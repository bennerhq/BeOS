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

struct SHyprButton {
    float                size    = 10;
    std::string          icon    = "";
    SP<Render::ITexture> iconTex;
    std::optional<float> m_fIconScale;
    std::optional<CHyprColor> m_iconColor;
};

class CHyprBar;

struct SGlobalState {
    std::vector<SHyprButton>  buttons;
    std::vector<WP<CHyprBar>> bars;
    eBeOSTabEdge              tabEdge = eBeOSTabEdge::TOP;
    eBeOSTabPosition          tabPosition = eBeOSTabPosition::TOP_LEFT;
    bool                      tabAtEnd = false;
    bool                      showCloseButton = true;
    bool                      showMinimizeButton = false;
    bool                      showZoomButton  = false;
    bool                      showMoveButton  = true;
    bool                      showTitle      = true;
    std::array<int, 4>        titleRounding = {0, 0, 0, 0};
    int                       titlePaddingTop = 0;
    int                       titlePaddingRight = 0;
    int                       titlePaddingBottom = 0;
    int                       titlePaddingLeft = 0;
    std::string               buttonAlignment = "split";
    std::string               closeAlignment = "left";
    std::string               minimizeAlignment = "left";
    std::string               zoomAlignment = "left";
    std::string               moveAlignment = "right";
    std::string               closeIcon       = "□";
    std::string               minimizeIcon    = "−";
    std::string               zoomIcon        = "⛶";
    std::string               moveIcon        = "✣";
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
    const auto& individualAlignment = index == 0 ? state.closeAlignment : index == 1 ? state.minimizeAlignment : index == 2 ? state.zoomAlignment : state.moveAlignment;
    if (individualAlignment == "left")
        return true;
    if (individualAlignment == "right")
        return false;

    if (state.buttonAlignment == "left")
        return true;
    if (state.buttonAlignment == "right")
        return false;

    // BeOS-style default: close, minimize and zoom precede the title;
    // move remains at the trailing edge.
    return index != 3;
}
