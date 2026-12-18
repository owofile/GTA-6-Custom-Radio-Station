// Custom's own logo picture: see custom_logo.hpp.
//
// The texture (radio_mudclub, Thrillbilly Mud Club Radio) is 256x256 BC7 in the console's tiled layout
// (Gfx10 S4K: 16 x 16 blocks of 16 bytes per 4 KiB tile), 65536 bytes, one mip. The game reads it
// with DirectStorage when the wheel's logos load; the plugin hands that read the encoded picture.
#include "custom_logo.hpp"
#include "json_lite.hpp"
#include "wheel_probe.hpp"

#include <windows.h>
#include <winhttp.h>
#include <wincodec.h>
#include <wrl/client.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

namespace fm {
namespace {

using Microsoft::WRL::ComPtr;

constexpr int kSize = 256;                 // pixels
constexpr int kBlocks = kSize / 4;         // 64 x 64 BC7 blocks
constexpr size_t kTexBytes = 65536;

LogFn g_log = nullptr;
std::thread g_thread;
std::atomic<bool> g_stop{false};

// The current song's cover, fetched in the background and shown as Custom's logo (custom_logo_cover).
std::thread g_cover_thread;
std::mutex g_cover_mu;
std::condition_variable g_cover_cv;
std::string g_cover_pending;      // the latest id requested; empty = idle
bool g_cover_quit = false;

// ---- the picture -------------------------------------------------------------------------------
// Read the PNG from this module (the ASI, or the offline test executable).
HRESULT open_picture(IWICImagingFactory* factory, const std::wstring& path, IWICBitmapDecoder** out)
{
    if (!path.empty())
        return factory->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, out);
    HMODULE self = nullptr;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                            reinterpret_cast<LPCWSTR>(&open_picture), &self))
        return HRESULT_FROM_WIN32(GetLastError());
    const auto info = FindResourceW(self, L"RADIO_DEFAULT_LOGO", MAKEINTRESOURCEW(10)); // RCDATA
    if (!info) return HRESULT_FROM_WIN32(GetLastError());
    const auto data = LoadResource(self, info);
    auto bytes = data ? static_cast<BYTE*>(LockResource(data)) : nullptr;
    const auto size = SizeofResource(self, info);
    if (!bytes || !size) return E_FAIL;
    ComPtr<IWICStream> stream;
    HRESULT hr = factory->CreateStream(&stream);
    if (FAILED(hr)) return hr;
    hr = stream->InitializeFromMemory(bytes, size);
    if (FAILED(hr)) return hr;
    return factory->CreateDecoderFromStream(stream.Get(), nullptr, WICDecodeMetadataCacheOnDemand, out);
}

bool load_rgba(const std::wstring& path, std::vector<uint8_t>& rgba, std::string& error)
{
    const HRESULT co = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    bool ok = false;
    {
        ComPtr<IWICImagingFactory> f;
        ComPtr<IWICBitmapDecoder> dec;
        ComPtr<IWICBitmapFrameDecode> frame;
        ComPtr<IWICFormatConverter> conv;
        ComPtr<IWICBitmapScaler> scaler;
        UINT w = 0, h = 0;
        HRESULT hr = S_OK;
        char code[32];
        if (FAILED(hr = CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&f)))) {
            std::snprintf(code, sizeof(code), " (%08lX)", (unsigned long)hr);
            error = std::string("Windows' image decoder is not available") + code;
        } else if (FAILED(hr = open_picture(f.Get(), path, &dec))) {
            std::snprintf(code, sizeof(code), " (%08lX)", (unsigned long)hr);
            error = std::string("cannot open the picture (missing, or not a format Windows can read)") + code;
        }
        else if (FAILED(dec->GetFrame(0, &frame)) || FAILED(frame->GetSize(&w, &h)) || !w || !h)
            error = "cannot read the picture";
        else if (FAILED(f->CreateFormatConverter(&conv)) ||
                 FAILED(conv->Initialize(frame.Get(), GUID_WICPixelFormat32bppRGBA, WICBitmapDitherTypeNone, nullptr, 0.0,
                                         WICBitmapPaletteTypeCustom)))
            error = "cannot convert the picture to RGBA";
        else {
            IWICBitmapSource* src = conv.Get();
            if (w != kSize || h != kSize) {
                if (FAILED(f->CreateBitmapScaler(&scaler)) ||
                    FAILED(scaler->Initialize(conv.Get(), kSize, kSize, WICBitmapInterpolationModeHighQualityCubic))) {
                    error = "cannot resize the picture";
                    src = nullptr;
                } else {
                    src = scaler.Get();
                }
            }
            rgba.assign(size_t(kSize) * kSize * 4, 0);
            if (src && SUCCEEDED(src->CopyPixels(nullptr, kSize * 4, (UINT)rgba.size(), rgba.data())))
                ok = true;
            else if (src)
                error = "cannot read the picture's pixels";
        }
    }
    if (SUCCEEDED(co)) CoUninitialize();
    return ok;
}

// ---- BC7 mode 6 (one subset, RGBA 7.7.7.7 endpoints with a p-bit each, 4-bit indices) ---------
constexpr int kWeights[16] = {0, 4, 9, 13, 17, 21, 26, 30, 34, 38, 43, 47, 51, 55, 60, 64};

struct Fit {
    long long err = -1;
    int e0[4]{}, e1[4]{}, pb0 = 0, pb1 = 0, idx[16]{};
};

