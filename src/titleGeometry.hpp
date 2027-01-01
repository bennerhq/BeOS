#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

inline std::array<int, 4> expandBeOSMarginShorthand(const std::array<int, 4>& values, const size_t count) {
    switch (count) {
        case 1: return {values[0], values[0], values[0], values[0]};
        case 2: return {values[0], values[1], values[0], values[1]};
        case 3: return {values[0], values[1], values[2], values[1]};
        case 4: return values;
        default: return {0, 0, 0, 0};
    }
}

inline std::array<int, 4> orientBeOSTitleValues(const std::array<int, 4>& values, const uint8_t position, const bool corners) {
    static constexpr std::array<std::array<size_t, 4>, 8> CORNER_MAP = {
        std::array<size_t, 4>{0, 1, 2, 3}, std::array<size_t, 4>{1, 0, 3, 2}, std::array<size_t, 4>{3, 0, 1, 2}, std::array<size_t, 4>{2, 1, 0, 3},
        std::array<size_t, 4>{2, 3, 0, 1}, std::array<size_t, 4>{3, 2, 1, 0}, std::array<size_t, 4>{1, 2, 3, 0}, std::array<size_t, 4>{0, 3, 2, 1},
    };
    static constexpr std::array<std::array<size_t, 4>, 8> PADDING_MAP = {
        std::array<size_t, 4>{0, 1, 2, 3}, std::array<size_t, 4>{0, 3, 2, 1}, std::array<size_t, 4>{3, 0, 1, 2}, std::array<size_t, 4>{1, 0, 3, 2},
        std::array<size_t, 4>{2, 3, 0, 1}, std::array<size_t, 4>{2, 1, 0, 3}, std::array<size_t, 4>{1, 2, 3, 0}, std::array<size_t, 4>{3, 2, 1, 0},
    };

    const auto& map = corners ? CORNER_MAP[position % 8] : PADDING_MAP[position % 8];
    return {values[map[0]], values[map[1]], values[map[2]], values[map[3]]};
}
