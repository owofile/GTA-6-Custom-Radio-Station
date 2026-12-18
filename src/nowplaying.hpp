#pragma once

#include "custom_logo.hpp"   // LogFn (via radio_engine.hpp)

#include <string>
#include <vector>

namespace fm {

struct UiBridge;

// The now-playing popup: on a song change it shows the cover, the title and the artist for a few
// seconds in the corner of the screen. The title (a bilibili / YouTube song) is fetched in a
// background worker so nothing blocks the audio; Chinese renders with GDI (VISE has no CJK glyphs),
// the card is saved as a PNG the VISE overlay draws. Non-blocking.
void nowplaying_start(LogFn log, const std::wstring& scripts_dir, const std::wstring& default_cover);
void nowplaying_stop();

// A new song from the engine worker thread. id is the track id (bilibili BV, a YouTube id, a local
// path or empty); the title/artist are what the engine resolved (empty for bilibili flat playlists,
// which the popup fixes by asking the bilibili view API itself).
void nowplaying_on_song(const std::string& id, const std::string& fallback_title,
                        const std::string& fallback_artist, bool user_initiated);

// CN edition (one radio, several playlists): the current playlist's card (its cover + its name),
// shown while the radio wheel is open. The card is rendered in a background thread and saved as
// scripts\playlist_N.png. cover_path is the playlist's cover file (data-folder relative or absolute);
// an empty or missing cover falls back to the default logo. Non-blocking.
void nowplaying_playlist(const std::wstring& name, const std::wstring& cover_path);

// The playlist card's scripts-relative file name (empty while none is ready). Call every frame.
std::string nowplaying_playlist_file();

// Called every VISE overlay frame. win_w / win_h are the swap chain's size in pixels.
void nowplaying_draw(const UiBridge* b, float win_w, float win_h);

// CN edition: draw the playlist card (bottom-left) while the wheel is open. show comes from the
// overlay state. win_w / win_h are the swap chain's size.
void nowplaying_playlist_draw(const UiBridge* b, float win_w, float win_h, bool show);

} // namespace fm
