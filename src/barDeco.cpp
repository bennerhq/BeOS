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

#include <climits>
#include <algorithm>

using namespace Render::GL;

// BeOS-style title tabs are deliberately short and anchored at the window's
// upper-left edge. The decoration still reserves the full bar height, but its
// visible and interactive width is limited here.
static constexpr double BEOS_TAB_WIDTH = 360.0;
static constexpr double BEOS_TAB_MAX_WIDTH = 480.0;

static bool isBeOSButton(const size_t index) {
    if (index == 0)
        return g_pGlobalState->showCloseButton;
    if (index == 1)
        return g_pGlobalState->showMinimizeButton;
    if (index == 2)
        return g_pGlobalState->showZoomButton;
    if (index == 3)
        return g_pGlobalState->showMoveButton;
    return false;
}

static float beOSButtonSlotSize() {
    float slotSize = 0.F;
    for (size_t i = 0; i < g_pGlobalState->buttons.size(); ++i) {
        if (isBeOSButton(i))
            slotSize = std::max(slotSize, g_pGlobalState->buttons[i].size);
    }
    return slotSize;
}

static const std::string& beOSButtonIcon(const size_t index) {
    if (index == 0)
        return g_pGlobalState->closeIcon;
    if (index == 1)
        return g_pGlobalState->minimizeIcon;
    if (index == 2)
        return g_pGlobalState->zoomIcon;
    return g_pGlobalState->moveIcon;
}

static bool isVerticalTab() {
    return g_pGlobalState->tabEdge == eBeOSTabEdge::LEFT || g_pGlobalState->tabEdge == eBeOSTabEdge::RIGHT;
}

static CBox applyTitlePadding(CBox box) {
    const auto padding = orientedTitlePadding(*g_pGlobalState);
    const auto top = static_cast<double>(padding[0]);
    const auto right = static_cast<double>(padding[1]);
    const auto bottom = static_cast<double>(padding[2]);
    const auto left = static_cast<double>(padding[3]);

    box.x += left;
    box.y += top;
    box.w = std::max(0.0, box.w - left - right);
    box.h = std::max(0.0, box.h - top - bottom);
    return box;
}

