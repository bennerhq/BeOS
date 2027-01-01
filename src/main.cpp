#define WLR_USE_UNSTABLE

#include <unistd.h>

#include <any>
#include <hyprland/src/Compositor.hpp>
#include <hyprland/src/desktop/view/window/Window.hpp>
#include <hyprland/src/desktop/view/window/WindowPresentation.hpp>
#include <hyprland/src/desktop/state/WindowState.hpp>
#include <hyprland/src/config/ConfigManager.hpp>
#include <hyprland/src/render/Renderer.hpp>
#include <hyprland/src/event/EventBus.hpp>
#include <hyprland/src/desktop/rule/windowRule/WindowRuleEffectContainer.hpp>
#include <hyprland/src/config/lua/bindings/LuaBindingsInternal.hpp>
#include <hyprland/src/config/lua/types/LuaConfigColor.hpp>
#include <hyprland/src/state/MonitorState.hpp>

#include <algorithm>

#include "barDeco.hpp"
#include "globals.hpp"

extern "C" {
#include <lua.h>
#include <lauxlib.h>
}

// Do NOT change this function.
APICALL EXPORT std::string PLUGIN_API_VERSION() {
    return HYPRLAND_API_VERSION;
}

static void onNewWindow(PHLWINDOW window) {
    if (true) {
        if (std::ranges::any_of(window->presentation().decorations(), [](const auto& d) { return d->getDisplayName() == "Hyprbar"; }))
            return;

        auto bar = Hyprutils::Memory::makeShared<CHyprBar>(window);
        g_pGlobalState->bars.emplace_back(bar);
        bar->m_self = bar;
        HyprlandAPI::addWindowDecoration(PHANDLE, window, std::move(bar));
    }
}

static void onPreConfigReload() {
    g_pGlobalState->buttons.clear();
}

static void onConfigReloaded() {
    for (auto& b : g_pGlobalState->bars) {
        if (!b)
            continue;

        b->onConfigReloaded();
    }
}

static void onUpdateWindowRules(PHLWINDOW window) {
    const auto BARIT = std::find_if(g_pGlobalState->bars.begin(), g_pGlobalState->bars.end(), [window](const auto& bar) { return bar->getOwner() == window; });

    if (BARIT == g_pGlobalState->bars.end())
        return;

    (*BARIT)->updateRules();
    window->updateWindowData();
}

static void onWindowTitle(PHLWINDOW window) {
    const auto BARIT = std::find_if(g_pGlobalState->bars.begin(), g_pGlobalState->bars.end(), [window](const auto& bar) { return bar->getOwner() == window; });

    if (BARIT != g_pGlobalState->bars.end())
        (*BARIT)->onTitleChanged();
}

int newLuaButton(lua_State* L) {
    if (!lua_istable(L, 1))
        return Config::Lua::Bindings::Internal::configError(L, "add_button: expected a table { bg_color, fg_color, size, icon, action }");

    SHyprButton button;

    {
        Hyprutils::Utils::CScopeGuard x([L] { lua_pop(L, 1); });

        lua_getfield(L, 1, "bg_color");

        Config::Lua::CLuaConfigColor parser(0);
        auto                         err = parser.parse(L);
        if (err.errorCode != Config::Lua::PARSE_ERROR_OK)
            return Config::Lua::Bindings::Internal::configError(L, "add_button: failed to parse bg_color");

    }

    {
        Hyprutils::Utils::CScopeGuard x([L] { lua_pop(L, 1); });

        lua_getfield(L, 1, "fg_color");

        Config::Lua::CLuaConfigColor parser(0);
        auto                         err = parser.parse(L);
        if (err.errorCode != Config::Lua::PARSE_ERROR_OK)
            return Config::Lua::Bindings::Internal::configError(L, "add_button: failed to parse fg_color");

    }

    {
        Hyprutils::Utils::CScopeGuard x([L] { lua_pop(L, 1); });

        lua_getfield(L, 1, "size");

        if (!lua_isnumber(L, -1))
            return Config::Lua::Bindings::Internal::configError(L, "add_button: size must be an integer");

        button.size = lua_tointeger(L, -1);
    }

    {
        Hyprutils::Utils::CScopeGuard x([L] { lua_pop(L, 1); });

        lua_getfield(L, 1, "icon");

        if (!lua_isstring(L, -1))
            return Config::Lua::Bindings::Internal::configError(L, "add_button: icon must be a string");

        button.icon = lua_tostring(L, -1);
    }

    {
        Hyprutils::Utils::CScopeGuard x([L] { lua_pop(L, 1); });

        lua_getfield(L, 1, "action");

        if (!lua_isstring(L, -1))
            return Config::Lua::Bindings::Internal::configError(L, "add_button: action must be a string");

    }

    g_pGlobalState->buttons.push_back(std::move(button));

    for (auto& b : g_pGlobalState->bars) {
        b->m_bButtonsDirty = true;
    }

    return 0;
}

