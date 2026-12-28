#include "HyprlandConfigCompat.hpp"
#define HyprlandAPI CompatHyprlandAPI
#include "OverviewInternal.hpp"
#include "OverviewCapture.hpp"
#include "HyprexpoLogic.hpp"
#include "OverviewPassElement.hpp"
#include "WindowIcons.hpp"
#define private   public
#define protected public
#include <hyprland/src/Compositor.hpp>
#include <hyprland/src/config/ConfigValue.hpp>
#include <hyprland/src/config/shared/actions/ConfigActions.hpp>
#include <hyprland/src/desktop/state/FocusState.hpp>
#include <hyprland/src/desktop/state/GlobalWindowController.hpp>
#include <hyprland/src/config/shared/complex/ComplexDataTypes.hpp>
#include <hyprland/src/animation/WorkspaceAnimationController.hpp>
#include <hyprland/src/render/OpenGL.hpp>
#include <hyprland/src/render/Renderer.hpp>
#include <hyprland/src/helpers/time/Time.hpp>
#include <hyprland/src/state/WorkspaceState.hpp>
#include <hyprland/src/state/MonitorState.hpp>
#include <hyprland/src/managers/eventLoop/EventLoopManager.hpp>
#include <hyprland/src/managers/fullscreen/FullscreenController.hpp>
#include <hyprland/src/managers/input/InputManager.hpp>
#include <hyprland/src/desktop/view/WLSurface.hpp>
#undef private
#undef protected
#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

// Removing the overview override replays the last client cursor. A fullscreen
// game can leave a custom surface behind, even on an empty destination.
// Reset the cache synchronously, before the new client sends its cursor.
static void resetDepartedFullscreenCursor() {
    auto& cursor = g_pInputManager->m_cursorSurfaceInfo;
    cursor.wlSurface->unassign();
    cursor.vHotspot = {};
    cursor.hidden = false;
    cursor.name = "left_ptr";
    if (g_pInputManager->cursorImageUnlocked())
        g_pHyprRenderer->setCursorFromName(cursor.name, true);
}

void COverview::redrawID(int id, bool forcelowres) {
    const auto MON = pMonitor.lock();
    if (!MON || (gridScroll && !isTileValid(id)))
        return;

    if (MON->m_activeWorkspace != startedOn && !closing) {
        // likely user changed.
        onWorkspaceChange();
    }

    blockOverviewRendering = true;

    Render::GL::g_pHyprOpenGL->makeEGLCurrent();
    settleWorkspaceMoveAnimations();

    if (images.empty()) {
        blockOverviewRendering = false;
        return;
    }

    id = std::clamp(id, 0, (int)images.size() - 1);

    CBox monbox{0, 0, MON->m_pixelSize.x, MON->m_pixelSize.y};

    if (!forcelowres && (size->value() != MON->m_size || closing))
        monbox = {{0, 0}, MON->m_pixelSize};

    if (!ENABLE_LOWRES)
        monbox = {{0, 0}, MON->m_pixelSize};

    auto& image = images[id];

    PHLWORKSPACE PWORKSPACE;
    if (image.pWorkspace) {
        PWORKSPACE = image.pWorkspace;
    }
    else {
        for (const auto& w : State::workspaceState()->workspacesCopy()) {
            if (workspaceHasID(w, image.workspaceID)) {
                PWORKSPACE = w;
                break;
            }
        }
    }
    image.pWorkspace = PWORKSPACE;
    if (Hyprexpo::Capture::captureWorkspacePreview({
        .monitor                   = MON,
        .workspace                 = PWORKSPACE,
        .startedOn                 = startedOn,
        .box                       = monbox,
        .showPinnedWindows         = showPinnedWindowsInPreview(),
        .animateStartedOnRestore   = true,
    }, image.fb)) {
        const auto owner = PWORKSPACE ? PWORKSPACE->m_monitor.lock() : PHLMONITOR{};
        image.wasActiveOnSource = owner && PWORKSPACE == owner->m_activeWorkspace;
        image.hadPinnedWindows = monitorHasPinnedPreviewWindows(owner);
    }

    blockOverviewRendering = false;
}

void COverview::redrawAll(bool forcelowres) {
    const auto MON = pMonitor.lock();
    if (!MON)
        return;

    for (size_t i = 0; i < images.size(); ++i) {
        redrawID(i, forcelowres);
    }
}

void COverview::shiftGrid() {
    // A second key (including Enter) can arrive before the next frame. Move
    // the logical tiles now, retaining just the last rendered set for reuse.
    auto& cache = previousGrid.empty() ? images : previousGrid;
    for (const int id : queuedRedrawIDs) {
        const auto old = std::ranges::find(cache, images[id].workspaceID, &SWorkspaceImage::workspaceID);
        if (old != cache.end())
            old->workspaceID = WORKSPACE_INVALID;
    }
    queuedRedrawIDs.clear();
    if (previousGrid.empty()) {
        previousGrid.swap(images);
        images.resize(previousGrid.size());
    }

    const auto ids = gridScroll->visibleIDs();
    for (size_t i = 0; i < images.size(); ++i) {
        images[i].box         = previousGrid[i].box;
        images[i].workspaceID = ids[i];
        images[i].pWorkspace  = findWorkspaceByID(ids[i]);
    }
    openedID  = tileForWorkspaceID(workspaceID(startedOn));
    closeOnID = -1;
    // Keep keyboard focus in the same screen cell unless it became padding.
    while (kbFocusID >= 0 && !isTileValid(kbFocusID))
        --kbFocusID;
    ensureKbFocusInitialized();
    updateHoveredFromMouse();
    damage();
    if (const auto mon = monitor())
        mon->scheduleFrame();
}

void COverview::refreshGridScroll() {
    Render::GL::g_pHyprOpenGL->makeEGLCurrent();
    const auto rows = gridScroll->topRow() - renderedTopRow;
    renderedTopRow = gridScroll->topRow();
    // Transfer previews by workspace ID. Token/index labels belong to
    // positions, so never move the label caches with the framebuffers.
    for (size_t i = 0; i < images.size(); ++i) {
        auto& tile = images[i];
        if (!isTileValid(i))
            continue;
        const auto old = std::ranges::find(previousGrid, tile.workspaceID, &SWorkspaceImage::workspaceID);
        if (old == previousGrid.end() || !old->fb || old->pWorkspace != tile.pWorkspace) {
            queueRedrawID(i);
            continue;
        }
        tile.fb                = std::move(old->fb);
        tile.wasActiveOnSource = old->wasActiveOnSource;
        tile.hadPinnedWindows  = old->hadPinnedWindows;
    }
    if (slideDurationMs && rows && !closing) {
        // Keep the last drawn position when another notch interrupts a slide.
        const auto step = std::clamp<int64_t>(rows, -gridShape.rows, gridShape.rows);
        const auto pitch = tileBoxForIndex(0, size->value(), GAP_WIDTH, currentOuterInset()).h + GAP_WIDTH;
        slideStartRows = std::clamp(step + slidePixels / std::max(1.0, pitch), -double(gridShape.rows), double(gridShape.rows));
        for (auto& tile : leavingTiles)
            tile.rowOffset -= step;
        for (size_t i = 0; i < previousGrid.size(); ++i) {
            auto& old = previousGrid[i];
            if (old.fb && old.workspaceID != WORKSPACE_INVALID)
                leavingTiles.push_back({static_cast<int>(i), -static_cast<int>(step), std::move(old.fb)});
        }
        std::erase_if(leavingTiles, [&](const SLeavingTile& tile) {
            const int row = tile.index / gridShape.cols + tile.rowOffset;
            return slideStartRows > 0 ? (row >= 0 || row + slideStartRows <= -1) :
                                        (row < gridShape.rows || row + slideStartRows >= gridShape.rows);
        });
    }
    previousGrid.clear();
    flushQueuedRedraws(false);
    watchPreviewSurfaces(false);
    if (rows)
        slideStart = std::chrono::steady_clock::now();
}