void encode_block(const int p[16][4], uint8_t out[16])
{
    int lo[4], hi[4];
    for (int c = 0; c < 4; ++c) {
        lo[c] = 255; hi[c] = 0;
        for (int i = 0; i < 16; ++i) { lo[c] = std::min(lo[c], p[i][c]); hi[c] = std::max(hi[c], p[i][c]); }
    }
    Fit best;
    for (int round = 0; round < 2; ++round) {
        for (int pb0 = 0; pb0 < 2; ++pb0)
            for (int pb1 = 0; pb1 < 2; ++pb1) {
                Fit f;
                f.pb0 = pb0; f.pb1 = pb1;
                int c0[4], c1[4];
                for (int c = 0; c < 4; ++c) {
                    f.e0[c] = std::clamp((lo[c] - pb0 + 1) >> 1, 0, 127);
                    f.e1[c] = std::clamp((hi[c] - pb1 + 1) >> 1, 0, 127);
                    c0[c] = (f.e0[c] << 1) | pb0;
                    c1[c] = (f.e1[c] << 1) | pb1;
                }
                int pal[16][4];
                for (int k = 0; k < 16; ++k)
                    for (int c = 0; c < 4; ++c) pal[k][c] = ((64 - kWeights[k]) * c0[c] + kWeights[k] * c1[c] + 32) >> 6;
                f.err = 0;
                for (int i = 0; i < 16; ++i) {
                    int bk = 0;
                    long long bd = -1;
                    for (int k = 0; k < 16; ++k) {
                        long long d = 0;
                        for (int c = 0; c < 4; ++c) { const long long t = p[i][c] - pal[k][c]; d += t * t; }
                        if (bd < 0 || d < bd) { bd = d; bk = k; }
                    }
                    f.idx[i] = bk;
                    f.err += bd;
                }
                if (best.err < 0 || f.err < best.err) best = f;
            }
        // Endpoints refit once by least squares on the chosen indices.
        double a11 = 0, a12 = 0, a22 = 0;
        for (int i = 0; i < 16; ++i) {
            const double w = kWeights[best.idx[i]] / 64.0;
            a11 += (1 - w) * (1 - w); a12 += (1 - w) * w; a22 += w * w;
        }
        const double det = a11 * a22 - a12 * a12;
        if (det > 1e-9) {
            for (int c = 0; c < 4; ++c) {
                double b1 = 0, b2 = 0;
                for (int i = 0; i < 16; ++i) {
                    const double w = kWeights[best.idx[i]] / 64.0;
                    b1 += (1 - w) * p[i][c]; b2 += w * p[i][c];
                }
                lo[c] = std::clamp((int)std::nearbyint((a22 * b1 - a12 * b2) / det), 0, 255);
                hi[c] = std::clamp((int)std::nearbyint((a11 * b2 - a12 * b1) / det), 0, 255);
            }
        }
    }
    // The first pixel's index must have its top bit clear: swap the endpoints if it does not.
    if (best.idx[0] >= 8) {
        for (int c = 0; c < 4; ++c) std::swap(best.e0[c], best.e1[c]);
        std::swap(best.pb0, best.pb1);
        for (int& i : best.idx) i = 15 - i;
    }
    std::memset(out, 0, 16);
    int pos = 0;
    auto put = [&](uint32_t v, int bits) {
        for (int b = 0; b < bits; ++b, ++pos)
            if (v >> b & 1) out[pos >> 3] |= uint8_t(1u << (pos & 7));
    };
    put(1u << 6, 7);                                   // mode 6
    for (int c = 0; c < 4; ++c) { put(best.e0[c], 7); put(best.e1[c], 7); }
    put(best.pb0, 1);
    put(best.pb1, 1);
    put(best.idx[0], 3);
    for (int i = 1; i < 16; ++i) put(best.idx[i], 4);
}

// Byte offset of block (x, y) in the tiled texture: 4 KiB tiles of 16 x 16 blocks, row-major, and
// inside a tile the block's bits in the order y0 y1 x0 x1 y2 x2 y3 x3.
size_t tiled_offset(int x, int y)
{
    static constexpr struct { bool is_x; int bit; } kEq[8] = {
        {false, 0}, {false, 1}, {true, 0}, {true, 1}, {false, 2}, {true, 2}, {false, 3}, {true, 3}};
    unsigned a = 0;
    for (int k = 0; k < 8; ++k) a |= unsigned(((kEq[k].is_x ? x % 16 : y % 16) >> kEq[k].bit) & 1) << k;
    const size_t tile = size_t(y / 16) * (kBlocks / 16) + x / 16;
    return tile * 4096 + a * 16;
}

// ---- the game's DirectStorage --------------------------------------------------------------------
// The title reads the texture with one DirectStorage request: zlib data from ttdb_ui.ttpf, inflated
// into its memory. Runners provide XCRDAPI.dll's interface (larp in its own code), and the title calls
// it through its objects' method tables; the plugin replaces two methods: opening a file (to know
// ttdb_ui.ttpf's file objects) and enqueuing a request. The texture's request is passed on reading
// the encoded picture from memory instead.

// A read request as the title builds it, 0x48 bytes.
struct DsRequest {
    uint64_t options;
    void* destination;
    uint64_t page_offset;
    uint32_t destination_size;
    uint32_t pad0;
    const void* source;          // a file object, or with kMemorySource an address
    uint64_t offset;
    uint32_t source_size;
    uint32_t intermediate_size;
    uint64_t tag;
    const char* name;
};
static_assert(sizeof(DsRequest) == 0x48, "DirectStorage request layout");

struct DsQueueDesc {
    uint64_t source_type;
    uint16_t capacity;
    int8_t priority;
    const char* name;
    uint64_t unknown;
};

constexpr uint64_t kZlib = 1;
constexpr uint64_t kBcpack = 0xFull << 1;
constexpr uint64_t kPageDestination = 1ull << 21;
constexpr uint64_t kMemorySource = 1ull << 22;

