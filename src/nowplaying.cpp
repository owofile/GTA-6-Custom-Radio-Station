// nowplaying.cpp  --  the now-playing popup (cover + title + artist) on a song change.
//
// The game reads Custom's logo texture only once (the wheel icon is fixed for the session), so the
// cover cannot follow the song in-game. This popup shows it instead: on a song change the engine
// calls nowplaying_on_song, a worker fetches the song's real title and cover (bilibili view API for a
// BV id, YouTube's thumbnail for an 11-char id), renders a card with GDI (VISE has no CJK glyphs, so
// Chinese needs the system font) and saves it as scripts\now_playing.png. The VISE overlay draws that
// PNG each frame with a fade in/hold/fade out. Nothing here touches the audio path.
#include "nowplaying.hpp"
#include "overlay.hpp"
#include "json_lite.hpp"

#include <windows.h>
#include <ocidl.h>
#include <winhttp.h>
#include <wincodec.h>
#include <wrl/client.h>

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace fm {
namespace {

using Microsoft::WRL::ComPtr;

LogFn g_log = nullptr;
std::wstring g_scripts;          // VISE's scripts root; draw_image reads the PNG from here
std::vector<uint8_t> g_default;  // 256x256 RGBA of the default cover (loaded once at start)

std::thread g_thread;
std::mutex g_mu;
std::condition_variable g_cv;
bool g_quit = false;
bool g_pending = false;
std::string g_id, g_title, g_artist;   // latest request; a fast skip coalesces
std::string g_last_id;                 // the song the popup last showed (or the session's first); engine thread only

std::atomic<bool> g_show{false};
std::atomic<unsigned long long> g_start_ms{0};
std::atomic<unsigned> g_seq{0};   // the card file's number; a fresh file name each song (VISE caches textures by path)

// CN edition (one radio, several playlists): the current playlist's card file (scripts-relative),
// built in a worker thread by nowplaying_playlist and drawn bottom-left while the wheel is open.
// The file name follows the sequence number (playlist_N.png); 0 = none ready yet.
std::atomic<unsigned> g_playlist_seq{0};

// Card layout (pixels). The PNG is drawn scaled; keep the aspect ratio here. The popup is meant to
// be unobtrusive: about a quarter of a 1920-wide window, top right.
constexpr int kImgW = 460, kImgH = 118;
constexpr int kCover = 94, kMargin = 12;
constexpr int kCoverSrc = 256;   // custom_logo_decode_memory always returns a 256x256 RGBA cover
constexpr int kTextX = kMargin + kCover + 14;
constexpr int kTextW = kImgW - kTextX - kMargin;
constexpr unsigned long long kFadeInMs = 180, kHoldMs = 3000, kFadeOutMs = 550;

std::wstring widen(const std::string& s)
{
    if (s.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0);
    std::wstring w(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), w.data(), n);
    return w;
}

std::string narrow(const std::wstring& s)
{
    if (s.empty()) return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0, nullptr, nullptr);
    std::string a(n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, s.c_str(), (int)s.size(), a.data(), n, nullptr, nullptr);
    return a;
}

bool read_file(const std::wstring& path, std::vector<uint8_t>& out)
{
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER sz{};
    bool ok = false;
    if (GetFileSizeEx(h, &sz) && sz.QuadPart > 0 && sz.QuadPart < (64 << 20)) {
        out.resize((size_t)sz.QuadPart);
        DWORD got = 0;
        ok = ReadFile(h, out.data(), (DWORD)out.size(), &got, nullptr) && got == out.size();
    }
    CloseHandle(h);
    return ok;
}

