#define WLR_USE_UNSTABLE

#include <hyprland/src/Compositor.hpp>
#include <hyprland/src/config/ConfigManager.hpp>
#include <hyprland/src/desktop/DesktopTypes.hpp>
#include <hyprland/src/helpers/time/Time.hpp>
#include <hyprland/src/output/Monitor.hpp>
#include <hyprland/src/render/Renderer.hpp>
#include <hyprland/src/event/EventBus.hpp>

#include "Dispatchers.hpp"
#include "globals.hpp"
#include "IOverviewSession.hpp"
#include "OverviewCapture.hpp"
#include "WindowIcons.hpp"
#include "OverviewBackground.hpp"
#include "PluginConfig.hpp"
#include <algorithm>
#include <stdexcept>
#include <string>

#ifndef HYPREXPO_VERSION
#define HYPREXPO_VERSION "v0.0.0-dev"
#endif

// Methods
inline CFunctionHook* g_pRenderWorkspaceHook = nullptr;
inline CFunctionHook* g_pAddDamageHookA      = nullptr;
inline CFunctionHook* g_pAddDamageHookB      = nullptr;
typedef void (*origRenderWorkspace)(void*, Render::CRenderContext&, PHLMONITOR, PHLWORKSPACE, const Time::steady_tp&, const CBox&);
typedef void (*origAddDamageA)(void*, const CBox&);
typedef void (*origAddDamageB)(void*, const pixman_region32_t*);

static IOverviewSession* drawableOverview(const PHLMONITOR& monitor) {
    auto* const overview = overviewForMonitor(monitor);
    if (!overview || isRenderingOverview() || Hyprexpo::Capture::isCapturingWorkspacePreview() ||
        overview->blocksOverviewRendering() || !overview->shouldRenderOverviewForMonitor(monitor))
        return nullptr;
    return overview;
}

static void hkRenderWorkspace(void* thisptr, Render::CRenderContext& ctx, PHLMONITOR pMonitor, PHLWORKSPACE pWorkspace, const Time::steady_tp& now, const CBox& geometry) {
    if (auto* const OV = drawableOverview(pMonitor))
        OV->render(ctx);
    else
        ((origRenderWorkspace)(g_pRenderWorkspaceHook->m_original))(thisptr, ctx, pMonitor, pWorkspace, now, geometry);
}

static void notifyForeignWorkspaceDamage(const PHLMONITOR& monitor) {
    if (!monitor || isRenderingOverview() || Hyprexpo::Capture::isCapturingWorkspacePreview())
        return;
    const auto source = overviewForMonitor(monitor);
    if (source && (source->blocksDamageReporting() || source->blocksOverviewRendering()))
        return;
    forEachOverview([&](IOverviewSession& session) { session.onSourceMonitorDamage(monitor); });
}

static void hkAddDamageA(void* thisptr, const CBox& box) {
    const auto PMONITOR   = (Monitor::CMonitor*)thisptr;
    const auto PMONITORSP = PMONITOR ? PMONITOR->m_self.lock() : PHLMONITOR{};

    notifyForeignWorkspaceDamage(PMONITORSP);

    auto* const OV = overviewForMonitor(PMONITORSP);

    if (!OV || Hyprexpo::Capture::isCapturingWorkspacePreview() || !OV->shouldRenderOverviewForMonitor(PMONITORSP) || OV->blocksDamageReporting()) {
        ((origAddDamageA)g_pAddDamageHookA->m_original)(thisptr, box);
        return;
    }

    OV->onDamageReported();
}

static void hkAddDamageB(void* thisptr, const pixman_region32_t* rg) {
    const auto PMONITOR   = (Monitor::CMonitor*)thisptr;
    const auto PMONITORSP = PMONITOR ? PMONITOR->m_self.lock() : PHLMONITOR{};

    notifyForeignWorkspaceDamage(PMONITORSP);

    auto* const OV = overviewForMonitor(PMONITORSP);

    if (!OV || Hyprexpo::Capture::isCapturingWorkspacePreview() || !OV->shouldRenderOverviewForMonitor(PMONITORSP) || OV->blocksDamageReporting()) {
        ((origAddDamageB)g_pAddDamageHookB->m_original)(thisptr, rg);
        return;
    }

    OV->onDamageReported();
}

static void failNotif(const std::string& reason) {
    HyprlandAPI::addNotification(PHANDLE, "[hyprexpo] Failure in initialization: " + reason, CHyprColor{1.0, 0.2, 0.2, 1.0}, 5000);
}

APICALL EXPORT std::string PLUGIN_API_VERSION() {
    return HYPRLAND_API_VERSION;
}

