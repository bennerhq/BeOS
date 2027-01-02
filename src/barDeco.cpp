#include "barDeco.hpp"

#include <hyprland/src/Compositor.hpp>
#include <hyprland/src/desktop/state/FocusState.hpp>
#include <hyprland/src/desktop/state/WindowState.hpp>
#include <hyprland/src/desktop/state/LayerState.hpp>
#include <hyprland/src/desktop/state/ViewHitTester.hpp>
#include <hyprland/src/desktop/view/window/Window.hpp>
#include <hyprland/src/desktop/view/window/WindowPresentation.hpp>
#include <hyprland/src/desktop/view/LayerSurface.hpp>
#include <hyprland/src/helpers/MiscFunctions.hpp>
#include <hyprland/src/keybinds/Manager.hpp>
#include <hyprland/src/managers/SeatManager.hpp>
#include <hyprland/src/managers/input/InputManager.hpp>
#include <hyprland/src/render/Renderer.hpp>
#include <hyprland/src/config/ConfigManager.hpp>
#include <hyprland/src/config/shared/complex/ComplexDataTypes.hpp>
#include <hyprland/src/config/shared/animation/AnimationTree.hpp>
#include <hyprland/src/config/shared/parserUtils/ParserUtils.hpp>
#include <hyprland/src/config/supplementary/executor/Executor.hpp>
#include <hyprland/src/config/shared/actions/ConfigActions.hpp>
#include <hyprland/src/managers/fullscreen/FullscreenTypes.hpp>
#include <hyprland/src/animation/AnimationManager.hpp>
#include <hyprland/src/protocols/LayerShell.hpp>
#include <hyprland/src/event/EventBus.hpp>
#include <hyprland/src/layout/LayoutManager.hpp>
#include <hyprland/src/render/OpenGL.hpp>
#include <hyprland/src/state/MonitorState.hpp>

#include "globals.hpp"
#include "BarPassElement.hpp"
#include "buttonLayout.hpp"

#include <climits>
#include <algorithm>

using namespace Render::GL;

// BeOS-style title tabs are deliberately short and anchored at the window's
// upper-left edge. The decoration still reserves the full bar height, but its
// visible and interactive width is limited here.
static constexpr double BEOS_TAB_WIDTH = 360.0;
static constexpr double BEOS_TAB_MAX_WIDTH = 480.0;

static bool isBeOSButton(const size_t index) {
    return index < g_pGlobalState->buttons.size() && g_pGlobalState->buttons[index].enabled;
}

static float beOSButtonSlotSize() {
    float slotSize = 0.F;
    for (size_t i = 0; i < g_pGlobalState->buttons.size(); ++i) {
        if (isBeOSButton(i))
            slotSize = std::max(slotSize, g_pGlobalState->buttons[i].size);
    }
    return slotSize;
}

static size_t visibleBeOSButtonCount() {
    return std::ranges::count_if(g_pGlobalState->buttons, [index = size_t{0}](const auto&) mutable { return isBeOSButton(index++); });
}

static const std::string& beOSButtonIcon(const size_t index) {
    return g_pGlobalState->buttons[index].icon;
}

static bool beOSButtonOnLeft(const size_t index) {
    return g_pGlobalState->buttons[index].alignment == eBeOSButtonAlignment::LEFT;
}

static std::pair<double, double> beOSButtonSideSpace(const double barPadding, const double buttonPadding, const double scale = 1.0) {
    const auto buttonSpace = (beOSButtonSlotSize() + buttonPadding) * scale;
    double     leftSpace   = barPadding * scale;
    double     rightSpace  = barPadding * scale;

    for (size_t i = 0; i < g_pGlobalState->buttons.size(); ++i) {
        if (!isBeOSButton(i))
            continue;
        if (beOSButtonOnLeft(i))
            leftSpace += buttonSpace;
        else
            rightSpace += buttonSpace;
    }

    return {leftSpace, rightSpace};
}

static std::vector<SBeOSButtonSlot> calculateButtonSlots(const double width, const double height, const double barPadding, const double buttonPadding,
                                                         const bool vertical, const double scale = 1.0) {
    const auto buttonSlotSize = static_cast<double>(beOSButtonSlotSize()) * scale;
    std::vector<SBeOSLayoutButton> inputs;
    inputs.reserve(g_pGlobalState->buttons.size());
    for (const auto& button : g_pGlobalState->buttons)
        inputs.emplace_back(button.enabled, button.alignment == eBeOSButtonAlignment::LEFT);

    const auto layout = calculateBeOSButtonLayout(width, height, barPadding, buttonPadding, buttonSlotSize, vertical, inputs);
    std::vector<SBeOSButtonSlot> slots;
    slots.reserve(layout.size());
    for (const auto& slot : layout)
        slots.emplace_back(slot.index, CBox{slot.x, slot.y, slot.width, slot.height});
    return slots;
}

static bool isVerticalTab() {
    return g_pGlobalState->tabEdge == eBeOSTabEdge::LEFT || g_pGlobalState->tabEdge == eBeOSTabEdge::RIGHT;
}

static CBox applyTitleMargin(CBox box) {
    // Margin values are authored for position 0 (top-left). Rotate them to
    // the active title-bar position before applying the external offsets.
    const auto margin = orientedTitleMargin(*g_pGlobalState);
    const auto top = static_cast<double>(margin[0]);
    const auto right = static_cast<double>(margin[1]);
    const auto bottom = static_cast<double>(margin[2]);
    const auto left = static_cast<double>(margin[3]);

    box.x += left - right;
    box.y += top - bottom;
    return box;
}

double CHyprBar::verticalTabLength() const {
    const double padding = g_pGlobalState->config.barPadding->value();
    const double buttonPadding = g_pGlobalState->config.barButtonPadding->value();
    const double buttonSlotSize = beOSButtonSlotSize();
    double length = padding * 2.0 + buttonPadding;
    length += visibleBeOSButtonCount() * (buttonSlotSize + buttonPadding);
    if (buttonSlotSize > 0)
        length += padding + buttonPadding;
    if (g_pGlobalState->showTitle && m_dTitleLength > 0)
        length += m_dTitleLength + buttonPadding;
    return length;
}

static CHyprColor configColor(Config::INTEGER color) {
    return CHyprColor{sc<uint64_t>(color)};
}

