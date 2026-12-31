// Whether a pixel belongs to a character's body: c is G-buffer slot 0, the material type in red, the object class in
// green and the material layer's mark in blue. A character's own model has class 125 or 253. A separate right arm is
// drawn in the class of held items, 160, where its skin (type 12) tells it from a weapon or a shield, and so does the
// mark 147 the material layer writes on the rings worn on that arm (vk_matlayer.h VK_MATL_CHARACTER, listed by
// tools/zgw_arm.py).
const int CHARACTER_MARK = 147;
bool is_character(ivec3 c) {
    return c.g == 125 || c.g == 253 || (c.g == 160 && (c.r == 12 || c.b == CHARACTER_MARK));
}