void COverview::damage() {
    const auto MON = pMonitor.lock();
    if (!MON)
        return;

    blockDamageReporting = true;
    g_pHyprRenderer->damageMonitor(MON);
    blockDamageReporting = false;
}

void COverview::onDamageReported() {
    const auto MON = pMonitor.lock();
    if (!MON)
        return;

    // The live workspace can be outside the scrolled grid.
    const int id = closing && closeOnID >= 0 ? closeOnID : openedID;
    if (id < 0) {
        if (!closing && MON->m_activeWorkspace != startedOn) {
            damage();
            MON->scheduleFrame();
        }
        return;
    }
    damageDirty = true;

    Vector2D SIZE = size->value();

    const auto GAPSIZE = (closing ? (1.0 - size->getPercent()) : size->getPercent()) * GAP_WIDTH;
    const auto OUTER = currentOuterInset();
    CBox texbox = tileBoxForIndex(id, SIZE, GAPSIZE, OUTER, true).translate(MON->m_position);

    damage();

    blockDamageReporting = true;
    g_pHyprRenderer->damageBox(texbox);
    blockDamageReporting = false;
    MON->scheduleFrame();
}

void COverview::onSourceMonitorDamage(const PHLMONITOR& source) {
    const auto MON = pMonitor.lock();
    if (!MON || !source || source == MON || closing || blockOverviewRendering)
        return;

    const bool hadQueuedRedraws = !queuedRedrawIDs.empty();
    const bool hasPinnedWindows = monitorHasPinnedPreviewWindows(source);
    for (size_t i = 0; i < images.size(); ++i) {
        auto& image = images[i];
        if (!image.pWorkspace) {
            for (const auto& workspace : State::workspaceState()->workspacesCopy()) {
                if (workspaceHasID(workspace, image.workspaceID)) {
                    image.pWorkspace = workspace;
                    break;
                }
            }
        }
        const auto& workspace = image.pWorkspace;
        if (!workspace)
            continue;
        const bool visible = workspace == source->m_activeWorkspace || workspace->visible() || workspace->m_forceRendering ||
            workspace->m_alpha->isBeingAnimated() || workspace->m_renderOffset->isBeingAnimated();
        // Refresh the old active tile once to remove its special overlay after a switch.
        // shortcut: pinned damage has no window identity; refine this when scoped damage is available.
        if (Hyprexpo::shouldRefreshSourceWorkspace(workspace->m_monitor == source, visible, image.wasActiveOnSource, hasPinnedWindows, image.hadPinnedWindows))
            queueRedrawID(i);
    }
    if (hadQueuedRedraws || queuedRedrawIDs.empty())
        return;

    // Capture only at this overview's next pre-render, outside the source damage stack.
    damage();
    MON->scheduleFrame();
}

void COverview::cancel() {
    if (closing)
        return;

    // Only an explicit cancel undoes a monitor transfer. Other closes without
    // a selection (bring, offscreen digits) have already chosen their focus.
    const auto origin = returnMonitor.lock();
    if (origin && State::monitorState()->contains(origin)) {
        (void)Config::Actions::focusMonitor(origin);
        if (State::monitorState()->query().vec(returnCursor).run() == origin)
            (void)Config::Actions::moveCursor(returnCursor);
    }

    close(false);
}

