// The list of held items behind the item screens, from the count the game gives.
#include "ui/held_items.h"
#include <cassert>

int main() {
    HeldItems h;
    // Taking a device out starts at one: the first is the item under the cursor.
    h.follow(false, 0, "Fan", true);
    h.follow(true, 1, "Fan", true);
    assert(h.of("Fan") == 1 && h.of("") == 0);
    h.follow(true, 3, "Wing", true);
    assert((h.names == std::vector<std::string>{"Fan", "Wing", "Wing"}));
    h.follow(true, 2, "Fan", true);   // putting back takes the one under the cursor
    assert((h.names == std::vector<std::string>{"Wing", "Wing"}));
    h.follow(false, 2, "Fan", true);   // the game's count may outlive the hold
    assert(h.names.empty());

    // Starting empty.
    h.follow(true, 0, "Apple", true);
    assert(h.names.empty());
    h.follow(true, 1, "Apple", true);
    assert(h.of("Apple") == 1);

    // Held before the screen came up: not known.
    for (int count : {1, 3}) {
        HeldItems late;
        late.follow(true, count, "Fan", false);
        assert(late.of("") == count && late.of("Fan") == 0);
    }
    HeldItems many;
    many.follow(true, 2, "Fan", true);
    assert(many.of("") == 2);
}