int setLuaTitle(lua_State* L) {
    const auto WINDOW = Config::Lua::Bindings::Internal::windowFromLuaSelectorOrObject(L, 1, "hl.plugin.hyprbars.set_title");
    if (!WINDOW)
        return Config::Lua::Bindings::Internal::configError(L, "hl.plugin.hyprbars.set_title: expected a window");

    const auto BARIT = std::ranges::find_if(g_pGlobalState->bars, [&WINDOW](const auto& bar) { return bar && bar->getOwner() == WINDOW; });
    if (BARIT == g_pGlobalState->bars.end())
        return Config::Lua::Bindings::Internal::configError(L, "hl.plugin.hyprbars.set_title: the window has no bar");

    (*BARIT)->setTitle(lua_isnoneornil(L, 2) ? std::nullopt : std::optional<std::string>{luaL_checkstring(L, 2)});
    return 0;
}

static bool readLuaButtonConfig(lua_State* L, const int buttonsIndex, const char* name, bool& enabled, std::string& icon, std::string& alignment) {
    lua_getfield(L, buttonsIndex, name);
    if (lua_isnil(L, -1)) {
        lua_pop(L, 1);
        return true;
    }
    if (!lua_istable(L, -1)) {
        lua_pop(L, 1);
        return false;
    }

    const auto buttonIndex = lua_absindex(L, -1);
    lua_getfield(L, buttonIndex, "enabled");
    if (!lua_isnil(L, -1)) {
        if (!lua_isboolean(L, -1)) {
            lua_pop(L, 2);
            return false;
        }
        enabled = lua_toboolean(L, -1);
    }
    lua_pop(L, 1);

    lua_getfield(L, buttonIndex, "icon");
    if (!lua_isnil(L, -1)) {
        if (!lua_isstring(L, -1)) {
            lua_pop(L, 2);
            return false;
        }
        icon = lua_tostring(L, -1);
    }
    lua_pop(L, 1);

    lua_getfield(L, buttonIndex, "alignment");
    if (!lua_isnil(L, -1)) {
        if (!lua_isstring(L, -1)) {
            lua_pop(L, 2);
            return false;
        }
        alignment = lua_tostring(L, -1);
        if (alignment != "left" && alignment != "right") {
            lua_pop(L, 2);
            return false;
        }
    }
    lua_pop(L, 2);
    return true;
}

