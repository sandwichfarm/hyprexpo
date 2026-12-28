#include "HyprexpoLogic.hpp"

#include "HyprexpoConfig.hpp"

#include <algorithm>
#include <charconv>
#include <cctype>
#include <cmath>
#include <limits>
#include <string_view>
#include <tuple>
#include <utility>

namespace Hyprexpo {

std::vector<int64_t> absoluteWorkspaceIDs(int64_t first, size_t count, int64_t cap) {
    std::vector<int64_t> ids(count, -1);
    if (first <= 0)
        return ids;
    for (size_t i = 0; i < count; ++i) {
        if (i > static_cast<uint64_t>(std::numeric_limits<int64_t>::max() - first))
            break;
        const auto id = first + static_cast<int64_t>(i);
        if (cap > 0 && id > cap)
            break;
        ids[i] = id;
    }
    return ids;
}

bool shouldRefreshSourceWorkspace(bool belongsToSource, bool visible, bool wasActive, bool hasPinned, bool hadPinned) {
    return belongsToSource && (visible || wasActive || hasPinned || hadPinned);
}

std::string trimString(std::string value) {
    while (!value.empty() && std::isspace(static_cast<unsigned char>(value.front())))
        value.erase(value.begin());
    while (!value.empty() && std::isspace(static_cast<unsigned char>(value.back())))
        value.pop_back();
    return value;
}

std::string lowerString(std::string value) {
    std::transform(value.begin(), value.end(), value.begin(), [](unsigned char c) { return std::tolower(c); });
    return value;
}

std::vector<std::string> splitCommaList(const std::string& value) {
    std::vector<std::string> entries;
    size_t                   start = 0;

    while (start <= value.size()) {
        size_t comma = value.find(',', start);
        if (comma == std::string::npos)
            comma = value.size();

        entries.push_back(trimString(value.substr(start, comma - start)));

        if (comma == value.size())
            break;
        start = comma + 1;
    }

    return entries;
}

SGridShape computeDynamicGridShape(int visibleCount) {
    if (visibleCount <= 0)
        return {1, 1};

    const int cols = std::max(1, static_cast<int>(std::ceil(std::sqrt(static_cast<double>(visibleCount)))));
    int       rows = static_cast<int>(std::ceil(static_cast<double>(visibleCount) / cols));
    if (visibleCount > 1 && rows < 2)
        rows = 2;

    return {cols, rows};
}

std::optional<std::vector<int64_t>> expandDynamicWorkspaceIDs(const std::vector<int64_t>& workspaceIDs, bool fillGaps, std::size_t maxExpandedWorkspaces) {
    std::vector<int64_t> normalized = workspaceIDs;
    std::sort(normalized.begin(), normalized.end());
    normalized.erase(std::unique(normalized.begin(), normalized.end()), normalized.end());

    if (!fillGaps || normalized.empty())
        return normalized;
    if (maxExpandedWorkspaces == 0)
        return std::nullopt;

    // Named workspaces have no positive ID, so only numbered ones define the range to fill.
    const auto firstNumbered = std::upper_bound(normalized.begin(), normalized.end(), int64_t{0});
    if (firstNumbered == normalized.end())
        return normalized;

    const int64_t  minID = *firstNumbered;
    const int64_t  maxID = normalized.back();
    const __int128 expandedCountWide = static_cast<__int128>(maxID) - static_cast<__int128>(minID) + 1;
    if (expandedCountWide <= 0 || expandedCountWide > static_cast<__int128>(maxExpandedWorkspaces))
        return std::nullopt;

    const std::size_t expandedCount = static_cast<std::size_t>(expandedCountWide);
    std::vector<int64_t> expanded(normalized.begin(), firstNumbered);
    expanded.reserve(expanded.size() + expandedCount);
    for (std::size_t offset = 0; offset < expandedCount; ++offset)
        expanded.push_back(minID + static_cast<int64_t>(offset));

    return expanded;
}

bool includeInDynamicGrid(int64_t workspaceID, int windowCount, bool skipEmpty) {
    return windowCount > 0 || (!skipEmpty && workspaceID > 0);
}

std::vector<int64_t> clampDynamicWorkspaceIDs(std::vector<int64_t> workspaceIDs, int64_t currentWorkspaceID, std::size_t maxWorkspaces) {
    if (workspaceIDs.size() <= maxWorkspaces)
        return workspaceIDs;

    const auto limit       = workspaceIDs.begin() + static_cast<std::ptrdiff_t>(maxWorkspaces);
    const bool currentLost = std::find(limit, workspaceIDs.end(), currentWorkspaceID) != workspaceIDs.end();
    workspaceIDs.erase(limit, workspaceIDs.end());
    if (currentLost && !workspaceIDs.empty())
        workspaceIDs.back() = currentWorkspaceID;

    return workspaceIDs;
}

SSize aspectCorrectTileSize(double screenW, double screenH, int cols, int rows, double gap) {
    if (screenW <= 0.0 || screenH <= 0.0 || cols <= 0 || rows <= 0)
        return {};

    const double safeGap = std::max(0.0, gap);
    const double monAspect = screenW / screenH;
    const double maxTileW  = std::max(0.0, (screenW - safeGap * (cols - 1)) / cols);
    const double maxTileH  = std::max(0.0, (screenH - safeGap * (rows - 1)) / rows);

    if (maxTileW <= 0.0 || maxTileH <= 0.0 || monAspect <= 0.0)
        return {0.0, 0.0};

    const double cellAspect = maxTileW / maxTileH;
    if (cellAspect > monAspect)
        return {maxTileH * monAspect, maxTileH};

    return {maxTileW, maxTileW / monAspect};
}

STileLayout computeTileLayout(int index, int visibleCount, SGridShape shape, SSize total, double gap, bool centerPartialRows) {
    STileLayout layout;

    if (visibleCount <= 0 || index < 0 || index >= visibleCount)
        return layout;

    shape.cols = std::max(1, shape.cols);
    shape.rows = std::max(1, shape.rows);

    const SSize tileSize = aspectCorrectTileSize(total.w, total.h, shape.cols, shape.rows, gap);
    const int   row      = index / shape.cols;
    const int   col      = index % shape.cols;

    const int    occupiedRows = std::max(1, static_cast<int>(std::ceil(static_cast<double>(visibleCount) / shape.cols)));
    const int    lastRow      = occupiedRows - 1;
    const int    tilesInLastRow = visibleCount % shape.cols == 0 ? shape.cols : visibleCount % shape.cols;
    const double stepX        = tileSize.w + gap;
    const double stepY        = tileSize.h + gap;
    const double gridW        = shape.cols * tileSize.w + (shape.cols - 1) * gap;
    const double gridH        = occupiedRows * tileSize.h + (occupiedRows - 1) * gap;
    const double baseX        = (total.w - gridW) / 2.0;
    const double baseY        = (total.h - gridH) / 2.0;

    double x = baseX + col * stepX;
    const double y = baseY + row * stepY;

    if (centerPartialRows && row == lastRow && tilesInLastRow < shape.cols) {
        const double rowW = tilesInLastRow * tileSize.w + (tilesInLastRow - 1) * gap;
        x                 = (total.w - rowW) / 2.0 + col * stepX;
    }

    layout.box = {x, y, tileSize.w, tileSize.h};
    layout.row = row;
    layout.col = col;
    return layout;
}

int tileIndexAtPoint(double x, double y, int visibleCount, SGridShape shape, SSize total, double gap, bool centerPartialRows) {
    for (int i = 0; i < visibleCount; ++i) {
        const auto layout = computeTileLayout(i, visibleCount, shape, total, gap, centerPartialRows);
        if (x >= layout.box.x && x < layout.box.x + layout.box.w && y >= layout.box.y && y < layout.box.y + layout.box.h)
            return i;
    }

    return -1;
}

static bool validRect(const SRect& rect) {
    return rect.w > 0.0 && rect.h > 0.0;
}

static double intervalDistance(double a0, double a1, double b0, double b1) {
    if (a1 < b0)
        return b0 - a1;
    if (b1 < a0)
        return a0 - b1;
    return 0.0;
}

std::optional<STileTarget> selectDirectionalTile(const SRect& source, EDirection direction, const std::vector<SGlobalTile>& candidates) {
    if (!validRect(source))
        return std::nullopt;

    const double sourceCenterX = source.x + source.w / 2.0;
    const double sourceCenterY = source.y + source.h / 2.0;
    std::optional<STileTarget> best;
    auto bestRank = std::tuple{std::numeric_limits<double>::infinity(), std::numeric_limits<double>::infinity(), std::numeric_limits<double>::infinity()};

    for (const auto& candidate : candidates) {
        if (candidate.overviewKey == 0 || candidate.tileIndex < 0 || !validRect(candidate.overviewGlobal) || !validRect(candidate.tileGlobal))
            continue;

        const double candidateCenterX = candidate.tileGlobal.x + candidate.tileGlobal.w / 2.0;
        const double candidateCenterY = candidate.tileGlobal.y + candidate.tileGlobal.h / 2.0;
        double       forward          = 0.0;
        double       perpendicular    = 0.0;
        double       centerDistance   = 0.0;

        switch (direction) {
            case EDirection::Left:
                if (candidate.tileGlobal.x + candidate.tileGlobal.w > source.x)
                    continue;
                forward        = std::max(0.0, source.x - (candidate.tileGlobal.x + candidate.tileGlobal.w));
                perpendicular  = intervalDistance(source.y, source.y + source.h, candidate.tileGlobal.y, candidate.tileGlobal.y + candidate.tileGlobal.h);
                centerDistance = std::abs(candidateCenterY - sourceCenterY);
                break;
            case EDirection::Right:
                if (candidate.tileGlobal.x < source.x + source.w)
                    continue;
                forward        = std::max(0.0, candidate.tileGlobal.x - (source.x + source.w));
                perpendicular  = intervalDistance(source.y, source.y + source.h, candidate.tileGlobal.y, candidate.tileGlobal.y + candidate.tileGlobal.h);
                centerDistance = std::abs(candidateCenterY - sourceCenterY);
                break;
            case EDirection::Up:
                if (candidate.tileGlobal.y + candidate.tileGlobal.h > source.y)
                    continue;
                forward        = std::max(0.0, source.y - (candidate.tileGlobal.y + candidate.tileGlobal.h));
                perpendicular  = intervalDistance(source.x, source.x + source.w, candidate.tileGlobal.x, candidate.tileGlobal.x + candidate.tileGlobal.w);
                centerDistance = std::abs(candidateCenterX - sourceCenterX);
                break;
            case EDirection::Down:
                if (candidate.tileGlobal.y < source.y + source.h)
                    continue;
                forward        = std::max(0.0, candidate.tileGlobal.y - (source.y + source.h));
                perpendicular  = intervalDistance(source.x, source.x + source.w, candidate.tileGlobal.x, candidate.tileGlobal.x + candidate.tileGlobal.w);
                centerDistance = std::abs(candidateCenterX - sourceCenterX);
                break;
        }

        const auto rank = std::tuple{forward, perpendicular, centerDistance};
        if (!best || rank < bestRank) {
            best     = STileTarget{candidate.overviewKey, candidate.tileIndex};
            bestRank = rank;
        }
    }

    return best;
}

std::optional<STileHit> hitTestGlobalTile(const SPoint& point, const std::vector<SGlobalTile>& tiles) {
    for (const auto& tile : tiles) {
        if (tile.overviewKey == 0 || tile.tileIndex < 0 || !validRect(tile.overviewGlobal) || !validRect(tile.tileGlobal))
            continue;
        if (point.x < tile.tileGlobal.x || point.x >= tile.tileGlobal.x + tile.tileGlobal.w || point.y < tile.tileGlobal.y || point.y >= tile.tileGlobal.y + tile.tileGlobal.h)
            continue;

        return STileHit{
            .overviewKey = tile.overviewKey,
            .tileIndex   = tile.tileIndex,
            .pointLocal  = {point.x - tile.overviewGlobal.x, point.y - tile.overviewGlobal.y},
        };
    }

    return std::nullopt;
}

static bool containsMonitorKey(const std::vector<uint64_t>& keys, uint64_t key) {
    return key != 0 && std::find(keys.begin(), keys.end(), key) != keys.end();
}

static void appendMonitorKey(std::vector<uint64_t>& keys, uint64_t key) {
    if (key != 0 && !containsMonitorKey(keys, key))
        keys.push_back(key);
}

static SOverviewDragTransition cleanupOverviewDrag(const SOverviewDragState& state) {
    if (!state.active)
        return {.next = state, .drop = std::nullopt, .cleanupMonitorKeys = {}, .accepted = false, .cleanup = false};

    return {
        .next               = {},
        .drop               = std::nullopt,
        .cleanupMonitorKeys = state.affectedMonitorKeys,
        .accepted           = true,
        .cleanup            = true,
    };
}

SOverviewDragTransition transitionOverviewDrag(const SOverviewDragState& state, const SOverviewDragEvent& event, const std::vector<uint64_t>& liveMonitorKeys) {
    if (event.type == EOverviewDragEventType::Press) {
        if (state.active || event.tileIndex < 0 || event.windowKey == 0 || !containsMonitorKey(liveMonitorKeys, event.monitorKey))
            return {.next = state, .drop = std::nullopt, .cleanupMonitorKeys = {}, .accepted = false, .cleanup = false};

        SOverviewDragState next;
        next.active           = true;
        next.sourceMonitorKey = event.monitorKey;
        next.sourceTileIndex  = event.tileIndex;
        next.windowKey        = event.windowKey;
        appendMonitorKey(next.affectedMonitorKeys, event.monitorKey);
        return {.next = std::move(next), .drop = std::nullopt, .cleanupMonitorKeys = {}, .accepted = true, .cleanup = false};
    }

    if (!state.active)
        return {.next = state, .drop = std::nullopt, .cleanupMonitorKeys = {}, .accepted = false, .cleanup = false};

    if (event.type == EOverviewDragEventType::Cancel || event.type == EOverviewDragEventType::AllClose)
        return cleanupOverviewDrag(state);

    const bool sourceLive = containsMonitorKey(liveMonitorKeys, state.sourceMonitorKey);
    const bool targetLive = state.targetMonitorKey == 0 || containsMonitorKey(liveMonitorKeys, state.targetMonitorKey);
    if (!sourceLive || !targetLive)
        return cleanupOverviewDrag(state);

    if (event.type == EOverviewDragEventType::MonitorDestroyed) {
        if (!containsMonitorKey(state.affectedMonitorKeys, event.monitorKey))
            return {.next = state, .drop = std::nullopt, .cleanupMonitorKeys = {}, .accepted = false, .cleanup = false};
        return cleanupOverviewDrag(state);
    }

    if (event.type == EOverviewDragEventType::Move) {
        auto next  = state;
        next.moved = true;
        return {.next = std::move(next), .drop = std::nullopt, .cleanupMonitorKeys = {}, .accepted = true, .cleanup = false};
    }

    if (event.type == EOverviewDragEventType::Target) {
        if (event.monitorKey == 0) {
            auto next             = state;
            next.targetMonitorKey = 0;
            next.targetTileIndex  = -1;
            return {.next = std::move(next), .drop = std::nullopt, .cleanupMonitorKeys = {}, .accepted = true, .cleanup = false};
        }
        if (event.tileIndex < 0 || !containsMonitorKey(liveMonitorKeys, event.monitorKey))
            return {.next = state, .drop = std::nullopt, .cleanupMonitorKeys = {}, .accepted = false, .cleanup = false};

        auto next             = state;
        next.targetMonitorKey = event.monitorKey;
        next.targetTileIndex  = event.tileIndex;
        appendMonitorKey(next.affectedMonitorKeys, event.monitorKey);
        return {.next = std::move(next), .drop = std::nullopt, .cleanupMonitorKeys = {}, .accepted = true, .cleanup = false};
    }

    if (event.type == EOverviewDragEventType::Release) {
        auto transition = cleanupOverviewDrag(state);
        if (state.moved && state.targetTileIndex >= 0 && containsMonitorKey(liveMonitorKeys, state.targetMonitorKey) &&
            (state.sourceMonitorKey != state.targetMonitorKey || state.sourceTileIndex != state.targetTileIndex)) {
            transition.drop = SOverviewDropIntent{
                .sourceMonitorKey = state.sourceMonitorKey,
                .sourceTileIndex  = state.sourceTileIndex,
                .targetMonitorKey = state.targetMonitorKey,
                .targetTileIndex  = state.targetTileIndex,
                .windowKey        = state.windowKey,
            };
        }
        return transition;
    }

    return {.next = state, .drop = std::nullopt, .cleanupMonitorKeys = {}, .accepted = false, .cleanup = false};
}

int clampGridColumns(int64_t columns) {
    return static_cast<int>(std::clamp<int64_t>(columns, HyprexpoConfig::COLUMNS_MIN, HyprexpoConfig::COLUMNS_MAX));
}

SGridShape computeFixedGridShape(int64_t columns, int64_t rows) {
    const int cols = clampGridColumns(columns);
    return {cols, rows > 0 ? clampGridColumns(rows) : cols};
}

CGridScroll::CGridScroll(SGridShape shape, int64_t rowsPerStep, int64_t first, int64_t active, int64_t cap, Resolver resolve) : m_resolve(std::move(resolve)) {
    constexpr int64_t MAX_ID = std::numeric_limits<uint32_t>::max();
    shape       = computeFixedGridShape(shape.cols, shape.rows);
    m_capacity  = shape.cols * shape.rows;
    m_columns   = shape.cols;
    m_wheelRows = std::clamp<int64_t>(rowsPerStep, 1, shape.rows);
    m_cap       = cap > 0 ? std::min(cap, MAX_ID) : MAX_ID;

    // A monitor can skip IDs owned by other outputs. Count positions, never
    // subtract workspace IDs. A failed lookup past the last ID ends the range.
    const auto countThrough = [this](int64_t id) {
        if (id <= 0 || m_resolve(id) == id)
            return std::max<int64_t>(0, id);
        int64_t lo = 0, hi = id;
        while (lo + 1 < hi) {
            const auto mid = lo + (hi - lo) / 2;
            const auto ws  = m_resolve(mid);
            if (ws > 0 && ws <= id)
                lo = mid;
            else
                hi = mid;
        }
        return lo;
    };
    m_first = countThrough(std::clamp<int64_t>(first, 1, MAX_ID) - 1) + 1;
    const auto topRowFor = [&](int64_t id) {
        const auto beyond = std::max<int64_t>(0, countThrough(id) - m_first + 1 - m_capacity);
        return (beyond + m_columns - 1) / m_columns;
    };
    m_lastTopRow = topRowFor(m_cap);
    if (active >= first && active <= m_cap)
        m_topRow = ((topRowFor(active) + m_wheelRows - 1) / m_wheelRows) * m_wheelRows;
}

bool CGridScroll::advance(int64_t steps, int rows) {
    // The keyboard can leave a page-sized wheel step between page boundaries.
    // Stop at the first step revealing the last row, even on a partial page.
    if (steps > 0) {
        if (m_topRow >= m_lastTopRow)
            return false;
        steps = std::min(steps, (m_lastTopRow - m_topRow + rows - 1) / rows);
    }
    const auto next = std::max<int64_t>(0, m_topRow + steps * rows);
    return std::exchange(m_topRow, next) != next;
}

bool CGridScroll::moveRow(int direction) {
    m_remainder = 0;
    return advance(direction, 1);
}

bool CGridScroll::wheel(int32_t discrete, double delta) {
    // Wayland value120 may arrive in fractions of a detent or several at
    // once. Smooth-only virtual wheels report 15 units per detent.
    constexpr double MAX_UNITS = std::numeric_limits<int32_t>::max();
    int64_t units = discrete;
    if (!units && std::isfinite(delta))
        units = std::llround(std::clamp(delta * 8, -MAX_UNITS, MAX_UNITS));
    if (!units)
        return false;
    if ((units < 0) != (m_remainder < 0))
        m_remainder = 0;
    units += m_remainder;
    m_remainder = units % 120;
    return advance(units / 120, m_wheelRows);
}

std::vector<int64_t> CGridScroll::visibleIDs() const {
    std::vector<int64_t> ids(m_capacity, -1);
    const auto start = m_first + m_topRow * m_columns;
    for (int i = 0; i < m_capacity && start + i <= m_cap; ++i) {
        const auto id = m_resolve(start + i);
        if (id <= 0 || id > m_cap)
            break;
        ids[i] = id;
    }
    return ids;
}

int gridColumnsToIncludeWorkspace(int configuredColumns, int firstWorkspaceID, int activeWorkspaceID, int maxColumns, int fixedRows) {
    const int cap  = std::max(HyprexpoConfig::COLUMNS_MIN, maxColumns);
    const int rows = fixedRows > 0 ? clampGridColumns(fixedRows) : 0;
    int       cols = std::clamp(configuredColumns, HyprexpoConfig::COLUMNS_MIN, cap);

    if (activeWorkspaceID <= firstWorkspaceID)
        return cols;

    const long long needed = static_cast<long long>(activeWorkspaceID) - firstWorkspaceID + 1;
    while (static_cast<long long>(cols) * (rows > 0 ? rows : cols) < needed && cols < cap)
        ++cols;

    return cols;
}

std::size_t centeredWorkspaceBacktrack(std::size_t tileCount, int64_t activeWorkspaceID, std::optional<int64_t> lowestExistingID,
                                       std::optional<int64_t> highestExistingID) {
    if (tileCount == 0)
        return 0;

    const std::size_t centerTarget = tileCount / 2;
    if (!lowestExistingID || !highestExistingID)
        return centerTarget > 0 ? centerTarget - 1 : 0;
    if (*lowestExistingID > *highestExistingID || activeWorkspaceID < *lowestExistingID || activeWorkspaceID > *highestExistingID)
        return centerTarget;

    const __int128 lastOffset      = static_cast<__int128>(tileCount - 1);
    const __int128 roomBefore      = static_cast<__int128>(activeWorkspaceID) - static_cast<__int128>(*lowestExistingID);
    const __int128 roomAfter       = static_cast<__int128>(*highestExistingID) - static_cast<__int128>(activeWorkspaceID);
    const __int128 maxBacktrack    = std::min(lastOffset, roomBefore);
    const __int128 minBacktrack    = std::max<__int128>(0, lastOffset - roomAfter);
    const __int128 boundedTarget   = std::min(maxBacktrack, std::max(static_cast<__int128>(centerTarget), minBacktrack));

    return static_cast<std::size_t>(boundedTarget);
}

static std::string_view trimWorkspaceToken(std::string_view token) {
    while (!token.empty() && std::isspace(static_cast<unsigned char>(token.front())))
        token.remove_prefix(1);
    while (!token.empty() && std::isspace(static_cast<unsigned char>(token.back())))
        token.remove_suffix(1);
    return token;
}

static std::optional<int64_t> parseReservedWorkspaceID(std::string_view token) {
    token = trimWorkspaceToken(token);
    if (token.empty() || !std::all_of(token.begin(), token.end(), [](unsigned char c) { return std::isdigit(c) != 0; }))
        return std::nullopt;

    int64_t    id     = 0;
    const auto result = std::from_chars(token.data(), token.data() + token.size(), id);
    if (result.ec != std::errc{} || result.ptr != token.data() + token.size() || id < 1)
        return std::nullopt;

    return id;
}

std::optional<SWorkspaceIDRange> workspaceRuleIDRange(const std::string& workspaceString) {
    const auto selector = trimWorkspaceToken(workspaceString);
    if (const auto id = parseReservedWorkspaceID(selector))
        return SWorkspaceIDRange{*id, *id};

    // Only a bare range selector reserves IDs; compound selectors such as r[1-5]w[1] describe
    // window state rather than a monitor's workspace plan.
    if (!selector.starts_with("r[") || !selector.ends_with("]"))
        return std::nullopt;

    const auto body = selector.substr(2, selector.size() - 3);
    const auto dash = body.find('-');
    if (dash == std::string_view::npos)
        return std::nullopt;

    const auto from = parseReservedWorkspaceID(body.substr(0, dash));
    const auto to   = parseReservedWorkspaceID(body.substr(dash + 1));
    if (!from || !to || *to < *from)
        return std::nullopt;

    return SWorkspaceIDRange{*from, *to};
}

int tileIndexFromPoint(double x, double y, double width, double height, int sideLength) {
    if (width <= 0 || height <= 0 || sideLength <= 0)
        return -1;

    const int safeSide = clampGridColumns(sideLength);
    const int hx       = std::clamp(static_cast<int>(x / width * safeSide), 0, safeSide - 1);
    const int hy       = std::clamp(static_cast<int>(y / height * safeSide), 0, safeSide - 1);
    return hx + hy * safeSide;
}

int numberKeyToVisibleIndex(int number) {
    if (number == 0)
        return 9;
    if (number < 1 || number > 9)
        return -1;

    return number - 1;
}

ENumberKeyMode numberKeyModeFromString(const std::string& mode) {
    const auto normalized = lowerString(trimString(mode));
    if (normalized == "index")
        return ENumberKeyMode::Index;
    if (normalized == "passthrough")
        return ENumberKeyMode::Passthrough;

    return ENumberKeyMode::Workspace;
}

bool shouldAbortOverviewCloseForWorkspaceMove(bool windowPinned, bool movedOnOverviewMonitor) {
    return !windowPinned && movedOnOverviewMonitor;
}

EOverviewModePreference overviewModePreferenceFromString(const std::string& mode) {
    const auto normalized = lowerString(trimString(mode));
    if (normalized == "grid")
        return EOverviewModePreference::Grid;

    return EOverviewModePreference::Auto;
}

SDropIntentGeometry computeDropIntentGeometry(const SDropIntentInput& input) {
    SDropIntentGeometry geometry;

    if (!input.targetValid || input.targetTileLocal.w <= 0.0 || input.targetTileLocal.h <= 0.0 || input.workspaceSize.w <= 0.0 || input.workspaceSize.h <= 0.0 || input.windowSize.w <= 0.0 ||
        input.windowSize.h <= 0.0)
        return geometry;

    const double ratioX = std::clamp((input.pointerLocal.x - input.targetTileLocal.x) / input.targetTileLocal.w, 0.0, 1.0);
    const double ratioY = std::clamp((input.pointerLocal.y - input.targetTileLocal.y) / input.targetTileLocal.h, 0.0, 1.0);
    const double scaleX = input.targetTileLocal.w / input.workspaceSize.w;
    const double scaleY = input.targetTileLocal.h / input.workspaceSize.h;

    const double minSize = std::max(0.0, input.minProxySize);
    const double proxyW  = std::clamp(input.windowSize.w * scaleX, std::min(input.targetTileLocal.w, minSize), input.targetTileLocal.w);
    const double proxyH  = std::clamp(input.windowSize.h * scaleY, std::min(input.targetTileLocal.h, minSize), input.targetTileLocal.h);
    const double pointX  = input.targetTileLocal.x + ratioX * input.targetTileLocal.w;
    const double pointY  = input.targetTileLocal.y + ratioY * input.targetTileLocal.h;

    // proxyW/proxyH are clamped to at most the tile size above, so `tile.x + tile.w - proxyW` is
    // algebraically >= tile.x. In floating point it is not: when the dragged window is at least as
    // large as the tile the proxy clamps to exactly tile.w/tile.h, and the subtraction can land an
    // ULP below tile.x. Passing that as clamp()'s upper bound is UB, and libstdc++ builds with
    // assertions enabled turn it into an abort() that takes the whole compositor down mid-render.
    const double maxProxyX = std::max(input.targetTileLocal.x, input.targetTileLocal.x + input.targetTileLocal.w - proxyW);
    const double maxProxyY = std::max(input.targetTileLocal.y, input.targetTileLocal.y + input.targetTileLocal.h - proxyH);

    geometry.valid                = true;
    geometry.targetWorkspacePoint = {ratioX * input.workspaceSize.w, ratioY * input.workspaceSize.h};
    geometry.targetProxyLocal     = {
        std::clamp(pointX - input.grabOffset.x * scaleX, input.targetTileLocal.x, maxProxyX),
        std::clamp(pointY - input.grabOffset.y * scaleY, input.targetTileLocal.y, maxProxyY),
        proxyW,
        proxyH,
    };

    return geometry;
}

SGestureSyncDecision evaluateGestureSync(const SGestureConfig& config) {
    if (config.fingers == 0)
        return {};

    if (config.fingers < 2 || config.fingers > 9)
        return {.error = "gesture_fingers must be 0 (disabled) or 2-9, got " + std::to_string(config.fingers)};

    if (!config.directionValid)
        return {.error = "gesture_direction '" + config.direction + "' is not a valid trackpad direction"};

    return {.registerGesture = true, .error = ""};
}

// Hyprland 0.56 exposes plugin strings as const char*.
std::string decodeConfigString(const void* dataptr, bool underlyingIsStdString, const std::string& fallback) {
    if (!dataptr)
        return fallback;

    if (underlyingIsStdString) {
        auto* const* ptr = reinterpret_cast<std::string* const*>(dataptr);
        return ptr && *ptr ? **ptr : fallback;
    }

    auto* const* ptr = reinterpret_cast<const char* const*>(dataptr);
    return ptr && *ptr ? std::string{*ptr} : fallback;
}

std::string fallbackTokenForVisibleIndex(int visibleIndex) {
    if (visibleIndex < 0)
        return "";
    if (visibleIndex < 9)
        return std::to_string(visibleIndex + 1);
    if (visibleIndex == 9)
        return "0";
    if (visibleIndex < 36)
        return std::string(1, static_cast<char>('a' + visibleIndex - 10));

    return "";
}

int fallbackTokenToVisibleIndex(const std::string& token) {
    const auto normalized = lowerString(trimString(token));
    if (normalized.size() != 1)
        return -1;

    const char c = normalized[0];
    if (c >= '1' && c <= '9')
        return c - '1';
    if (c == '0')
        return 9;
    if (c >= 'a' && c <= 'z')
        return 10 + c - 'a';

    return -1;
}

static int hexTo(char c) {
    if (c >= '0' && c <= '9')
        return c - '0';
    if (c >= 'a' && c <= 'f')
        return 10 + (c - 'a');
    if (c >= 'A' && c <= 'F')
        return 10 + (c - 'A');
    return -1;
}

static bool parseHexByte(const std::string& value, size_t index, int& out) {
    if (index + 1 >= value.size())
        return false;

    const int hi = hexTo(value[index]);
    const int lo = hexTo(value[index + 1]);
    if (hi < 0 || lo < 0)
        return false;

    out = (hi << 4) | lo;
    return true;
}

bool parseHexRGBA8(const std::string& value, SColorRGBA& out) {
    const std::string hex = trimString(value);
    if (hex.size() != 8)
        return false;

    int r = 0, g = 0, b = 0, a = 0;
    if (!parseHexByte(hex, 0, r) || !parseHexByte(hex, 2, g) || !parseHexByte(hex, 4, b) || !parseHexByte(hex, 6, a))
        return false;

    out = SColorRGBA{r / 255.F, g / 255.F, b / 255.F, a / 255.F};
    return true;
}

static bool parseHexARGB8(const std::string& value, SColorRGBA& out) {
    const std::string hex = trimString(value);
    if (hex.size() != 8)
        return false;

    int a = 0, r = 0, g = 0, b = 0;
    if (!parseHexByte(hex, 0, a) || !parseHexByte(hex, 2, r) || !parseHexByte(hex, 4, g) || !parseHexByte(hex, 6, b))
        return false;

    out = SColorRGBA{r / 255.F, g / 255.F, b / 255.F, a / 255.F};
    return true;
}

bool parseSolidColorSpec(const std::string& value, SColorRGBA& out) {
    std::string spec = trimString(value);
    if (spec.empty())
        return false;

    const std::string lowered = lowerString(spec);
    if (lowered.starts_with("rgb(") && spec.ends_with(")")) {
        const auto hex = spec.substr(4, spec.size() - 5);
        return parseHexRGBA8(hex + "ff", out);
    }

    if (lowered.starts_with("rgba(") && spec.ends_with(")")) {
        const auto hex = spec.substr(5, spec.size() - 6);
        return parseHexRGBA8(hex, out);
    }

    if (lowered.starts_with("0x"))
        spec = spec.substr(2);

    return parseHexARGB8(spec, out);
}

SGradientSpec parseGradientSpec(const std::string& value) {
    SGradientSpec spec;
    std::string   normalized = value;
    normalized.erase(std::remove(normalized.begin(), normalized.end(), ','), normalized.end());

    const auto p1 = normalized.find("rgba(");
    const auto p2 = normalized.find("rgba(", p1 == std::string::npos ? 0 : p1 + 1);
    if (p1 == std::string::npos || p2 == std::string::npos)
        return spec;

    const auto e1 = normalized.find(')', p1);
    const auto e2 = normalized.find(')', p2);
    if (e1 == std::string::npos || e2 == std::string::npos)
        return spec;

    if (!parseHexRGBA8(normalized.substr(p1 + 5, e1 - (p1 + 5)), spec.c1) || !parseHexRGBA8(normalized.substr(p2 + 5, e2 - (p2 + 5)), spec.c2))
        return spec;

    const auto deg = normalized.find("deg", e2);
    if (deg != std::string::npos) {
        size_t begin = normalized.rfind(' ', deg);
        if (begin == std::string::npos)
            begin = e2 + 1;
        else
            begin += 1;

        float parsed = 0.F;
        const auto angle = trimString(normalized.substr(begin, deg - begin));
        const auto res   = std::from_chars(angle.data(), angle.data() + angle.size(), parsed);
        if (res.ec == std::errc{} && res.ptr == angle.data() + angle.size())
            spec.angleDeg = parsed;
    }

    spec.valid = true;
    return spec;
}

bool isGradientBorderSpec(const std::string& value) {
    const auto first = value.find("rgba(");
    return first != std::string::npos && value.find("rgba(", first + 1) != std::string::npos;
}

bool shouldShowWorkspaceLabel(bool labelEnabled, const std::string& labelShow, bool isHovered, bool isFocused, bool isCurrent) {
    if (!labelEnabled)
        return false;

    const auto mode = lowerString(trimString(labelShow));
    if (mode == "never")
        return false;
    if (mode == "hover")
        return isHovered;
    if (mode == "focus")
        return isFocused;
    if (mode == "hover+focus")
        return isHovered || isFocused;
    if (mode == "current+focus")
        return isCurrent || isFocused;

    return true;
}

std::string resolveBorderSpec(const std::string& modernSpec, const std::string& legacySpec) {
    const auto modern = trimString(modernSpec);
    return modern.empty() ? trimString(legacySpec) : modern;
}

std::string resolveLabelPosition(const std::string& modernValue, bool modernSetByUser, const std::string& legacyValue, bool legacySetByUser) {
    if (modernSetByUser || !legacySetByUser)
        return trimString(modernValue);
    return trimString(legacyValue);
}

int resolveLabelFontSize(int modernValue, bool modernSetByUser, int legacyValue, bool legacySetByUser) {
    const int selected = modernSetByUser || !legacySetByUser ? modernValue : legacyValue / 2;
    return std::max(8, selected);
}

static std::vector<std::string> splitWhitespace(const std::string& value) {
    std::vector<std::string> tokens;
    size_t                   cursor = 0;

    while (cursor < value.size()) {
        while (cursor < value.size() && std::isspace(static_cast<unsigned char>(value[cursor])))
            ++cursor;
        const size_t begin = cursor;
        while (cursor < value.size() && !std::isspace(static_cast<unsigned char>(value[cursor])))
            ++cursor;
        if (begin < cursor)
            tokens.push_back(value.substr(begin, cursor - begin));
    }

    return tokens;
}

SWorkspaceMethodSpec parseWorkspaceMethodSpec(const std::string& method) {
    SWorkspaceMethodSpec spec;
    const auto           tokens = splitWhitespace(method);

    if (tokens.size() != 2) {
        spec.error = "expected '<center|first> <workspace>'";
        return spec;
    }

    const auto mode = lowerString(tokens[0]);
    if (mode == "center")
        spec.mode = EWorkspaceMethodMode::Center;
    else if (mode == "first")
        spec.mode = EWorkspaceMethodMode::First;
    else {
        spec.error = "expected workspace method 'center' or 'first'";
        return spec;
    }

    if (tokens[1].empty()) {
        spec.error = "workspace token cannot be empty";
        return spec;
    }

    spec.workspace = tokens[1];
    spec.valid     = true;
    return spec;
}

SExpoCommand parseExpoCommand(const std::string& arg) {
    const std::string TRIMMED = trimString(arg);

    if (TRIMMED == "all")
        return {.command = "toggle", .allMonitors = true};

    if (TRIMMED.ends_with(" all"))
        return {.command = trimString(TRIMMED.substr(0, TRIMMED.size() - 4)), .allMonitors = true};

    return {.command = TRIMMED, .allMonitors = false};
}

SWorkspaceMethodSpec resolveWorkspaceMethodForMonitor(const std::string& config, const std::string& monitorName) {
    const std::string trimmed = trimString(config);
    if (trimmed.empty())
        return parseWorkspaceMethodSpec(HyprexpoConfig::WORKSPACE_METHOD_DEFAULT);

    std::string globalFallback;
    for (const auto& entry : splitCommaList(trimmed)) {
        if (entry.empty())
            continue;

        const auto tokens = splitWhitespace(entry);
        if (tokens.size() == 3) {
            if (tokens[0] == monitorName)
                return parseWorkspaceMethodSpec(tokens[1] + " " + tokens[2]);
            continue;
        }

        if (tokens.size() == 2 && globalFallback.empty())
            globalFallback = entry;
    }

    if (!globalFallback.empty())
        return parseWorkspaceMethodSpec(globalFallback);

    auto invalid = parseWorkspaceMethodSpec(trimmed);
    if (!invalid.valid && invalid.error.empty())
        invalid.error = "invalid workspace method config";
    return invalid;
}

SRect windowIconBox(const SRect& window, const std::string& position, double maxSize, double sizeRatio, double offsetX, double offsetY, double padding) {
    const double PAD = std::max(0.0, padding);
    const double SIDE = std::max(0.0, std::min({maxSize, sizeRatio * std::min(window.w, window.h), std::min(window.w, window.h) - 2.0 * PAD}));

    auto anchor = lowerString(trimString(position));
    std::replace(anchor.begin(), anchor.end(), '_', '-');

    SRect box{window.x + (window.w - SIDE) / 2.0 + offsetX, window.y + (window.h - SIDE) / 2.0 + offsetY, SIDE, SIDE};
    if (anchor.starts_with("top"))
        box.y = window.y + PAD + offsetY;
    else if (anchor.starts_with("bottom"))
        box.y = window.y + window.h - SIDE - PAD - offsetY;
    if (anchor.ends_with("left"))
        box.x = window.x + PAD + offsetX;
    else if (anchor.ends_with("right"))
        box.x = window.x + window.w - SIDE - PAD - offsetX;
    return box;
}

std::optional<SRect> intersectRects(const SRect& a, const SRect& b) {
    const double X1 = std::max(a.x, b.x);
    const double Y1 = std::max(a.y, b.y);
    const double X2 = std::min(a.x + a.w, b.x + b.w);
    const double Y2 = std::min(a.y + a.h, b.y + b.h);
    if (X2 <= X1 || Y2 <= Y1)
        return std::nullopt;
    return SRect{X1, Y1, X2 - X1, Y2 - Y1};
}

bool rectContains(const SRect& outer, const SRect& inner) {
    return inner.x >= outer.x && inner.y >= outer.y && inner.x + inner.w <= outer.x + outer.w && inner.y + inner.h <= outer.y + outer.h;
}

std::string chromiumAppHost(const std::string& windowClass) {
    const std::string PREFIX = "chrome-";
    const auto        END    = windowClass.find("__");
    if (!windowClass.starts_with(PREFIX) || END == std::string::npos || END <= PREFIX.size())
        return "";
    return windowClass.substr(PREFIX.size(), END - PREFIX.size());
}

}