// GTA VI 1.0.2.1 (game_scarlett_master.exe): where XCRDAPI.dll!DStorageGetFactory's address is kept,
// and where the texture's compressed data lies in ttdb_ui.ttpf.
constexpr uintptr_t kGetFactoryIatRva = 0x6793FB8;
constexpr uint64_t kLogoOffset = 0xDE2B600;
constexpr uint32_t kLogoPacked = 55167;
// CN edition: the second radio's own logo slot (ICON_DONOR, a hidden station next to Thrillbilly
// in ttdb_ui.ttpf). Radio 1 borrows this slot so the two radios show different pictures. Found by
// probe: it is not preloaded with the wheel logos; the game reads it when the radio is shown.
constexpr uint64_t kLogoOffset2 = 0xDE33D00;
constexpr uint32_t kLogoPacked2 = 26900;
constexpr GUID kFactoryIid = {0x62959D11, 0xD45F, 0x4884, {0xA0, 0xA3, 0xF7, 0x86, 0x2E, 0xA2, 0x43, 0xAE}};
constexpr int kOpenFileSlot = 4, kCreateQueueSlot = 10, kEnqueueSlot = 3;

using GetFactoryFn = HRESULT (*)(const GUID*, void**);
using OpenFileFn = HRESULT (*)(void*, const wchar_t*, const GUID*, void**);
using CreateQueueFn = HRESULT (*)(void*, const DsQueueDesc*, const GUID*, void**);
using EnqueueFn = void (*)(void*, const DsRequest*);

// The encoded picture the game's logo read gets (BC7, 65536 bytes), shared so an update on a song
// change never frees the buffer a DirectStorage read is still copying. g_picture_prev keeps the one
// before it alive until the next swap; reads complete in milliseconds, song changes are seconds apart.
std::atomic<std::shared_ptr<const std::vector<uint8_t>>> g_picture;
std::atomic<std::shared_ptr<const std::vector<uint8_t>>> g_picture_prev;
std::atomic<std::shared_ptr<const std::vector<uint8_t>>> g_default_picture;   // set once at init, before the hooks
std::atomic<std::shared_ptr<const std::vector<uint8_t>>> g_icon2;             // radio 1's own wheel icon
// CN edition: the current playlist's cover. When set it wins over the song cover for the DE2B600 slot
// (the single radio's wheel cell), so the wheel icon follows the playlist, not the song.
std::atomic<std::shared_ptr<const std::vector<uint8_t>>> g_playlist_picture;
// CN probe: solid red card for the DE33D00 slot, so the user can see which wheel cell uses it.
// Remove once that slot's station is identified.
std::atomic<std::shared_ptr<const std::vector<uint8_t>>> g_red_picture;
// CN probe: numbered cards replacing the preloaded radio logos (0x105xxxxx..0x106xxxxx) so the
// user can report which numbered card the ICON_DONOR slot shows. Remove once located.
std::vector<std::shared_ptr<const std::vector<uint8_t>>> g_numbers;
std::atomic<bool> g_numbers_ready{false};
std::atomic<int> g_num_seq{0};
std::atomic<int> g_num_logged{0};
std::atomic<OpenFileFn> g_open_file{nullptr};
std::atomic<EnqueueFn> g_enqueue{nullptr};
void** g_open_file_slot = nullptr;
void** g_enqueue_slot = nullptr;
std::atomic<void*> g_ui_files[8]{};            // ttdb_ui.ttpf's file objects, as they are opened
std::atomic<int> g_logged{0};
std::atomic<int> g_swapped{0};
std::atomic<int> g_near_logged{0};
std::atomic<bool> g_seen_read{false};

bool ends_with_ui_pool(const wchar_t* path)
{
    static constexpr wchar_t kName[] = L"ttdb_ui.ttpf";
    constexpr size_t n = sizeof(kName) / sizeof(kName[0]) - 1;
    const size_t len = std::wcslen(path);
    return len >= n && _wcsicmp(path + len - n, kName) == 0 && (len == n || path[len - n - 1] == L'\\' || path[len - n - 1] == L'/');
}

HRESULT hooked_open_file(void* factory, const wchar_t* path, const GUID* iid, void** out)
{
    const HRESULT hr = g_open_file.load()(factory, path, iid, out);
    if (SUCCEEDED(hr) && path && out && *out && ends_with_ui_pool(path)) {
        for (auto& slot : g_ui_files) {
            void* expected = nullptr;
            if (slot.compare_exchange_strong(expected, *out)) break;
        }
    }
    return hr;
}

// 0: not one of ours; 1: the Thrillbilly slot (radio 0); 2: the ICON_DONOR slot (radio 1).
// Matched by offset + packed size + destination size alone. The two slots are unique in the UI
// pool, and the ICON_DONOR slot's request does not always carry a file object we saw opened (it
// comes through a different handle), so a source check would reject it.
int logo_request(const DsRequest& r)
{
    if (r.destination_size != kTexBytes) return 0;
    if (r.options & (kMemorySource | kPageDestination | kBcpack) || !(r.options & kZlib)) return 0;
    if (r.offset == kLogoOffset && r.source_size == kLogoPacked) return 1;
    if (r.offset == kLogoOffset2 && r.source_size == kLogoPacked2) return 2;
    return 0;
}

