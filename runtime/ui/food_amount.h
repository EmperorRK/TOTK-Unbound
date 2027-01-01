// How much a dish gives where its effect level is an amount: hearts in quarters, stamina in parts of a wheel. The other
// effects have a strength of 1 to 3 and last for a time.
#pragma once
#include <cstring>

struct FoodAmount {
    int quarters = 0;    // of a heart
    float wheels = 0;    // of stamina
    explicit operator bool() const { return quarters > 0 || wheels > 0; }
};
inline bool food_effect_is_amount(const char *effect) {
    return !std::strcmp(effect, "LifeMaxUp") || !std::strcmp(effect, "LifeRepair") || !std::strcmp(effect, "StaminaRecover") ||
           !std::strcmp(effect, "ExStaminaMaxUp");
}
inline FoodAmount food_amount(const char *effect, int level) {
    FoodAmount n;
    if (level <= 0) return n;
    if (!std::strcmp(effect, "LifeMaxUp") || !std::strcmp(effect, "LifeRepair")) n.quarters = level;
    if (!std::strcmp(effect, "StaminaRecover")) n.wheels = level / 5.f;
    if (!std::strcmp(effect, "ExStaminaMaxUp")) n.wheels = level < 10 ? level / 5.f : 2;   // the game's page ends at two wheels, though levels go to 20
    return n;
}
