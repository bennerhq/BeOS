#pragma once

#include <hyprland/src/plugins/PluginAPI.hpp>
#include <hyprland/src/render/Texture.hpp>
#include <hyprland/src/config/values/types/BoolValue.hpp>
#include <hyprland/src/config/values/types/IntValue.hpp>
#include <hyprland/src/config/values/types/StringValue.hpp>
#include <hyprland/src/config/values/types/ColorValue.hpp>
#include <hyprland/src/config/values/types/FontWeightValue.hpp>

#include <optional>
#include <array>
#include "titleGeometry.hpp"

inline HANDLE PHANDLE = nullptr;

enum class eBeOSTabEdge : uint8_t {
    TOP,
    BOTTOM,
    LEFT,
    RIGHT,
};

enum class eBeOSTabPosition : uint8_t {
    TOP_LEFT,
    TOP_RIGHT,
    RIGHT_TOP,
    RIGHT_BOTTOM,
    BOTTOM_RIGHT,
    BOTTOM_LEFT,
    LEFT_BOTTOM,
    LEFT_TOP,
};

enum class eBeOSFramePosition : uint8_t {
    OUTSIDE,
    INSIDE,
};

enum class eBeOSButtonAlignment : uint8_t {
    LEFT,
    RIGHT,
};

enum class eBeOSButtonAction : uint8_t {
    CLOSE,
    MINIMIZE,
    MAXIMIZE,
    CYCLE_POSITION,
};

struct SBeOSButton {
    bool                 enabled = false;
    float                size = 10;
    std::string          icon;
    eBeOSButtonAlignment alignment = eBeOSButtonAlignment::LEFT;
    eBeOSButtonAction    action = eBeOSButtonAction::CLOSE;
    SP<Render::ITexture> iconTex;
    std::optional<float> m_fIconScale;
    std::optional<CHyprColor> m_iconColor;
};

inline std::array<SBeOSButton, 4> defaultBeOSButtons() {
    return {{
        {.enabled = true, .size = 10, .icon = "□", .alignment = eBeOSButtonAlignment::LEFT, .action = eBeOSButtonAction::CLOSE},
        {.enabled = false, .size = 10, .icon = "−", .alignment = eBeOSButtonAlignment::LEFT, .action = eBeOSButtonAction::MINIMIZE},
        {.enabled = false, .size = 10, .icon = "⛶", .alignment = eBeOSButtonAlignment::LEFT, .action = eBeOSButtonAction::MAXIMIZE},
        {.enabled = true, .size = 10, .icon = "✣", .alignment = eBeOSButtonAlignment::RIGHT, .action = eBeOSButtonAction::CYCLE_POSITION},
    }};
}

class CHyprBar;

struct SGlobalState {
    std::array<SBeOSButton, 4> buttons = defaultBeOSButtons();
    uint8_t                   legacyButtonCount = 0;
    std::vector<WP<CHyprBar>> bars;
    eBeOSTabEdge              tabEdge = eBeOSTabEdge::TOP;
    eBeOSTabPosition          tabPosition = eBeOSTabPosition::TOP_LEFT;
    bool                      tabAtEnd = false;
    bool                      showTitle      = true;
    bool                      alwaysVisible  = true;
    eBeOSFramePosition        framePosition = eBeOSFramePosition::OUTSIDE;
    std::array<int, 4>        titleRounding = {0, 0, 0, 0};
    std::array<int, 4>        titleMargin = {0, 0, 0, 0};
    uint32_t                  nobarRuleIdx      = 0;
    uint32_t                  barColorRuleIdx   = 0;
    uint32_t                  titleColorRuleIdx = 0;

    struct {
        SP<Config::Values::CColorValue>      barColor, textColor, inactiveButtonColor;
        SP<Config::Values::CIntValue>        barHeight;
        SP<Config::Values::CIntValue>        barTextSize;
        SP<Config::Values::CFontWeightValue> barTextWeight;
        SP<Config::Values::CIntValue>        barPadding;
        SP<Config::Values::CIntValue>        barButtonPadding;
        SP<Config::Values::CBoolValue>       barBlur, barTitleEnabled, barPartOfWindow, barPrecedenceOverBorder, enabled, iconOnHover, buttonsOnHover;
        SP<Config::Values::CStringValue>     barTextFont, barTextAlign, barButtonsAlignment, onDoubleClick;
    } config;
};

inline UP<SGlobalState> g_pGlobalState;

inline std::array<int, 4> orientTitleValues(const std::array<int, 4>& values, const eBeOSTabPosition position, const bool corners) {
    return orientBeOSTitleValues(values, static_cast<uint8_t>(position), corners);
}

inline std::array<int, 4> orientedTitleRounding(const SGlobalState& state) {
    return orientTitleValues(state.titleRounding, state.tabPosition, true);
}

inline std::array<int, 4> orientedTitleMargin(const SGlobalState& state) {
    return orientTitleValues(state.titleMargin, state.tabPosition, false);
}

inline void setBeOSTabPosition(SGlobalState& state, const eBeOSTabPosition position) {
    state.tabPosition = position;
    switch (position) {
        case eBeOSTabPosition::TOP_LEFT:     state.tabEdge = eBeOSTabEdge::TOP;    state.tabAtEnd = false; break;
        case eBeOSTabPosition::TOP_RIGHT:    state.tabEdge = eBeOSTabEdge::TOP;    state.tabAtEnd = true; break;
        case eBeOSTabPosition::RIGHT_TOP:   state.tabEdge = eBeOSTabEdge::RIGHT;  state.tabAtEnd = false; break;
        case eBeOSTabPosition::RIGHT_BOTTOM:state.tabEdge = eBeOSTabEdge::RIGHT;  state.tabAtEnd = true; break;
        case eBeOSTabPosition::BOTTOM_RIGHT:state.tabEdge = eBeOSTabEdge::BOTTOM; state.tabAtEnd = true; break;
        case eBeOSTabPosition::BOTTOM_LEFT: state.tabEdge = eBeOSTabEdge::BOTTOM; state.tabAtEnd = false; break;
        case eBeOSTabPosition::LEFT_BOTTOM: state.tabEdge = eBeOSTabEdge::LEFT;   state.tabAtEnd = true; break;
        case eBeOSTabPosition::LEFT_TOP:    state.tabEdge = eBeOSTabEdge::LEFT;   state.tabAtEnd = false; break;
    }
}

inline bool beOSButtonOnLeft(const SGlobalState& state, const size_t index) {
    return index < state.buttons.size() && state.buttons[index].alignment == eBeOSButtonAlignment::LEFT;
}