void hooked_enqueue(void* queue, const DsRequest* request)
{
    const EnqueueFn next = g_enqueue.load();
    if (!g_seen_read.exchange(true)) g_log("logo: the game's DirectStorage reads now pass through the plugin");
    // CN probe: log every 256x256 logo texture read so we can map wheel logo pointers to their
    // ttdb_ui.ttpf offsets (needed for per-radio station icons). Remove once the mapping is known.
    static std::atomic<int> g_probe{0};
    if (request && request->destination_size == kTexBytes && !(request->options & kMemorySource) &&
        g_probe.fetch_add(1) < 4096)
        g_log("logo-probe: offset=%llX packed=%u dest=%p src=%p",
              (unsigned long long)request->offset, request->source_size, request->destination, request->source);
    if (request && (request->offset == kLogoOffset || request->offset == kLogoOffset2)) {
        if (const int how = logo_request(*request)) {
            // CN edition: the single radio's cell (DE2B600, how==1) shows the current playlist's
            // cover when one is set, else the song cover / default logo. The DE33D00 slot (how==2)
            // is no longer used (the second wheel radio is gone); keep the probe card harmless.
            std::shared_ptr<const std::vector<uint8_t>> pic;
            if (how == 1) {
                pic = g_playlist_picture.load();
                if (!pic) pic = g_picture.load();
            } else {
                pic = g_red_picture.load();
            }
            if (!pic) { next(queue, request); return; }
            DsRequest mine = *request;
            mine.options = (request->options & ~kZlib) | kMemorySource;
            mine.source = pic->data();
            mine.offset = 0;
            mine.source_size = uint32_t(kTexBytes);
            mine.intermediate_size = 0;
            if (g_swapped.fetch_add(1) < 4)
                g_log("logo: the game is loading the logo texture; it gets your picture (radio %d)", how - 1);
            else
                g_log("logo: the game loaded the logo texture again (#%d); it gets your picture (radio %d)",
                      g_swapped.load(), how - 1);
            next(queue, &mine);
            return;
        }
        if (g_logged.fetch_add(1) < 4)
            g_log("logo: a read at the logo's position that is not the logo (options %llX, %u -> %u bytes); left alone",
                  (unsigned long long)request->options, request->source_size, request->destination_size);
    } else if (request && request->offset >= kLogoOffset - 0x10000 && request->offset <= kLogoOffset + 0x10000) {
        if (g_near_logged.fetch_add(1) < 10)
            g_log("logo: a read near the logo's position (offset %llX, %u -> %u bytes, options %llX); left alone",
                  (unsigned long long)request->offset, request->source_size, request->destination_size,
                  (unsigned long long)request->options);
    }
    // CN probe: the ~49 station logos the game preloads at startup live at 0x105xxxxx..0x106xxxxx
    // (packed 15-29 KB). Replace each, in load order, with a numbered card. The ICON_DONOR slot
    // (radio 1) is one of these, so the user can report the card number it shows. Remove once located.
    if (request && g_numbers_ready.load() &&
        request->offset >= 0x10500000 && request->offset <= 0x10690000 &&
        request->source_size >= 15000 && request->destination_size == kTexBytes) {
        const int idx = g_num_seq.fetch_add(1);
        if (idx >= 0 && idx < (int)g_numbers.size()) {
            const auto& pic = g_numbers[idx];
            DsRequest mine = *request;
            mine.options = (request->options & ~kZlib) | kMemorySource;
            mine.source = pic->data();
            mine.offset = 0;
            mine.source_size = uint32_t(kTexBytes);
            mine.intermediate_size = 0;
            if (g_num_logged.fetch_add(1) < 8)
                g_log("logo: preloaded radio logo #%d (offset %llX) -> numbered card", idx + 1,
                      (unsigned long long)request->offset);
            next(queue, &mine);
            return;
        }
    }
    next(queue, request);
}

bool readable_ptr(const void* p, size_t n, bool exec)
{
    MEMORY_BASIC_INFORMATION mbi{};
    if (!p || !VirtualQuery(p, &mbi, sizeof(mbi)) || mbi.State != MEM_COMMIT || (mbi.Protect & (PAGE_GUARD | PAGE_NOACCESS)))
        return false;
    if (exec && !(mbi.Protect & (PAGE_EXECUTE | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY)))
        return false;
    return static_cast<const uint8_t*>(p) + n <= static_cast<const uint8_t*>(mbi.BaseAddress) + mbi.RegionSize;
}

// Calls into the runner, guarded: a runner that does not offer these the way larp does fails here
// instead of taking the game down.
HRESULT seh_get_factory(GetFactoryFn fn, void** out)
{
    __try {
        return fn(&kFactoryIid, out);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return E_FAIL;
    }
}

HRESULT seh_create_queue(CreateQueueFn fn, void* factory, const DsQueueDesc* desc, void** out)
{
    __try {
        return fn(factory, desc, nullptr, out);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return E_FAIL;
    }
}

bool patch_slot(void** slot, void* fn, void** old)
{
    DWORD prot = 0;
    if (!VirtualProtect(slot, sizeof(void*), PAGE_READWRITE, &prot)) return false;
    *old = InterlockedExchangePointer(slot, fn);
    DWORD ignored = 0;
    VirtualProtect(slot, sizeof(void*), prot, &ignored);
    FlushInstructionCache(GetCurrentProcess(), slot, sizeof(void*));
    return true;
}

