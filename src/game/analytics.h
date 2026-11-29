#pragma once

// analytics.h — 深度结算遥测分析引擎 v2 (v3.7.0)
// 纯 C++20 跨平台实现（零 SDL 依赖，纳入 sakura-game-logic）

#include "game/chart.h"

#include <array>
#include <vector>

namespace sakura::game
{

struct ScatterPoint
{
    int         timeMs         = 0;
    float       normTime       = 0.0f;
    float       clampedErrorMs = 0.0f;
    JudgeResult result         = JudgeResult::None;
    bool        isKeyboard     = true;
    bool        timed          = true;
};

struct DriftSample
{
    float normTime        = 0.0f;
    float smoothedErrorMs = 0.0f;
};

struct ScatterTimelineReport
{
    std::vector<ScatterPoint> points;
    std::vector<DriftSample>  driftCurve;
    float                     meanOffsetMs = 0.0f;
    float                     stdDevMs     = 0.0f;
    float                     unstableRate = 0.0f;
};

struct LaneStatEntry
{
    int   laneIndex        = 0;
    int   totalNotes       = 0;
    float weightedAccuracy = 100.0f;
    float meanOffsetMs     = 0.0f;
    float stdDevMs         = 0.0f;
    float perfectRatio     = 1.0f;
    int   missCount        = 0;
};

struct LaneAnalyticsReport
{
    std::array<LaneStatEntry, kTotalKeyboardLanes> lanes{};
    LaneStatEntry                                  mouseSummary{};
    int                                            weakestLaneIndex = -1;
};

struct SpatialHeatmapCell
{
    int   col             = 0;
    int   row             = 0;
    bool  populated       = false;
    int   noteCount       = 0;
    float accuracy        = 100.0f;
    float meanAbsTimingMs = 0.0f;
    int   missCount       = 0;
};

struct SpatialHeatmapReport
{
    std::array<std::array<SpatialHeatmapCell, 8>, 8> grid{}; // grid[row][col]
    int                                              totalMouseSamples = 0;
    int                                              worstCol          = -1;
    int                                              worstRow          = -1;
};

struct WeakWindowResult
{
    bool  valid           = false;
    int   windowStartMs   = 0;
    int   windowEndMs     = 0;
    int   practiceStartMs = 0;
    int   practiceEndMs   = 0;
    float totalLoss       = 0.0f;
    float localAccuracy   = 100.0f;
    int   noteCount       = 0;
    int   missAndBadCount = 0;
};

class PerformanceAnalytics
{
public:
    static ScatterTimelineReport BuildScatterTimeline(const std::vector<JudgmentSample>& samples,
                                                      int songDurationMs);
    static LaneAnalyticsReport BuildLaneAnalytics(const std::vector<JudgmentSample>& samples);
    static SpatialHeatmapReport BuildMouseSpatialHeatmap(const std::vector<JudgmentSample>& samples);
    static WeakWindowResult FindWeakestWindow(const std::vector<JudgmentSample>& samples,
                                              int songDurationMs,
                                              int windowDurationMs = 12000);
};

} // namespace sakura::game