static std::optional<CHyprColor> frameBorderColor(const bool active) {
    static auto ACTIVE_BORDER   = CConfigValue<Config::IComplexConfigValue>("general:col.active_border");
    static auto INACTIVE_BORDER = CConfigValue<Config::IComplexConfigValue>("general:col.inactive_border");
    const auto& border = active ? ACTIVE_BORDER : INACTIVE_BORDER;

    if (!border.good())
        return std::nullopt;

    const auto gradient = dynamic_cast<const Config::CGradientValueData*>(border.ptr());
    if (!gradient || gradient->m_colors.empty())
        return std::nullopt;

    return gradient->m_colors.front();
}

static std::string trimTitle(const std::string& title) {
    const auto first = title.find_first_not_of(" \t\r\n");
    if (first == std::string::npos)
        return {};

    const auto last = title.find_last_not_of(" \t\r\n");
    return title.substr(first, last - first + 1);
}

CHyprBar::CHyprBar(PHLWINDOW pWindow) : IHyprWindowDecoration(pWindow) {
    m_pWindow = pWindow;

    const auto PMONITOR         = pWindow->m_monitor.lock();
    PMONITOR->m_scheduledRecalc = true;

    // button events
    m_pMouseButtonCallback = Event::bus()->m_events.input.mouse.button.listen([&](IPointer::SButtonEvent e, Event::SCallbackInfo& info) { onMouseButton(info, e); });
    m_pTouchDownCallback   = Event::bus()->m_events.input.touch.down.listen([&](ITouch::SDownEvent e, Event::SCallbackInfo& info) { onTouchDown(info, e); });
    m_pTouchUpCallback     = Event::bus()->m_events.input.touch.up.listen([&](ITouch::SUpEvent e, Event::SCallbackInfo& info) { onTouchUp(info, e); });

    // move events
    m_pTouchMoveCallback = Event::bus()->m_events.input.touch.motion.listen([&](ITouch::SMotionEvent e, Event::SCallbackInfo& info) { onTouchMove(info, e); });
    m_pMouseMoveCallback = Event::bus()->m_events.input.mouse.move.listen([&](Vector2D c, Event::SCallbackInfo& info) { onMouseMove(c); });

}

CHyprBar::~CHyprBar() {
    std::erase(g_pGlobalState->bars, m_self);
}

SDecorationPositioningInfo CHyprBar::getPositioningInfo() {
    const auto                 HEIGHT     = g_pGlobalState->config.barHeight->value();
    const auto                 ENABLED    = g_pGlobalState->config.enabled->value();
    const auto                 PRECEDENCE = g_pGlobalState->config.barPrecedenceOverBorder->value();

    SDecorationPositioningInfo info;
    info.policy         = m_hidden ? DECORATION_POSITION_ABSOLUTE : DECORATION_POSITION_STICKY;
    if (g_pGlobalState->tabEdge == eBeOSTabEdge::TOP)
        info.edges = DECORATION_EDGE_TOP;
    else if (g_pGlobalState->tabEdge == eBeOSTabEdge::BOTTOM)
        info.edges = DECORATION_EDGE_BOTTOM;
    else if (g_pGlobalState->tabEdge == eBeOSTabEdge::LEFT)
        info.edges = DECORATION_EDGE_LEFT;
    else
        info.edges = DECORATION_EDGE_RIGHT;
    info.priority       = PRECEDENCE ? 10005 : 5000;
    info.reserved       = g_pGlobalState->framePosition == eBeOSFramePosition::OUTSIDE;
    const auto EXTENT = sc<int>(m_hidden || !ENABLED || g_pGlobalState->framePosition == eBeOSFramePosition::INSIDE ? 0 : HEIGHT);
    if (g_pGlobalState->tabEdge == eBeOSTabEdge::TOP)
        info.desiredExtents = {{0, EXTENT}, {0, 0}};
    else if (g_pGlobalState->tabEdge == eBeOSTabEdge::BOTTOM)
        info.desiredExtents = {{0, 0}, {0, EXTENT}};
    else if (g_pGlobalState->tabEdge == eBeOSTabEdge::LEFT)
        info.desiredExtents = {{EXTENT, 0}, {0, 0}};
    else
        info.desiredExtents = {{0, 0}, {EXTENT, 0}};
    return info;
}

void CHyprBar::onPositioningReply(const SDecorationPositioningReply& reply) {
    if (reply.assignedGeometry.size() != m_bAssignedBox.size())
        m_bWindowSizeChanged = true;

    m_bAssignedBox = reply.assignedGeometry;
}

std::string CHyprBar::getDisplayName() {
    return "Hyprbar";
}

bool CHyprBar::inputIsValid() {
    if (!g_pGlobalState->config.enabled->value() || m_hidden)
        return false;

    if (g_pSeatManager->m_seatGrab && !g_pSeatManager->m_seatGrab->accepts(m_pWindow->wlSurface()->resource()))
        return false;

    const auto MOUSE    = g_pInputManager->getMouseCoordsInternal();
    auto       PMONITOR = Desktop::focusState()->monitor();

    if (!PMONITOR)
        return false;

    if (!g_pGlobalState->alwaysVisible && m_pWindow.lock() != Desktop::focusState()->window())
        return false;

    Desktop::CViewHitTester hitTester{*Desktop::viewState()};

    const auto              WINDOWATCURSOR = hitTester.windowAt(MOUSE, Desktop::View::RESERVED_EXTENTS | Desktop::View::INPUT_EXTENTS | Desktop::View::ALLOW_FLOATING);

    auto                    focusState = Desktop::focusState();
    auto                    window     = focusState->window();

    if (WINDOWATCURSOR != m_pWindow && m_pWindow != window)
        return false;

    PHLLS    foundSurface = nullptr;
    Vector2D surfaceCoords;

    // Check Top Layer
    hitTester.layerSurfaceAt(MOUSE, &PMONITOR->m_layerSurfaceLayers[ZWLR_LAYER_SHELL_V1_LAYER_TOP], &surfaceCoords, &foundSurface);
    if (foundSurface)
        return false;

    // Check Overlay Layer
    hitTester.layerSurfaceAt(MOUSE, &PMONITOR->m_layerSurfaceLayers[ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY], &surfaceCoords, &foundSurface);
    if (foundSurface)
        return false;

    return true;
}

void CHyprBar::onMouseButton(Event::SCallbackInfo& info, IPointer::SButtonEvent e) {
    if (!inputIsValid())
        return;

    if (e.state != WL_POINTER_BUTTON_STATE_PRESSED) {
        handleUpEvent(info);
        return;
    }

    handleDownEvent(info, std::nullopt);
}

void CHyprBar::onTouchDown(Event::SCallbackInfo& info, ITouch::SDownEvent e) {
    // Don't do anything if you're already grabbed a window with another finger
    if (!inputIsValid() || e.touchID != 0)
        return;

    handleDownEvent(info, e);
}

