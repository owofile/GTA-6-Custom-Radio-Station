// radios.cpp  --  radios.json parsing and the youtube.txt fallback (see radios.hpp).
#include "radios.hpp"
#include "json_lite.hpp"

#include <windows.h>
#include <fstream>
#include <unordered_set>

namespace fm {

static std::wstring widen(const std::string& s)
{
    if (s.empty()) return {};
    std::wstring w(s.size(), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), &w[0], (int)w.size());
    return w;
}

static std::string trim(const std::string& s)
{
    size_t a = 0, b = s.size();
    while (a < b && (s[a] == ' ' || s[a] == '\t' || s[a] == '\r' || s[a] == '\n')) ++a;
    while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r' || s[b - 1] == '\n')) --b;
    return s.substr(a, b - a);
}

// json_lite keeps booleans as Kind::Bool (n() only reads Kind::Num), so read them explicitly.
static bool bool_of(const fm::json::Json* v, bool def)
{
    if (!v) return def;
    if (v->kind == fm::json::Json::Bool || v->kind == fm::json::Json::Num) return v->num != 0;
    return def;
}

static std::vector<Radio> from_youtube(const std::wstring& yt_txt_path, const std::wstring& default_name)
{
    Radio def;
    def.id = "default";
    def.name = default_name.empty() ? L"bilibili" : default_name;
    std::ifstream yt(yt_txt_path, std::ios::binary);
    if (yt) {
        std::string line;
        std::unordered_set<std::string> seen;
        while (std::getline(yt, line)) {
            line = trim(line);
            if (line.empty() || line[0] == '#') continue;
            RadioSource src;
            if (const size_t eq = line.find('='); eq != std::string::npos) {
                src.name = widen(trim(line.substr(0, eq)));
                src.url = trim(line.substr(eq + 1));
            } else {
                src.url = line;
            }
            if (src.url.empty() || !seen.insert(src.url).second) continue;
            def.sources.push_back(std::move(src));
        }
    }
    return {std::move(def)};
}

bool load_radios(const std::wstring& json_path, const std::wstring& yt_txt_path,
                 const std::wstring& default_name, std::vector<Radio>& out,
                 std::wstring* station_name, std::string* err)
{
    out.clear();
    if (station_name) station_name->clear();
    std::ifstream f(json_path, std::ios::binary);
    if (!f) {   // no radios.json yet: one default radio from youtube.txt
        out = from_youtube(yt_txt_path, default_name);
        if (station_name && !out.empty()) *station_name = out[0].name;
        return true;
    }
    std::string body((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    fm::json::Json root;
    fm::json::JsonParser ps{body.data(), body.data() + body.size()};
    if (body.empty() || !ps.value(root) || root.kind != fm::json::Json::Obj) {
        if (err) *err = "radios.json is not a JSON object";
        return false;
    }
    const fm::json::Json* radios = root.get("radios");
    if (!radios || radios->kind != fm::json::Json::Arr) {
        if (err) *err = "radios.json has no \"radios\" array";
        return false;
    }
    // CN edition: the top-level station name (the radio's wheel cell). A v1 file has no "station":
    // fall back to the first playlist's name, then to default_name.
    if (station_name) {
        *station_name = widen(root.s("station"));
        if (station_name->empty() && !radios->arr.empty() && radios->arr[0].kind == fm::json::Json::Obj)
            *station_name = widen(radios->arr[0].s("name"));
        if (station_name->empty()) *station_name = default_name;
    }
    for (const fm::json::Json& r : radios->arr) {
        if (r.kind != fm::json::Json::Obj) continue;
        Radio rad;
        rad.id = r.s("id");
        rad.name = widen(r.s("name"));
        rad.cover = widen(r.s("cover"));
        rad.shuffle = bool_of(r.get("shuffle"), true);
        rad.allow_long = bool_of(r.get("allow_long"), false);
        if (const fm::json::Json* srcs = r.get("sources"); srcs && srcs->kind == fm::json::Json::Arr) {
            for (const fm::json::Json& s : srcs->arr) {
                if (s.kind != fm::json::Json::Obj) continue;
                RadioSource rs;
                rs.name = widen(s.s("name"));
                rs.url = s.s("url");
                if (rs.url.empty()) continue;
                rad.sources.push_back(std::move(rs));
            }
        }
        if (const fm::json::Json* sn = r.get("songs"); sn && sn->kind == fm::json::Json::Arr) {
            for (const fm::json::Json& s : sn->arr) {
                if (s.kind != fm::json::Json::Obj) continue;
                RadioSong song;
                song.id = s.s("id");
                if (song.id.empty()) continue;
                song.title = s.s("title");
                song.duration = s.n("duration");
                rad.songs.push_back(std::move(song));
            }
        }
        if (rad.id.empty()) rad.id = "radio" + std::to_string(out.size());
        if (rad.name.empty()) rad.name = widen(rad.id);
        out.push_back(std::move(rad));
    }
    if (out.empty()) {
        out = from_youtube(yt_txt_path, default_name);   // an empty list: fall back
        if (station_name && station_name->empty() && !out.empty()) *station_name = out[0].name;
    }
    return true;
}

} // namespace fm
