// radios_test_main.cpp - offline verification of fm::load_radios (radios.cpp).
#include "radios.hpp"
#include <windows.h>
#include <cstdio>
#include <cstring>
#include <string>
#include <fstream>

static std::string utf8(const std::wstring& w) {
    if (w.empty()) return {};
    std::string s(w.size() * 4, '\0');
    int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), &s[0], (int)s.size(), 0, 0);
    if (n > 0) s.resize(n); else s.clear();
    return s;
}

static void dump(const std::vector<fm::Radio>& out) {
    for (auto& r : out) {
        printf("  radio id=%s name=[%s] shuffle=%d allow_long=%d sources=%zu\n",
               r.id.c_str(), utf8(r.name).c_str(), (int)r.shuffle, (int)r.allow_long, r.sources.size());
        for (auto& s : r.sources)
            printf("    src name=[%s] url=%s\n", utf8(s.name).c_str(), s.url.c_str());
    }
}

int main() {
    // test 1: no radios.json -> youtube.txt fallback (one default radio, one source per line).
    {
        std::vector<fm::Radio> out; std::string err;
        bool ok = fm::load_radios(L"C:\\nope\\radios.json",
                                  L"D:\\game\\shinen-amd\\bin\\plugins\\gta6-custom-radio\\youtube.txt",
                                  L"bilibili", out, &err);
        printf("test1 fallback ok=%d err=[%s] radios=%zu\n", (int)ok, err.c_str(), out.size());
        dump(out);
    }
    // test 2: a radios.json with two radios (one Chinese, one allow_long), verify parsing.
    {
        const char* json = "{\"version\":1,\"radios\":["
            "{\"id\":\"bilibili\",\"name\":\"bilibili\",\"cover\":\"logo.png\",\"shuffle\":true,\"allow_long\":false,"
            "\"sources\":[{\"name\":\"音乐\",\"url\":\"https://www.bilibili.com/medialist/detail/ml3653523891\"},"
            "{\"name\":\"\",\"url\":\"https://www.bilibili.com/video/BV132LnziEmA\"}]},"
            "{\"id\":\"night\",\"name\":\"夜听\",\"cover\":\"\",\"shuffle\":false,\"allow_long\":true,"
            "\"sources\":[{\"name\":\"\",\"url\":\"https://www.bilibili.com/video/BV1xx411c7mD\"}]}]}";
        std::ofstream f("C:\\Users\\Lain\\AppData\\Local\\Temp\\opencode\\radios_parse_test.json", std::ios::binary);
        f << json; f.close();
        std::vector<fm::Radio> out; std::string err;
        bool ok = fm::load_radios(L"C:\\Users\\Lain\\AppData\\Local\\Temp\\opencode\\radios_parse_test.json",
                                  L"C:\\nope\\youtube.txt", L"bilibili", out, &err);
        printf("test2 parse ok=%d err=[%s] radios=%zu\n", (int)ok, err.c_str(), out.size());
        dump(out);
    }
    // test 3: empty radios array -> fallback.
    {
        std::ofstream f("C:\\Users\\Lain\\AppData\\Local\\Temp\\opencode\\radios_empty_test.json", std::ios::binary);
        f << "{\"version\":1,\"radios\":[]}"; f.close();
        std::vector<fm::Radio> out; std::string err;
        bool ok = fm::load_radios(L"C:\\Users\\Lain\\AppData\\Local\\Temp\\opencode\\radios_empty_test.json",
                                  L"D:\\game\\shinen-amd\\bin\\plugins\\gta6-custom-radio\\youtube.txt",
                                  L"bilibili", out, &err);
        printf("test3 empty-array ok=%d err=[%s] radios=%zu\n", (int)ok, err.c_str(), out.size());
        dump(out);
    }
    return 0;
}