static int configureLua(lua_State* L) {
    if (!lua_istable(L, 1))
        return Config::Lua::Bindings::Internal::configError(L, "configure: expected a table");

    auto tabPosition   = g_pGlobalState->tabPosition;
    auto showClose     = g_pGlobalState->showCloseButton;
    auto showMinimize  = g_pGlobalState->showMinimizeButton;
    auto showZoom      = g_pGlobalState->showZoomButton;
    auto showMove      = g_pGlobalState->showMoveButton;
    auto showTitle     = g_pGlobalState->showTitle;
    auto titleText     = g_pGlobalState->showTitle;
    auto framePosition = g_pGlobalState->framePosition;
    auto titleRounding = g_pGlobalState->titleRounding;
    auto titlePadding = g_pGlobalState->titlePadding;
    auto closeIcon     = g_pGlobalState->closeIcon;
    auto minimizeIcon  = g_pGlobalState->minimizeIcon;
    auto zoomIcon      = g_pGlobalState->zoomIcon;
    auto moveIcon      = g_pGlobalState->moveIcon;
    auto buttonAlignment = g_pGlobalState->buttonAlignment;
    auto closeAlignment = g_pGlobalState->closeAlignment;
    auto minimizeAlignment = g_pGlobalState->minimizeAlignment;
    auto zoomAlignment = g_pGlobalState->zoomAlignment;
    auto moveAlignment = g_pGlobalState->moveAlignment;

    const auto positionFromName = [](const std::string& name, eBeOSTabPosition& position) {
        if (name == "top-left") position = eBeOSTabPosition::TOP_LEFT;
        else if (name == "top-right") position = eBeOSTabPosition::TOP_RIGHT;
        else if (name == "right-top") position = eBeOSTabPosition::RIGHT_TOP;
        else if (name == "right-bottom") position = eBeOSTabPosition::RIGHT_BOTTOM;
        else if (name == "bottom-right") position = eBeOSTabPosition::BOTTOM_RIGHT;
        else if (name == "bottom-left") position = eBeOSTabPosition::BOTTOM_LEFT;
        else if (name == "left-bottom") position = eBeOSTabPosition::LEFT_BOTTOM;
        else if (name == "left-top") position = eBeOSTabPosition::LEFT_TOP;
        else return false;
        return true;
    };

    lua_getfield(L, 1, "position");
    if (!lua_isnil(L, -1)) {
        if (lua_isinteger(L, -1)) {
            const auto position = lua_tointeger(L, -1);
            if (position < 0 || position > 7) {
                lua_pop(L, 1);
                return Config::Lua::Bindings::Internal::configError(L, "configure: position must be an integer from 0 to 7");
            }
            tabPosition = static_cast<eBeOSTabPosition>(position);
            lua_pop(L, 1);
        } else if (lua_istable(L, -1)) {
            const auto positionIndex = lua_absindex(L, -1);
            std::string attach;
            lua_getfield(L, positionIndex, "attach");
            if (!lua_isnil(L, -1)) {
                if (!lua_isstring(L, -1)) {
                    lua_pop(L, 2);
                    return Config::Lua::Bindings::Internal::configError(L, "configure: position.attach must be horizontal or vertical");
                }
                attach = lua_tostring(L, -1);
                if (attach != "horizontal" && attach != "vertical") {
                    lua_pop(L, 2);
                    return Config::Lua::Bindings::Internal::configError(L, "configure: position.attach must be horizontal or vertical");
                }
            }
            lua_pop(L, 1);
            lua_getfield(L, positionIndex, "side");
            if (!lua_isnil(L, -1)) {
                if (!lua_isstring(L, -1)) {
                    lua_pop(L, 2);
                    return Config::Lua::Bindings::Internal::configError(L, "configure: position.side must be top, right, bottom or left");
                }
                const std::string side = lua_tostring(L, -1);
                lua_pop(L, 1);

                if ((!attach.empty() && attach == "horizontal" && side != "top" && side != "bottom") ||
                    (!attach.empty() && attach == "vertical" && side != "left" && side != "right")) {
                    lua_pop(L, 1);
                    return Config::Lua::Bindings::Internal::configError(L, "configure: position.attach does not match position.side");
                }

                lua_getfield(L, positionIndex, "align");
                if (!lua_isstring(L, -1)) {
                    lua_pop(L, 2);
                    return Config::Lua::Bindings::Internal::configError(L, "configure: position.align must be left/right or top/bottom");
                }
                const std::string align = lua_tostring(L, -1);
                lua_pop(L, 2);

                if (side == "top" && align == "left")
                    tabPosition = eBeOSTabPosition::TOP_LEFT;
                else if (side == "top" && align == "right")
                    tabPosition = eBeOSTabPosition::TOP_RIGHT;
                else if (side == "right" && align == "top")
                    tabPosition = eBeOSTabPosition::RIGHT_TOP;
                else if (side == "right" && align == "bottom")
                    tabPosition = eBeOSTabPosition::RIGHT_BOTTOM;
                else if (side == "bottom" && align == "right")
                    tabPosition = eBeOSTabPosition::BOTTOM_RIGHT;
                else if (side == "bottom" && align == "left")
                    tabPosition = eBeOSTabPosition::BOTTOM_LEFT;
                else if (side == "left" && align == "bottom")
                    tabPosition = eBeOSTabPosition::LEFT_BOTTOM;
                else if (side == "left" && align == "top")
                    tabPosition = eBeOSTabPosition::LEFT_TOP;
                else
                    return Config::Lua::Bindings::Internal::configError(L, "configure: invalid side/align combination");
            } else {
                lua_pop(L, 1);
                // Keep accepting the previous x/y form for existing configs.
                lua_getfield(L, positionIndex, "x");
                if (!lua_isstring(L, -1)) {
                    lua_pop(L, 2);
                    return Config::Lua::Bindings::Internal::configError(L, "configure: position.x must be left or right");
                }
                const std::string x = lua_tostring(L, -1);
                lua_pop(L, 1);

                if ((!attach.empty() && attach == "horizontal" && x != "top" && x != "bottom") ||
                    (!attach.empty() && attach == "vertical" && x != "left" && x != "right")) {
                    lua_pop(L, 1);
                    return Config::Lua::Bindings::Internal::configError(L, "configure: position.attach does not match position.x");
                }

                lua_getfield(L, positionIndex, "y");
                if (!lua_isstring(L, -1)) {
                    lua_pop(L, 2);
                    return Config::Lua::Bindings::Internal::configError(L, "configure: position.y must be top or bottom");
                }
                const std::string y = lua_tostring(L, -1);
                lua_pop(L, 2);

                if (x == "top" && y == "left")
                    tabPosition = eBeOSTabPosition::TOP_LEFT;
                else if (x == "top" && y == "right")
                    tabPosition = eBeOSTabPosition::TOP_RIGHT;
                else if (x == "right" && y == "top")
                    tabPosition = eBeOSTabPosition::RIGHT_TOP;
                else if (x == "right" && y == "bottom")
                    tabPosition = eBeOSTabPosition::RIGHT_BOTTOM;
                else if (x == "bottom" && y == "right")
                    tabPosition = eBeOSTabPosition::BOTTOM_RIGHT;
                else if (x == "bottom" && y == "left")
                    tabPosition = eBeOSTabPosition::BOTTOM_LEFT;
                else if (x == "left" && y == "bottom")
                    tabPosition = eBeOSTabPosition::LEFT_BOTTOM;
                else if (x == "left" && y == "top")
                    tabPosition = eBeOSTabPosition::LEFT_TOP;
                else
                    return Config::Lua::Bindings::Internal::configError(L, "configure: x/y must describe an edge and its alignment");
            }
        } else if (lua_isstring(L, -1)) {
            const std::string position = lua_tostring(L, -1);
            if (!positionFromName(position, tabPosition)) {
                // Keep accepting the old single-axis form for existing configs.
                if (position == "top") tabPosition = eBeOSTabPosition::TOP_LEFT;
                else if (position == "right") tabPosition = eBeOSTabPosition::RIGHT_TOP;
                else if (position == "bottom") tabPosition = eBeOSTabPosition::BOTTOM_RIGHT;
                else if (position == "left") tabPosition = eBeOSTabPosition::LEFT_TOP;
                else {
                    lua_pop(L, 1);
                    return Config::Lua::Bindings::Internal::configError(L, "configure: invalid position; use top-left, top-right, right-top, right-bottom, bottom-right, bottom-left, left-bottom or left-top");
                }
            }
            lua_pop(L, 1);
        } else {
                lua_pop(L, 1);
                return Config::Lua::Bindings::Internal::configError(L, "configure: position must be a named position or side/align table");
        }
    } else {
        lua_pop(L, 1);
    }

    lua_getfield(L, 1, "show_text");
    if (!lua_isnil(L, -1)) {
        if (!lua_isboolean(L, -1)) {
            lua_pop(L, 1);
            return Config::Lua::Bindings::Internal::configError(L, "configure: show_text must be boolean");
        }
        titleText = lua_toboolean(L, -1);
    }
    lua_pop(L, 1);

    lua_getfield(L, 1, "frame_position");
    if (!lua_isnil(L, -1)) {
        if (!lua_isstring(L, -1)) {
            lua_pop(L, 1);
            return Config::Lua::Bindings::Internal::configError(L, "configure: frame_position must be inside or outside");
        }
        const auto position = std::string{lua_tostring(L, -1)};
        if (position == "inside")
            framePosition = eBeOSFramePosition::INSIDE;
        else if (position == "outside")
            framePosition = eBeOSFramePosition::OUTSIDE;
        else {
            lua_pop(L, 1);
            return Config::Lua::Bindings::Internal::configError(L, "configure: frame_position must be inside or outside");
        }
    }
    lua_pop(L, 1);

    const auto configIndex = 1;
    lua_getfield(L, configIndex, "rounding");
    if (!lua_isnil(L, -1)) {
        if (lua_isinteger(L, -1)) {
            const auto radius = lua_tointeger(L, -1);
            if (radius < 0) {
                lua_pop(L, 1);
                    return Config::Lua::Bindings::Internal::configError(L, "configure: rounding must be non-negative");
            }
            titleRounding.fill(radius);
        } else if (lua_istable(L, -1) && lua_rawlen(L, -1) == 4) {
            const auto roundingIndex = lua_absindex(L, -1);
            for (int i = 0; i < 4; ++i) {
                lua_rawgeti(L, roundingIndex, i + 1);
                if (!lua_isinteger(L, -1) || lua_tointeger(L, -1) < 0) {
                    lua_pop(L, 2);
                        return Config::Lua::Bindings::Internal::configError(L, "configure: rounding values must be non-negative integers");
                }
                titleRounding[i] = lua_tointeger(L, -1);
                lua_pop(L, 1);
            }
        } else {
            lua_pop(L, 1);
            return Config::Lua::Bindings::Internal::configError(L, "configure: rounding must be an integer or a table of four integers");
        }
    }
    lua_pop(L, 1);

    lua_getfield(L, configIndex, "padding");
    if (!lua_isnil(L, -1)) {
        if (lua_isinteger(L, -1)) {
            const auto padding = lua_tointeger(L, -1);
            if (padding < 0) {
                lua_pop(L, 1);
                return Config::Lua::Bindings::Internal::configError(L, "configure: padding must be non-negative");
            }
            titlePadding.fill(padding);
        } else if (!lua_istable(L, -1) || lua_rawlen(L, -1) != 4) {
            lua_pop(L, 1);
            return Config::Lua::Bindings::Internal::configError(L, "configure: padding must be an integer or a table of four integers");
        }
        const auto paddingIndex = lua_absindex(L, -1);
        for (int i = 0; i < 4; ++i) {
            lua_rawgeti(L, paddingIndex, i + 1);
            if (!lua_isinteger(L, -1) || lua_tointeger(L, -1) < 0) {
                lua_pop(L, 2);
                return Config::Lua::Bindings::Internal::configError(L, "configure: padding values must be non-negative integers");
            }
            titlePadding[i] = lua_tointeger(L, -1);
            lua_pop(L, 1);
        }
    }
    lua_pop(L, 1);

    lua_getfield(L, 1, "buttons");
    if (!lua_isnil(L, -1)) {
        if (!lua_istable(L, -1)) {
            lua_pop(L, 1);
            return Config::Lua::Bindings::Internal::configError(L, "configure: buttons must be a table");
        }
        const auto buttonsIndex = lua_absindex(L, -1);
        lua_getfield(L, buttonsIndex, "alignment");
        if (!lua_isnil(L, -1)) {
            if (!lua_isstring(L, -1)) {
                lua_pop(L, 2);
                return Config::Lua::Bindings::Internal::configError(L, "configure: buttons.alignment must be left, right or split");
            }
            buttonAlignment = lua_tostring(L, -1);
            if (buttonAlignment != "left" && buttonAlignment != "right" && buttonAlignment != "split") {
                lua_pop(L, 2);
                return Config::Lua::Bindings::Internal::configError(L, "configure: buttons.alignment must be left, right or split");
            }
            if (buttonAlignment == "left")
                closeAlignment = minimizeAlignment = zoomAlignment = moveAlignment = "left";
            else if (buttonAlignment == "right")
                closeAlignment = minimizeAlignment = zoomAlignment = moveAlignment = "right";
            else {
                closeAlignment = minimizeAlignment = zoomAlignment = "left";
                moveAlignment = "right";
            }
        }
        lua_pop(L, 1);
        if (!readLuaButtonConfig(L, buttonsIndex, "close", showClose, closeIcon, closeAlignment) ||
            !readLuaButtonConfig(L, buttonsIndex, "minimize", showMinimize, minimizeIcon, minimizeAlignment) ||
            !readLuaButtonConfig(L, buttonsIndex, "zoom", showZoom, zoomIcon, zoomAlignment) ||
            !readLuaButtonConfig(L, buttonsIndex, "move", showMove, moveIcon, moveAlignment)) {
            lua_pop(L, 1);
            return Config::Lua::Bindings::Internal::configError(L, "configure: each button needs boolean enabled and string icon values");
        }
    }
    lua_pop(L, 1);

    setBeOSTabPosition(*g_pGlobalState, tabPosition);
    g_pGlobalState->showCloseButton = showClose;
    g_pGlobalState->showMinimizeButton = showMinimize;
    g_pGlobalState->showZoomButton  = showZoom;
    g_pGlobalState->showMoveButton  = showMove;
    showTitle = titleText;
    g_pGlobalState->showTitle       = showTitle;
    g_pGlobalState->framePosition = framePosition;
    g_pGlobalState->titleRounding = titleRounding;
    g_pGlobalState->titlePadding = titlePadding;
    g_pGlobalState->buttonAlignment   = std::move(buttonAlignment);
    g_pGlobalState->closeAlignment = std::move(closeAlignment);
    g_pGlobalState->minimizeAlignment = std::move(minimizeAlignment);
    g_pGlobalState->zoomAlignment = std::move(zoomAlignment);
    g_pGlobalState->moveAlignment = std::move(moveAlignment);
    g_pGlobalState->closeIcon       = std::move(closeIcon);
    g_pGlobalState->minimizeIcon    = std::move(minimizeIcon);
    g_pGlobalState->zoomIcon        = std::move(zoomIcon);
    g_pGlobalState->moveIcon        = std::move(moveIcon);

    for (auto& weakBar : g_pGlobalState->bars) {
        if (const auto bar = weakBar.lock()) {
            bar->m_bButtonsDirty = true;
            g_pDecorationPositioner->repositionDeco(bar.get());
            bar->damageEntire();
        }
    }
    return 0;
}

