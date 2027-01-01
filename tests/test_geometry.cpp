#include "../src/buttonLayout.hpp"
#include "../src/titleGeometry.hpp"

#include <cassert>
#include <array>
#include <cmath>
#include <vector>

static void assertNear(const double actual, const double expected) {
    assert(std::abs(actual - expected) < 0.001);
}

static void testHorizontalButtonLayout() {
    const std::vector<SBeOSLayoutButton> buttons = {{true, true}, {true, false}, {true, true}, {false, true}};
    const auto slots = calculateBeOSButtonLayout(200, 20, 5, 3, 10, false, buttons);

    assert(slots.size() == 3);
    assert(slots[0].index == 0 && slots[1].index == 1 && slots[2].index == 2);
    assertNear(slots[0].x, 5);
    assertNear(slots[1].x, 185);
    assertNear(slots[2].x, 18);
    assertNear(slots[0].y, 5);
    assertNear(slots[0].width, 13);
}

static void testVerticalButtonLayout() {
    const std::vector<SBeOSLayoutButton> buttons = {{true, false}, {true, true}, {true, true}};
    const auto slots = calculateBeOSButtonLayout(20, 100, 5, 3, 10, true, buttons);

    assert(slots.size() == 3);
    assertNear(slots[0].x, 5);
    assertNear(slots[0].y, 5);
    assertNear(slots[1].y, 18);
    assertNear(slots[2].y, 31);
    assertNear(slots[0].width, 13);
    assertNear(slots[0].height, 10);
}

static void testTitleOrientation() {
    const std::array<int, 4> values = {1, 2, 3, 4};
    const std::array<std::array<int, 4>, 8> expectedCorners = {{
        {1, 2, 3, 4}, {2, 1, 4, 3}, {4, 1, 2, 3}, {3, 2, 1, 4},
        {3, 4, 1, 2}, {4, 3, 2, 1}, {2, 3, 4, 1}, {1, 4, 3, 2},
    }};
    const std::array<std::array<int, 4>, 8> expectedPadding = {{
        {1, 2, 3, 4}, {1, 4, 3, 2}, {4, 1, 2, 3}, {2, 1, 4, 3},
        {3, 4, 1, 2}, {3, 2, 1, 4}, {2, 3, 4, 1}, {4, 3, 2, 1},
    }};

    for (uint8_t position = 0; position < 8; ++position) {
        assert(orientBeOSTitleValues(values, position, true) == expectedCorners[position]);
        assert(orientBeOSTitleValues(values, position, false) == expectedPadding[position]);
    }
}

static void testMarginShorthand() {
    const std::array<int, 4> values = {1, 2, 3, 4};
    assert(expandBeOSMarginShorthand(values, 1) == (std::array<int, 4>{1, 1, 1, 1}));
    assert(expandBeOSMarginShorthand(values, 2) == (std::array<int, 4>{1, 2, 1, 2}));
    assert(expandBeOSMarginShorthand(values, 3) == (std::array<int, 4>{1, 2, 3, 2}));
    assert(expandBeOSMarginShorthand(values, 4) == values);
}

int main() {
    testHorizontalButtonLayout();
    testVerticalButtonLayout();
    testTitleOrientation();
    testMarginShorthand();
}