void COverview::close(bool switchToSelection) {
    if (closing)
        return;

    // The teardown animation is now committed; lock out further swipe input so a
    // re-grabbed gesture can't rewind it (issue #57 follow-up: close replay).
    m_closeCommitted = true;

    const auto MON = pMonitor.lock();
    if (!MON) {
        closing = true;
        destroyOverview(this);
        return;
    }

    resetSubmapIfNeeded();

    if (images.empty()) {
        destroyOverview(this);
        return;
    }

    if (gridScroll && !switchToSelection)
        closeOnID = -1;
    const int ID = closeOnID == -1 ? openedID : closeOnID;
    if (gridScroll && ID < 0) {
        // Cancel with the original workspace offscreen. There is no valid
        // zoom target. Leave the callback stack before destroying the owner.
        closing = true;
        g_pEventLoopManager->doLater([owner = WP<Hyprutils::Animation::CBaseAnimatedVariable>{size}] { removeOverview(owner); });
        return;
    }

    const int   SAFEID = std::clamp(ID, 0, (int)images.size() - 1);
    const auto& TILE   = images[SAFEID];

    const auto SELECTED = switchToSelection && isTileValid(SAFEID) ? ensureWorkspaceForTile(SAFEID) : PHLWORKSPACE{};
    const auto TARGET = SELECTED ? SELECTED->m_monitor.lock() : PHLMONITOR{};
    const bool fromFullscreen = switchToSelection && Desktop::focusState()->monitor() == MON && Fullscreen::controller()->hasFullscreen(MON);
    if (TARGET && TARGET != MON) {
        closing = true;
        const auto key = overviewMonitorKey(MON);
        const auto generation = m_sessionGeneration;
        // Leave the input/animation stack before destroying sessions or changing focus.
        g_pEventLoopManager->doLater([key, generation, SELECTED, fromFullscreen] {
            if (!overviewForSession(key, generation))
                return;
            destroyAllOverviews();
            const auto TARGET = SELECTED->m_monitor.lock();
            if (!TARGET || std::ranges::find(State::monitorState()->monitors(), TARGET) == State::monitorState()->monitors().end())
                return;
            TARGET->setSpecialWorkspace(0);
            const auto CHANGE = Config::Actions::changeWorkspace(SELECTED);
            if (!CHANGE) {
                Log::logger->log(Log::ERR, Log::logFnName(), "[hyprexpo] failed to select foreign workspace: {}", CHANGE.error().message);
                return;
            }
            if (fromFullscreen)
                resetDepartedFullscreenCursor();
            const auto MOVE = Config::Actions::moveCursor(TARGET->m_position + TARGET->m_size / 2.0);
            if (!MOVE)
                Log::logger->log(Log::ERR, Log::logFnName(), "[hyprexpo] failed to move cursor: {}", MOVE.error().message);
            for (const auto& monitor : State::monitorState()->monitors()) {
                g_pHyprRenderer->damageMonitor(monitor);
                monitor->scheduleFrame();
            }
        });
        return;
    }

    const auto targetSize = zoomSizeForCurrentGrid(MON->m_size);
    *size = targetSize;
    *pos  = -(tilePosForID(SAFEID, targetSize, 0.0) * MON->m_scale);

    closing = true;

    // Confirmation may arrive before pre-render. The full close redraw
    // replaces all previews, so release the old set first.
    if (!previousGrid.empty()) {
        Render::GL::g_pHyprOpenGL->makeEGLCurrent();
        previousGrid.clear();
    }
    redrawAll();

    if (switchToSelection && (TILE.workspaceID != WORKSPACE_INVALID || emptyTilesSelectable) &&
        (TILE.workspaceID != activeWorkspaceID(MON) || Desktop::focusState()->monitor() != MON)) {
        MON->setSpecialWorkspace(0);

        // If this tile's workspace was WORKSPACE_INVALID, move to the next
        // empty workspace. This should only happen if skip_empty is on, in
        // which case some tiles will be left with this ID intentionally.
        const WORKSPACEID NEWID = TILE.workspaceID == WORKSPACE_INVALID ? nextEmptyWorkspaceIDForMonitor(MON) : TILE.workspaceID;

        // A tile can name a workspace that does not exist yet -- an anchored
        // grid (workspace_method "<output> first N") lays out max_workspace
        // slots whether or not those workspaces have ever been opened. Reuse
        // the same helper the drag paths use: it returns the existing
        // workspace or creates it. Without this, selecting such a tile fell
        // through to changeWorkspace(id), which cannot create one, and the
        // selection silently did nothing.
        PHLWORKSPACE NEWIDWS;
        if (TILE.workspaceID != WORKSPACE_INVALID)
            NEWIDWS = ensureWorkspaceForTile(SAFEID);

        if (!NEWIDWS) {
            for (const auto& w : State::workspaceState()->workspacesCopy()) {
                if (workspaceHasID(w, NEWID)) {
                    NEWIDWS = w;
                    break;
                }
            }
        }

        const auto OLDWS = MON->m_activeWorkspace;

        if (!NEWIDWS && NEWID != WORKSPACE_INVALID)
            NEWIDWS = createWorkspaceForMonitor(NEWID, MON);

        const auto CHANGE = Config::Actions::changeWorkspace(NEWIDWS);
        if (!CHANGE)
            Log::logger->log(Log::ERR, Log::logFnName(), "[hyprexpo] failed to change workspace: {}", CHANGE.error().message);

        if (CHANGE && OLDWS != MON->m_activeWorkspace) {
            if (fromFullscreen)
                resetDepartedFullscreenCursor();
            Animation::Workspace::startAnimation(MON->m_activeWorkspace, Animation::Workspace::ANIMATION_TYPE_IN, true, true);
            Animation::Workspace::startAnimation(OLDWS, Animation::Workspace::ANIMATION_TYPE_OUT, false, true);
        }

        startedOn = MON->m_activeWorkspace;
    }

    size->setCallbackOnEnd(removeOverview);
}

void COverview::onPreRender() {
    m_background.update(pMonitor.lock());
    if (!previousGrid.empty() && !m_closeCommitted)
        refreshGridScroll();
    else if (!closing)
        flushQueuedRedraws();
    if (damageDirty) {
        damageDirty = false;
        redrawID(closing && closeOnID >= 0 ? closeOnID : openedID);
    }
    flushQueuedRedraws(false);
}

void COverview::onWorkspaceChange() {
    const auto MON = pMonitor.lock();
    if (!MON)
        return;

    if (valid(startedOn))
        Animation::Workspace::startAnimation(startedOn, Animation::Workspace::ANIMATION_TYPE_OUT, false, true);
    else
        startedOn = MON->m_activeWorkspace;

    if (const int id = tileForWorkspaceID(activeWorkspaceID(MON)); id >= 0 || gridScroll)
        openedID = id;

    closeOnID = openedID;
    close();
}

void COverview::render(Render::CRenderContext& ctx) {
    g_pHyprRenderer->addPassElement(ctx, makeUnique<COverviewPassElement>(pMonitor.lock(), m_sessionGeneration));
}

bool COverview::shouldRenderOverviewForMonitor(const PHLMONITOR& monitor) const {
    if (pMonitor != monitor)
        return false;

    const auto MON = pMonitor.lock();
    if (!MON)
        return false;

    if (closing && (externalWorkspaceMoveDuringClose || MON->m_activeWorkspace != startedOn))
        return false;

    return true;
}


