// text_hook.cpp  --  give the Custom station its own wheel name (no other text is touched).
//
// Found in game_scarlett_master.exe (1.0.2.1):
//   0x375D280  GetText(ctx, labelHash, flag)            -> text source, then source->vfunc[1]
//   0x37580D0  FindTextSource(ctx, labelHash, ...)      (locked by 0xAB444B8)
//   0x3758400  walk loaded text dictionaries             -> calls 0x4FFE10 per dictionary
//   0x4FFE10   DictLookup(u32 dictionary, u32 labelHash) -> text object*, or null
//              (swiss table: 16-byte groups, entries {u32 hash, ..., object* at +8}); one caller.
//
// The PS5 mod hooked text lookup for the borrowed label and rewrote the string. Here 0x4FFE10 is
// hooked instead: a NEW label (kCustomLabel) returns a private copy of a real text object whose
// string pointer points at the user's name. Every other label goes straight to the original
// function, so no station's text is modified.

#include "text_hook.hpp"
#include <vise_game.hpp>
#include "wheel_inject.hpp"
#include "wheel_probe.hpp"

#include <windows.h>

#include <atomic>
#include <cstdio>
#include <cstring>
#include <string>

namespace fm {
namespace {

constexpr uintptr_t kDictLookupRva = 0x4FFE10;
constexpr uint8_t kPrologue[14] = {0x56, 0x48, 0x83, 0xEC, 0x20, 0x89, 0xC8, 0xF7, 0xD0, 0xA9, 0xFF, 0xFF, 0x3F, 0x00};

using DictLookupFn = void*(__fastcall*)(uint32_t dict, uint32_t hash);
DictLookupFn g_orig = nullptr;
std::atomic<void*> g_template{nullptr};   // a real text object (for the template label)
std::atomic<void*> g_fake{nullptr};       // our object for kCustomLabel (radio 0's name)
uint32_t g_template_label = 0;
// g_mem layout: +0x000 radio name objects (kMaxRadioLabels * 0x10), +0x200 song title/artist objects,
// +0x400 name buffers (kMaxRadioLabels * 2 * 0x400), +0x5000 trampoline, +0x6000 title buffers,
// +0x6800 artist buffers. Each text object is {vtable, text pointer}; the pointer is switched between
// its two buffers so a reader on another thread never sees half-written text.
uint8_t* g_mem = nullptr;
bool g_installed = false;
int g_kind = 0;                           // 1 = UTF-8, 2 = UTF-16 (as the template uses)

constexpr size_t kMemSize = 0x8000;
constexpr int kMaxRadioLabels = 8;        // matches kMaxWheelRadios
constexpr size_t kNameObjBase = 0x000;
constexpr size_t kSongObjBase = 0x200;
constexpr size_t kNameBufBase = 0x400;
constexpr size_t kNameBufStep = 0x800;    // 2 * 0x400 per radio
constexpr size_t kTrampOff = 0x5000;
constexpr size_t kTitleBuf[2] = {0x6000, 0x6400};
constexpr size_t kArtistBuf[2] = {0x6800, 0x6C00};

// The wheel's song lines: labels joaat("<id>S") / joaat("<id>A") for a made-up text id that changes
// with every song (so the wheel never keeps stale text). 0 = no label.
constexpr uint32_t kSongTextIdBase = 9900000;
struct SongText {
    size_t obj;
    size_t buf[2];
    int active;
    std::atomic<uint32_t> label;
};
SongText g_song[2] = {{kSongObjBase, {kTitleBuf[0], kTitleBuf[1]}, 0, {0}},
                      {kSongObjBase + 0x10, {kArtistBuf[0], kArtistBuf[1]}, 0, {0}}};   // title, artist
std::atomic<bool> g_song_ready{false};
uint32_t g_song_n = 0;

// One name object per radio: radio i's wheel label hash is wheel_custom_hash(i).
struct RadioName { size_t obj; size_t buf[2]; int active; uint32_t label; };
RadioName g_radio[kMaxRadioLabels];
int g_radio_n = 0;
std::atomic<int> g_current_radio{0};

// Writes text into a 0x400-byte buffer in the template's encoding. Returns false if it can't be encoded.
bool write_text(uint8_t* str, const std::string& text)
{
    memset(str, 0, 0x400);
    if (g_kind == 1) {
        size_t n = text.size() < 0x3FF ? text.size() : 0x3FF;
        while (n > 0 && n < text.size() && ((unsigned char)text[n] & 0xC0) == 0x80) --n;   // whole characters only
        memcpy(str, text.data(), n);
        return true;
    }
    const int n = MultiByteToWideChar(CP_UTF8, 0, text.c_str(), -1, reinterpret_cast<wchar_t*>(str), 0x1FF);
    if (n <= 0) {
        // Too long for the buffer: take the longest prefix that fits.
        std::wstring w(text.size() + 1, L'\0');
        const int m = MultiByteToWideChar(CP_UTF8, 0, text.c_str(), -1, w.data(), (int)w.size());
        if (m <= 0) return false;
        wchar_t* ws = reinterpret_cast<wchar_t*>(str);
        wcsncpy(ws, w.c_str(), 0x1FE);
        ws[0x1FE] = 0;   // the failed call may have left bytes here
    }
    return true;
}

// "Open": the radio wheel asks for this prompt every frame while it is on screen (song bar signal).
constexpr uint32_t kWheelOpenLabel = 0x6CE078BDu;
std::atomic<unsigned long long> g_open_ms{0};

// Dictionaries the game has looked text up in (text_hook_lookup tries them for a label).
constexpr int kDicts = 8;
std::atomic<uint32_t> g_dicts[kDicts];
std::atomic<int> g_ndicts{0};

std::atomic<bool> menu_dictionary{false};
void* menu_label(uint32_t dict,uint32_t hash);
void* __fastcall detour(uint32_t dict, uint32_t hash)
{
    {
        const int n = g_ndicts.load(std::memory_order_relaxed);
        bool seen = false;
        for (int i = 0; i < n && !seen; ++i) seen = g_dicts[i].load(std::memory_order_relaxed) == dict;
        if (!seen && n < kDicts) { g_dicts[n].store(dict, std::memory_order_relaxed); g_ndicts.store(n + 1, std::memory_order_release); }
    }
    if (hash == kWheelOpenLabel) g_open_ms.store(GetTickCount64(), std::memory_order_relaxed);
    // Each Custom radio has its own wheel label hash; answer with its own name object.
    for (int i = 0; i < g_radio_n; ++i)
        if (hash && hash == g_radio[i].label) return g_mem + g_radio[i].obj;
    if (g_song_ready.load(std::memory_order_acquire)) {
        for (const SongText& s : g_song) {
            if (hash && hash == s.label.load(std::memory_order_acquire)) return g_mem + s.obj;
        }
    }
    if(((hash & 0xfffff000u)==0xc6ad0000u || hash==0x7021d371u) &&
       menu_dictionary.load(std::memory_order_acquire)){
        if(auto label=menu_label(dict,hash))return label;
    }
    void* r = g_orig(dict, hash);
    if (r && hash == g_template_label && !g_template.load()) g_template = r;
    return r;
}

uint32_t joaat(const char* s)
{
    uint32_t h = 0;
    for (; *s; ++s) {
        char c = *s;
        if (c >= 'A' && c <= 'Z') c = (char)(c + 32);
        h += (uint8_t)c;
        h += h << 10;
        h ^= h >> 6;
    }
    h += h << 3;
    h ^= h >> 11;
    h += h << 15;
    return h;
}

bool rd(uintptr_t a, void* out, size_t n)
{
    if (a < 0x10000) return false;
    __try { memcpy(out, reinterpret_cast<const void*>(a), n); return true; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

// NUL-terminated printable text (UTF-8) or UTF-16 at p? Returns 1 = UTF-8, 2 = UTF-16, 0 = no.
int text_kind(uintptr_t p, char* preview, size_t pn)
{
    uint8_t b[128];
    if (p < 0x10000 || p > 0x7FFFFFFFFFFFull || !rd(p, b, sizeof b)) return 0;
    size_t n = 0;
    while (n < sizeof b && b[n] && (b[n] >= 0x20 || b[n] == '\t')) ++n;
    if (n >= 2 && n < sizeof b && b[n] == 0) {
        snprintf(preview, pn, "%.*s", (int)n, reinterpret_cast<char*>(b));
        return 1;
    }
    size_t w = 0;
    while (w * 2 + 1 < sizeof b && b[w * 2 + 1] == 0 && b[w * 2] >= 0x20) ++w;
    if (w >= 2 && w * 2 + 1 < sizeof b && b[w * 2] == 0 && b[w * 2 + 1] == 0) {
        size_t k = 0;
        for (; k < w && k + 1 < pn; ++k) preview[k] = (char)b[k * 2];
        preview[k] = 0;
        return 2;
    }
    return 0;
}

void* safe_lookup(uint32_t dict, uint32_t hash)
{
    __try { return g_orig(dict, hash); } __except (EXCEPTION_EXECUTE_HANDLER) { return nullptr; }
}

extern "C" const char* cr_radio_label(uint32_t hash);
void* menu_label(uint32_t dict,uint32_t hash){
    // Borrow the Settings label type, not the station-name buffers. The Rust
    // side owns the UTF-8 text rings. Keep stable objects for both generations.
    const char* text=cr_radio_label(hash);
    if(!text)return nullptr;
    struct Label { std::atomic<uintptr_t> type{}; std::atomic<const char*> text{}; };
    static_assert(sizeof(Label)==16);
    static Label labels[4097];
    static std::atomic<uintptr_t> type{};
    auto vt=type.load(std::memory_order_acquire);
    if(!vt){
        constexpr uint32_t settings=0x2226fb22u;
        auto source=safe_lookup(dict,settings);
        if(!source)source=safe_lookup(0xffffffffu,settings);
        uintptr_t object[2]{};
        if(!source || !rd(uintptr_t(source),object,sizeof(object)))return nullptr;
        auto base=uintptr_t(find_game_base());
        if(!base || object[0]<base || object[0]>=base+0x10000000u)return nullptr;
        char sample[8]{};
        if(text_kind(object[1],sample,sizeof(sample))!=1)return nullptr;
        vt=object[0];
        type.store(vt,std::memory_order_release);
    }
    auto& slot=labels[hash==0x7021d371u?4096u:hash&4095u];
    slot.type.store(vt,std::memory_order_relaxed);
    slot.text.store(text,std::memory_order_release);
    return &slot;
}
} // namespace

bool radio_menu_dictionary(bool enable){
    menu_dictionary.store(enable && g_installed,std::memory_order_release);
    return g_installed;
}

std::string text_hook_lookup(uint32_t hash)
{
    if (!g_orig || !hash || !g_kind) return {};
    void* obj = safe_lookup(0xFFFFFFFFu, hash);   // all dictionaries
    for (int i = 0, n = g_ndicts.load(std::memory_order_acquire); !obj && i < n; ++i)
        obj = safe_lookup(g_dicts[i].load(std::memory_order_relaxed), hash);
    if (!obj) return {};
    uint64_t p = 0;
    if (!rd((uintptr_t)obj + 8, &p, 8) || p < 0x10000 || p > 0x7FFFFFFFFFFFull) return {};
    uint8_t b[512] = {};
    if (!rd((uintptr_t)p, b, sizeof b - 2)) return {};
    if (g_kind == 1) {
        size_t n = 0;
        while (n < sizeof b - 2 && b[n]) ++n;
        return std::string(reinterpret_cast<char*>(b), n);
    }
    const wchar_t* w = reinterpret_cast<const wchar_t*>(b);
    size_t n = 0;
    while (n < (sizeof b - 2) / 2 && w[n]) ++n;
    if (!n) return {};
    const int m = WideCharToMultiByte(CP_UTF8, 0, w, (int)n, nullptr, 0, nullptr, nullptr);
    std::string out(m > 0 ? m : 0, '\0');
    if (m > 0) WideCharToMultiByte(CP_UTF8, 0, w, (int)n, out.data(), m, nullptr, nullptr);
    return out;
}

bool text_hook_install(LogFn L, uint32_t template_label)
{
    if (g_installed) return true;
    uint8_t* base = find_game_base();
    if (!base) { L("text: game image not found"); return false; }
    uint8_t* target = base + kDictLookupRva;
    uint8_t cur[14] = {};
    if (!rd((uintptr_t)target, cur, 14) || memcmp(cur, kPrologue, 14) != 0) {
        L("text: dictionary lookup not where expected (different game build?), using fallback name");
        return false;
    }
    g_template_label = template_label;
    g_mem = static_cast<uint8_t*>(VirtualAlloc(nullptr, kMemSize, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
    if (!g_mem) { L("text: alloc failed"); return false; }

    // Trampoline: the 14 original bytes, then jmp [rip] back to target+14.
    uint8_t* tramp = g_mem + kTrampOff;
    memcpy(tramp, kPrologue, 14);
    const uint8_t jmp_abs[6] = {0xFF, 0x25, 0, 0, 0, 0};
    memcpy(tramp + 14, jmp_abs, 6);
    const uint64_t back = (uint64_t)(uintptr_t)(target + 14);
    memcpy(tramp + 20, &back, 8);
    g_orig = reinterpret_cast<DictLookupFn>(tramp);

    // Patch: jmp [rip] -> detour (exactly 14 bytes, over whole instructions).
    uint8_t patch[14];
    memcpy(patch, jmp_abs, 6);
    const uint64_t to = (uint64_t)(uintptr_t)&detour;
    memcpy(patch + 6, &to, 8);
    DWORD old = 0;
    if (!VirtualProtect(target, 14, PAGE_EXECUTE_READWRITE, &old)) { L("text: VirtualProtect failed"); return false; }
    memcpy(target, patch, 14);
    FlushInstructionCache(GetCurrentProcess(), target, 14);
    DWORD tmp;
    VirtualProtect(target, 14, old, &tmp);
    g_installed = true;
    L("text: hooked dictionary lookup at game+%X; Custom label %08X", (unsigned)kDictLookupRva, kCustomLabel);
    return true;
}

bool text_hook_have_template() { return g_template.load() != nullptr; }
bool text_hook_ready() { return g_fake.load() != nullptr; }
void text_hook_disable()
{
    g_song_ready = false;
    g_fake = nullptr;
    g_radio_n = 0;
}

bool text_hook_build(LogFn L, const std::vector<std::string>& names)
{
    if (g_fake.load()) return true;
    const uintptr_t t = (uintptr_t)g_template.load();
    if (!t || names.empty()) return false;
    uint8_t obj[0x100] = {};
    if (!rd(t, obj, sizeof obj)) { L("text: template object unreadable"); return false; }
    for (int off = 0; off < 0x40; off += 16) {
        L("text: template +%02X: %016llx %016llx", off, *reinterpret_cast<unsigned long long*>(obj + off),
          *reinterpret_cast<unsigned long long*>(obj + off + 8));
    }
    // Text objects are { vtable (in the game image), const char* text }: on 1.0.2.1 the text is at +8.
    const uintptr_t base = (uintptr_t)find_game_base();
    const uint64_t vt = *reinterpret_cast<uint64_t*>(obj);
    if (!base || vt < base || vt >= base + 0x10000000ull) {
        L("text: template object has no vtable at +0 (%llx); using fallback name", (unsigned long long)vt);
        return false;
    }
    const int field = 8;
    char preview[96] = {};
    const int kind = text_kind((uintptr_t)*reinterpret_cast<uint64_t*>(obj + field), preview, sizeof preview);
    if (!kind) { L("text: template +8 is not text; using fallback name"); return false; }
    L("text: template text at +%02X (%s): \"%s\"", field, kind == 1 ? "UTF-8" : "UTF-16", preview);

    const int n = (int)(std::min)(names.size(), (size_t)kMaxRadioLabels);
    if (n < 1) return false;
    memset(g_mem, 0, kNameBufBase + (size_t)kMaxRadioLabels * kNameBufStep);   // objects + name buffers
    g_kind = kind;
    g_radio_n = n;
    for (int i = 0; i < n; ++i) {
        RadioName& r = g_radio[i];
        r.obj = kNameObjBase + (size_t)i * 0x10;
        r.buf[0] = kNameBufBase + (size_t)i * kNameBufStep;
        r.buf[1] = r.buf[0] + 0x400;
        r.active = 0;
        r.label = wheel_custom_hash(i);   // radio 0 = kCustomHash = kCustomLabel
        memcpy(g_mem + r.obj, obj, 0x10); // vtable + text pointer only
        if (!write_text(g_mem + r.buf[0], names[i])) return false;
        const uint64_t sp = (uint64_t)(uintptr_t)(g_mem + r.buf[0]);
        memcpy(g_mem + r.obj + field, &sp, 8);
    }
    g_fake = g_mem + g_radio[0].obj;
    // The song title / artist objects: same model, each pointing at its first (empty) buffer.
    for (SongText& s : g_song) {
        memcpy(g_mem + s.obj, obj, 0x10);
        memset(g_mem + s.buf[0], 0, 0x400);
        const uint64_t bp = (uint64_t)(uintptr_t)(g_mem + s.buf[0]);
        memcpy(g_mem + s.obj + field, &bp, 8);
        s.active = 0;
        s.label = 0;
    }
    g_song_ready.store(true, std::memory_order_release);
    L("text: %d Custom radio label(s) built (radio 0 = %08X, %d name object(s))", n, (unsigned)g_radio[0].label, n);
    return true;
}

void text_hook_set_current(int i)
{
    g_current_radio.store(i >= 0 && i < kMaxRadioLabels ? i : 0, std::memory_order_relaxed);
}

bool text_hook_set_radio(int i, const std::string& text)
{
    if (i < 0 || i >= g_radio_n || !g_kind || text.empty()) return false;
    RadioName& r = g_radio[i];
    // Fill the buffer the game is NOT reading, then switch the text pointer in one aligned
    // 8-byte store, so a lookup on another thread sees either the old or the new name.
    const int next = r.active ^ 1;
    if (!write_text(g_mem + r.buf[next], text)) return false;
    InterlockedExchange64(reinterpret_cast<volatile LONG64*>(g_mem + r.obj + 8), (LONG64)(uintptr_t)(g_mem + r.buf[next]));
    r.active = next;
    return true;
}

bool text_hook_set(const std::string& text)
{
    return text_hook_set_radio(g_current_radio.load(std::memory_order_relaxed), text);
}

bool text_hook_set_song(const std::string& title, const std::string& artist)
{
    if (!g_fake.load() || !g_kind || !g_song_ready.load()) return false;
    const uint32_t id = kSongTextIdBase + (g_song_n++ % 10000);
    const std::string* text[2] = {&title, &artist};
    for (int i = 0; i < 2; ++i) {
        SongText& s = g_song[i];
        if (text[i]->empty()) { s.label.store(0, std::memory_order_release); continue; }
        // Fill the buffer the game is not reading, switch the pointer, then publish the new label.
        const int next = s.active ^ 1;
        if (!write_text(g_mem + s.buf[next], *text[i])) { s.label.store(0, std::memory_order_release); continue; }
        InterlockedExchange64(reinterpret_cast<volatile LONG64*>(g_mem + s.obj + 8), (LONG64)(uintptr_t)(g_mem + s.buf[next]));
        s.active = next;
        char b[16];
        snprintf(b, sizeof b, "%u%c", id, i == 0 ? 'S' : 'A');
        s.label.store(joaat(b), std::memory_order_release);
    }
    return true;
}

uint32_t text_hook_song_label(bool artist)
{
    if (!g_fake.load(std::memory_order_relaxed)) return 0;
    return g_song[artist ? 1 : 0].label.load(std::memory_order_acquire);
}

unsigned long long text_hook_wheel_open_ms() { return g_open_ms.load(); }

} // namespace fm