APICALL EXPORT PLUGIN_DESCRIPTION_INFO PLUGIN_INIT(HANDLE handle) {
    PHANDLE = handle;

    const std::string HASH        = __hyprland_api_get_hash();
    const std::string CLIENT_HASH = __hyprland_api_get_client_hash();

    if (HASH != CLIENT_HASH) {
        HyprlandAPI::addNotification(PHANDLE, "[hyprbars] Failure in initialization: Version mismatch (headers ver is not equal to running hyprland ver)",
                                     CHyprColor{1.0, 0.2, 0.2, 1.0}, 5000);
        throw std::runtime_error("[hb] Version mismatch");
    }

    g_pGlobalState                    = makeUnique<SGlobalState>();
    g_pGlobalState->nobarRuleIdx      = Desktop::Rule::windowEffects()->registerEffect("hyprbars:no_bar");
    g_pGlobalState->barColorRuleIdx   = Desktop::Rule::windowEffects()->registerEffect("hyprbars:bar_color");
    g_pGlobalState->titleColorRuleIdx = Desktop::Rule::windowEffects()->registerEffect("hyprbars:title_color");

    static auto P  = Event::bus()->m_events.window.open.listen([&](PHLWINDOW w) { onNewWindow(w); });
    static auto P3 = Event::bus()->m_events.window.updateRules.listen([&](PHLWINDOW w) { onUpdateWindowRules(w); });
    static auto P6 = Event::bus()->m_events.window.title.listen([&](PHLWINDOW w) { onWindowTitle(w); });

    g_pGlobalState->config.barColor            = makeShared<Config::Values::CColorValue>("plugin:hyprbars:bar_color", "Change the bar color", 0x88333333);
    g_pGlobalState->config.textColor           = makeShared<Config::Values::CColorValue>("plugin:hyprbars:col.text", "Change the text color", 0xffffffff);
    g_pGlobalState->config.inactiveButtonColor = makeShared<Config::Values::CColorValue>(
        "plugin:hyprbars:inactive_button_color", "Change the inactive button's color. 0x00000000 means unset", 0x00000000);
    g_pGlobalState->config.barHeight       = makeShared<Config::Values::CIntValue>("plugin:hyprbars:bar_height", "Change the bar's height", 15);
    g_pGlobalState->config.barTextSize     = makeShared<Config::Values::CIntValue>("plugin:hyprbars:bar_text_size", "Change the bar's text size", 10);
    g_pGlobalState->config.barTextWeight   = makeShared<Config::Values::CFontWeightValue>("plugin:hyprbars:bar_text_weight", "Bar's title text weight (e.g. \"bold\" or an integer 100-1000)", 400);
    g_pGlobalState->config.barTitleEnabled = makeShared<Config::Values::CBoolValue>("plugin:hyprbars:bar_title_enabled", "Whether to enable titles in the bar", true);
    g_pGlobalState->config.barBlur         = makeShared<Config::Values::CBoolValue>("plugin:hyprbars:bar_blur", "Whether to enable blur of the bar", false);
    g_pGlobalState->config.barTextFont     = makeShared<Config::Values::CStringValue>("plugin:hyprbars:bar_text_font", "Bar's text font", "Sans");
    g_pGlobalState->config.barTextAlign    = makeShared<Config::Values::CStringValue>("plugin:hyprbars:bar_text_align", "Bar's text alignment", "center");
    g_pGlobalState->config.barPartOfWindow =
        makeShared<Config::Values::CBoolValue>("plugin:hyprbars:bar_part_of_window", "Whether the bar is a part of the window (reserves space)", true);
    g_pGlobalState->config.barPrecedenceOverBorder =
        makeShared<Config::Values::CBoolValue>("plugin:hyprbars:bar_precedence_over_border", "Whether the bar is before, or after the border", false);
    g_pGlobalState->config.barButtonsAlignment = makeShared<Config::Values::CStringValue>("plugin:hyprbars:bar_buttons_alignment", "Alignment of the bar buttons", "right");
    g_pGlobalState->config.barPadding          = makeShared<Config::Values::CIntValue>("plugin:hyprbars:bar_padding", "Padding of the bar", 7);
    g_pGlobalState->config.barButtonPadding    = makeShared<Config::Values::CIntValue>("plugin:hyprbars:bar_button_padding", "Padding of the bar buttons", 5);
    g_pGlobalState->config.enabled             = makeShared<Config::Values::CBoolValue>("plugin:hyprbars:enabled", "Whether bars are enabled", true);
    g_pGlobalState->config.iconOnHover         = makeShared<Config::Values::CBoolValue>("plugin:hyprbars:icon_on_hover", "Whether to use an icon on hover of the buttons", false);
    g_pGlobalState->config.buttonsOnHover      = makeShared<Config::Values::CBoolValue>(
        "plugin:hyprbars:buttons_on_hover", "Whether the buttons are only drawn while the cursor is over the bar", false);
    g_pGlobalState->config.onDoubleClick       = makeShared<Config::Values::CStringValue>("plugin:hyprbars:on_double_click", "Action to execute on double click of the bar", "");

    // Omarchy's titlebar setup supplies these compatibility options. They are
    // intentionally accepted but unused by the BeOS tab renderer.
    static auto workspaceTag = makeShared<Config::Values::CStringValue>("plugin:hyprbars:workspace_tag", "Compatibility option", "");
    static auto buttonRounding = makeShared<Config::Values::CIntValue>("plugin:hyprbars:button_rounding", "Compatibility option", 0);

    HyprlandAPI::addConfigValueV2(PHANDLE, g_pGlobalState->config.barColor);
    HyprlandAPI::addConfigValueV2(PHANDLE, g_pGlobalState->config.textColor);
    HyprlandAPI::addConfigValueV2(PHANDLE, g_pGlobalState->config.inactiveButtonColor);
    HyprlandAPI::addConfigValueV2(PHANDLE, g_pGlobalState->config.barHeight);
    HyprlandAPI::addConfigValueV2(PHANDLE, g_pGlobalState->config.barTextSize);
    HyprlandAPI::addConfigValueV2(PHANDLE, g_pGlobalState->config.barTextWeight);
    HyprlandAPI::addConfigValueV2(PHANDLE, g_pGlobalState->config.barTitleEnabled);
    HyprlandAPI::addConfigValueV2(PHANDLE, g_pGlobalState->config.barBlur);
    HyprlandAPI::addConfigValueV2(PHANDLE, g_pGlobalState->config.barTextFont);
    HyprlandAPI::addConfigValueV2(PHANDLE, g_pGlobalState->config.barTextAlign);
    HyprlandAPI::addConfigValueV2(PHANDLE, g_pGlobalState->config.barPartOfWindow);
    HyprlandAPI::addConfigValueV2(PHANDLE, g_pGlobalState->config.barPrecedenceOverBorder);
    HyprlandAPI::addConfigValueV2(PHANDLE, g_pGlobalState->config.barButtonsAlignment);
    HyprlandAPI::addConfigValueV2(PHANDLE, g_pGlobalState->config.barPadding);
    HyprlandAPI::addConfigValueV2(PHANDLE, g_pGlobalState->config.barButtonPadding);
    HyprlandAPI::addConfigValueV2(PHANDLE, g_pGlobalState->config.enabled);
    HyprlandAPI::addConfigValueV2(PHANDLE, g_pGlobalState->config.iconOnHover);
    HyprlandAPI::addConfigValueV2(PHANDLE, g_pGlobalState->config.buttonsOnHover);
    HyprlandAPI::addConfigValueV2(PHANDLE, g_pGlobalState->config.onDoubleClick);
    HyprlandAPI::addConfigValueV2(PHANDLE, workspaceTag);
    HyprlandAPI::addConfigValueV2(PHANDLE, buttonRounding);

    HyprlandAPI::addLuaFunction(PHANDLE, "hyprbars", "add_button", ::newLuaButton);
    HyprlandAPI::addLuaFunction(PHANDLE, "hyprbars", "set_title", ::setLuaTitle);
    HyprlandAPI::addLuaFunction(PHANDLE, "hyprbars", "configure", ::configureLua);

    static auto P4 = Event::bus()->m_events.config.preReload.listen([&] { onPreConfigReload(); });
    static auto P5 = Event::bus()->m_events.config.reloaded.listen([&] { onConfigReloaded(); });

    // add deco to existing windows
    for (auto& w : Desktop::windowState()->windows()) {
        if (w->isHidden() || !validMapped(w))
            continue;

        onNewWindow(w);
    }

    HyprlandAPI::reloadConfig();

    return {"hyprbars", "A plugin to add title bars to windows.", "Vaxry", "1.0"};
}

APICALL EXPORT void PLUGIN_EXIT() {
    for (auto& m : State::monitorState()->monitors())
        m->m_scheduledRecalc = true;

    g_pHyprRenderer->context().m_pass.removeAllOfType("CBarPassElement");

    Desktop::Rule::windowEffects()->unregisterEffect(g_pGlobalState->barColorRuleIdx);
    Desktop::Rule::windowEffects()->unregisterEffect(g_pGlobalState->titleColorRuleIdx);
    Desktop::Rule::windowEffects()->unregisterEffect(g_pGlobalState->nobarRuleIdx);
}