void CHyprBar::onTouchUp(Event::SCallbackInfo& info, ITouch::SUpEvent e) {
    if (!m_bDragPending || !m_bTouchEv || e.touchID != m_touchId)
        return;

    handleUpEvent(info);
}

void CHyprBar::onMouseMove(Vector2D coords) {
    // ensure proper redraws of button icons on hover when using hardware cursors
    // buttons_on_hover: the buttons only exist while the cursor is over the bar,
    // so the whole bar has to be redrawn as the cursor crosses its edge.
    if (g_pGlobalState->config.buttonsOnHover->value()) {
        const auto BOX     = tabBoxGlobal();
        const auto COORDS  = cursorRelativeToBar();
        const bool HOVERED = VECINRECT(COORDS, 0, 0, BOX.w, BOX.h);
        if (HOVERED != m_bBarHovered) {
            m_bBarHovered = HOVERED;
            damageEntire();
        }
    }

    if (!m_bDragPending || m_bTouchEv || !validMapped(m_pWindow) || m_touchId != 0)
        return;

    m_bDragPending = false;
    handleMovement();
}

void CHyprBar::onTouchMove(Event::SCallbackInfo& info, ITouch::SMotionEvent e) {
    if (!m_bDragPending || !m_bTouchEv || !validMapped(m_pWindow) || e.touchID != m_touchId)
        return;

    if (!m_bDraggingThis) {
        // Initial setup for dragging a window.
        (void)Config::Actions::floatWindow(Config::Actions::eTogglableAction::TOGGLE_ACTION_ENABLE, m_pWindow.lock());
        // Pin it so you can change workspaces while dragging a window
        (void)Config::Actions::pinWindow(Config::Actions::eTogglableAction::TOGGLE_ACTION_ENABLE, m_pWindow.lock());

        g_layoutManager->beginDragTarget(m_pWindow.lock()->layoutTarget(), MBIND_MOVE);
        m_bDraggingThis = true;
    }
}

void CHyprBar::handleDownEvent(Event::SCallbackInfo& info, std::optional<ITouch::SDownEvent> touchEvent) {
    m_bTouchEv = touchEvent.has_value();
    if (m_bTouchEv)
        m_touchId = touchEvent.value().touchID;

    const auto PWINDOW = m_pWindow.lock();

    auto       COORDS = cursorRelativeToBar();
    if (m_bTouchEv) {
        ITouch::SDownEvent e        = touchEvent.value();
        PHLMONITOR         PMONITOR = nullptr;
        for (auto& m : State::monitorState()->monitors()) {
            if (m->m_name == (!e.device->m_boundOutput.empty() ? e.device->m_boundOutput : "")) {
                PMONITOR = m;
                break;
            }
        }
        PMONITOR = PMONITOR ? PMONITOR : Desktop::focusState()->monitor();
        COORDS   = Vector2D(PMONITOR->m_position.x + e.pos.x * PMONITOR->m_size.x, PMONITOR->m_position.y + e.pos.y * PMONITOR->m_size.y) - tabBoxGlobal().pos();
    }

    const auto HEIGHT           = g_pGlobalState->config.barHeight->value();
    const auto BARBUTTONPADDING = g_pGlobalState->config.barButtonPadding->value();
    const auto BARPADDING       = g_pGlobalState->config.barPadding->value();
    const auto ON_DOUBLE_CLICK  = g_pGlobalState->config.onDoubleClick->value();

    const auto TAB_INPUT_HEIGHT = isVerticalTab() ? tabBoxGlobal().h : HEIGHT - 1;
    if (!VECINRECT(COORDS, 0, 0, tabBoxGlobal().w, TAB_INPUT_HEIGHT)) {

        if (m_bDraggingThis) {
            if (m_bTouchEv)
                (void)Config::Actions::floatWindow(Config::Actions::eTogglableAction::TOGGLE_ACTION_DISABLE);
            g_layoutManager->endDragTarget();
            LOG(Log::DEBUG, "[hyprbars] Dragging ended on {:x}", (uintptr_t)PWINDOW.get());
        }

        m_bDraggingThis = false;
        m_bDragPending  = false;
        m_bTouchEv      = false;
        return;
    }

    // don't swallow clicks meant for xdg popups (e.g. context menus) overlapping the bar
    if (PWINDOW->hasPopupAt(COORDS + tabBoxGlobal().pos()))
        return;

    if (Desktop::focusState()->window() != PWINDOW)
        Desktop::focusState()->fullWindowFocus(PWINDOW, Desktop::FOCUS_REASON_CLICK);

    if (PWINDOW->isFloating())
        Desktop::windowState()->raise(PWINDOW);

    info.cancelled   = true;
    m_bCancelledDown = true;

    if (doButtonPress(BARPADDING, BARBUTTONPADDING, COORDS))
        return;

    if (!ON_DOUBLE_CLICK.empty() &&
        std::chrono::duration_cast<std::chrono::milliseconds>(Time::steadyNow() - m_lastMouseDown).count() < 400 /* Arbitrary delay I found suitable */) {
        Config::Supplementary::executor()->spawn(ON_DOUBLE_CLICK);
        m_bDragPending = false;
    } else {
        m_lastMouseDown = Time::steadyNow();
        m_bDragPending  = true;
    }
}

void CHyprBar::handleUpEvent(Event::SCallbackInfo& info) {
    if (m_pWindow.lock() != Desktop::focusState()->window())
        return;

    if (m_bCancelledDown)
        info.cancelled = true;

    m_bCancelledDown = false;

    if (m_bDraggingThis) {
        g_layoutManager->endDragTarget();
        m_bDraggingThis = false;
        if (m_bTouchEv)
            (void)Config::Actions::floatWindow(Config::Actions::eTogglableAction::TOGGLE_ACTION_DISABLE);

        LOG(Log::DEBUG, "[hyprbars] Dragging ended on {:x}", (uintptr_t)m_pWindow.lock().get());
    }

    m_bDragPending = false;
    m_bTouchEv     = false;
    m_touchId      = 0;
}

void CHyprBar::handleMovement() {
    g_layoutManager->beginDragTarget(m_pWindow.lock()->layoutTarget(), MBIND_MOVE);
    m_bDraggingThis = true;
    LOG(Log::DEBUG, "[hyprbars] Dragging initiated on {:x}", (uintptr_t)m_pWindow.lock().get());
    return;
}