void COverview::fullRender(Render::CRenderContext& ctx) {
    const auto MON = pMonitor.lock();
    if (!MON)
        return;

    if (MON->m_activeWorkspace != startedOn && !closing) {
        // likely user changed.
        onWorkspaceChange();
    }

    Vector2D SIZE = size->value();

    const auto GAPSIZE = (closing ? (1.0 - size->getPercent()) : size->getPercent()) * GAP_WIDTH;
    const auto OUTER   = currentOuterInset();
    const auto SHAPE   = currentGridShape();

    clearWithColor(BG_COLOR.stripA());
    if (!m_background.render(ctx, MON) && wallpaperBg && MON->m_background) {
        CRegion backgroundDamage{0, 0, INT16_MAX, INT16_MAX};
        CBox    backgroundBox{{0, 0}, MON->m_transformedSize};
        Render::GL::g_pHyprOpenGL->renderTextureInternal(ctx, MON->m_background, backgroundBox, {.damage = &backgroundDamage, .a = 1.0f});
        Render::GL::g_pHyprOpenGL->renderRect(ctx, backgroundBox, CHyprColor{0x00000066}, {});
    }

    auto* const* PTILEROUND  = (Hyprlang::INT* const*)HyprlandAPI::getConfigValue(PHANDLE, "plugin:hyprexpo:tile_rounding")->getDataStaticPtr();
    auto* const* PTOUNDPWR   = (Hyprlang::FLOAT* const*)HyprlandAPI::getConfigValue(PHANDLE, "plugin:hyprexpo:tile_rounding_power")->getDataStaticPtr();
    auto* const* PTILEROUNDF = (Hyprlang::INT* const*)HyprlandAPI::getConfigValue(PHANDLE, "plugin:hyprexpo:tile_rounding_focus")->getDataStaticPtr();
    auto* const* PTILEROUNDC = (Hyprlang::INT* const*)HyprlandAPI::getConfigValue(PHANDLE, "plugin:hyprexpo:tile_rounding_current")->getDataStaticPtr();
    auto* const* PTILEROUNDH = (Hyprlang::INT* const*)HyprlandAPI::getConfigValue(PHANDLE, "plugin:hyprexpo:tile_rounding_hover")->getDataStaticPtr();

    const int   BASE_ROUND_SCALED    = std::max(0, (int)std::lround((double)**PTILEROUND * MON->m_scale));
    const int   FOCUS_ROUND_SCALED   = **PTILEROUNDF >= 0 ? std::max(0, (int)std::lround((double)**PTILEROUNDF * MON->m_scale)) : BASE_ROUND_SCALED;
    const int   CURRENT_ROUND_SCALED = **PTILEROUNDC >= 0 ? std::max(0, (int)std::lround((double)**PTILEROUNDC * MON->m_scale)) : BASE_ROUND_SCALED;
    const int   HOVER_ROUND_SCALED   = **PTILEROUNDH >= 0 ? std::max(0, (int)std::lround((double)**PTILEROUNDH * MON->m_scale)) : BASE_ROUND_SCALED;
    const float ROUND_PWR            = **PTOUNDPWR;

    std::vector<CBox> tileBoxes(images.size());
    const bool        entryAnimationActive = animateEntry && !closing;
    bool              entryAnimationPending = false;
    const double      entryElapsed = entryAnimationActive ? std::chrono::duration<double>(std::chrono::steady_clock::now() - createdAt).count() : 0.0;

    if (slideStartRows != 0 || slidePixels != 0 || !leavingTiles.empty()) {
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - slideStart).count();
        const double remaining = closing || m_isSwiping ? 0.0 : std::clamp(1.0 - ms / slideDurationMs, 0.0, 1.0);
        const double pitch = tileBoxForIndex(0, SIZE, GAPSIZE, OUTER).h + GAPSIZE;
        slidePixels = slideStartRows * pitch * remaining * remaining * remaining;
        if (std::abs(slidePixels) * MON->m_scale < 0.5) {
            slidePixels = slideStartRows = 0;
            leavingTiles.clear();
        } else {
            for (const auto& tile : leavingTiles) {
                auto box = tileBoxForIndex(tile.index, SIZE, GAPSIZE, OUTER);
                box.y += slidePixels + tile.rowOffset * pitch;
                box.scale(MON->m_scale).translate(pos->value());
                box.round();
                CRegion damage{0, 0, INT16_MAX, INT16_MAX};
                if (auto texture = tile.fb->getTexture())
                    Render::GL::g_pHyprOpenGL->renderTextureInternal(ctx, texture, box, {.damage = &damage, .round = BASE_ROUND_SCALED, .roundingPower = ROUND_PWR});
            }
            damage();
            MON->scheduleFrame();
        }
        updateHoveredFromMouse();
    }

    for (size_t y = 0; y < (size_t)SHAPE.rows; ++y) {
        for (size_t x = 0; x < (size_t)SHAPE.cols; ++x) {
            const int id = x + y * SHAPE.cols;
            if (id < 0 || id >= (int)images.size())
                continue;
            CBox texbox = tileBoxForIndex(id, SIZE, GAPSIZE, OUTER, true);
            texbox.y += slidePixels;
            texbox.scale(MON->m_scale).translate(pos->value());
            texbox.round();
            tileBoxes[id] = texbox;

            int tileRound = BASE_ROUND_SCALED;
            if ((int)id == kbFocusID)
                tileRound = FOCUS_ROUND_SCALED;
            else if ((int)id == openedID)
                tileRound = CURRENT_ROUND_SCALED;
            else if ((int)id == hoveredID)
                tileRound = HOVER_ROUND_SCALED;

            const int maxCornerPx = std::max(0, (int)std::floor(std::min(texbox.w, texbox.h) / 2.0));
            tileRound = std::min(tileRound, maxCornerPx);

            float alpha = 1.0f;
            if (entryAnimationActive) {
                const double delay = (double)id * 0.05;
                const double raw   = std::clamp((entryElapsed - delay) / 0.2, 0.0, 1.0);
                alpha              = (float)(raw * raw * (3.0 - 2.0 * raw));
                if (raw < 1.0)
                    entryAnimationPending = true;
            }

            CRegion damage{0, 0, INT16_MAX, INT16_MAX};
            if (const auto texture = images[id].fb ? images[id].fb->getTexture() : nullptr; texture)
                Render::GL::g_pHyprOpenGL->renderTextureInternal(ctx, texture, texbox, {.damage = &damage, .a = alpha, .round = tileRound, .roundingPower = ROUND_PWR});

            renderWindowIcons(ctx, id, texbox, alpha);
        }
    }

    // overlays: labels and borders
    auto* const* PLABELEN    = (Hyprlang::INT* const*)HyprlandAPI::getConfigValue(PHANDLE, "plugin:hyprexpo:label_enable")->getDataStaticPtr();
    auto* const* PLABELSIZE  = (Hyprlang::INT* const*)HyprlandAPI::getConfigValue(PHANDLE, "plugin:hyprexpo:label_font_size")->getDataStaticPtr();
    auto const*  PLABELPOS   = (Hyprlang::STRING const*)HyprlandAPI::getConfigValue(PHANDLE, "plugin:hyprexpo:label_position")->getDataStaticPtr();
    auto const*  PLABELPOSL  = (Hyprlang::STRING const*)HyprlandAPI::getConfigValue(PHANDLE, "plugin:hyprexpo:label_pos")->getDataStaticPtr();
    auto* const* PLABELSIZEL = (Hyprlang::INT* const*)HyprlandAPI::getConfigValue(PHANDLE, "plugin:hyprexpo:label_size")->getDataStaticPtr();
    auto* const* PACTCOL     = (Hyprlang::INT* const*)HyprlandAPI::getConfigValue(PHANDLE, "plugin:hyprexpo:active_highlight_col")->getDataStaticPtr();
    auto* const* PHOVCOL     = (Hyprlang::INT* const*)HyprlandAPI::getConfigValue(PHANDLE, "plugin:hyprexpo:hover_highlight_col")->getDataStaticPtr();
    auto const*  PLABELMODE  = (Hyprlang::STRING const*)HyprlandAPI::getConfigValue(PHANDLE, "plugin:hyprexpo:label_text_mode")->getDataStaticPtr();
    auto const*  PTOKENMAP   = (Hyprlang::STRING const*)HyprlandAPI::getConfigValue(PHANDLE, "plugin:hyprexpo:label_token_map")->getDataStaticPtr();
    auto* const* PLABELOX    = (Hyprlang::INT* const*)HyprlandAPI::getConfigValue(PHANDLE, "plugin:hyprexpo:label_offset_x")->getDataStaticPtr();
    auto* const* PLABELOY    = (Hyprlang::INT* const*)HyprlandAPI::getConfigValue(PHANDLE, "plugin:hyprexpo:label_offset_y")->getDataStaticPtr();
    auto const*  PLABELSHOW  = (Hyprlang::STRING const*)HyprlandAPI::getConfigValue(PHANDLE, "plugin:hyprexpo:label_show")->getDataStaticPtr();
    auto* const* PLCOLDEF    = (Hyprlang::INT* const*)HyprlandAPI::getConfigValue(PHANDLE, "plugin:hyprexpo:label_color_default")->getDataStaticPtr();
    auto* const* PLCOLHOV    = (Hyprlang::INT* const*)HyprlandAPI::getConfigValue(PHANDLE, "plugin:hyprexpo:label_color_hover")->getDataStaticPtr();
    auto* const* PLCOLFOC    = (Hyprlang::INT* const*)HyprlandAPI::getConfigValue(PHANDLE, "plugin:hyprexpo:label_color_focus")->getDataStaticPtr();
    auto* const* PLCOLCUR    = (Hyprlang::INT* const*)HyprlandAPI::getConfigValue(PHANDLE, "plugin:hyprexpo:label_color_current")->getDataStaticPtr();
    auto* const* PWSNUMCOL   = (Hyprlang::INT* const*)HyprlandAPI::getConfigValue(PHANDLE, "plugin:hyprexpo:workspace_number_color")->getDataStaticPtr();
    auto* const* PLSCALEH    = (Hyprlang::FLOAT* const*)HyprlandAPI::getConfigValue(PHANDLE, "plugin:hyprexpo:label_scale_hover")->getDataStaticPtr();
    auto* const* PLSCALEF    = (Hyprlang::FLOAT* const*)HyprlandAPI::getConfigValue(PHANDLE, "plugin:hyprexpo:label_scale_focus")->getDataStaticPtr();
    auto* const* PLBGEN      = (Hyprlang::INT* const*)HyprlandAPI::getConfigValue(PHANDLE, "plugin:hyprexpo:label_bg_enable")->getDataStaticPtr();
    auto* const* PLBGCOL     = (Hyprlang::INT* const*)HyprlandAPI::getConfigValue(PHANDLE, "plugin:hyprexpo:label_bg_color")->getDataStaticPtr();
    auto* const* PLBGROUND   = (Hyprlang::INT* const*)HyprlandAPI::getConfigValue(PHANDLE, "plugin:hyprexpo:label_bg_rounding")->getDataStaticPtr();
    auto const*  PLBGSHAPE   = (Hyprlang::STRING const*)HyprlandAPI::getConfigValue(PHANDLE, "plugin:hyprexpo:label_bg_shape")->getDataStaticPtr();
    auto* const* PLBGPAD     = (Hyprlang::INT* const*)HyprlandAPI::getConfigValue(PHANDLE, "plugin:hyprexpo:label_padding")->getDataStaticPtr();

    auto* const* PBWIDTH     = (Hyprlang::INT* const*)HyprlandAPI::getConfigValue(PHANDLE, "plugin:hyprexpo:border_width")->getDataStaticPtr();
    auto const*  PBCOLCUR    = (Hyprlang::STRING const*)HyprlandAPI::getConfigValue(PHANDLE, "plugin:hyprexpo:border_color_current")->getDataStaticPtr();
    auto const*  PBCOLFOC    = (Hyprlang::STRING const*)HyprlandAPI::getConfigValue(PHANDLE, "plugin:hyprexpo:border_color_focus")->getDataStaticPtr();
    auto const*  PBCOLHOV    = (Hyprlang::STRING const*)HyprlandAPI::getConfigValue(PHANDLE, "plugin:hyprexpo:border_color_hover")->getDataStaticPtr();
    auto const*  PBGRCUR     = (Hyprlang::STRING const*)HyprlandAPI::getConfigValue(PHANDLE, "plugin:hyprexpo:border_grad_current")->getDataStaticPtr();
    auto const*  PBGREFOC    = (Hyprlang::STRING const*)HyprlandAPI::getConfigValue(PHANDLE, "plugin:hyprexpo:border_grad_focus")->getDataStaticPtr();
    auto const*  PBGREHOV    = (Hyprlang::STRING const*)HyprlandAPI::getConfigValue(PHANDLE, "plugin:hyprexpo:border_grad_hover")->getDataStaticPtr();

    auto* const* PDRAGPROXYCOL    = (Hyprlang::INT* const*)HyprlandAPI::getConfigValue(PHANDLE, "plugin:hyprexpo:drag_drop_proxy_color")->getDataStaticPtr();
    auto* const* PDRAGPROXYACTCOL = (Hyprlang::INT* const*)HyprlandAPI::getConfigValue(PHANDLE, "plugin:hyprexpo:drag_drop_proxy_active_color")->getDataStaticPtr();
    auto const*  PDRAGPROXYBORDER = (Hyprlang::STRING const*)HyprlandAPI::getConfigValue(PHANDLE, "plugin:hyprexpo:drag_drop_proxy_border_color")->getDataStaticPtr();
    auto* const* PDRAGPROXYBWIDTH = (Hyprlang::INT* const*)HyprlandAPI::getConfigValue(PHANDLE, "plugin:hyprexpo:drag_drop_proxy_border_width")->getDataStaticPtr();
    auto* const* PDRAGPROXYROUND  = (Hyprlang::INT* const*)HyprlandAPI::getConfigValue(PHANDLE, "plugin:hyprexpo:drag_drop_proxy_rounding")->getDataStaticPtr();
    auto const*  PDRAGSOURCEBORDER = (Hyprlang::STRING const*)HyprlandAPI::getConfigValue(PHANDLE, "plugin:hyprexpo:drag_drop_source_border_color")->getDataStaticPtr();
    auto* const* PDRAGSOURCEBWIDTH = (Hyprlang::INT* const*)HyprlandAPI::getConfigValue(PHANDLE, "plugin:hyprexpo:drag_drop_source_border_width")->getDataStaticPtr();

    auto* const* PSELECTEN   = (Hyprlang::INT* const*)HyprlandAPI::getConfigValue(PHANDLE, "plugin:hyprexpo:selection_label_enable")->getDataStaticPtr();
    auto const*  PSELECTMAP  = (Hyprlang::STRING const*)HyprlandAPI::getConfigValue(PHANDLE, "plugin:hyprexpo:selection_label_token_map")->getDataStaticPtr();
    auto const*  PSELECTPOS  = (Hyprlang::STRING const*)HyprlandAPI::getConfigValue(PHANDLE, "plugin:hyprexpo:selection_label_position")->getDataStaticPtr();
    auto* const* PSELECTOX   = (Hyprlang::INT* const*)HyprlandAPI::getConfigValue(PHANDLE, "plugin:hyprexpo:selection_label_offset_x")->getDataStaticPtr();
    auto* const* PSELECTOY   = (Hyprlang::INT* const*)HyprlandAPI::getConfigValue(PHANDLE, "plugin:hyprexpo:selection_label_offset_y")->getDataStaticPtr();
    auto* const* PSELECTCOL  = (Hyprlang::INT* const*)HyprlandAPI::getConfigValue(PHANDLE, "plugin:hyprexpo:selection_label_color")->getDataStaticPtr();

    auto normalizeAnchor = [](std::string anchor) {
        std::replace(anchor.begin(), anchor.end(), '_', '-');
        return anchor;
    };

    auto resolveWorkspaceName = [&](size_t id) -> std::string {
        if (id >= images.size())
            return {};

        const auto& image = images[id];
        if (image.pWorkspace && !image.pWorkspace->displayName().empty())
            return image.pWorkspace->displayName();

        for (const auto& workspace : State::workspaceState()->workspacesCopy()) {
            if (!workspace || !workspaceHasID(workspace, image.workspaceID))
                continue;

            if (!workspace->displayName().empty())
                return workspace->displayName();
            break;
        }

        return std::to_string(image.workspaceID);
    };

    auto renderLabel = [&](SP<Render::ITexture>& tex, Vector2D& sz, const std::string& label, const CHyprColor& col, float scaleMul, const CBox& tile, const std::string& anchor,
                           int offsetX, int offsetY, int fontSize) {
        if (label.empty())
            return;

        const int baseF = std::max(8, fontSize);
        if (!tex || tex->m_texID == 0) {
            const int fsz = std::max(8, (int)std::round(baseF * scaleMul));
            Vector2D  buf{std::max(32, fsz * std::max(2, (int)label.size())), std::max(24, fsz + 8)};
            tex = renderNumberTexture(label, col, buf, MON->m_scale, fsz);
            if (tex)
                sz = tex->m_size;
        }

        if (!tex || tex->m_texID == 0)
            return;

        auto* const* PLPIXELSNAP = (Hyprlang::INT* const*)HyprlandAPI::getConfigValue(PHANDLE, "plugin:hyprexpo:label_pixel_snap")->getDataStaticPtr();

        auto placeBox = [&](const CBox& tileBox, const Vector2D& size, const std::string& anchorName, int offsetX2, int offsetY2) -> CBox {
            double x = tileBox.x, y = tileBox.y;
            if (anchorName == "top-left") {
                x += offsetX2;
                y += offsetY2;
            } else if (anchorName == "top-right") {
                x += tileBox.w - size.x - offsetX2;
                y += offsetY2;
            } else if (anchorName == "bottom-left") {
                x += offsetX2;
                y += tileBox.h - size.y - offsetY2;
            } else if (anchorName == "bottom-right") {
                x += tileBox.w - size.x - offsetX2;
                y += tileBox.h - size.y - offsetY2;
            } else {
                x += (tileBox.w - size.x) / 2.0;
                y += (tileBox.h - size.y) / 2.0;
            }
            return CBox{x, y, (double)size.x, (double)size.y};
        };

        auto drawWithBG = [&]() {
            const int pad = **PLBGPAD;
            Vector2D  bgSize = {sz.x + pad * 2, sz.y + pad * 2};
            const std::string shape{*PLBGSHAPE};
            int roundPx = **PLBGROUND;
            if (shape == "circle" || shape == "square") {
                const double side = std::max(bgSize.x, bgSize.y);
                bgSize            = {side, side};
                roundPx           = (shape == "circle") ? std::lround(side / 2.0) : 0;
            }
            CBox bg = placeBox(tile, bgSize, anchor, offsetX, offsetY);
            CBox lb{bg.x + (bg.w - sz.x) / 2.0, bg.y + (bg.h - sz.y) / 2.0, (double)sz.x, (double)sz.y};
            if (**PLPIXELSNAP) {
                bg.round();
                lb.round();
            }
            Render::GL::g_pHyprOpenGL->renderRect(ctx, bg, CHyprColor{(uint64_t)**PLBGCOL}, {.round = roundPx});
            Render::GL::g_pHyprOpenGL->renderTexture(ctx, tex, lb, {.a = 1.0});
        };

        auto drawNoBG = [&]() {
            CBox lb = placeBox(tile, sz, anchor, offsetX, offsetY);
            if (**PLPIXELSNAP)
                lb.round();
            Render::GL::g_pHyprOpenGL->renderTexture(ctx, tex, lb, {.a = 1.0});
        };

        if (**PLBGEN)
            drawWithBG();
        else
            drawNoBG();
    };

    auto drawBorderForID = [&](int id, const std::string& borderSpec, const std::string& deprecatedGradSpec, int roundScaled, int borderWidthOverride = -1) {
        if (!isTileValid(id) || id < 0 || id >= (int)tileBoxes.size())
            return;
        if (borderWidthOverride == 0)
            return;

        const CBox& box = tileBoxes[id];
        if (box.w <= 0.0 || box.h <= 0.0)
            return;

        const int BWIDTH = borderWidthOverride > 0 ? borderWidthOverride : (int)**PBWIDTH;
        if (BWIDTH <= 0)
            return;

        const std::string effectiveSpec = Hyprexpo::resolveBorderSpec(borderSpec, deprecatedGradSpec);

        if (isGradientBorderSpec(effectiveSpec)) {
            const auto spec = parseGradientSpec(effectiveSpec);
            if (spec.valid) {
                Config::CGradientValueData grad;
                grad.m_colors.clear();
                grad.m_colors.push_back(spec.c1);
                grad.m_colors.push_back(spec.c2);
                grad.m_angle = spec.angleDeg * (float)M_PI / 180.f;
                grad.updateColorsOk();
                Render::GL::g_pHyprOpenGL->renderBorder(ctx, box, grad, {.round = roundScaled, .roundingPower = ROUND_PWR, .borderSize = BWIDTH});
            }
        } else if (!effectiveSpec.empty()) {
            Hyprexpo::SColorRGBA parsedColor;
            if (Hyprexpo::parseSolidColorSpec(effectiveSpec, parsedColor)) {
                CHyprColor color{parsedColor.r, parsedColor.g, parsedColor.b, parsedColor.a};
                Render::GL::g_pHyprOpenGL->renderBorder(ctx, box, color, {.round = roundScaled, .roundingPower = ROUND_PWR, .borderSize = BWIDTH});
            } else {
                Log::logger->log(Log::ERR, Log::logFnName(), "[hyprexpo] invalid border color config: {}", effectiveSpec);
            }
        }
    };

    auto drawProxyBorder = [&](const CBox& proxy, int round, int borderWidth, const std::string& borderSpec, const std::string& fallbackSpec) {
        if (borderWidth <= 0)
            return;

        const std::string effectiveSpec = borderSpec.empty() ? fallbackSpec : borderSpec;
        if (effectiveSpec.empty())
            return;

        if (isGradientBorderSpec(effectiveSpec)) {
            const auto spec = parseGradientSpec(effectiveSpec);
            if (!spec.valid)
                return;

            Config::CGradientValueData grad;
            grad.m_colors = {spec.c1, spec.c2};
            grad.m_angle  = spec.angleDeg * (float)M_PI / 180.f;
            grad.updateColorsOk();
            Render::GL::g_pHyprOpenGL->renderBorder(ctx, proxy, grad, {.round = round, .roundingPower = ROUND_PWR, .borderSize = borderWidth});
            return;
        }

        Hyprexpo::SColorRGBA parsedColor;
        if (!Hyprexpo::parseSolidColorSpec(effectiveSpec, parsedColor)) {
            Log::logger->log(Log::ERR, Log::logFnName(), "[hyprexpo] invalid drag_drop_proxy_border_color config: {}", effectiveSpec);
            return;
        }

        Config::CGradientValueData grad{CHyprColor{parsedColor.r, parsedColor.g, parsedColor.b, parsedColor.a}};
        grad.updateColorsOk();
        Render::GL::g_pHyprOpenGL->renderBorder(ctx, proxy, grad, {.round = round, .roundingPower = ROUND_PWR, .borderSize = borderWidth});
    };

    std::vector<std::string> selectionTokens;
    if (!std::string{*PSELECTMAP}.empty())
        selectionTokens = splitCommaList(std::string{*PSELECTMAP});

    if (!closing && (**PLABELEN || **PSELECTEN || showWorkspaceNumbers)) {
        const int labelHoveredID = hoveredID;
        const bool modernPositionSet = CompatHyprlandAPI::configValueSetByUser("plugin:hyprexpo:label_position");
        const bool legacyPositionSet = CompatHyprlandAPI::configValueSetByUser("plugin:hyprexpo:label_pos");
        const bool modernSizeSet     = CompatHyprlandAPI::configValueSetByUser("plugin:hyprexpo:label_font_size");
        const bool legacySizeSet     = CompatHyprlandAPI::configValueSetByUser("plugin:hyprexpo:label_size");
        const std::string labelAnchor = normalizeAnchor(
            Hyprexpo::resolveLabelPosition(std::string{*PLABELPOS}, modernPositionSet, std::string{*PLABELPOSL}, legacyPositionSet));
        const int labelFontSize = Hyprexpo::resolveLabelFontSize(**PLABELSIZE, modernSizeSet, **PLABELSIZEL, legacySizeSet);

        auto resolveState = [&](int id) -> int {
            if (id == kbFocusID)
                return 2;
            if (id == openedID)
                return 3;
            if (id == labelHoveredID)
                return 1;
            return 0;
        };

        std::vector<std::string> labelTokens;
        if (!std::string{*PTOKENMAP}.empty())
            labelTokens = splitCommaList(std::string{*PTOKENMAP});

        int tokenCounter = 0;
        for (size_t id = 0; id < images.size(); ++id) {
            const auto& image = images[id];
            const auto& tile  = tileBoxes[id];

            if (image.workspaceID == WORKSPACE_INVALID || tile.w <= 0.0 || tile.h <= 0.0)
                continue;

            const bool labelEnabled = **PLABELEN || showWorkspaceNumbers;
            const std::string labelShow = showWorkspaceNumbers ? "always" : std::string{*PLABELSHOW};
            if (Hyprexpo::shouldShowWorkspaceLabel(labelEnabled, labelShow, (int)id == labelHoveredID, (int)id == kbFocusID, (int)id == openedID)) {
                std::string label;
                const std::string mode = showWorkspaceNumbers ? std::string{"id"} : std::string{*PLABELMODE};
                if (dynamicGrid && showWorkspaceNames) {
                    label = resolveWorkspaceName(id);
                } else if (mode == "token") {
                    if (tokenCounter < (int)labelTokens.size() && !labelTokens[tokenCounter].empty())
                        label = labelTokens[tokenCounter];
                    else
                        label = fallbackTokenForVisibleIndex(tokenCounter);
                } else if (mode == "index") {
                    label = std::to_string(tokenCounter + 1);
                } else {
                    label = std::to_string(images[id].workspaceID);
                }

                const int st = resolveState((int)id);
                if (!label.empty()) {
                    if (showWorkspaceNumbers)
                        renderLabel(images[id].labelTexDefault, images[id].labelSizeDefault, label, CHyprColor{(uint64_t)**PWSNUMCOL}, 1.0f, tile, labelAnchor, **PLABELOX, **PLABELOY,
                                    labelFontSize);
                    else if (st == 1)
                        renderLabel(images[id].labelTexHover, images[id].labelSizeHover, label, CHyprColor{(uint64_t)**PLCOLHOV}, **PLSCALEH, tile, labelAnchor, **PLABELOX,
                                    **PLABELOY, labelFontSize);
                    else if (st == 2)
                        renderLabel(images[id].labelTexFocus, images[id].labelSizeFocus, label, CHyprColor{(uint64_t)**PLCOLFOC}, **PLSCALEF, tile, labelAnchor, **PLABELOX,
                                    **PLABELOY, labelFontSize);
                    else if (st == 3)
                        renderLabel(images[id].labelTexCurrent, images[id].labelSizeCurrent, label, CHyprColor{(uint64_t)**PLCOLCUR}, 1.0f, tile, labelAnchor, **PLABELOX,
                                    **PLABELOY, labelFontSize);
                    else
                        renderLabel(images[id].labelTexDefault, images[id].labelSizeDefault, label, CHyprColor{(uint64_t)**PLCOLDEF}, 1.0f, tile, labelAnchor, **PLABELOX,
                                    **PLABELOY, labelFontSize);
                }
            }

            if (**PSELECTEN && tokenCounter < (int)selectionTokens.size() && !selectionTokens[tokenCounter].empty())
                renderLabel(images[id].selectionLabelTex, images[id].selectionLabelSize, selectionTokens[tokenCounter], CHyprColor{(uint64_t)**PSELECTCOL}, 1.0f, tile,
                            std::string{*PSELECTPOS}, **PSELECTOX, **PSELECTOY, **PLABELSIZE);

            ++tokenCounter;
        }
    }

    const int RND_CUR = CURRENT_ROUND_SCALED;
    const int RND_FOC = FOCUS_ROUND_SCALED;
    const int RND_HOV = HOVER_ROUND_SCALED;

    auto legacyColorSpec = [](uint64_t color) {
        constexpr char HEX[] = "0123456789abcdef";
        std::string    spec  = "0x00000000";
        for (int index = 0; index < 8; ++index)
            spec[9 - index] = HEX[(color >> (index * 4)) & 0xF];
        return spec;
    };

    const std::string currentLegacySpec = dynamicGrid ? legacyColorSpec((uint64_t)**PACTCOL) : std::string{};
    const std::string hoverLegacySpec   = dynamicGrid ? legacyColorSpec((uint64_t)**PHOVCOL) : std::string{};
    const std::string currentFallback   = Hyprexpo::resolveBorderSpec(std::string{*PBGRCUR}, currentLegacySpec);
    const std::string hoverFallback     = Hyprexpo::resolveBorderSpec(std::string{*PBGREHOV}, hoverLegacySpec);

    if (hoveredID != -1 && hoveredID != openedID && hoveredID != kbFocusID)
        drawBorderForID(hoveredID, std::string{*PBCOLHOV}, hoverFallback, RND_HOV);
    drawBorderForID(openedID, std::string{*PBCOLCUR}, currentFallback, RND_CUR);
    if (kbFocusID != -1)
        drawBorderForID(kbFocusID, std::string{*PBCOLFOC}, std::string{*PBGREFOC}, RND_FOC);

    const auto OVERVIEWKEY = overviewMonitorKey(MON);
    if (g_overviewDrag.state.moved && g_overviewDrag.state.sourceMonitorKey == OVERVIEWKEY && isTileValid(g_overviewDrag.state.sourceTileIndex)) {
        const std::string sourceBorder = std::string{*PDRAGSOURCEBORDER}.empty() ? std::string{*PBCOLFOC} : std::string{*PDRAGSOURCEBORDER};
        const int         sourceWidth  = **PDRAGSOURCEBWIDTH >= 0 ? **PDRAGSOURCEBWIDTH : (int)**PBWIDTH;
        drawBorderForID(g_overviewDrag.state.sourceTileIndex, sourceBorder, std::string{*PBGREFOC}, RND_FOC, sourceWidth);
    }

    if (g_overviewDrag.window && g_overviewDrag.state.targetMonitorKey == OVERVIEWKEY && isTileValid(g_overviewDrag.state.targetTileIndex)) {
        const auto windowBox = g_overviewDrag.window->getWindowMainSurfaceBox();
        if (windowBox.w > 0 && windowBox.h > 0) {
            const int  TARGET             = g_overviewDrag.state.targetTileIndex;
            const auto targetTileBox      = tileBoxForIndex(TARGET, SIZE, GAPSIZE, OUTER, true);
            const Vector2D pointerLocal   = g_overviewDrag.pointerGlobal - MON->m_position;
            const auto dropIntent = Hyprexpo::computeDropIntentGeometry({
                .targetValid     = true,
                .pointerLocal    = {pointerLocal.x, pointerLocal.y},
                .targetTileLocal = {targetTileBox.x, targetTileBox.y, targetTileBox.w, targetTileBox.h},
                .workspaceSize   = {MON->m_size.x, MON->m_size.y},
                .windowSize      = {windowBox.w, windowBox.h},
                .grabOffset      = {g_overviewDrag.grabOffset.x, g_overviewDrag.grabOffset.y},
            });
            if (dropIntent.valid) {
                CBox proxy{
                    dropIntent.targetProxyLocal.x,
                    dropIntent.targetProxyLocal.y,
                    dropIntent.targetProxyLocal.w,
                    dropIntent.targetProxyLocal.h,
                };
                proxy.scale(MON->m_scale).translate(pos->value());
                proxy.round();

                const int maxProxyRound = std::max(0, (int)std::floor(std::min(proxy.w, proxy.h) / 2.0));
                const int autoRound     = std::min(RND_FOC, maxProxyRound);
                const int round        = **PDRAGPROXYROUND >= 0 ? std::min(std::max(0, (int)std::lround((double)**PDRAGPROXYROUND * MON->m_scale)), maxProxyRound) : autoRound;

                Render::GL::g_pHyprOpenGL->renderRect(ctx, proxy, CHyprColor{(uint64_t)(g_overviewDrag.state.moved ? **PDRAGPROXYACTCOL : **PDRAGPROXYCOL)}, {.round = round, .roundingPower = ROUND_PWR});

                const int borderWidth = **PDRAGPROXYBWIDTH >= 0 ? **PDRAGPROXYBWIDTH : std::max(2, (int)**PBWIDTH + 1);
                std::string effectiveSpec = std::string{*PDRAGPROXYBORDER}.empty() ? std::string{*PBCOLFOC} : std::string{*PDRAGPROXYBORDER};
                if (effectiveSpec.empty())
                    effectiveSpec = std::string{*PBGREFOC};
                drawProxyBorder(proxy, round, borderWidth, effectiveSpec, std::string{*PBGREFOC});
            }
        }
    }

    if (entryAnimationPending)
        damage();
}

