// Unit tests for runtime/ui/pose_favorites_io.h: clang++ -std=c++20 -Wall -Wextra -Iruntime tests/pose_favorites_test.cpp -o <out> && <out>
#include "ui/pose_favorites_io.h"
#include <cassert>
#include <cstdio>

using namespace pose_favorites_io;

int main() {
    const std::vector<std::string_view> catalog = {"001", "002", "014", "069", "Custom_A"};

    Values in = {"001|014|Custom_A", "014|001|Custom_A", "002|069", "069|002", "1", "0"};
    const std::string ini = serialize(in);
    Values out;
    std::string bad;
    assert(parse(ini, catalog, out, &bad) == Result::Ok);
    assert(out == in);

    // UTF-8 BOM + comments + LF line endings accepted.
    const std::string bom_ini = "\xef\xbb\xbf# comment\n; semicolon\n[PoseFavorites]\nVersion=1\n"
                                "TOTK_ZGW_POSES=001\nTOTK_ZGW_POSE_ORDER=001\n"
                                "TOTK_ZGW_INVENTORY_POSES=\nTOTK_ZGW_INVENTORY_POSE_ORDER=\n"
                                "TOTK_INV_POSE_IGNORE_VANILLA=0\nTOTK_INV_POSE_IGNORE_NEUTRAL=0\n";
    assert(parse(bom_ini, catalog, out, &bad) == Result::Ok);
    assert(out[0] == "001" && out[2].empty());

    // Unknown pose rejected with offending ID reported, leaving `out` unchanged.
    Values prev = out;
    Values bad_v = in;
    bad_v[2] = "002|999";
    bad_v[3] = "002|999";
    assert(parse(serialize(bad_v), catalog, out, &bad) == Result::UnknownPose);
    assert(bad == "999");
    assert(out == prev);

    // Duplicate IDs rejected.
    Values dup = in;
    dup[0] = "001|001";
    assert(parse(serialize(dup), catalog, out) == Result::Invalid);

    // Order containing an ID not in selection rejected.
    Values bad_order = in;
    bad_order[1] = "001|002";
    assert(parse(serialize(bad_order), catalog, out) == Result::Invalid);

    // Non-boolean flag rejected.
    Values bad_flag = in;
    bad_flag[4] = "2";
    assert(parse(serialize(bad_flag), catalog, out) == Result::Invalid);

    // Missing header, wrong version, missing key, NUL byte rejected.
    assert(parse("Version=1\n", catalog, out) == Result::Invalid);
    assert(parse("[PoseFavorites]\nVersion=2\n", catalog, out) == Result::Invalid);
    assert(parse(ini + std::string("\0", 1), catalog, out) == Result::Invalid);

    puts("pose_favorites_test: passed");
    return 0;
}
