// Portable, bounded INI snapshot. The caller supplies the installed catalog and commits only a validated complete snapshot.
#pragma once
#include <algorithm>
#include <array>
#include <string>
#include <string_view>
#include <vector>

namespace pose_favorites_io {
inline constexpr std::array<const char *, 6> keys = {
    "TOTK_ZGW_POSES", "TOTK_ZGW_POSE_ORDER", "TOTK_ZGW_INVENTORY_POSES", "TOTK_ZGW_INVENTORY_POSE_ORDER",
    "TOTK_INV_POSE_IGNORE_VANILLA", "TOTK_INV_POSE_IGNORE_NEUTRAL"
};
using Values = std::array<std::string, keys.size()>;
inline constexpr size_t max_file = 32768;

inline std::string_view trim(std::string_view s) {
    const auto first = s.find_first_not_of(" \t\r");
    return first == s.npos ? std::string_view{} : s.substr(first, s.find_last_not_of(" \t\r") - first + 1);
}

inline std::vector<std::string_view> split(std::string_view s) {
    std::vector<std::string_view> out;
    if (s.empty()) return out;
    for (;;) {
        const auto p = s.find('|');
        out.push_back(s.substr(0, p));
        if (p == s.npos) return out;
        s.remove_prefix(p + 1);
    }
}

enum class Result { Ok, Invalid, UnknownPose };

inline Result validate(const Values &v, const std::vector<std::string_view> &catalog, std::string *unknown_id = nullptr) {
    for (size_t i = 0; i < 4; ++i) {
        const auto list = split(v[i]);
        std::vector<std::string_view> seen;
        for (const auto id : list) {
            if (id.empty() || std::find(seen.begin(), seen.end(), id) != seen.end()) return Result::Invalid;
            if (std::find(catalog.begin(), catalog.end(), id) == catalog.end()) {
                if (unknown_id) *unknown_id = std::string(id);
                return Result::UnknownPose;
            }
            seen.push_back(id);
        }
        if (i % 2) {
            const auto selection = split(v[i - 1]);
            for (const auto id : list)
                if (std::find(selection.begin(), selection.end(), id) == selection.end()) return Result::Invalid;
        }
    }
    for (size_t i = 4; i < v.size(); ++i)
        if (v[i] != "0" && v[i] != "1") return Result::Invalid;
    return Result::Ok;
}

inline Result parse(std::string_view s, const std::vector<std::string_view> &catalog, Values &out,
                    std::string *unknown_id = nullptr) {
    if (s.size() > max_file || s.find('\0') != s.npos) return Result::Invalid;
    if (s.substr(0, 3) == "\xef\xbb\xbf") s.remove_prefix(3);
    Values v;
    std::array<bool, keys.size()> seen{};
    bool header = false, version = false;
    while (!s.empty()) {
        const auto end = s.find('\n');
        const auto line = trim(s.substr(0, end));
        s = end == s.npos ? std::string_view{} : s.substr(end + 1);
        if (line.empty() || line.front() == ';' || line.front() == '#') continue;
        if (line == "[PoseFavorites]") {
            if (header) return Result::Invalid;
            header = true;
            continue;
        }
        if (!header) return Result::Invalid;
        const auto eq = line.find('=');
        if (eq == line.npos) return Result::Invalid;
        const auto key = trim(line.substr(0, eq)), value = trim(line.substr(eq + 1));
        if (key == "Version") {
            if (version || value != "1") return Result::Invalid;
            version = true;
            continue;
        }
        size_t i = 0;
        while (i < keys.size() && key != keys[i]) ++i;
        if (i == keys.size() || seen[i]) return Result::Invalid;
        seen[i] = true;
        v[i] = value;
    }
    if (!header || !version || std::find(seen.begin(), seen.end(), false) != seen.end()) return Result::Invalid;
    const auto result = validate(v, catalog, unknown_id);
    if (result == Result::Ok) out = std::move(v);
    return result;
}

inline std::string serialize(const Values &v) {
    std::string out = "[PoseFavorites]\r\nVersion=1\r\n";
    for (size_t i = 0; i < v.size(); ++i)
        out += std::string(keys[i]) + "=" + v[i] + "\r\n";
    return out;
}
}