bool CHyprBar::activateButton(const size_t index) {
    if (index >= g_pGlobalState->buttons.size())
        return false;

    switch (g_pGlobalState->buttons[index].action) {
        case eBeOSButtonAction::CLOSE:
            (void)Config::Actions::closeWindow(m_pWindow.lock());
            return true;
        case eBeOSButtonAction::MINIMIZE:
            m_pWindow.lock()->backend().setMinimized(true);
            return true;
        case eBeOSButtonAction::MAXIMIZE:
            (void)Config::Actions::fullscreenWindow(Fullscreen::FSMODE_MAXIMIZED, true, m_pWindow.lock());
            return true;
        case eBeOSButtonAction::CYCLE_POSITION:
            for (auto& weakBar : g_pGlobalState->bars) {
                if (const auto bar = weakBar.lock()) {
                    g_pHyprRenderer->damageBox(bar->assignedBoxGlobal());
                    g_pHyprRenderer->damageBox(bar->tabBoxGlobal());
                    bar->damageEntire();
                }
            }

            const auto nextPosition = static_cast<uint8_t>(g_pGlobalState->tabPosition) + 1;
            setBeOSTabPosition(*g_pGlobalState, static_cast<eBeOSTabPosition>(nextPosition % 8));

            for (auto& weakBar : g_pGlobalState->bars) {
                if (const auto bar = weakBar.lock()) {
                    g_pDecorationPositioner->repositionDeco(bar.get());
                    g_pHyprRenderer->damageBox(bar->assignedBoxGlobal());
                    g_pHyprRenderer->damageBox(bar->tabBoxGlobal());
                    bar->damageEntire();
                }
            }
            return true;
    }

    return false;
}

bool CHyprBar::doButtonPress(Config::INTEGER barPadding, Config::INTEGER barButtonPadding, Vector2D COORDS) {
    const bool VERTICAL = isVerticalTab();
    const auto tabBox = tabBoxGlobal();
    const auto slots = calculateButtonSlots(tabBox.w, tabBox.h, barPadding, barButtonPadding, VERTICAL);

    for (const auto& slot : slots) {
        if (VECINRECT(COORDS, slot.box.x, slot.box.y, slot.box.x + slot.box.w, slot.box.y + slot.box.h)) {
            return activateButton(slot.index);
        }
    }
    return false;
}

void CHyprBar::renderBarTitle(const Vector2D& bufferSize, const float scale) {
    const auto COLORVAL         = g_pGlobalState->config.textColor->value();
    const auto SIZE             = g_pGlobalState->config.barTextSize->value();
    const auto WEIGHT           = g_pGlobalState->config.barTextWeight->value();
    const auto FONT             = g_pGlobalState->config.barTextFont->value();
    const auto ALIGN            = g_pGlobalState->config.barTextAlign->value();
    const auto BARPADDING       = g_pGlobalState->config.barPadding->value();
    const auto BARBUTTONPADDING = g_pGlobalState->config.barButtonPadding->value();

    float      buttonSizes = BARBUTTONPADDING;
    const auto buttonSlotSize = beOSButtonSlotSize();
    buttonSizes += visibleBeOSButtonCount() * (buttonSlotSize + BARBUTTONPADDING);

    const int  scaledSize        = std::round(SIZE * scale);
    const auto scaledButtonsSize = buttonSizes * scale;
    const auto scaledBarPadding  = BARPADDING * scale;
    const int  paddingTotal      = scaledBarPadding * 2 + scaledButtonsSize;
    const int  maxWidth          = std::clamp(sc<int>(bufferSize.x - paddingTotal), 0, INT_MAX);

    if (m_szLastTitle.empty() || maxWidth < 1) {
        m_pTextTex = nullptr;
        m_dTitleLength = 0;
        return;
    }

    const CHyprColor COLOR = m_bForcedTitleColor.value_or(configColor(COLORVAL));
    m_pTextTex             = g_pHyprRenderer->renderText(m_szLastTitle, COLOR, scaledSize, false, FONT, maxWidth, WEIGHT.m_value);
    m_dTitleLength         = m_pTextTex ? m_pTextTex->m_size.x / scale : 0;
}

void CHyprBar::renderBarButtonsText(Render::CRenderContext& ctx, CBox* barBox, const float scale, const float a) {
    if (g_pGlobalState->config.buttonsOnHover->value() && !m_bBarHovered)
        return;

    const auto BARBUTTONPADDING = g_pGlobalState->config.barButtonPadding->value();
    const auto BARPADDING       = g_pGlobalState->config.barPadding->value();

    const bool VERTICAL = isVerticalTab();
    const auto buttonSlotSize = beOSButtonSlotSize();
    const auto slots = calculateButtonSlots(barBox->width, barBox->height, BARPADDING * scale, BARBUTTONPADDING * scale, VERTICAL, scale);

    for (const auto& slot : slots) {
        auto&      button           = g_pGlobalState->buttons[slot.index];
        const auto scaledButtonSize = buttonSlotSize * scale;
        const auto& slotBox = slot.box;

        button.icon = beOSButtonIcon(slot.index);

        const auto fgcol = m_bForcedTitleColor.value_or(configColor(g_pGlobalState->config.textColor->value()));
        const bool NEEDICON = !button.icon.empty() &&
            (m_bButtonsDirty || m_bTitleColorChanged || !button.iconTex || button.iconTex->m_texID == 0 || !button.m_fIconScale.has_value() ||
             std::abs(button.m_fIconScale.value_or(0.F) - scale) > 1e-6 || !button.m_iconColor.has_value() || button.m_iconColor.value() != fgcol);
        if (NEEDICON) {
            const auto iconFontScale = slot.index == 3 ? 0.95 : 0.75;
            button.iconTex =
                g_pHyprRenderer->renderText(button.icon, fgcol, std::round(buttonSlotSize * iconFontScale * scale), false, g_pGlobalState->config.barTextFont->value(), scaledButtonSize);
            button.m_fIconScale = scale;
            button.m_iconColor = fgcol;
        }

        if (!button.iconTex || button.iconTex->m_texID == 0)
            continue;

        const auto iconX = barBox->x + slotBox.x + (scaledButtonSize - button.iconTex->m_size.x) / 2.0;
        const auto iconY = barBox->y + slotBox.y + (scaledButtonSize - button.iconTex->m_size.y) / 2.0;
        CBox       pos   = {iconX, iconY, button.iconTex->m_size.x, button.iconTex->m_size.y};
        pos.round(); // snap to whole pixels, otherwise the icon is sampled at a half-pixel offset and blurs

        // Give the glyph itself a shallow extruded look. There is no button
        // face or frame; the offset copy is part of the icon.
        CBox extrusion = pos;
        extrusion.x += std::max(1.F, scale);
        extrusion.y += std::max(1.F, scale);
        g_pHyprOpenGL->renderTexture(ctx, button.iconTex, extrusion, {.a = a * 0.42F});
        g_pHyprOpenGL->renderTexture(ctx, button.iconTex, pos, {.a = a});
    }
}