// App icon drawn over each window's spot in a workspace tile (tileBox is in render pixels).
void COverview::renderWindowIcons(Render::CRenderContext& ctx, int id, const CBox& tileBox, float alpha) {
    if (!HyprlandAPI::intValue("plugin:hyprexpo:window_icon_enable"))
        return;

    // Window positions map through the workspace's own output, since captureWorkspacePreview() renders a
    // foreign workspace on its owner; sizes use this overview's scale, since tileBox is in its pixels.
    const auto MON       = pMonitor.lock();
    const auto WORKSPACE = workspaceForTile(id);
    const auto SOURCE    = WORKSPACE && WORKSPACE->m_monitor ? WORKSPACE->m_monitor.lock() : MON;
    if (!MON || !WORKSPACE || !SOURCE || SOURCE->m_size.x <= 0 || SOURCE->m_size.y <= 0)
        return;

    const auto   POSITION = HyprlandAPI::stringValue("plugin:hyprexpo:window_icon_position");
    auto* const* PRATIO   = (Hyprlang::FLOAT* const*)HyprlandAPI::getConfigValue(PHANDLE, "plugin:hyprexpo:window_icon_size_ratio")->getDataStaticPtr();
    const double SCALE    = MON->m_scale;
    const int    MAXPX    = std::max(1, (int)std::lround(HyprlandAPI::intValue("plugin:hyprexpo:window_icon_size") * SCALE));
    const double OFFX     = HyprlandAPI::intValue("plugin:hyprexpo:window_icon_offset_x") * SCALE;
    const double OFFY     = HyprlandAPI::intValue("plugin:hyprexpo:window_icon_offset_y") * SCALE;
    const bool   BG       = HyprlandAPI::intValue("plugin:hyprexpo:window_icon_bg_enable");
    const double PAD      = BG ? std::max(0.0, HyprlandAPI::intValue("plugin:hyprexpo:window_icon_padding") * SCALE) : 0.0;
    const int    ROUND    = (int)std::lround(HyprlandAPI::intValue("plugin:hyprexpo:window_icon_bg_rounding") * SCALE);
    CHyprColor   bgColor{(uint64_t)HyprlandAPI::intValue("plugin:hyprexpo:window_icon_bg_color")};
    bgColor.a *= alpha;

    const Hyprexpo::SRect TILE{tileBox.x, tileBox.y, tileBox.w, tileBox.h};
    const double          SX = tileBox.w / SOURCE->m_size.x;
    const double          SY = tileBox.h / SOURCE->m_size.y;
    for (const auto& window : Desktop::windowState()->windows()) {
        if (!windowVisibleOnWorkspace(window, WORKSPACE))
            continue;

        // Only the part of the window shown in this tile counts; off-screen columns and floats hanging off the
        // output edge must not paint over the neighbouring tile.
        const auto            WIN = window->getWindowMainSurfaceBox();
        const Hyprexpo::SRect preview{tileBox.x + (WIN.x - SOURCE->m_position.x) * SX, tileBox.y + (WIN.y - SOURCE->m_position.y) * SY, WIN.w * SX, WIN.h * SY};
        const auto            VISIBLE = Hyprexpo::intersectRects(preview, TILE);
        if (!VISIBLE)
            continue;

        const auto            BOX = Hyprexpo::windowIconBox(*VISIBLE, POSITION, MAXPX, **PRATIO, OFFX, OFFY, PAD);
        const Hyprexpo::SRect BGBOX{BOX.x - PAD, BOX.y - PAD, BOX.w + 2 * PAD, BOX.h + 2 * PAD};
        if (BOX.w < 1 || !Hyprexpo::rectContains(TILE, BGBOX))
            continue;

        const auto TEX = windowIconTexture(window, MAXPX);
        if (!TEX)
            continue;

        if (BG) {
            CBox bg{BGBOX.x, BGBOX.y, BGBOX.w, BGBOX.h};
            bg.round();
            Render::GL::g_pHyprOpenGL->renderRect(ctx, bg, bgColor, {.round = std::min(ROUND, (int)(bg.w / 2))});
        }
        CBox icon{BOX.x, BOX.y, BOX.w, BOX.h};
        Render::GL::g_pHyprOpenGL->renderTexture(ctx, TEX, icon.round(), {.a = alpha});
    }
}
