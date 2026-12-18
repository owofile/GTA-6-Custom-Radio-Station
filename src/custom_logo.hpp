#pragma once

#include "radio_engine.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace fm {

// Custom's own logo picture. Custom borrows the logo slot of Thrillbilly Mud Club Radio, a hidden
// station that is not on the wheel (station_icon = -1). The game reads that logo's texture (256x256
// BC7) with DirectStorage; the plugin hands that read the user's picture instead.
// Nothing on disk is changed. The read is recognised by its place in ttdb_ui.ttpf (GTA VI 1.0.2.1); if
// it does not come, the wheel shows the Thrillbilly logo.
// An empty image_path selects the bundled CUSTOM artwork for both functions.
// An explicit blank custom_logo INI entry skips the image loader altogether.
bool custom_logo_start(LogFn log, const std::wstring& image_path);
void custom_logo_stop();

// CN edition: a radio's own wheel icon. Radio 1 (the second radio) borrows a second logo slot
// (ICON_DONOR) instead of the Thrillbilly one radio 0 has; path is that radio's cover file (the
// radios.json "cover" field, data-folder relative or absolute). Radio 0 keeps following the song's
// cover. Returns false if that radio has no slot of its own. The picture is encoded in a worker
// thread (the BC7 encoder is slow), so this returns before the icon is ready.
bool custom_logo_set_radio_icon(int radio_index, const std::wstring& path);

// CN edition (one radio, several playlists): the current playlist's cover, shown on the single
// radio's wheel cell (the DE2B600 slot) ahead of the song cover. path is the playlist's cover file
// (data-folder relative or absolute), or empty to go back to following the song. The BC7 encode runs
// in a worker thread; this returns before the icon is ready. Non-blocking.
void custom_logo_set_playlist_icon(const std::wstring& path);

// Follows the song on the radio wheel: fetches the current video's cover (bilibili BV or YouTube id)
// and shows it as Custom's logo, replacing the picture set by custom_logo_start. Empty id / local /
// SoundCloud / Plex tracks put the default picture back. Non-blocking (a worker does the network and
// the BC7 encode); a no-op unless the logo is active.
void custom_logo_cover(const std::string& id);

// The picture (any format Windows decodes: PNG, JPG, BMP, GIF, TIFF, ...) scaled to 256x256 and
// encoded as the game stores the texture: BC7, tiled. 65536 bytes; empty on failure (`error` says why).
std::vector<uint8_t> custom_logo_encode(const std::wstring& image_path, std::string& error);

// The picture bytes (a downloaded song cover, any format Windows decodes) center-cropped to a square,
// scaled to 256x256 and encoded the same way. Empty on failure (`error` says why).
std::vector<uint8_t> custom_logo_encode_memory(const std::vector<uint8_t>& image, std::string& error);

// The picture bytes center-cropped to a square, scaled to 256x256, as 32bpp RGBA (256*256*4 bytes).
// False on failure (`error` says why). The now-playing card uses this to draw the cover itself.
bool custom_logo_decode_memory(const std::vector<uint8_t>& image, std::vector<uint8_t>& rgba, std::string& error);

} // namespace fm