// Finds the runner's DirectStorage methods and puts the hooks in. Empty on success, else why not.
std::string install_hooks()
{
    uint8_t* const game = find_game_base();
    if (!game) return "the game was not found in memory";
    auto** const iat = reinterpret_cast<void**>(game + kGetFactoryIatRva);
    if (!readable_ptr(iat, sizeof(void*), false)) return "the game's DirectStorage import is not readable (another game version?)";
    auto* const get_factory = reinterpret_cast<GetFactoryFn>(*iat);
    if (!readable_ptr(reinterpret_cast<void*>(get_factory), 1, true)) return "DirectStorage is not set up yet";

    void* factory = nullptr;
    if (FAILED(seh_get_factory(get_factory, &factory)) || !readable_ptr(factory, sizeof(void*), false))
        return "DirectStorage did not hand out its factory";
    auto** const factory_methods = *static_cast<void***>(factory);
    if (!readable_ptr(factory_methods, sizeof(void*) * (kCreateQueueSlot + 1), false)) return "DirectStorage's factory looks different";

    // A queue of our own shows the method table every queue shares. It stays open and empty.
    const DsQueueDesc desc{0, 128, 0, "custom-radio logo", 1};
    void* queue = nullptr;
    auto* const create_queue = reinterpret_cast<CreateQueueFn>(factory_methods[kCreateQueueSlot]);
    if (!readable_ptr(reinterpret_cast<void*>(create_queue), 1, true) ||
        FAILED(seh_create_queue(create_queue, factory, &desc, &queue)) || !readable_ptr(queue, sizeof(void*), false))
        return "DirectStorage did not make a queue";
    auto** const queue_methods = *static_cast<void***>(queue);
    if (!readable_ptr(queue_methods, sizeof(void*) * (kEnqueueSlot + 1), false) ||
        !readable_ptr(queue_methods[kEnqueueSlot], 1, true) || !readable_ptr(factory_methods[kOpenFileSlot], 1, true))
        return "DirectStorage's queue looks different";

    g_enqueue = reinterpret_cast<EnqueueFn>(queue_methods[kEnqueueSlot]);
    g_open_file = reinterpret_cast<OpenFileFn>(factory_methods[kOpenFileSlot]);
    void* old = nullptr;
    if (!patch_slot(&factory_methods[kOpenFileSlot], reinterpret_cast<void*>(&hooked_open_file), &old))
        return "cannot change DirectStorage's file method";
    g_open_file_slot = &factory_methods[kOpenFileSlot];
    if (!patch_slot(&queue_methods[kEnqueueSlot], reinterpret_cast<void*>(&hooked_enqueue), &old)) {
        patch_slot(g_open_file_slot, reinterpret_cast<void*>(g_open_file.load()), &old);
        g_open_file_slot = nullptr;
        return "cannot change DirectStorage's queue method";
    }
    g_enqueue_slot = &queue_methods[kEnqueueSlot];
    return {};
}

void remove_hooks()
{
    void* old = nullptr;
    if (g_enqueue_slot) patch_slot(g_enqueue_slot, reinterpret_cast<void*>(g_enqueue.load()), &old);
    if (g_open_file_slot) patch_slot(g_open_file_slot, reinterpret_cast<void*>(g_open_file.load()), &old);
    g_enqueue_slot = g_open_file_slot = nullptr;
}

void sleep_for(double seconds)
{
    const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(int(seconds * 1000));
    while (!g_stop.load() && std::chrono::steady_clock::now() < until)
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
}

void worker(std::wstring path)
{
    std::string error;
    auto pic = std::make_shared<const std::vector<uint8_t>>(custom_logo_encode(path, error));
    if (pic->empty()) {
        g_log("logo: %s; Custom shows the Thrillbilly logo instead", error.c_str());
        return;
    }
    g_default_picture = pic;
    g_picture = pic;
    // DirectStorage is set up early; give it a minute in case the plugin starts first.
    for (int tries = 0; !g_stop.load(); ++tries) {
        error = install_hooks();
        if (error.empty()) {
            g_log("logo: your picture is ready (%zu bytes); the game will get it when it loads the logo", pic->size());
            return;
        }
        if (tries >= 60) break;
        sleep_for(1.0);
    }
    if (!g_stop.load()) g_log("logo: %s; Custom shows the Thrillbilly logo instead", error.c_str());
}

// ---- the current song's cover (bilibili / YouTube), shown as Custom's logo ---------------------
std::string narrow(const std::wstring& w)
{
    if (w.empty()) return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    std::string s(n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), s.data(), n, nullptr, nullptr);
    return s;
}

std::wstring widen(const std::string& s)
{
    if (s.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0);
    std::wstring w(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), w.data(), n);
    return w;
}

// rgba (256x256x4) -> the game's BC7 tiled layout.
std::vector<uint8_t> encode_rgba_tiled(const std::vector<uint8_t>& rgba)
{
    std::vector<uint8_t> tiled(kTexBytes);
    int px[16][4];
    for (int by = 0; by < kBlocks; ++by)
        for (int bx = 0; bx < kBlocks; ++bx) {
            for (int i = 0; i < 16; ++i) {
                const uint8_t* s = &rgba[(size_t(by * 4 + i / 4) * kSize + bx * 4 + i % 4) * 4];
                for (int c = 0; c < 4; ++c) px[i][c] = s[c];
            }
            encode_block(px, &tiled[tiled_offset(bx, by)]);
        }
    return tiled;
}

