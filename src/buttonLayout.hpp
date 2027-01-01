#pragma once

#include <cstddef>
#include <vector>

struct SBeOSLayoutButton {
    bool enabled;
    bool left;
};

struct SBeOSLayoutSlot {
    size_t index;
    double x;
    double y;
    double width;
    double height;
};

inline std::vector<SBeOSLayoutSlot> calculateBeOSButtonLayout(const double width, const double height, const double barPadding, const double buttonPadding,
                                                             const double slotSize, const bool vertical, const std::vector<SBeOSLayoutButton>& buttons) {
    std::vector<SBeOSLayoutSlot> slots;
    if (slotSize <= 0)
        return slots;

    double leftOffset  = barPadding;
    double rightOffset = barPadding;
    slots.reserve(buttons.size());

    for (size_t i = 0; i < buttons.size(); ++i) {
        if (!buttons[i].enabled)
            continue;

        // On vertical tabs, "left" means the near/top end and "right"
        // means the far/bottom end. Horizontal tabs use the same flag for
        // the physical left/right sides.
        const bool left = buttons[i].left;
        const auto x = vertical ? (width - slotSize) / 2.0 : (left ? leftOffset : width - slotSize - rightOffset);
        const auto y = vertical ? (left ? leftOffset : height - buttonPadding - slotSize - rightOffset) : (height - slotSize) / 2.0;
        slots.emplace_back(i, x, y, slotSize + buttonPadding, slotSize);

        if (left)
            leftOffset += buttonPadding + slotSize;
        else
            rightOffset += buttonPadding + slotSize;
    }

    return slots;
}
