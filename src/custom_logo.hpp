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