// CN probe: a 256x256 white card with the number `n` in black (to locate the ICON_DONOR texture).
// Returns RGBA, matching what encode_rgba_tiled expects.
std::vector<uint8_t> make_number_rgba(int n)
{
    const int W = kSize, H = kSize;
    std::vector<uint8_t> bgra(size_t(W) * H * 4);
    HDC screen = GetDC(nullptr);
    HDC dc = CreateCompatibleDC(screen);
    HBITMAP bmp = CreateCompatibleBitmap(screen, W, H);
    HGDIOBJ old = SelectObject(dc, bmp);
    RECT r{0, 0, W, H};
    FillRect(dc, &r, static_cast<HBRUSH>(GetStockObject(WHITE_BRUSH)));
    wchar_t t[16];
    _snwprintf_s(t, _countof(t), _TRUNCATE, L"%d", n);
    HFONT font = CreateFontW(190, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                             OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                             DEFAULT_PITCH | FF_DONTCARE, L"Arial");
    HGDIOBJ oldfont = SelectObject(dc, font);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, RGB(0, 0, 0));
    DrawTextW(dc, t, -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = W;
    bmi.bmiHeader.biHeight = -H;
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;
    GetDIBits(dc, bmp, 0, H, bgra.data(), &bmi, DIB_RGB_COLORS);
    SelectObject(dc, oldfont);
    SelectObject(dc, old);
    DeleteObject(font);
    DeleteObject(bmp);
    DeleteDC(dc);
    ReleaseDC(nullptr, screen);
    std::vector<uint8_t> rgba(size_t(W) * H * 4);
    for (size_t i = 0; i < size_t(W) * H; ++i) {
        rgba[i * 4 + 0] = bgra[i * 4 + 2];   // B -> R
        rgba[i * 4 + 1] = bgra[i * 4 + 1];   // G
        rgba[i * 4 + 2] = bgra[i * 4 + 0];   // R -> B
        rgba[i * 4 + 3] = 255;               // opaque
    }
    return rgba;
}

// CN probe: encode cards 1..64 so the preloaded radio logos can be replaced in load order. Called
// once from custom_logo_start (before the hooks and the game's logo preload), so the cards are
// ready by the time the preloaded reads arrive.
void build_number_icons()
{
    if (g_numbers_ready.load()) return;
    g_numbers.reserve(64);
    for (int n = 1; n <= 64; ++n) {
        auto rgba = make_number_rgba(n);
        g_numbers.push_back(std::make_shared<const std::vector<uint8_t>>(encode_rgba_tiled(rgba)));
    }
    g_numbers_ready = true;
    g_log("logo: %d numbered probe cards ready", (int)g_numbers.size());
    // CN probe: the DE33D00 slot gets a solid red card this run, so the user can tell which wheel
    // cell uses it. Remove once that slot's station is identified.
    std::vector<uint8_t> red(size_t(kSize) * kSize * 4);
    for (size_t i = 0; i < size_t(kSize) * kSize; ++i) {
        red[i * 4 + 0] = 255;
        red[i * 4 + 1] = 0;
        red[i * 4 + 2] = 0;
        red[i * 4 + 3] = 255;
    }
    g_red_picture = std::make_shared<const std::vector<uint8_t>>(encode_rgba_tiled(red));
    g_log("logo: red probe card ready for the DE33D00 slot");
}

// Decode an image held in memory (a downloaded cover) to full-size RGBA + its dimensions.
bool load_rgba_memory(const std::vector<uint8_t>& image, std::vector<uint8_t>& rgba, UINT& w, UINT& h, std::string& error)
{
    const HRESULT co = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    bool ok = false;
    {
        ComPtr<IWICImagingFactory> f;
        ComPtr<IWICStream> stream;
        ComPtr<IWICBitmapDecoder> dec;
        ComPtr<IWICBitmapFrameDecode> frame;
        ComPtr<IWICFormatConverter> conv;
        HRESULT hr = S_OK;
        char code[32];
        if (FAILED(hr = CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&f)))) {
            std::snprintf(code, sizeof(code), " (%08lX)", (unsigned long)hr);
            error = std::string("Windows' image decoder is not available") + code;
        } else if (FAILED(hr = f->CreateStream(&stream)) || FAILED(hr = stream->InitializeFromMemory(const_cast<BYTE*>(image.data()), (DWORD)image.size())) ||
                   FAILED(hr = f->CreateDecoderFromStream(stream.Get(), nullptr, WICDecodeMetadataCacheOnDemand, &dec))) {
            std::snprintf(code, sizeof(code), " (%08lX)", (unsigned long)hr);
            error = std::string("cannot read the cover (not an image Windows can decode)") + code;
        } else if (FAILED(dec->GetFrame(0, &frame)) || FAILED(frame->GetSize(&w, &h)) || !w || !h)
            error = "cannot read the cover";
        else if (FAILED(f->CreateFormatConverter(&conv)) ||
                 FAILED(conv->Initialize(frame.Get(), GUID_WICPixelFormat32bppRGBA, WICBitmapDitherTypeNone, nullptr, 0.0,
                                         WICBitmapPaletteTypeCustom)))
            error = "cannot convert the cover to RGBA";
        else {
            rgba.assign(size_t(w) * h * 4, 0);
            if (SUCCEEDED(conv->CopyPixels(nullptr, w * 4, (UINT)rgba.size(), rgba.data()))) ok = true;
            else error = "cannot read the cover's pixels";
        }
    }
    if (SUCCEEDED(co)) CoUninitialize();
    return ok;
}