void CHyprBar::draw(Render::CRenderContext& ctx, PHLMONITOR monitor, const float& a, const Render::SWindowRenderPresentation& presentation) {
    const auto ENABLED = g_pGlobalState->config.enabled->value();

    if (m_bLastEnabledState != ENABLED) {
        m_bLastEnabledState = ENABLED;
        g_pDecorationPositioner->repositionDeco(this);
    }

    if (m_hidden || !validMapped(m_pWindow) || !ENABLED)
        return;

    const auto PWINDOW = m_pWindow.lock();

    if (!g_pGlobalState->alwaysVisible && PWINDOW != Desktop::focusState()->window())
        return;

    if (!PWINDOW->m_ruleApplicator->decorate().valueOrDefault())
        return;

    // Window movement can change the global decoration position without
    // changing the positioner's assigned geometry. Damage the last rendered
    // location before queuing the pass for the new location, otherwise a thin
    // border/tab fragment can survive behind the moved window.
    auto currentBox = assignedBoxGlobal();
    currentBox.expand(10);
    if (m_bLastRenderedBox.w > 0 && m_bLastRenderedBox.h > 0 &&
        (m_bLastRenderedBox.x != currentBox.x || m_bLastRenderedBox.y != currentBox.y || m_bLastRenderedBox.w != currentBox.w ||
         m_bLastRenderedBox.h != currentBox.h))
        g_pHyprRenderer->damageBox(m_bLastRenderedBox);

    auto data = CBarPassElement::SBarData{this, a};
    Render::IHyprRenderer::addPassElement(ctx, makeUnique<CBarPassElement>(data));
}

static void renderRoundedTab(Render::CRenderContext& ctx, const CBox& tabBarBox, const CHyprColor& color, const std::array<int, 4>& rounding, const bool shouldBlur,
                             const float alpha, const float roundingPower) {
    const bool uniformRounding = rounding[0] == rounding[1] && rounding[1] == rounding[2] && rounding[2] == rounding[3];
    // A mixed-corner tab is assembled from several rectangles. Blurring every
    // piece makes the inactive bar accumulate different blur passes and can
    // visibly flicker as focus changes. Keep the geometry deterministic there;
    // the single-pass uniform path below retains normal blur behavior.
    const bool blur = shouldBlur && uniformRounding;
    const auto renderRect = [&](const CBox& box, const int radius) {
        if (box.w < 1 || box.h < 1)
            return;
        g_pHyprOpenGL->renderRect(ctx, box, color,
                                  CHyprOpenGLImpl::SRectRenderData{.round = radius, .roundingPower = roundingPower, .blur = blur, .blurA = alpha});
    };

    const auto tl = static_cast<double>(rounding[0]);
    const auto tr = static_cast<double>(rounding[1]);
    const auto br = static_cast<double>(rounding[2]);
    const auto bl = static_cast<double>(rounding[3]);
    const auto top = std::max(tl, tr);
    const auto right = std::max(tr, br);
    const auto bottom = std::max(bl, br);
    const auto left = std::max(tl, bl);

    if (uniformRounding) {
        renderRect(tabBarBox, rounding[0]);
        g_pHyprOpenGL->scissor(ctx, tabBarBox);
        return;
    }

    renderRect({tabBarBox.x + left, tabBarBox.y, std::max(0.0, tabBarBox.w - left - right), tabBarBox.h}, 0);
    renderRect({tabBarBox.x, tabBarBox.y + top, tabBarBox.w, std::max(0.0, tabBarBox.h - top - bottom)}, 0);
    renderRect({tabBarBox.x + tl, tabBarBox.y, std::max(0.0, tabBarBox.w - tl - tr), top}, 0);
    renderRect({tabBarBox.x + bl, tabBarBox.y + tabBarBox.h - bottom, std::max(0.0, tabBarBox.w - bl - br), bottom}, 0);
    renderRect({tabBarBox.x, tabBarBox.y + tl, left, std::max(0.0, tabBarBox.h - tl - bl)}, 0);
    renderRect({tabBarBox.x + tabBarBox.w - right, tabBarBox.y + tr, right, std::max(0.0, tabBarBox.h - tr - br)}, 0);

    const std::array<CBox, 4> cornerScissors = {
        CBox{tabBarBox.x, tabBarBox.y, tl, tl},
        CBox{tabBarBox.x + tabBarBox.w - tr, tabBarBox.y, tr, tr},
        CBox{tabBarBox.x + tabBarBox.w - br, tabBarBox.y + tabBarBox.h - br, br, br},
        CBox{tabBarBox.x, tabBarBox.y + tabBarBox.h - bl, bl, bl},
    };
    for (size_t i = 0; i < cornerScissors.size(); ++i) {
        if (rounding[i] == 0)
            continue;
        g_pHyprOpenGL->scissor(ctx, cornerScissors[i]);
        renderRect(tabBarBox, rounding[i]);
    }
    g_pHyprOpenGL->scissor(ctx, tabBarBox);
}

