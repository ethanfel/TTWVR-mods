#include "../Sorting.h"
#include <cassert>
#include <limits>
using namespace sorting;
int main() {
    Catalog c;
    c.cases.insert(10);
    c.components = {10, 20};
    assert(c.group(Misc, 10, 31, 0, 0) == 1 && c.group(Misc, 20, 31, 0, 0) == 2 &&
           c.group(Misc, 30, 31, 0, 0) == 3);
    assert(c.group(Aid, 1, 0x2f, 11, 5) == 1 && c.group(Aid, 2, 0x2f, 10, 1) == 2);
    c.magazines.insert(42);
    assert(c.group(Aid, 42, 0x2f, 12, 1) == 4 && c.group(Aid, 5, 0x2f, 10, 5) == 1);
    assert(c.group(Aid, 3, 0x2f, 12, 2) == 3 && c.group(Aid, 4, 0x19, 0, 0) == 4);
    assert(rank(ItemWeight, 2, 1, 0) > rank(ItemWeight, 1, 12, 0));
    assert(rank(StackWeight, 2, 1, 0) < rank(StackWeight, 1, 12, 0));
    assert(rank(Recent, 1, 99, 0) < rank(Recent, 0, 1, 12));
    assert(rank(ItemWeight, std::numeric_limits<float>::quiet_NaN(), 1, 0) == 0);
    Choices s;
    for (int i = 0; i < 4; ++i)
        s.cycle(Misc, false);
    assert(s.misc == 0 && s.aid == 0 && s.order == 0);
    s.cycle(Aid, false);
    s.cycle(1, false);
    s.cycle(Misc, true);
    assert(s.filter(Aid) == 1 && s.filter(1) == 0 && s.order == ItemWeight);
}