// A GET over WinHTTP into memory. `referer` is sent when given (some CDNs want it).
bool http_get_bytes(const std::wstring& url, std::vector<uint8_t>& out, const std::wstring& referer)
{
    URL_COMPONENTS uc{sizeof uc};
    wchar_t host[256], path[4096];
    uc.lpszHostName = host; uc.dwHostNameLength = 256;
    uc.lpszUrlPath = path; uc.dwUrlPathLength = 4096;
    if (!WinHttpCrackUrl(url.c_str(), 0, 0, &uc)) return false;
    HINTERNET ses = WinHttpOpen(L"GTA6CustomRadio-Cover/1.0", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, nullptr, nullptr, 0);
    if (!ses) ses = WinHttpOpen(L"GTA6CustomRadio-Cover/1.0", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, nullptr, nullptr, 0);
    if (!ses) return false;
    WinHttpSetTimeouts(ses, 5000, 8000, 15000, 30000);
    HINTERNET con = WinHttpConnect(ses, host, uc.nPort, 0);
    HINTERNET req = con ? WinHttpOpenRequest(con, L"GET", path, nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                                             uc.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0) : nullptr;
    bool ok = false;
    if (req) {
        const std::wstring hdr = referer.empty() ? std::wstring() : L"Referer: " + referer;
        const wchar_t* hdrp = hdr.empty() ? nullptr : hdr.c_str();
        if (WinHttpSendRequest(req, hdrp, hdrp ? (DWORD)-1L : 0, nullptr, 0, 0, 0) && WinHttpReceiveResponse(req, nullptr)) {
            DWORD status = 0, sz = sizeof status;
            WinHttpQueryHeaders(req, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, nullptr, &status, &sz, nullptr);
            if (status == 200) {
                std::vector<uint8_t> buf(1 << 16);
                out.clear();
                for (;;) {
                    DWORD got = 0;
                    if (!WinHttpReadData(req, buf.data(), (DWORD)buf.size(), &got)) { ok = false; break; }
                    if (!got) break;
                    out.insert(out.end(), buf.begin(), buf.begin() + got);
                    if (out.size() > (8u << 20)) { ok = false; break; }   // 8 MiB cap
                }
                ok = !out.empty();
            }
        }
    }
    if (req) WinHttpCloseHandle(req);
    if (con) WinHttpCloseHandle(con);
    WinHttpCloseHandle(ses);
    return ok;
}

// The cover image URL for a track id (bilibili BV or a YouTube video id), plus the Referer some
// CDNs want. False = no cover known (local, SoundCloud, Plex, a live stream).
bool fetch_cover_url(const std::string& id, std::wstring& url, std::wstring& referer)
{
    if (id.rfind("BV", 0) == 0) {
        // A bilibili multi-P id may carry a _pN suffix (BV..._p2): the view API wants the plain bvid.
        std::string bv = id;
        if (const auto p = bv.rfind("_p"); p != std::string::npos && p + 2 < bv.size()) {
            bool digits = true;
            for (size_t i = p + 2; i < bv.size(); ++i) if (bv[i] < '0' || bv[i] > '9') { digits = false; break; }
            if (digits) bv = bv.substr(0, p);
        }
        std::vector<uint8_t> body;
        if (!http_get_bytes(L"https://api.bilibili.com/x/web-interface/view?bvid=" + widen(bv), body, L"https://www.bilibili.com"))
            return false;
        fm::json::Json root;
        fm::json::JsonParser ps{reinterpret_cast<const char*>(body.data()), reinterpret_cast<const char*>(body.data() + body.size())};
        if (!ps.value(root)) return false;
        const fm::json::Json* data = root.get("data");
        const fm::json::Json* pic = data ? data->get("pic") : nullptr;
        if (!pic || pic->kind != fm::json::Json::Str || pic->str.empty()) return false;
        url = widen(pic->str);
        referer = L"https://www.bilibili.com";
        return true;
    }
    if (id.size() == 11 && id.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-") == std::string::npos) {
        url = L"https://i.ytimg.com/vi/" + widen(id) + L"/maxresdefault.jpg";
        referer.clear();
        return true;
    }
    return false;
}

void process_cover(const std::string& id)
{
    g_log("logo: cover worker got id='%s' (hooks %d)", id.c_str(), (int)(g_enqueue_slot != nullptr));
    if (!g_enqueue_slot) return;   // the logo isn't live (no hooks) yet
    std::wstring url, referer;
    if (!id.empty() && fetch_cover_url(id, url, referer)) {
        g_log("logo: cover url for %s: %s", id.c_str(), narrow(url).c_str());
        std::vector<uint8_t> bytes;
        if (http_get_bytes(url, bytes, referer)) {
            std::string error;
            auto pic = std::make_shared<const std::vector<uint8_t>>(custom_logo_encode_memory(bytes, error));
            if (!pic->empty()) {
                g_picture_prev = g_picture.exchange(pic);
                g_log("logo: cover for %s is on the wheel", id.c_str());
                return;
            }
            g_log("logo: cover for %s could not be encoded: %s", id.c_str(), error.c_str());
            return;
        }
        g_log("logo: cover for %s could not be downloaded", id.c_str());
        return;
    }
    // No cover (local, SoundCloud, Plex, a stream): put the default picture back.
    if (const auto d = g_default_picture.load()) {
        g_picture_prev = g_picture.exchange(d);
        g_log("logo: cover for %s has no known image; default logo back", id.empty() ? "(empty id)" : id.c_str());
    }
}

void cover_worker()
{
    for (;;) {
        std::string id;
        {
            std::unique_lock<std::mutex> lk(g_cover_mu);
            g_cover_cv.wait(lk, [] { return g_cover_quit || !g_cover_pending.empty(); });
            if (g_cover_quit) break;
            id = std::move(g_cover_pending);
            g_cover_pending.clear();
        }
        // Only the latest request is kept, so a fast skip to the next song coalesces here.
        process_cover(id);
    }
}

} // namespace

std::vector<uint8_t> custom_logo_encode(const std::wstring& image_path, std::string& error)
{
    std::vector<uint8_t> rgba;
    if (!load_rgba(image_path, rgba, error)) return {};
    return encode_rgba_tiled(rgba);
}