double CHyprBar::verticalTabLength() const {
    const double padding = g_pGlobalState->config.barPadding->value();
    const double buttonPadding = g_pGlobalState->config.barButtonPadding->value();
    const double buttonSlotSize = beOSButtonSlotSize();
    double length = padding * 2.0 + buttonPadding;
    for (size_t i = 0; i < g_pGlobalState->buttons.size(); ++i) {
        if (isBeOSButton(i))
            length += buttonSlotSize + buttonPadding;
    }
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

    const auto& value = active ? ACTIVE_BORDER : INACTIVE_BORDER;
    if (!value.good())
        return std::nullopt;

    const auto gradient = dynamic_cast<const Config::CGradientValueData*>(value.ptr());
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

    Animation::mgr()->createAnimation(configColor(g_pGlobalState->config.barColor->value()), m_cRealBarColor, Config::animationTree()->getAnimationPropertyConfig("border"),
                                      pWindow, AVARDAMAGE_NONE);
    m_cRealBarColor->setUpdateCallback([&](auto) { damageEntire(); });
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

    if (doButtonPress(BARPADDING, BARBUTTONPADDING, HEIGHT, COORDS))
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

bool CHyprBar::doButtonPress(Config::INTEGER barPadding, Config::INTEGER barButtonPadding, Config::INTEGER barHeight, Vector2D COORDS) {
    const bool VERTICAL = isVerticalTab();
    const auto BARBUF = VERTICAL ? Vector2D{sc<double>(barHeight), tabBoxGlobal().h} : Vector2D{tabBoxGlobal().w, sc<double>(barHeight)};
    float leftOffset = barPadding;
    float rightOffset = barPadding;
    const auto buttonSlotSize = beOSButtonSlotSize();

    for (size_t i = 0; i < g_pGlobalState->buttons.size(); ++i) {
        if (!isBeOSButton(i))
            continue;

        const bool left = VERTICAL ? true : beOSButtonOnLeft(*g_pGlobalState, i);
        Vector2D currentPos = VERTICAL ? Vector2D{(BARBUF.x - buttonSlotSize) / 2.0, left ? leftOffset : BARBUF.y - barButtonPadding - buttonSlotSize - rightOffset} :
                                        Vector2D{left ? leftOffset : BARBUF.x - barButtonPadding - buttonSlotSize - rightOffset, (BARBUF.y - buttonSlotSize) / 2.0};
        currentPos = currentPos.floor();

        if (VECINRECT(COORDS, currentPos.x, currentPos.y, currentPos.x + buttonSlotSize + barButtonPadding, currentPos.y + buttonSlotSize)) {
            if (i == 0)
                (void)Config::Actions::closeWindow(m_pWindow.lock());
            else if (i == 1)
                m_pWindow.lock()->backend().setMinimized(true);
            else if (i == 2)
                (void)Config::Actions::fullscreenWindow(Fullscreen::FSMODE_MAXIMIZED, true, m_pWindow.lock());
            else if (i == 3) {
                // Damage old positions before changing the shared edge.
                for (auto& weakBar : g_pGlobalState->bars) {
                    if (const auto bar = weakBar.lock())
                        bar->damageEntire();
                }

                const auto nextPosition = static_cast<uint8_t>(g_pGlobalState->tabPosition) + 1;
                setBeOSTabPosition(*g_pGlobalState, static_cast<eBeOSTabPosition>(nextPosition % 8));

                for (auto& weakBar : g_pGlobalState->bars) {
                    if (const auto bar = weakBar.lock()) {
                        g_pDecorationPositioner->repositionDeco(bar.get());
                        bar->damageEntire();
                    }
                }
            }
            return true;
        }

        if (left)
            leftOffset += barButtonPadding + buttonSlotSize;
        else
            rightOffset += barButtonPadding + buttonSlotSize;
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
    for (size_t i = 0; i < g_pGlobalState->buttons.size(); ++i) {
        if (!isBeOSButton(i))
            continue;
        buttonSizes += buttonSlotSize + BARBUTTONPADDING;
    }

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

    float leftOffset = BARPADDING * scale;
    float rightOffset = BARPADDING * scale;
    const bool VERTICAL = isVerticalTab();
    const auto buttonSlotSize = beOSButtonSlotSize();

    for (size_t i = 0; i < g_pGlobalState->buttons.size(); ++i) {
        if (!isBeOSButton(i))
            continue;
        auto&      button           = g_pGlobalState->buttons[i];
        const auto scaledButtonSize = buttonSlotSize * scale;
        const auto scaledButtonsPad = BARBUTTONPADDING * scale;
        const bool left = VERTICAL ? true : beOSButtonOnLeft(*g_pGlobalState, i);

        button.icon = beOSButtonIcon(i);

        const auto fgcol = m_bForcedTitleColor.value_or(configColor(g_pGlobalState->config.textColor->value()));
        const bool NEEDICON = !button.icon.empty() &&
            (m_bButtonsDirty || m_bTitleColorChanged || !button.iconTex || button.iconTex->m_texID == 0 || !button.m_fIconScale.has_value() ||
             std::abs(button.m_fIconScale.value_or(0.F) - scale) > 1e-6 || !button.m_iconColor.has_value() || button.m_iconColor.value() != fgcol);
        if (NEEDICON) {
            const auto iconFontScale = i == 3 ? 0.95 : 0.75;
            button.iconTex =
                g_pHyprRenderer->renderText(button.icon, fgcol, std::round(buttonSlotSize * iconFontScale * scale), false, g_pGlobalState->config.barTextFont->value(), scaledButtonSize);
            button.m_fIconScale = scale;
            button.m_iconColor = fgcol;
        }

        if (!button.iconTex || button.iconTex->m_texID == 0)
            continue;

        const auto iconX = VERTICAL ? barBox->x + (barBox->width - button.iconTex->m_size.x) / 2.0 :
                                     (left ? barBox->x + leftOffset + (scaledButtonSize - button.iconTex->m_size.x) / 2.0 :
                                            barBox->x + barBox->width - rightOffset - scaledButtonSize + (scaledButtonSize - button.iconTex->m_size.x) / 2.0);
        const auto iconY = VERTICAL ? (left ? barBox->y + leftOffset + (scaledButtonSize - button.iconTex->m_size.y) / 2.0 :
                                             barBox->y + barBox->height - rightOffset - scaledButtonSize + (scaledButtonSize - button.iconTex->m_size.y) / 2.0) :
                                     barBox->y + barBox->height / 2.0 - button.iconTex->m_size.y / 2.0;
        CBox       pos   = {iconX, iconY, button.iconTex->m_size.x, button.iconTex->m_size.y};
        pos.round(); // snap to whole pixels, otherwise the icon is sampled at a half-pixel offset and blurs

        // Give the glyph itself a shallow extruded look. There is no button
        // face or frame; the offset copy is part of the icon.
        CBox extrusion = pos;
        extrusion.x += std::max(1.F, scale);
        extrusion.y += std::max(1.F, scale);
        g_pHyprOpenGL->renderTexture(ctx, button.iconTex, extrusion, {.a = a * 0.42F});
        g_pHyprOpenGL->renderTexture(ctx, button.iconTex, pos, {.a = a});
        if (left)
            leftOffset += scaledButtonsPad + scaledButtonSize;
        else
            rightOffset += scaledButtonsPad + scaledButtonSize;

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

    if (!PWINDOW->m_ruleApplicator->decorate().valueOrDefault())
        return;

    auto data = CBarPassElement::SBarData{this, a};
    Render::IHyprRenderer::addPassElement(ctx, makeUnique<CBarPassElement>(data));
}

void CHyprBar::renderPass(Render::CRenderContext& ctx, PHLMONITOR pMonitor, const float& a) {
    const auto  PWINDOW = m_pWindow.lock();

    static auto PENABLEBLURGLOBAL = CConfigValue<Config::BOOL>("decoration:blur:enabled");
    const auto  BARCOLOR          = g_pGlobalState->config.barColor->value();
    const auto  HEIGHT            = g_pGlobalState->config.barHeight->value();
    const auto  PRECEDENCE        = g_pGlobalState->config.barPrecedenceOverBorder->value();
    const auto  SHOWTEXT          = g_pGlobalState->showTitle;
    const auto  ENABLETITLE       = g_pGlobalState->config.barTitleEnabled->value() && SHOWTEXT;
    const auto  ENABLEBLUR        = g_pGlobalState->config.barBlur->value();

    const bool currentWindowFocus = PWINDOW == Desktop::focusState()->window();
    if (currentWindowFocus != m_bWindowHasFocus) {
        m_bWindowHasFocus = currentWindowFocus;
        // The title text color can change with focus even when the button
        // background is transparent. Rebuild the glyph texture as well.
        m_bButtonsDirty = true;
    }

    const CHyprColor DEST_COLOR = frameBorderColor(currentWindowFocus).value_or(m_bForcedBarColor.value_or(configColor(BARCOLOR)));
    if (DEST_COLOR != m_cRealBarColor->goal())
        *m_cRealBarColor = DEST_COLOR;

    CHyprColor color = m_cRealBarColor->value();

    color.a *= a;
    const bool SHOULDBLUR   = ENABLEBLUR && *PENABLEBLURGLOBAL && color.a < 1.F;

    if (HEIGHT < 1) {
        m_iLastHeight = HEIGHT;
        return;
    }

    const auto PWORKSPACE      = PWINDOW->m_workspace;
    const auto WORKSPACEOFFSET = PWORKSPACE && !(PWINDOW->m_state & Desktop::View::WINDOW_STATE_PINNED) ? PWORKSPACE->m_renderOffset->value() : Vector2D();

    const auto WINDOW_ROUNDING = PWINDOW->presentation().rounding() + (PRECEDENCE ? 0 : PWINDOW->presentation().borderSize());
    const auto scaledWindowRounding = WINDOW_ROUNDING > 0 ? WINDOW_ROUNDING * pMonitor->m_scale - 2 : 0;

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

    titleBarBox = applyTitlePadding(titleBarBox);
    titleBarBox.translate(PWINDOW->presentation().floatingOffset()).scale(pMonitor->m_scale).round();

    if (titleBarBox.w < 1 || titleBarBox.h < 1)
        return;

    g_pHyprOpenGL->scissor(ctx, titleBarBox);

    if (WINDOW_ROUNDING && g_pGlobalState->framePosition == eBeOSFramePosition::OUTSIDE) {
        // the +1 is a shit garbage temp fix until renderRect supports an alpha matte
        CBox windowBox = {PWINDOW->position(Desktop::View::IGeometric::GEOMETRIC_CURRENT).x + PWINDOW->presentation().floatingOffset().x - pMonitor->m_position.x + 1,
                          PWINDOW->position(Desktop::View::IGeometric::GEOMETRIC_CURRENT).y + PWINDOW->presentation().floatingOffset().y - pMonitor->m_position.y + 1,
                          PWINDOW->size(Desktop::View::IGeometric::GEOMETRIC_CURRENT).x - 2, PWINDOW->size(Desktop::View::IGeometric::GEOMETRIC_CURRENT).y - 2};

        if (windowBox.w < 1 || windowBox.h < 1)
            return;

        glClearStencil(0);
        glClear(GL_STENCIL_BUFFER_BIT);

        g_pHyprOpenGL->setCapStatus(GL_STENCIL_TEST, true);

        glStencilFunc(GL_ALWAYS, 1, -1);
        glStencilOp(GL_KEEP, GL_KEEP, GL_REPLACE);

        glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);

        windowBox.translate(WORKSPACEOFFSET).scale(pMonitor->m_scale).round();
        g_pHyprOpenGL->renderRect(ctx, windowBox, CHyprColor(0, 0, 0, 0),
                                  CHyprOpenGLImpl::SRectRenderData{.round = sc<int>(scaledWindowRounding), .roundingPower = m_pWindow->presentation().roundingPower()});
        glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);

        glStencilFunc(GL_NOTEQUAL, 1, -1);
        glStencilOp(GL_KEEP, GL_KEEP, GL_REPLACE);
    }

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

    const auto renderTabRect = [&](const CBox& box, const int rounding) {
        if (box.w < 1 || box.h < 1)
            return;
        g_pHyprOpenGL->renderRect(ctx, box, color,
                                  CHyprOpenGLImpl::SRectRenderData{.round = rounding, .roundingPower = m_pWindow->presentation().roundingPower(), .blur = SHOULDBLUR, .blurA = a});
    };

    const auto tl = static_cast<double>(scaledTabRounding[0]);
    const auto tr = static_cast<double>(scaledTabRounding[1]);
    const auto br = static_cast<double>(scaledTabRounding[2]);
    const auto bl = static_cast<double>(scaledTabRounding[3]);
    const auto top = std::max(tl, tr);
    const auto right = std::max(tr, br);
    const auto bottom = std::max(bl, br);
    const auto left = std::max(tl, bl);

    renderTabRect({tabBarBox.x + left, tabBarBox.y, std::max(0.0, tabBarBox.w - left - right), tabBarBox.h}, 0);
    renderTabRect({tabBarBox.x, tabBarBox.y + top, tabBarBox.w, std::max(0.0, tabBarBox.h - top - bottom)}, 0);
    renderTabRect({tabBarBox.x + tl, tabBarBox.y, std::max(0.0, tabBarBox.w - tl - tr), top}, 0);
    renderTabRect({tabBarBox.x + bl, tabBarBox.y + tabBarBox.h - bottom, std::max(0.0, tabBarBox.w - bl - br), bottom}, 0);
    renderTabRect({tabBarBox.x, tabBarBox.y + tl, left, std::max(0.0, tabBarBox.h - tl - bl)}, 0);
    renderTabRect({tabBarBox.x + tabBarBox.w - right, tabBarBox.y + tr, right, std::max(0.0, tabBarBox.h - tr - br)}, 0);

    const std::array<CBox, 4> cornerScissors = {
        CBox{tabBarBox.x, tabBarBox.y, tl, tl},
        CBox{tabBarBox.x + tabBarBox.w - tr, tabBarBox.y, tr, tr},
        CBox{tabBarBox.x + tabBarBox.w - br, tabBarBox.y + tabBarBox.h - br, br, br},
        CBox{tabBarBox.x, tabBarBox.y + tabBarBox.h - bl, bl, bl},
    };
    for (size_t i = 0; i < cornerScissors.size(); ++i) {
        if (scaledTabRounding[i] == 0)
            continue;
        g_pHyprOpenGL->scissor(ctx, cornerScissors[i]);
        renderTabRect(tabBarBox, scaledTabRounding[i]);
    }
    g_pHyprOpenGL->scissor(ctx, tabBarBox);

    // render title
    const int  SCALEDTEXTSIZE = std::round(g_pGlobalState->config.barTextSize->value() * pMonitor->m_scale);
    const auto TITLE          = trimTitle(m_forcedTitle.value_or(PWINDOW->metadata().title()));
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
        double buttonWidth = BUTTONPADDING;
        const auto buttonSlotSize = beOSButtonSlotSize();
        for (size_t i = 0; i < g_pGlobalState->buttons.size(); ++i) {
            if (isBeOSButton(i))
                buttonWidth += buttonSlotSize + BUTTONPADDING;
        }

        const double titleWidth = SHOWTEXT && ENABLETITLE && m_pTextTex ? m_pTextTex->m_size.x / pMonitor->m_scale : 0.0;
        const double measuredWidth = std::clamp(
            g_pGlobalState->config.barPadding->value() * 2.0 + titleWidth + buttonWidth, 1.0, BEOS_TAB_MAX_WIDTH);
        if (std::abs(measuredWidth - m_dTabWidth) > 0.5) {
            m_dTabWidth = measuredWidth;
            g_pDecorationPositioner->repositionDeco(this);
        }
    }

    if (WINDOW_ROUNDING && g_pGlobalState->framePosition == eBeOSFramePosition::OUTSIDE) {
        // cleanup stencil
        glClearStencil(0);
        glClear(GL_STENCIL_BUFFER_BIT);
        g_pHyprOpenGL->setCapStatus(GL_STENCIL_TEST, false);
        glStencilMask(-1);
        glStencilFunc(GL_ALWAYS, 1, 0xFF);
    }

    const auto contentHeight = std::min(tabBarBox.h, BARBUF.y);
    CBox textBox = {tabBarBox.x, tabBarBox.y + (tabBarBox.h - contentHeight) / 2.0, TAB_WIDTH, contentHeight};
    if (!VERTICAL && SHOWTEXT && ENABLETITLE && m_pTextTex) {
        const auto BARPADDING       = g_pGlobalState->config.barPadding->value();
        const auto BARBUTTONPADDING = g_pGlobalState->config.barButtonPadding->value();
        const auto ALIGN            = g_pGlobalState->config.barTextAlign->value();

        const auto scaledBarPadding  = BARPADDING * pMonitor->m_scale;
        double leftButtonSpace       = scaledBarPadding;
        double rightButtonSpace      = scaledBarPadding;
        const auto buttonSlotSize = beOSButtonSlotSize();
        for (size_t i = 0; i < g_pGlobalState->buttons.size(); ++i) {
            if (!isBeOSButton(i))
                continue;
            const auto buttonSpace = (buttonSlotSize + BARBUTTONPADDING) * pMonitor->m_scale;
            if (beOSButtonOnLeft(*g_pGlobalState, i))
                leftButtonSpace += buttonSpace;
            else
                rightButtonSpace += buttonSpace;
        }
        const auto availableTitleWidth = TAB_WIDTH - leftButtonSpace - rightButtonSpace;
        const auto xOffset              = ALIGN == "center" ? std::round(leftButtonSpace + (availableTitleWidth - m_pTextTex->m_size.x) / 2.0) :
                                                               std::round(leftButtonSpace);
        const auto yOffset           = std::round((textBox.h - m_pTextTex->m_size.y) / 2.0);
        CBox       titleBox          = {textBox.x + xOffset, textBox.y + yOffset, m_pTextTex->m_size.x, m_pTextTex->m_size.y};

        // The title texture is measured at the maximum possible width so a
        // terminal title can make the tab grow. Clip its actual draw area to
        // the space between the left and right controls so that the first
        // frame of a resize can never paint text underneath an icon.
        const double titleRight = tabBarBox.x + TAB_WIDTH - rightButtonSpace;
        CBox titleClip = {titleBox.x, tabBarBox.y, std::max(0.0, titleRight - titleBox.x), tabBarBox.h};
        // During the frame in which a title causes the tab to grow, the
        // decoration can still have its old geometry. Do not draw a texture
        // that cannot fit in the reserved title slot; the next repositioned
        // frame will draw it at its native, unchanged size.
        if (titleBox.w <= titleClip.w + 0.5) {
            g_pHyprOpenGL->scissor(ctx, titleClip);
            g_pHyprOpenGL->renderTexture(ctx, m_pTextTex, titleBox, {.a = a});
        }
        g_pHyprOpenGL->scissor(ctx, tabBarBox);
    }

    if (VERTICAL && ENABLETITLE && m_pTextTex) {
        const auto BARPADDING = g_pGlobalState->config.barPadding->value() * pMonitor->m_scale;
        double titleY = tabBarBox.y + BARPADDING;
        if (g_pGlobalState->showCloseButton && !g_pGlobalState->buttons.empty())
            titleY += (beOSButtonSlotSize() + g_pGlobalState->config.barButtonPadding->value()) * pMonitor->m_scale;

        const auto titleWidth = static_cast<double>(m_pTextTex->m_size.y);
        const auto titleHeight = static_cast<double>(m_pTextTex->m_size.x);
        CBox rotatedTitle = {tabBarBox.x + (tabBarBox.w - titleWidth) / 2.0, titleY, titleWidth, titleHeight};
        g_pHyprOpenGL->scissor(ctx, tabBarBox);
        const auto oldTransform = m_pTextTex->m_transform;
        m_pTextTex->m_transform = HYPRUTILS_TRANSFORM_90;
        g_pHyprOpenGL->renderTexture(ctx, m_pTextTex, rotatedTitle, {.a = a});
        m_pTextTex->m_transform = oldTransform;
    }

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

void CHyprBar::onConfigReloaded() {
    m_bButtonsDirty      = true;
    m_bTitleColorChanged = true;
    m_pTextTex           = nullptr;
    m_dTabWidth          = BEOS_TAB_WIDTH;

    g_pDecorationPositioner->repositionDeco(this);
    damageEntire();
}

void CHyprBar::damageEntire() {
    g_pHyprRenderer->damageBox(assignedBoxGlobal());
}

Vector2D CHyprBar::cursorRelativeToBar() {
    return g_pInputManager->getMouseCoordsInternal() - tabBoxGlobal().pos();
}

eDecorationLayer CHyprBar::getDecorationLayer() {
    return g_pGlobalState->framePosition == eBeOSFramePosition::OUTSIDE && g_pGlobalState->tabEdge == eBeOSTabEdge::TOP ? DECORATION_LAYER_UNDER : DECORATION_LAYER_OVER;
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
    box = applyTitlePadding(box);
    if (isVerticalTab()) {
        box.w = std::min(box.w, static_cast<double>(g_pGlobalState->config.barHeight->value()));
        box.h = std::min(box.h, verticalTabLength());
    } else {
        box.w = std::min(box.w, desiredTabWidth());
        if (g_pGlobalState->tabAtEnd) {
            const auto padding = orientedTitlePadding(*g_pGlobalState);
            box.x += assignedBoxGlobal().w - padding[3] - padding[1] - box.w;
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