// A GET over WinHTTP into memory (the same shape as the logo cover's, self-contained so the popup
// does not depend on custom_logo.cpp's internals).
bool http_get(const std::wstring& url, std::vector<uint8_t>& out, const std::wstring& referer)
{
    URL_COMPONENTS uc{sizeof uc};
    wchar_t host[256], path[4096];
    uc.lpszHostName = host; uc.dwHostNameLength = 256;
    uc.lpszUrlPath = path; uc.dwUrlPathLength = 4096;
    if (!WinHttpCrackUrl(url.c_str(), 0, 0, &uc)) return false;
    HINTERNET ses = WinHttpOpen(L"GTA6CustomRadio-NowPlaying/1.0", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, nullptr, nullptr, 0);
    if (!ses) ses = WinHttpOpen(L"GTA6CustomRadio-NowPlaying/1.0", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, nullptr, nullptr, 0);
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

// A bilibili multi-P id carries a _pN suffix; the view API wants the plain bvid.
std::string plain_bvid(std::string bv)
{
    if (const auto p = bv.rfind("_p"); p != std::string::npos && p + 2 < bv.size()) {
        bool digits = true;
        for (size_t i = p + 2; i < bv.size(); ++i) if (bv[i] < '0' || bv[i] > '9') { digits = false; break; }
        if (digits) bv = bv.substr(0, p);
    }
    return bv;
}

// The bilibili view API gives the real title, the uploader (artist) and the cover URL in one call.
bool fetch_view(const std::string& id, std::string& title, std::string& artist, std::wstring& pic)
{
    std::vector<uint8_t> body;
    if (!http_get(L"https://api.bilibili.com/x/web-interface/view?bvid=" + widen(plain_bvid(id)), body,
                  L"https://www.bilibili.com")) return false;
    fm::json::Json root;
    fm::json::JsonParser ps{reinterpret_cast<const char*>(body.data()), reinterpret_cast<const char*>(body.data() + body.size())};
    if (!ps.value(root)) return false;
    const fm::json::Json* data = root.get("data");
    if (!data) return false;
    if (const fm::json::Json* t = data->get("title"); t && t->kind == fm::json::Json::Str) title = t->str;
    if (const fm::json::Json* owner = data->get("owner")) {
        if (const fm::json::Json* nm = owner->get("name"); nm && nm->kind == fm::json::Json::Str) artist = nm->str;
    }
    if (const fm::json::Json* p = data->get("pic"); p && p->kind == fm::json::Json::Str && !p->str.empty())
        pic = widen(p->str);
    return !title.empty() || !pic.empty();
}

bool is_youtube_id(const std::string& id)
{
    return id.size() == 11 && id.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-") == std::string::npos;
}

// Bilinear-scale the 256x256 cover into a dst square, compositing it over opaque dst pixels. dst is
// the square's top-left; stride is the row stride (the card's full width in pixels).
void composite_cover(uint8_t* dst, int dstw, int dsth, int stride, const std::vector<uint8_t>& cover)
{
    for (int y = 0; y < dsth; ++y) {
        const double sy = double(y) * (kCoverSrc - 1) / (dsth - 1);
        const int y0 = (int)sy, y1 = std::min(y0 + 1, kCoverSrc - 1);
        const double fy = sy - y0;
        for (int x = 0; x < dstw; ++x) {
            const double sx = double(x) * (kCoverSrc - 1) / (dstw - 1);
            const int x0 = (int)sx, x1 = std::min(x0 + 1, kCoverSrc - 1);
            const double fx = sx - x0;
            uint8_t c[4];
            for (int ch = 0; ch < 4; ++ch) {
                const double a = cover[(size_t(y0) * kCoverSrc + x0) * 4 + ch];
                const double b = cover[(size_t(y0) * kCoverSrc + x1) * 4 + ch];
                const double d = cover[(size_t(y1) * kCoverSrc + x0) * 4 + ch];
                const double e = cover[(size_t(y1) * kCoverSrc + x1) * 4 + ch];
                const double top = a + (b - a) * fx, bot = d + (e - d) * fx;
                c[ch] = uint8_t(std::clamp((int)std::nearbyint(top + (bot - top) * fy), 0, 255));
            }
            uint8_t* d = dst + ((size_t)y * stride + x) * 4;
            const unsigned al = c[3];
            // The cover is RGBA (R first) but the DIB and the saved PNG are BGRA, so the cover's red
            // and blue channels must trade places; writing them straight through swapped them and
            // tinted the cover. GDI writes the text and background itself in COLORREF (BGRA), so only
            // the cover area was off — exactly the "colour is not quite right" the user saw.
            d[0] = uint8_t((c[2] * al + d[0] * (255 - al)) / 255);   // cover blue -> B slot
            d[1] = uint8_t((c[1] * al + d[1] * (255 - al)) / 255);   // green unchanged
            d[2] = uint8_t((c[0] * al + d[2] * (255 - al)) / 255);   // cover red -> R slot
            d[3] = 255;
        }
    }
}

// Draw the card into a top-down 32bpp BGRA DIB and return the pixels (or empty on failure).
std::vector<uint8_t> render_card(const std::vector<uint8_t>* cover, const std::wstring& title, const std::wstring& artist)
{
    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = kImgW;
    bmi.bmiHeader.biHeight = -kImgH;   // top-down
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr;
    HDC screen = GetDC(nullptr);
    HDC dc = CreateCompatibleDC(screen);
    HBITMAP bmp = CreateDIBSection(screen, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
    ReleaseDC(nullptr, screen);
    if (!bmp || !bits || !dc) {
        if (bmp) DeleteObject(bmp);
        if (dc) DeleteDC(dc);
        return {};
    }
    HGDIOBJ old = SelectObject(dc, bmp);

    // Opaque dark background (the popup fades via draw_image's alpha, not per-pixel alpha).
    uint8_t* p = static_cast<uint8_t*>(bits);
    for (int i = 0; i < kImgW * kImgH; ++i) { p[i * 4 + 0] = 18; p[i * 4 + 1] = 18; p[i * 4 + 2] = 24; p[i * 4 + 3] = 255; }

    if (cover && !cover->empty()) {
        const int cx = kMargin, cy = (kImgH - kCover) / 2;
        composite_cover(p + ((size_t)cy * kImgW + cx) * 4, kCover, kCover, kImgW, *cover);
    }

    SetBkMode(dc, TRANSPARENT);
    HFONT title_font = CreateFontW(-23, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                                   OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY, DEFAULT_PITCH, L"Microsoft YaHei");
    HFONT artist_font = CreateFontW(-14, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                                    OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY, DEFAULT_PITCH, L"Microsoft YaHei");
    if (title_font) {
        HGDIOBJ of = SelectObject(dc, title_font);
        SetTextColor(dc, RGB(255, 255, 255));
        RECT r{kTextX, 16, kTextX + kTextW, 64};
        DrawTextW(dc, title.c_str(), -1, &r, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
        SelectObject(dc, of);
        DeleteObject(title_font);
    }
    if (artist_font) {
        HGDIOBJ of = SelectObject(dc, artist_font);
        SetTextColor(dc, RGB(190, 190, 196));
        RECT r{kTextX, 66, kTextX + kTextW, 106};
        DrawTextW(dc, artist.c_str(), -1, &r, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
        SelectObject(dc, of);
        DeleteObject(artist_font);
    }

    // GDI's ClearType writes the alpha channel of the text pixels (0 = see-through), which would
    // make the letters hollow when VISE blends the PNG by alpha. The card is opaque and the text was
    // already blended into the RGB against the dark background, so force every pixel fully opaque.
    for (int i = 0; i < kImgW * kImgH; ++i) p[i * 4 + 3] = 255;

    std::vector<uint8_t> out((size_t)kImgW * kImgH * 4);
    std::memcpy(out.data(), bits, out.size());
    SelectObject(dc, old);
    DeleteObject(bmp);
    DeleteDC(dc);
    return out;
}

// Save a top-down 32bpp BGRA buffer as a PNG (WIC).
bool save_png(const std::wstring& path, int w, int h, const std::vector<uint8_t>& bgra)
{
    const HRESULT co = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    bool ok = false;
    {
        ComPtr<IWICImagingFactory> f;
        ComPtr<IWICStream> stream;
        ComPtr<IWICBitmapEncoder> enc;
        ComPtr<IWICBitmapFrameEncode> frame;
        ComPtr<IPropertyBag2> props;
        if (SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&f))) &&
            SUCCEEDED(f->CreateStream(&stream)) &&
            SUCCEEDED(stream->InitializeFromFilename(path.c_str(), GENERIC_WRITE)) &&
            SUCCEEDED(f->CreateEncoder(GUID_ContainerFormatPng, nullptr, &enc)) &&
            SUCCEEDED(enc->Initialize(stream.Get(), WICBitmapEncoderNoCache)) &&
            SUCCEEDED(enc->CreateNewFrame(&frame, &props)) &&
            SUCCEEDED(frame->Initialize(props.Get()))) {
            WICPixelFormatGUID fmt = GUID_WICPixelFormat32bppBGRA;
            if (SUCCEEDED(frame->SetSize((UINT)w, (UINT)h)) && SUCCEEDED(frame->SetPixelFormat(&fmt)) &&
                fmt == GUID_WICPixelFormat32bppBGRA &&
                SUCCEEDED(frame->WritePixels((UINT)h, (UINT)w * 4, (UINT)bgra.size(), const_cast<BYTE*>(bgra.data()))))
                ok = SUCCEEDED(frame->Commit()) && SUCCEEDED(enc->Commit());
        }
    }
    if (SUCCEEDED(co)) CoUninitialize();
    return ok;
}

void worker()
{
    for (;;) {
        std::string id, fallback_title, fallback_artist;
        {
            std::unique_lock<std::mutex> lk(g_mu);
            g_cv.wait(lk, [] { return g_quit || g_pending; });
            if (g_quit) break;
            id = g_id; fallback_title = g_title; fallback_artist = g_artist;
            g_pending = false;   // latest wins; a fast skip coalesces
        }

        // A failure anywhere (a bad response, a decode problem, a font issue) must never take the
        // game down: this thread has no SEH guard, so swallow anything and wait for the next song.
        try {
        std::string title = fallback_title, artist = fallback_artist;
        std::vector<uint8_t> cover;
        if (id.rfind("BV", 0) == 0) {
            std::wstring pic;
            std::string t, a;
            if (fetch_view(id, t, a, pic)) {
                if (!t.empty()) title = t;
                if (!a.empty()) artist = a;
                if (!pic.empty()) {
                    // One retry: bilibili's cover CDN (i*.hdslb.com) wobbles, and a failed fetch would
                    // silently fall back to the default cover. Log the outcome either way.
                    std::vector<uint8_t> bytes;
                    bool got = http_get(pic, bytes, L"https://www.bilibili.com");
                    if (!got) {
                        if (g_log) g_log("now playing: cover download failed for '%s', retrying", id.c_str());
                        got = http_get(pic, bytes, L"https://www.bilibili.com");
                    }
                    if (got) {
                        std::string err;
                        std::vector<uint8_t> rgba;
                        if (custom_logo_decode_memory(bytes, rgba, err)) {
                            if (g_log) g_log("now playing: cover decoded %zu bytes for '%s'", rgba.size(), id.c_str());
                            cover = std::move(rgba);
                        } else if (g_log) g_log("now playing: cover decode failed: %s", err.c_str());
                    } else if (g_log) g_log("now playing: cover download failed for '%s'", id.c_str());
                }
            } else {
                // CN: a failed view API must not drop the popup — the song still changed and the
                // user wants to know what is playing. Fall back to the local title (or the id) and
                // the default cover rather than showing nothing.
                if (g_log) g_log("now playing: view API failed for '%s', using fallback title", id.c_str());
                if (title.empty()) title = id;
                artist.clear();
                cover.clear();
            }
        } else if (is_youtube_id(id)) {
            // maxresdefault.jpg 404s for many songs; fall back to hqdefault.jpg (always there).
            std::vector<uint8_t> bytes;
            bool got = http_get(L"https://i.ytimg.com/vi/" + widen(id) + L"/maxresdefault.jpg", bytes, L"");
            if (!got) got = http_get(L"https://i.ytimg.com/vi/" + widen(id) + L"/hqdefault.jpg", bytes, L"");
            if (got) {
                std::string err;
                std::vector<uint8_t> rgba;
                if (custom_logo_decode_memory(bytes, rgba, err)) cover = std::move(rgba);
                else if (g_log) g_log("now playing: cover decode failed: %s", err.c_str());
            }
        }
        const bool used_default = cover.empty();
        if (used_default) cover = g_default;

        const std::vector<uint8_t> card = render_card(cover.empty() ? nullptr : &cover, widen(title), widen(artist));
        if (card.empty()) { if (g_log) g_log("now playing: render failed for '%s'", id.c_str()); continue; }
        const std::wstring tmp = g_scripts + L"\\now_playing.tmp.png";
        if (!save_png(tmp, kImgW, kImgH, card)) { if (g_log) g_log("now playing: save failed for '%s'", id.c_str()); continue; }
        // A fresh file name every song: VISE caches the texture by path, so a fixed name would keep
        // showing the first song's card forever. Drop the one from two songs ago (the textures VISE
        // already drew stay in its own cache either way).
        const unsigned seq = ++g_seq;
        const std::wstring name = L"now_playing_" + std::to_wstring(seq) + L".png";
        MoveFileExW(tmp.c_str(), (g_scripts + L"\\" + name).c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
        if (seq >= 2) DeleteFileW((g_scripts + L"\\now_playing_" + std::to_wstring(seq - 2) + L".png").c_str());
        g_start_ms = GetTickCount64();
        g_show = true;
        if (g_log) g_log("now playing: showed id='%s' title='%s' artist='%s' cover=%s", id.c_str(),
                         title.c_str(), artist.c_str(), used_default ? "default" : "real");
        } catch (...) {
            if (g_log) g_log("now playing: failed for id='%s'", id.c_str());
        }
    }
}

} // namespace

void nowplaying_start(LogFn log, const std::wstring& scripts_dir, const std::wstring& default_cover)
{
    if (g_thread.joinable()) return;
    g_log = log;
    g_scripts = scripts_dir;
    g_quit = false;
    g_pending = false;
    g_show = false;
    g_last_id.clear();
    g_seq = 0;
    if (!default_cover.empty()) {
        std::vector<uint8_t> bytes;
        std::string err;
        if (read_file(default_cover, bytes)) custom_logo_decode_memory(bytes, g_default, err);
    }
    g_thread = std::thread(worker);
    if (g_log) g_log("now playing: started (scripts=%s, default cover %s)", narrow(scripts_dir).c_str(),
                     g_default.empty() ? "none" : "loaded");
}

void nowplaying_stop()
{
    {
        std::lock_guard<std::mutex> lk(g_mu);
        g_quit = true;
    }
    g_cv.notify_all();
    if (g_thread.joinable()) g_thread.join();
    g_show = false;
}

void nowplaying_on_song(const std::string& id, const std::string& fallback_title,
                        const std::string& fallback_artist, bool user_initiated)
{
    if (!g_thread.joinable()) return;
    std::lock_guard<std::mutex> lk(g_mu);
    // The radio starting or resuming on its own (the first song, a station restore, a title update
    // mid-play) is not a switch worth showing: only songs the user actually asked for pop up. And an
    // empty id is an engine prompt ("no songs yet"), not a song.
    if (!user_initiated) return;
    if (id.empty()) return;
    // CN: no last-id dedup — returning to the same song (playlist A -> B -> A, or next then prev
    // back to the same track) must pop up too. The engine's consume-once switch flag below already
    // stops an auto-play from re-showing the same song.
    g_id = id;
    g_title = fallback_title;
    g_artist = fallback_artist;
    g_pending = true;   // latest wins
    g_cv.notify_one();
}

void nowplaying_draw(const UiBridge* b, float win_w, float win_h)
{
    if (!b || !b->draw_image || !g_show.load()) return;
    const unsigned long long now = GetTickCount64();
    const unsigned long long elapsed = now - g_start_ms.load();
    const unsigned long long total = kFadeInMs + kHoldMs + kFadeOutMs;
    if (elapsed > total) { g_show = false; return; }
    float alpha = 1.f;
    if (elapsed < kFadeInMs) alpha = float(elapsed) / float(kFadeInMs);
    else if (elapsed > kFadeInMs + kHoldMs) alpha = 1.f - float(elapsed - kFadeInMs - kHoldMs) / float(kFadeOutMs);
    const float scale = std::min(1.f, win_w / 1280.f);
    const float w = kImgW * scale, h = kImgH * scale;
    const float x = win_w - w - 24.f * scale, y = 24.f * scale;
    char name[64];
    std::snprintf(name, sizeof(name), "now_playing_%u.png", g_seq.load());
    b->draw_image(b->ctx, name, x, y, w, h, 1.f, 1.f, 1.f, alpha);
}

// ---- CN edition: the playlist card (cover + playlist name), bottom-left while the wheel is open ----

void nowplaying_playlist(const std::wstring& name, const std::wstring& cover_path)
{
    if (g_scripts.empty()) return;
    std::thread([name, cover_path] {
        try {
            std::vector<uint8_t> cover;
            if (!cover_path.empty()) {
                std::vector<uint8_t> bytes;
                if (read_file(cover_path, bytes)) {
                    std::string err;
                    if (!custom_logo_decode_memory(bytes, cover, err) && g_log)
                        g_log("now playing: playlist cover decode failed: %s", err.c_str());
                } else if (g_log) {
                    g_log("now playing: playlist cover '%s' unreadable; using the default",
                          narrow(cover_path).c_str());
                }
            }
            if (cover.empty()) cover = g_default;
            const std::vector<uint8_t> card = render_card(cover.empty() ? nullptr : &cover, name, L"");
            if (card.empty()) { if (g_log) g_log("now playing: playlist card render failed for '%s'", narrow(name).c_str()); return; }
            const std::wstring tmp = g_scripts + L"\\playlist.tmp.png";
            if (!save_png(tmp, kImgW, kImgH, card)) { if (g_log) g_log("now playing: playlist card save failed"); return; }
            // A fresh file name each playlist: VISE caches the texture by path (same trick as the song card).
            const unsigned seq = ++g_playlist_seq;
            const std::wstring fn = L"playlist_" + std::to_wstring(seq) + L".png";
            MoveFileExW(tmp.c_str(), (g_scripts + L"\\" + fn).c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
            if (seq >= 2) DeleteFileW((g_scripts + L"\\playlist_" + std::to_wstring(seq - 2) + L".png").c_str());
            if (g_log) g_log("now playing: playlist card '%s' ready (%s)", narrow(name).c_str(), narrow(fn).c_str());
        } catch (...) {
            if (g_log) g_log("now playing: playlist card failed for '%s'", narrow(name).c_str());
        }
    }).detach();
}

std::string nowplaying_playlist_file()
{
    const unsigned seq = g_playlist_seq.load();
    return seq ? "playlist_" + std::to_string(seq) + ".png" : std::string();
}

void nowplaying_playlist_draw(const UiBridge* b, float win_w, float win_h, bool show)
{
    if (!b || !b->draw_image) return;
    const unsigned seq = g_playlist_seq.load();
    if (!show || !seq) return;
    const float scale = std::min(1.f, win_w / 1280.f);
    const float w = kImgW * scale, h = kImgH * scale;
    // Top-left: the bottom-left column is the map / GPS / controls box and the bottom-right the
    // vehicle stats, so top-left is the one free corner. (The song popup mirrors at top-right.)
    const float x = 24.f * scale, y = 24.f * scale;
    char name[64];
    std::snprintf(name, sizeof(name), "playlist_%u.png", seq);
    b->draw_image(b->ctx, name, x, y, w, h, 1.f, 1.f, 1.f, 1.f);
}

} // namespace fm
