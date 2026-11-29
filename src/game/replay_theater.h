#pragma once

// replay_theater.h — 全息回放剧场：每 2000ms 确定性关键帧索引、任意跳转与双区输入遥测 (v3.7.0)
// 纯 C++20 跨平台实现（零 SDL 依赖，纳入 sakura-game-logic）

#include "game/chart.h"
#include "game/play_session.h"
#include "game/replay.h"

#include <array>
#include <cstddef>
#include <vector>

namespace sakura::game
{

inline constexpr int kReplayKeyframeIntervalMs = 2000;

enum class TimelineMarkerKind
{
    Miss  = 0,
    Bad   = 1,
    Fever = 2
};

struct TimelineMarker
{
    int                timeMs = 0;
    TimelineMarkerKind kind   = TimelineMarkerKind::Miss;
};

struct InputTelemetryState
{
    std::array<bool, kTotalKeyboardLanes> laneDown{};
    std::array<int, kTotalKeyboardLanes>  lanePressCounts{};
    float                                 currentKps     = 0.0f;
    float                                 cursorX        = 0.5f;
    float                                 cursorY        = 0.5f;
    bool                                  mouseDown      = false;
    bool                                  rightMouseDown = false;
    std::vector<ClickErrorSample>         recentClickVectors;
};

struct ReplayKeyframe
{
    int                 timeMs      = 0;
    std::size_t         inputCursor = 0;
    PlaySessionSnapshot snapshot;
};

class ReplayTheater
{
public:
    static constexpr int kKeyframeIntervalMs = kReplayKeyframeIntervalMs;
    static constexpr std::array<float, 7> kSpeedPresets = {
        0.25f, 0.50f, 0.75f, 1.00f, 1.25f, 1.50f, 2.00f
    };

    ReplayTheater() = default;

    bool Initialize(const ChartData& baseChart, const Replay& replay, int endMsOverride = 0);
    void AdvanceToMs(int targetMs);
    void SeekToMs(int targetMs);

    int GetCurrentTimeMs() const noexcept { return m_currentTimeMs; }
    int GetTotalDurationMs() const noexcept { return m_totalDurationMs; }
    std::size_t GetKeyframeCount() const noexcept { return m_keyframes.size(); }
    const std::vector<TimelineMarker>& GetMarkers() const noexcept { return m_markers; }
    const PlaySession& Session() const noexcept { return m_session; }
    const ChartData& WorkingChart() const noexcept { return m_workingChart; }
    ChartData& WorkingChart() noexcept { return m_workingChart; }
    InputTelemetryState BuildInputTelemetry(int windowMs = 1200) const;

    static float StepSpeedPreset(float currentRate, int deltaSteps) noexcept;

private:
    bool                                              m_initialized     = false;
    ChartData                                         m_workingChart;
    Replay                                            m_replay;
    PlaySession                                       m_session;
    int                                               m_currentTimeMs   = 0;
    int                                               m_totalDurationMs = 0;
    std::vector<ReplayKeyframe>                       m_keyframes;
    std::vector<TimelineMarker>                       m_markers;
    std::vector<ClickErrorSample>                     m_allClickVectors;
    std::array<std::vector<int>, kTotalKeyboardLanes> m_lanePressTimesMs{};
};

} // namespace sakura::game
