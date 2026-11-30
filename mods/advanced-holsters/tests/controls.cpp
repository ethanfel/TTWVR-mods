#include "../Controls.h"
#include <cassert>
#include <initializer_list>
int main() {
    holsters::Touch touch[2];
    auto sample = [&](int h, int slot, unsigned now, bool valid = true) {
        touch[h].locate(slot, now);
        return touch[h].poll(valid, now);
    };
    assert(sample(0, 7, 10) == 7 && sample(1, -1, 10) == -1);
    assert(sample(0, 7, 50) == -1 && sample(1, 7, 50) == 7);
    assert(sample(0, -1, 80) == -1 && sample(0, 7, 110) == -1);
    assert(sample(0, 2, 140) == -1 && sample(0, 7, 175) == -1);
    assert(sample(0, 2, 200) == -1 && sample(0, 2, 260) == 2);
    assert(sample(0, -1, 300) == -1 && sample(0, -1, 405) == -1);
    assert(sample(0, 2, 410) == 2 && sample(0, 2, 450) == -1);
    assert(touch[0].poll(true, 620) == -1); // stale location
    assert(touch[0].poll(true, 630) == -1 && sample(0, 2, 640) == 2);
    assert(sample(1, 7, 650, false) == -1 && touch[1].poll(true, 651) == -1);
    assert(sample(1, 7, 660) == 7);
    for (int drawing : {0, 1}) {
        holsters::Hand hands[2];
        auto &h = hands[drawing];
        h.sample(true, 0, 0, true);
        h.sample(true, .8f, 0, true);
        assert(h.selected() && !h.mute);
        h.sample(true, .8f, .8f, true);
        assert(h.selected() && h.mute && !hands[1 - drawing].selected());
        h.sample(true, 0, .8f, false);
        assert(h.selected() && !h.mute);
        h.sample(true, .9f, .9f, true);
        assert(h.selected() && !h.mute);
        h.sample(true, 0, 0, false);
        assert(!h.selected());
        h.sample(true, 0, .8f, true);
        h.sample(true, .8f, .8f, true);
        assert(!h.selected() && !h.mute);
        h.sample(false, 0, 0, false);
        h.sample(true, .8f, .8f, false);
        assert(!h.selected());
        h.sample(true, .8f, 0, false);
        h.sample(true, .8f, .8f, false);
        assert(h.selected() && !h.mute);
        h.sample(true, .8f, .8f, true);
        assert(!h.mute);
    }
}