void CHyprBar::renderBarTitleText(Render::CRenderContext& ctx, const CBox& tabBarBox, const CBox& textBox, const double tabWidth, const float scale,
                                  const bool vertical, const float a) {
    if (!m_pTextTex)
        return;

    if (!vertical) {
        const auto barPadding = g_pGlobalState->config.barPadding->value();
        const auto buttonPadding = g_pGlobalState->config.barButtonPadding->value();
        const auto alignment = g_pGlobalState->config.barTextAlign->value();
        const auto [leftButtonSpace, rightButtonSpace] = beOSButtonSideSpace(barPadding, buttonPadding, scale);
        const auto availableTitleWidth = tabWidth - leftButtonSpace - rightButtonSpace;
        const auto xOffset = alignment == "center" ? std::round(leftButtonSpace + (availableTitleWidth - m_pTextTex->m_size.x) / 2.0) : std::round(leftButtonSpace);
        const auto yOffset = std::round((textBox.h - m_pTextTex->m_size.y) / 2.0);
        const CBox titleBox = {textBox.x + xOffset, textBox.y + yOffset, m_pTextTex->m_size.x, m_pTextTex->m_size.y};

        const double titleRight = tabBarBox.x + tabWidth - rightButtonSpace;
        const CBox titleClip = {titleBox.x, tabBarBox.y, std::max(0.0, titleRight - titleBox.x), tabBarBox.h};
        if (titleBox.w <= titleClip.w + 0.5) {
            g_pHyprOpenGL->scissor(ctx, titleClip);
            g_pHyprOpenGL->renderTexture(ctx, m_pTextTex, titleBox, {.a = a});
        }
        g_pHyprOpenGL->scissor(ctx, tabBarBox);
        return;
    }

    const auto barPadding = g_pGlobalState->config.barPadding->value() * scale;
    double titleY = tabBarBox.y + barPadding;
    if (g_pGlobalState->buttons[0].enabled)
        titleY += (beOSButtonSlotSize() + g_pGlobalState->config.barButtonPadding->value()) * scale;

    const auto titleWidth = static_cast<double>(m_pTextTex->m_size.y);
    const auto titleHeight = static_cast<double>(m_pTextTex->m_size.x);
    const CBox rotatedTitle = {tabBarBox.x + (tabBarBox.w - titleWidth) / 2.0, titleY, titleWidth, titleHeight};
    g_pHyprOpenGL->scissor(ctx, tabBarBox);
    const auto oldTransform = m_pTextTex->m_transform;
    m_pTextTex->m_transform = HYPRUTILS_TRANSFORM_90;
    g_pHyprOpenGL->renderTexture(ctx, m_pTextTex, rotatedTitle, {.a = a});
    m_pTextTex->m_transform = oldTransform;
}

void CHyprBar::renderPass(Render::CRenderContext& ctx, PHLMONITOR pMonitor, const float& a) {
    const auto  PWINDOW = m_pWindow.lock();

    // A previous decoration pass must not constrain this pass. In particular,
    // a stale scissor or stencil test can make only part of the title-bar
    // frame appear after focus or position changes.
    g_pHyprOpenGL->scissor(ctx, nullptr);
    g_pHyprOpenGL->setCapStatus(GL_STENCIL_TEST, false);
    glStencilMask(-1);
    glStencilFunc(GL_ALWAYS, 1, 0xFF);

    static auto PENABLEBLURGLOBAL = CConfigValue<Config::BOOL>("decoration:blur:enabled");
    const auto  BARCOLOR          = g_pGlobalState->config.barColor->value();
    const auto  HEIGHT            = g_pGlobalState->config.barHeight->value();
    const auto  SHOWTEXT          = g_pGlobalState->showTitle;
    const auto  ENABLETITLE       = g_pGlobalState->config.barTitleEnabled->value() && SHOWTEXT;
    const auto  ENABLEBLUR        = g_pGlobalState->config.barBlur->value();

    const bool currentWindowFocus = PWINDOW == Desktop::focusState()->window();
    if (currentWindowFocus != m_bWindowHasFocus) {
        m_bWindowHasFocus    = currentWindowFocus;
        m_bButtonsDirty      = true;
        m_bTitleColorChanged = true;
    }
    const auto configuredBarColor = m_bForcedBarColor.value_or(configColor(BARCOLOR));
    const CHyprColor DEST_COLOR = frameBorderColor(currentWindowFocus).value_or(configuredBarColor);
    CHyprColor color = DEST_COLOR;

    color.a *= a;
    const bool SHOULDBLUR   = ENABLEBLUR && *PENABLEBLURGLOBAL && color.a < 1.F;

    if (HEIGHT < 1) {
        m_iLastHeight = HEIGHT;
        return;
    }

    const auto SCALED_HEIGHT = sc<int>(HEIGHT);
    if (g_pGlobalState->tabEdge == eBeOSTabEdge::TOP)
        m_seExtents = {{0, SCALED_HEIGHT}, {0, 0}};
    else if (g_pGlobalState->tabEdge == eBeOSTabEdge::BOTTOM)
        m_seExtents = {{0, 0}, {0, SCALED_HEIGHT}};
    else if (g_pGlobalState->tabEdge == eBeOSTabEdge::LEFT)
        m_seExtents = {{SCALED_HEIGHT, 0}, {0, 0}};
    else
        m_seExtents = {{0, 0}, {SCALED_HEIGHT, 0}};

    const auto DECOBOX = assignedBoxGlobal();
    m_bLastRenderedBox = DECOBOX;
    m_bLastRenderedBox.expand(10);

    const bool VERTICAL = isVerticalTab();
    const int  PRE_SCALED_TEXT_SIZE = std::round(g_pGlobalState->config.barTextSize->value() * pMonitor->m_scale);
    const auto PRE_TITLE = trimTitle(m_forcedTitle.value_or(PWINDOW->metadata().title()));
    if (!ENABLETITLE) {
        m_pTextTex = nullptr;
        m_dTitleLength = 0;
    } else if (m_szLastTitle != PRE_TITLE || m_bWindowSizeChanged || !m_pTextTex || m_pTextTex->m_texID == 0 ||
               m_bTitleColorChanged || m_iLastScaledTextSize != PRE_SCALED_TEXT_SIZE) {
        const auto oldTitleLength = m_dTitleLength;
        m_szLastTitle = PRE_TITLE;
        const auto titleMeasureWidth = VERTICAL ? BEOS_TAB_MAX_WIDTH : std::min(DECOBOX.w, BEOS_TAB_MAX_WIDTH);
        renderBarTitle(Vector2D{titleMeasureWidth, 0.0}, pMonitor->m_scale);
        m_iLastScaledTextSize = PRE_SCALED_TEXT_SIZE;
        if (VERTICAL && std::abs(oldTitleLength - m_dTitleLength) > 0.5)
            g_pDecorationPositioner->repositionDeco(this);
    }
    const auto TAB_LENGTH = VERTICAL ? verticalTabLength() : desiredTabWidth();
    const auto BARBUF = VERTICAL ? Vector2D{HEIGHT * pMonitor->m_scale, TAB_LENGTH * pMonitor->m_scale} :
                                   Vector2D{DECOBOX.w * pMonitor->m_scale, HEIGHT * pMonitor->m_scale};

    CBox       titleBarBox = {DECOBOX.x - pMonitor->m_position.x, DECOBOX.y - pMonitor->m_position.y, VERTICAL ? HEIGHT : DECOBOX.w,
                              VERTICAL ? TAB_LENGTH : HEIGHT};

    titleBarBox = applyTitleMargin(titleBarBox);
    titleBarBox.translate(PWINDOW->presentation().floatingOffset()).scale(pMonitor->m_scale).round();

    if (titleBarBox.w < 1 || titleBarBox.h < 1)
        return;

    g_pHyprOpenGL->scissor(ctx, titleBarBox);

    const auto TAB_WIDTH = VERTICAL ? titleBarBox.w : std::min(titleBarBox.w, desiredTabWidth() * pMonitor->m_scale);
    CBox tabBarBox = titleBarBox;
    if (!VERTICAL) {
        tabBarBox.w = TAB_WIDTH;
        if (g_pGlobalState->tabAtEnd)
            tabBarBox.x += titleBarBox.w - TAB_WIDTH;
    }

    const auto orientedRounding = orientedTitleRounding(*g_pGlobalState);
    std::array<int, 4> scaledTabRounding;
    for (size_t i = 0; i < scaledTabRounding.size(); ++i)
        scaledTabRounding[i] = std::min<int>(std::round(orientedRounding[i] * pMonitor->m_scale), std::min(tabBarBox.w, tabBarBox.h) / 2.0);

    renderRoundedTab(ctx, tabBarBox, color, scaledTabRounding, SHOULDBLUR, a, m_pWindow->presentation().roundingPower());

    // Render title text after the tab geometry is known.
    const int  SCALEDTEXTSIZE = std::round(g_pGlobalState->config.barTextSize->value() * pMonitor->m_scale);
    const auto TITLE = trimTitle(m_forcedTitle.value_or(PWINDOW->metadata().title()));
    if (!VERTICAL && SHOWTEXT && ENABLETITLE &&
        (m_szLastTitle != TITLE || m_bWindowSizeChanged || !m_pTextTex || m_pTextTex->m_texID == 0 || m_bTitleColorChanged || m_iLastScaledTextSize != SCALEDTEXTSIZE)) {
        m_szLastTitle = TITLE;
        // Measure against the available window width, not the current tab
        // width.  Using TAB_WIDTH here truncates a newly longer terminal
        // title to the old width, so the tab can never grow after `cd`.
        renderBarTitle(Vector2D{std::min(DECOBOX.w, BEOS_TAB_MAX_WIDTH), BARBUF.y}, pMonitor->m_scale);
        m_iLastScaledTextSize = SCALEDTEXTSIZE;
    }

    // Measure after rendering. Caching this value avoids a feedback loop:
    // the texture is constrained by the tab width, while the tab width is
    // derived from the texture.
    if (!VERTICAL) {
        const double BUTTONPADDING = g_pGlobalState->config.barButtonPadding->value();
        const double buttonWidth = BUTTONPADDING + visibleBeOSButtonCount() * (beOSButtonSlotSize() + BUTTONPADDING);

        const double titleWidth = SHOWTEXT && ENABLETITLE && m_pTextTex ? m_pTextTex->m_size.x / pMonitor->m_scale : 0.0;
        const double measuredWidth = std::clamp(
            g_pGlobalState->config.barPadding->value() * 2.0 + titleWidth + buttonWidth, 1.0, BEOS_TAB_MAX_WIDTH);
        if (std::abs(measuredWidth - m_dTabWidth) > 0.5) {
            m_dTabWidth = measuredWidth;
            g_pDecorationPositioner->repositionDeco(this);
        }
    }

    const auto contentHeight = std::min(tabBarBox.h, BARBUF.y);
    CBox textBox = {tabBarBox.x, tabBarBox.y + (tabBarBox.h - contentHeight) / 2.0, TAB_WIDTH, contentHeight};
    if (SHOWTEXT && ENABLETITLE)
        renderBarTitleText(ctx, tabBarBox, textBox, TAB_WIDTH, pMonitor->m_scale, VERTICAL, a);

    g_pHyprOpenGL->scissor(ctx, nullptr);

    renderBarButtonsText(ctx, &textBox, pMonitor->m_scale, a);
    m_bButtonsDirty = false;

    m_bWindowSizeChanged = false;
    m_bTitleColorChanged = false;

    // dynamic updates change the extents
    if (m_iLastHeight != HEIGHT) {
        PWINDOW->layoutTarget()->recalc();
        m_iLastHeight = HEIGHT;
    }
}

