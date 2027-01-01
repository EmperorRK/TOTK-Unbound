// What Link has taken out of the pouch, in the order he took it. The game only says how many there are.
#pragma once
#include <algorithm>
#include <string>
#include <vector>

struct HeldItems {
    std::vector<std::string> names;   // "" when it is not known
    bool on = false;

    // now: the item under the game's cursor. watched: the screen was up before this, so a first item was taken from there.
    void follow(bool holding, int count, const char *now, bool watched) {
        if (!holding) count = 0;
        if (!holding || !on) names.assign(watched && count == 1 ? 0 : count, "");
        on = holding;
        while ((int)names.size() < count) names.push_back(now);
        while ((int)names.size() > count) {
            const auto one = std::find(names.rbegin(), names.rend(), now);
            names.erase(one == names.rend() ? names.end() - 1 : one.base() - 1);
        }
    }
    int of(const char *actor) const { return (int)std::count(names.begin(), names.end(), actor); }
};