APICALL EXPORT PLUGIN_DESCRIPTION_INFO PLUGIN_INIT(HANDLE handle) {
    PHANDLE = handle;

    const std::string HASH = __hyprland_api_get_hash();

    if (HASH != __hyprland_api_get_client_hash()) {
        failNotif("Version mismatch (headers ver is not equal to running hyprland ver)");
        throw std::runtime_error("[he] Version mismatch");
    }

    auto FNS = HyprlandAPI::findFunctionsByName(PHANDLE, "renderWorkspace");
    const auto renderWorkspace = std::ranges::find_if(FNS, [](const auto& function) {
        return function.demangled.contains("Render::CRenderContext&") && function.demangled.contains("CBox const&");
    });
    if (renderWorkspace == FNS.end()) {
        failNotif("no geometry renderWorkspace overload for hook");
        throw std::runtime_error("[he] No fns for hook renderWorkspace");
    }

    g_pRenderWorkspaceHook = HyprlandAPI::createFunctionHook(PHANDLE, renderWorkspace->address, (void*)hkRenderWorkspace);

    FNS = HyprlandAPI::findFunctionsByName(PHANDLE, "addDamageEPK15pixman_region32");
    if (FNS.empty()) {
        failNotif("no fns for hook addDamageEPK15pixman_region32");
        throw std::runtime_error("[he] No fns for hook addDamageEPK15pixman_region32");
    }

    g_pAddDamageHookB = HyprlandAPI::createFunctionHook(PHANDLE, FNS[0].address, (void*)hkAddDamageB);

    FNS = HyprlandAPI::findFunctionsByName(PHANDLE, "_ZN7Monitor8CMonitor9addDamageERKN9Hyprutils4Math4CBoxE");
    if (FNS.empty()) {
        failNotif("no fns for hook Monitor::CMonitor::addDamage(CBox)");
        throw std::runtime_error("[he] No fns for hook Monitor::CMonitor::addDamage(CBox)");
    }

    g_pAddDamageHookA = HyprlandAPI::createFunctionHook(PHANDLE, FNS[0].address, (void*)hkAddDamageA);

    bool success = g_pRenderWorkspaceHook->hook();
    success      = success && g_pAddDamageHookA->hook();
    success      = success && g_pAddDamageHookB->hook();

    if (!success) {
        failNotif("Failed initializing hooks");
        throw std::runtime_error("[he] Failed initializing hooks");
    }

    // Direct scanout can return before render.pre and bypass renderWorkspace.
    static auto PRECHECKS = Event::bus()->m_events.render.preChecks.listen([](PHLMONITOR pMonitor) {
        if (pMonitor && pMonitor->m_solitaryClient && drawableOverview(pMonitor))
            pMonitor->m_solitaryClient.reset();
    });

    static auto P = Event::bus()->m_events.render.pre.listen([](PHLMONITOR pMonitor) {
        if (auto* const OV = overviewForMonitor(pMonitor))
            OV->onPreRender();
    });

    static auto PMONITORREMOVED = Event::bus()->m_events.monitor.removed.listen([](PHLMONITOR monitor) {
        if (auto* const OV = overviewForMonitor(monitor))
            destroyOverview(OV);
    });

    static auto PKEY = Event::bus()->m_events.input.keyboard.key.listen([](IKeyboard::SKeyEvent event, Event::SCallbackInfo& info) {
        if (shouldCancelOverview(event)) {
            info.cancelled = true;
            closeOverviews(false);
            return;
        }

        if (shouldSelectWorkspaceFromKey(event))
            info.cancelled = true;
    });

    static auto PCFG = Event::bus()->m_events.config.reloaded.listen([]() {
        clearOverviewBackgroundCache();
        Hyprexpo::Capture::notifyOverviewCaptureConfigReload();
        clearWindowIconCache(); // picks up newly installed apps and icon theme changes
        forEachOverview([](IOverviewSession& overview) { overview.onConfigReload(); });
        syncExpoGestureFromConfig();
    });

    registerHyprexpoDispatchers();

    registerHyprexpoConfigValues();

    HyprlandAPI::reloadConfig();

    syncExpoGestureFromConfig();

    return {"hyprexpo", "hyprexpo+ with keyboard selection, labels, and borders", "sandwich", HYPREXPO_VERSION};
}

APICALL EXPORT void PLUGIN_EXIT() {
    disableExpoGestureRegistration();

    destroyAllOverviews();
    clearOverviewBackgroundCache();
    auto& ctx = g_pHyprRenderer->context();
    ctx.m_pass.removeAllOfType("COverviewPassElement");
    if (ctx.m_currentPass && ctx.m_currentPass != &ctx.m_pass)
        ctx.m_currentPass->removeAllOfType("COverviewPassElement");
    clearWindowIconCache();

    Config::mgr()->reload();
    resetDispatcherRuntime();
}