eDecorationType CHyprBar::getDecorationType() {
    return DECORATION_CUSTOM;
}

void CHyprBar::updateWindow(PHLWINDOW pWindow) {
    if (pWindow) {
        const auto title = trimTitle(m_forcedTitle.value_or(pWindow->metadata().title()));
        if (title != m_szLastTitle) {
            m_pTextTex           = nullptr;
            m_bWindowSizeChanged = true;
            m_bButtonsDirty      = true;
        }
    }

    damageEntire();
}

void CHyprBar::onTitleChanged() {
    // The title event can arrive before the new xdg_toplevel title is visible
    // through metadata(). Read it during the next render pass instead.
    m_pTextTex           = nullptr;
    m_bWindowSizeChanged = true;
    m_bButtonsDirty      = true;
    damageEntire();
}

void CHyprBar::onWindowFocus() {
    const auto window = m_pWindow.lock();
    const bool focused = window && window == Desktop::focusState()->window();
    if (focused == m_bWindowHasFocus)
        return;

    m_bWindowHasFocus    = focused;
    m_bButtonsDirty      = true;
    m_bTitleColorChanged = true;
    damageEntire();
}

void CHyprBar::onConfigReloaded() {
    m_bButtonsDirty      = true;
    m_bTitleColorChanged = true;
    m_pTextTex           = nullptr;
    m_dTabWidth          = BEOS_TAB_WIDTH;

    g_pDecorationPositioner->repositionDeco(this);
    damageEntire();
}

void CHyprBar::damageEntire() {
    // A moving window can leave the old decoration pixels outside the new
    // assigned box. Damage both locations so borders/tab edges cannot remain
    // as trails after a drag.
    if (m_bLastRenderedBox.w > 0 && m_bLastRenderedBox.h > 0)
        g_pHyprRenderer->damageBox(m_bLastRenderedBox);
    auto currentBox = assignedBoxGlobal();
    currentBox.expand(10);
    g_pHyprRenderer->damageBox(currentBox);
}

Vector2D CHyprBar::cursorRelativeToBar() {
    return g_pInputManager->getMouseCoordsInternal() - tabBoxGlobal().pos();
}

eDecorationLayer CHyprBar::getDecorationLayer() {
    // Keep the title bar above the window border. When the top bar was placed
    // underneath the border, the previous active-border color could remain as
    // a yellow line after the window lost focus.
    return DECORATION_LAYER_OVER;
}

uint64_t CHyprBar::getDecorationFlags() {
    return DECORATION_ALLOWS_MOUSE_INPUT | (g_pGlobalState->config.barPartOfWindow->value() ? DECORATION_PART_OF_MAIN_WINDOW : 0);
}

