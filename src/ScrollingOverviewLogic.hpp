#pragma once

#include "HyprexpoLogic.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace Hyprexpo::Scrolling {

enum class EDirection {
    Right,
    Left,
    Down,
    Up,
};

enum class EWorkspaceKind {
    Scrolling,
    Empty,
    Mixed,
    Terminal,
};

enum class EHitKind {
    Outside,
    Target,
    EmptyWorkspace,
    MixedWorkspace,
    TerminalWorkspace,
};

enum class EFocusDirection {
    Left,
    Right,
    Up,
    Down,
};

enum class EColumnPlacement {
    None,
    Existing,
    Before,
    After,
};

enum class EDropKind {
    Invalid,
    NoOp,
    ExistingColumn,
    NewColumnBefore,
    NewColumnAfter,
    CrossWorkspace,
    MixedFallback,
    TerminalWorkspace,
};

struct STargetSpec {
    uint64_t token      = 0;
    double   proportion = 0.0;
};

struct SColumnSpec {
    uint64_t                 token  = 0;
    double                   extent = 0.0;
    std::vector<STargetSpec> targets;
};

struct STapeSpec {
    EDirection              direction = EDirection::Right;
    std::vector<SColumnSpec> columns;
};

struct SPlacedTarget {
    uint64_t token             = 0;
    uint64_t columnToken       = 0;
    size_t   nativeColumnIndex = 0;
    size_t   nativeRowIndex    = 0;
    SRect    box;
};

struct STapeLayout {
    bool                       valid = false;
    std::string                error;
    SRect                      bounds;
    std::vector<SPlacedTarget> targets;
};

struct SWorkspaceSpec {
    int64_t        workspaceID = 0;
    EWorkspaceKind kind        = EWorkspaceKind::Scrolling;
    STapeSpec      tape;
};

struct SSceneConfig {
    double  viewportWidth      = 0.0;
    double  viewportHeight     = 0.0;
    double  rowHeight          = 0.0;
    double  rowGap             = 0.0;
    double  columnGap          = 0.0;
    int64_t terminalWorkspaceID = 0;
};

struct SPlacedWorkspace {
    int64_t        workspaceID = 0;
    EWorkspaceKind kind        = EWorkspaceKind::Scrolling;
    EDirection     direction   = EDirection::Right;
    SRect          box;
};

struct SSceneTarget : SPlacedTarget {
    int64_t workspaceID = 0;
    bool    floating    = false; // window grid only: a floating window has no native column
};

struct SScene {
    bool                          valid = false;
    std::string                   error;
    double                        contentHeight = 0.0;
    std::vector<SPlacedWorkspace> workspaces;
    std::vector<SSceneTarget>     targets;
};

struct SHitResult {
    EHitKind kind        = EHitKind::Outside;
    int64_t  workspaceID = 0;
    uint64_t targetToken = 0;
    size_t   columnIndex = 0;
    size_t   rowIndex    = 0;
};

struct SFocusRef {
    EHitKind kind        = EHitKind::Outside;
    int64_t  workspaceID = 0;
    uint64_t targetToken = 0;
};

struct SDropSource {
    int64_t workspaceID             = 0;
    size_t  columnIndex             = 0;
    size_t  rowIndex                = 0;
    bool    sourceColumnWillDisappear = false;
};

struct SDropIntent {
    EDropKind       kind                  = EDropKind::Invalid;
    EColumnPlacement placement            = EColumnPlacement::None;
    int64_t          workspaceID           = 0;
    size_t           columnIndex           = 0;
    size_t           adjustedColumnIndex   = 0;
    size_t           rowIndex              = 0;
    // Window grid only: the preview the drop is placed against, and whether it
    // lands on that preview's trailing side (right for a new column, below for a stack).
    uint64_t         anchorToken           = 0;
    bool             anchorTrailing        = false;
};

struct SCaptureRequest {
    uint64_t token  = 0;
    uint32_t width  = 0;
    uint32_t height = 0;
};

struct SCaptureAllocation {
    uint64_t token   = 0;
    uint32_t width   = 0;
    uint32_t height  = 0;
    bool     capture = false;
};

struct SCapturePlan {
    bool                            valid = false;
    int                             multiplier = 4;
    uint64_t                        budgetPixels = 0;
    double                          scale = 0.0;
    std::vector<SCaptureAllocation> allocations;
};

// How a scrolling session presents its scene. A new presentation adds a value
// here, a traits row below and a scene builder case; every other behavioral
// difference is read from the traits so it is declared in one place.
enum class EScenePresentation {
    Tape,
    WindowGrid,
};

