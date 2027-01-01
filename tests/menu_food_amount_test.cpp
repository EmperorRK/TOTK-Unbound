// Which effects of a dish are amounts, and how much a level of them is.
#include "ui/food_amount.h"
#include <cassert>
#include <cmath>
#include <cstdio>

int main() {
    const auto near = [](float a, float b) { return std::fabs(a - b) < .001f; };
    assert(food_amount("LifeMaxUp", 4).quarters == 4 && food_amount("LifeRepair", 108).quarters == 108);
    assert(near(food_amount("StaminaRecover", 1).wheels, .2f) && near(food_amount("StaminaRecover", 15).wheels, 3));
    assert(near(food_amount("ExStaminaMaxUp", 1).wheels, .2f) && near(food_amount("ExStaminaMaxUp", 7).wheels, 1.4f));
    assert(near(food_amount("ExStaminaMaxUp", 10).wheels, 2) && near(food_amount("ExStaminaMaxUp", 20).wheels, 2));
    assert(!food_amount("ResistCold", 2) && !food_effect_is_amount("ResistCold") && !food_effect_is_amount("AttackUp"));
    assert(food_effect_is_amount("LifeMaxUp") && !food_amount("LifeMaxUp", 0));
    puts("food amount: ok");
}