CBox CHyprBar::assignedBoxGlobal() {
    if (!validMapped(m_pWindow))
        return {};

    CBox box = m_bAssignedBox;
    uint32_t edge = DECORATION_EDGE_TOP;
    if (g_pGlobalState->tabEdge == eBeOSTabEdge::BOTTOM)
        edge = DECORATION_EDGE_BOTTOM;
    else if (g_pGlobalState->tabEdge == eBeOSTabEdge::LEFT)
        edge = DECORATION_EDGE_LEFT;
    else if (g_pGlobalState->tabEdge == eBeOSTabEdge::RIGHT)
        edge = DECORATION_EDGE_RIGHT;
    box.translate(g_pDecorationPositioner->getEdgeDefinedPoint(edge, m_pWindow.lock()));

    const auto PWORKSPACE      = m_pWindow->m_workspace;
    const auto WORKSPACEOFFSET = PWORKSPACE && !(m_pWindow->m_state & Desktop::View::WINDOW_STATE_PINNED) ? PWORKSPACE->m_renderOffset->value() : Vector2D();

    box = box.translate(WORKSPACEOFFSET);

    if (isVerticalTab()) {
        const auto WINDOWPOS = m_pWindow->position(Desktop::View::IGeometric::GEOMETRIC_CURRENT) + WORKSPACEOFFSET;
        const auto WINDOWSIZE = m_pWindow->size(Desktop::View::IGeometric::GEOMETRIC_CURRENT);
        const auto BORDER = m_pWindow->presentation().borderSize();
        const auto OUTER_X = WINDOWPOS.x - BORDER;
        const auto OUTER_Y = WINDOWPOS.y - BORDER;
        const auto OUTER_W = WINDOWSIZE.x + BORDER * 2.0;
        const auto PMONITOR = m_pWindow->m_monitor.lock();
        const auto SCALE = PMONITOR ? PMONITOR->m_scale : 1.0;
        const auto TABHEIGHT = verticalTabLength();
        box.w = g_pGlobalState->config.barHeight->value();
        box.h = TABHEIGHT;
        // The side tab sits outside the frame, so its top aligns with the
        // frame's outer edge rather than the client geometry edge.
        box.y = std::ceil(OUTER_Y * SCALE) / SCALE;
        if (g_pGlobalState->tabAtEnd)
            box.y = std::ceil((OUTER_Y + WINDOWSIZE.y + BORDER * 2.0 - TABHEIGHT) * SCALE) / SCALE;
        if (g_pGlobalState->framePosition == eBeOSFramePosition::INSIDE)
            box.x = g_pGlobalState->tabEdge == eBeOSTabEdge::LEFT ? OUTER_X : OUTER_X + OUTER_W - box.w;
        else
            box.x = g_pGlobalState->tabEdge == eBeOSTabEdge::LEFT ? OUTER_X - box.w : OUTER_X + OUTER_W;
    } else {
        const auto WINDOWPOS = m_pWindow->position(Desktop::View::IGeometric::GEOMETRIC_CURRENT) + WORKSPACEOFFSET;
        const auto WINDOWSIZE = m_pWindow->size(Desktop::View::IGeometric::GEOMETRIC_CURRENT);
        const auto BORDER = m_pWindow->presentation().borderSize();
        const auto OUTER_Y = WINDOWPOS.y - BORDER;
        const auto OUTER_H = WINDOWSIZE.y + BORDER * 2.0;
        box.x = WINDOWPOS.x - BORDER;
        box.w = WINDOWSIZE.x + BORDER * 2.0;
        if (g_pGlobalState->framePosition == eBeOSFramePosition::INSIDE)
            box.y = g_pGlobalState->tabEdge == eBeOSTabEdge::TOP ? OUTER_Y : OUTER_Y + OUTER_H - box.h;
        else
            box.y = g_pGlobalState->tabEdge == eBeOSTabEdge::TOP ? OUTER_Y - box.h : OUTER_Y + OUTER_H;
    }

    return box;
}

CBox CHyprBar::tabBoxGlobal() {
    auto box = assignedBoxGlobal();
    box = applyTitleMargin(box);
    if (isVerticalTab()) {
        box.w = std::min(box.w, static_cast<double>(g_pGlobalState->config.barHeight->value()));
        box.h = std::min(box.h, verticalTabLength());
    } else {
        box.w = std::min(box.w, desiredTabWidth());
        if (g_pGlobalState->tabAtEnd) {
            const auto margin = orientedTitleMargin(*g_pGlobalState);
            box.x += assignedBoxGlobal().w - margin[3] - margin[1] - box.w;
        }
    }
    return box;
}

double CHyprBar::desiredTabWidth() {
    return std::clamp(m_dTabWidth, 1.0, BEOS_TAB_MAX_WIDTH);
}

PHLWINDOW CHyprBar::getOwner() {
    return m_pWindow.lock();
}

void CHyprBar::setTitle(std::optional<std::string> title) {
    m_forcedTitle = std::move(title);
    m_pTextTex           = nullptr;
    m_bWindowSizeChanged = true;
    damageEntire();
}

void CHyprBar::updateRules() {
    const auto PWINDOW              = m_pWindow.lock();
    auto       prevHidden           = m_hidden;
    auto       prevForcedTitleColor = m_bForcedTitleColor;

    m_bForcedBarColor   = std::nullopt;
    m_bForcedTitleColor = std::nullopt;
    m_hidden            = false;

    if (PWINDOW->m_ruleApplicator->m_otherProps.props.contains(g_pGlobalState->nobarRuleIdx))
        m_hidden = truthy(PWINDOW->m_ruleApplicator->m_otherProps.props.at(g_pGlobalState->nobarRuleIdx)->effect);
    if (PWINDOW->m_ruleApplicator->m_otherProps.props.contains(g_pGlobalState->barColorRuleIdx))
        m_bForcedBarColor = CHyprColor(Config::ParserUtils::parseColor(PWINDOW->m_ruleApplicator->m_otherProps.props.at(g_pGlobalState->barColorRuleIdx)->effect).value_or(0));
    if (PWINDOW->m_ruleApplicator->m_otherProps.props.contains(g_pGlobalState->titleColorRuleIdx))
        m_bForcedTitleColor = CHyprColor(Config::ParserUtils::parseColor(PWINDOW->m_ruleApplicator->m_otherProps.props.at(g_pGlobalState->titleColorRuleIdx)->effect).value_or(0));

    if (prevHidden != m_hidden)
        g_pDecorationPositioner->repositionDeco(this);
    if (prevForcedTitleColor != m_bForcedTitleColor)
        m_bTitleColorChanged = true;
}