// CN edition: a radio's own wheel icon. Radio 1 borrows the ICON_DONOR logo slot (see the hooks),
// so the picture is encoded in a worker thread (the BC7 encoder is slow) and handed to that slot.
// Radio 0 keeps following the song's cover; radios past 1 have no slot of their own yet.
bool custom_logo_set_radio_icon(int radio_index, const std::wstring& path)
{
    if (radio_index != 1) return false;
    if (!g_thread.joinable()) { g_log("logo: station icon for radio %d ignored (logo inactive)", radio_index); return false; }
    std::thread([radio_index, path] {
        std::string error;
        auto pic = std::make_shared<const std::vector<uint8_t>>(custom_logo_encode(path, error));
        if (pic->empty()) {
            g_log("logo: station icon for radio %d failed: %s", radio_index, error.c_str());
            return;
        }
        g_icon2 = pic;
        g_log("logo: station icon for radio %d is ready (%zu bytes)", radio_index, pic->size());
    }).detach();
    return true;
}

// CN edition (one radio, several playlists): the current playlist's cover on the single wheel cell.
// An empty path falls back to the radio's default logo (logo.png), not the song cover; a playlist
// without its own cover keeps the radio's identity on the cell.
void custom_logo_set_playlist_icon(const std::wstring& path)
{
    if (!g_thread.joinable()) { g_log("logo: playlist icon ignored (logo inactive)"); return; }
    if (path.empty()) {
        g_playlist_picture = g_default_picture.load();   // the default logo; may be null
        g_log("logo: playlist has no cover; the wheel shows the default logo");
        return;
    }
    std::thread([path] {
        std::string error;
        auto pic = std::make_shared<const std::vector<uint8_t>>(custom_logo_encode(path, error));
        if (pic->empty()) {
            g_log("logo: playlist icon failed: %s", error.c_str());
            return;
        }
        g_playlist_picture = pic;
        g_log("logo: playlist icon is ready (%zu bytes)", pic->size());
    }).detach();
}

// The cover bytes (PNG/JPG/...) center-cropped to a square, scaled to 256x256, as 32bpp RGBA.
bool custom_logo_decode_memory(const std::vector<uint8_t>& image, std::vector<uint8_t>& rgba, std::string& error)
{
    UINT w = 0, h = 0;
    if (!load_rgba_memory(image, rgba, w, h, error)) return false;
    if (w != h) {
        // A video cover is 16:9; crop to the biggest centered square so it isn't distorted.
        const UINT side = std::min(w, h), ox = (w - side) / 2, oy = (h - side) / 2;
        std::vector<uint8_t> sq(size_t(side) * side * 4);
        for (UINT y = 0; y < side; ++y)
            std::memcpy(&sq[size_t(y) * side * 4], &rgba[(size_t(oy + y) * w + ox) * 4], side * 4);
        rgba = std::move(sq);
        w = h = side;
    }
    if (w != kSize || h != kSize) {
        std::vector<uint8_t> out(size_t(kSize) * kSize * 4);
        for (int y = 0; y < kSize; ++y) {
            const double sy = double(y) * (h - 1) / (kSize - 1);
            const int y0 = (int)sy, y1 = std::min(y0 + 1, int(h) - 1);
            const double fy = sy - y0;
            for (int x = 0; x < kSize; ++x) {
                const double sx = double(x) * (w - 1) / (kSize - 1);
                const int x0 = (int)sx, x1 = std::min(x0 + 1, int(w) - 1);
                const double fx = sx - x0;
                for (int c = 0; c < 4; ++c) {
                    const double a = rgba[(size_t(y0) * w + x0) * 4 + c];
                    const double b = rgba[(size_t(y0) * w + x1) * 4 + c];
                    const double d = rgba[(size_t(y1) * w + x0) * 4 + c];
                    const double e = rgba[(size_t(y1) * w + x1) * 4 + c];
                    const double top = a + (b - a) * fx, bot = d + (e - d) * fx;
                    out[(size_t(y) * kSize + x) * 4 + c] = uint8_t(std::clamp((int)std::nearbyint(top + (bot - top) * fy), 0, 255));
                }
            }
        }
        rgba = std::move(out);
    }
    return true;
}

// The cover bytes (PNG/JPG/...) center-cropped to a square, scaled to 256x256, encoded like
// custom_logo_encode. Empty on failure (`error` says why).
std::vector<uint8_t> custom_logo_encode_memory(const std::vector<uint8_t>& image, std::string& error)
{
    std::vector<uint8_t> rgba;
    if (!custom_logo_decode_memory(image, rgba, error)) return {};
    return encode_rgba_tiled(rgba);
}

bool custom_logo_start(LogFn log, const std::wstring& image_path)
{
    if (g_thread.joinable()) return false;
    g_log = log;
    g_stop = false;
    g_cover_quit = false;
    // CN probe: build the numbered cards before the game preloads the station logos, so the
    // preloaded reads get replaced in load order. Remove once the ICON_DONOR slot is located.
    build_number_icons();
    g_thread = std::thread(worker, image_path);
    g_cover_thread = std::thread(cover_worker);
    return true;
}

void custom_logo_stop()
{
    g_stop = true;
    if (g_thread.joinable()) g_thread.join();
    {
        std::lock_guard<std::mutex> lk(g_cover_mu);
        g_cover_quit = true;
    }
    g_cover_cv.notify_all();
    if (g_cover_thread.joinable()) g_cover_thread.join();
    remove_hooks();
}

void custom_logo_cover(const std::string& id)
{
    if (!g_cover_thread.joinable()) { g_log("logo: cover request '%s' ignored (logo inactive)", id.c_str()); return; }
    {
        std::lock_guard<std::mutex> lk(g_cover_mu);
        g_cover_pending = id;                 // latest wins; a fast skip coalesces
    }
    g_log("logo: cover request '%s' queued", id.c_str());
    g_cover_cv.notify_one();
}

} // namespace fm
