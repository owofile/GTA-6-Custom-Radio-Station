// radios.hpp  --  the CN edition's multi-radio model: a list of stations, each with its own
// name, optional cover, play mode and sources (bilibili / NetEase links). Stored in radios.json
// in the data folder; a missing file falls back to the old youtube.txt as one default radio.
#pragma once

#include <string>
#include <vector>

namespace fm {

struct RadioSource {
    std::wstring name;   // shown next to the source (empty = auto from the link)
    std::string  url;    // bilibili / NetEase / playlist link
};

struct RadioSong {
    std::string id;        // bilibili BV id / yt id (a single song, added per-song in the tool)
    std::string title;
    double      duration = 0;   // seconds, 0 = unknown
};

struct Radio {
    std::string  id;          // stable identifier (renames keep it)
    std::wstring name;        // wheel display name
    std::wstring cover;       // per-radio cover, data-folder relative (empty = global logo.png)
    bool         shuffle = true;    // stage 2: this radio's play mode (stored, not yet applied)
    bool         allow_long = false; // stage 2: this radio ignores the 6-minute song limit
    std::vector<RadioSource> sources;   // whole sources: bilibili folders / playlists / NetEase links
    std::vector<RadioSong>   songs;     // single songs added by hand (per-song management)
};

// Parses radios.json. On a parse error returns false and fills err. When the file is missing (or
// has no radios), builds a single default radio named default_name from youtube.txt (one source per
// line) so existing setups keep working. A radio without sources is kept (it just plays nothing).
//
// CN edition (one radio, several playlists): the top-level "station" field is the radio's name (the
// one wheel cell); "radios" is the playlist list, each with its own cover / sources / songs. When
// station is absent (a v1 file), it falls back to radios[0].name, then to default_name.
bool load_radios(const std::wstring& json_path, const std::wstring& yt_txt_path,
                 const std::wstring& default_name, std::vector<Radio>& out,
                 std::wstring* station_name = nullptr, std::string* err = nullptr);

} // namespace fm