struct SPresentationTraits {
    bool siblingWorkspaceRows     = true;  // other workspaces on the monitor become rows
    bool terminalRow              = true;  // the tape builder allocates a "next empty workspace" row
    bool dragEnabled              = true;  // presses can become positional window drags
    bool numberBadges             = false; // targets carry 1-9/0 badges in scene order
    bool indexSelectsTargets      = false; // kb_selecti/digits pick targets (else workspace rows)
    bool floatingTargetsNavigable = false; // floating windows are scene targets rather than overlays
    bool gridDropSides            = false; // drop sides are the preview's screen left/right, not the tape axis
};

constexpr SPresentationTraits presentationTraits(EScenePresentation presentation) {
    switch (presentation) {
        case EScenePresentation::WindowGrid:
            return {.siblingWorkspaceRows = false, .terminalRow = false, .dragEnabled = true, .numberBadges = true, .indexSelectsTargets = true, .floatingTargetsNavigable = true,
                    .gridDropSides = true};
        case EScenePresentation::Tape: break;
    }
    return {};
}

EScenePresentation presentationForSessionKind(Hyprexpo::EOverviewSessionKind kind);

struct SWindowGridItem {
    uint64_t token             = 0;
    SSize    size;
    size_t   nativeColumnIndex = 0;
    size_t   nativeRowIndex    = 0;
    bool     floating          = false;
};

struct SWindowGridConfig {
    double     viewportWidth  = 0.0;
    double     viewportHeight = 0.0;
    double     margin         = 0.0;
    double     gap            = 0.0;
    int        columns        = 0;
    EDirection direction      = EDirection::Right; // the workspace's native scroll direction
};

struct SOverviewTransition {
    double progress = 0.0;
    double opacity  = 0.0;
    double scale    = 0.9;
    double offsetY  = 0.0;
};

STapeLayout layoutTape(const STapeSpec& tape, SPoint origin, double crossExtent, double gap);
SScene      buildScene(const std::vector<SWorkspaceSpec>& workspaces, int64_t activeWorkspaceID, const SSceneConfig& config);
// One workspace's windows as a fixed grid that fits the viewport; columns <= 0 picks ceil(sqrt(n)).
int         windowGridColumns(size_t count, int requestedColumns);
// Grid reading order (left to right, then down) follows the tape as it appears on screen:
// native columns in visual order for the scroll direction, column rows in native order,
// floating windows last in their given order.
std::vector<SWindowGridItem> orderWindowGridItems(std::vector<SWindowGridItem> items, EDirection direction);
SScene      buildWindowGridScene(int64_t workspaceID, const std::vector<SWindowGridItem>& items, const SWindowGridConfig& config);
double      initialPan(const SScene& scene, int64_t activeWorkspaceID, double viewportHeight);
double      clampPan(const SScene& scene, double pan, double viewportHeight);
double      panBy(const SScene& scene, double currentPan, double delta, double viewportHeight);
SHitResult  hitTest(const SScene& scene, SPoint viewportPoint, double pan);
SFocusRef   moveFocus(const SScene& scene, const SFocusRef& current, EFocusDirection direction);
SFocusRef   focusAfterRefresh(const SScene& scene, const SFocusRef& current, int64_t activeWorkspaceID);
size_t      adjustDestinationColumnIndex(size_t sourceColumn, size_t destinationColumn, bool sourceColumnRemoved);
SDropIntent resolveDrop(const SScene& scene, const SDropSource& source, SPoint viewportPoint, double pan, double edgeFraction = 0.2);
// Window grid drop: the outer quarters of a tiled preview insert a new column on
// that screen side (mapped through the tape direction to native before/after);
// the middle stacks into the preview's column above or below it. Floating
// previews and the grid background are never drop targets.
SDropIntent resolveWindowGridDrop(const SScene& scene, const SDropSource& source, SPoint viewportPoint, double pan, double edgeFraction = 0.25);
// Presses on floating window grid previews select but never drag.
bool        targetDraggable(const SScene& scene, const SHitResult& hit);
SCapturePlan planCaptureBudget(uint32_t monitorWidth, uint32_t monitorHeight, int multiplier, const std::vector<SCaptureRequest>& requests);
std::optional<SRect> fitWindowPreview(SSize windowPixels, SSize capturePixels);
SOverviewTransition overviewTransition(double progress, SSize viewport);
SRect                applyOverviewTransition(SRect box, SSize viewport, const SOverviewTransition& transition);
double               transitionForSwipe(bool closing, double swipeDelta, double distance);

}
