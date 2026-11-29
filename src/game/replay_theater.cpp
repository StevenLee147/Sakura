// replay_theater.cpp — 全息回放剧场确定性关键帧跳转与输入遥测实现 (v3.7.0)
// 纯 C++20 跨平台实现（零 SDL 依赖）

#include "game/replay_theater.h"
#include "game/chart_utils.h"
#include "game/gameplay_mods.h"

#include <algorithm>
#include <cmath>

namespace sakura::game
{

namespace
{

constexpr std::size_t kMaxRecentClickVectors = 8;
constexpr int         kChartTailSettleMs     = 300;
constexpr int         kTailMarkerStepMs      = 50;

float ClampNorm(float v) noexcept
{
    if (!std::isfinite(v))
    {
        return 0.5f;
    }
    return std::clamp(v, 0.0f, 1.0f);
}

float SanitizePointerScale(float v) noexcept
{
    if (!std::isfinite(v) || v < 0.1f || v > 10.0f)
    {
        return 1.0f;
    }
    return v;
}

} // namespace

float ReplayTheater::StepSpeedPreset(float currentRate, int deltaSteps) noexcept
{
    constexpr int kCount = static_cast<int>(kSpeedPresets.size());
    const float safeRate = std::isfinite(currentRate) ? currentRate : 1.00f;

    int exactIdx = -1;
    int closestIdx = 0;
    float bestDiff = std::abs(kSpeedPresets[0] - safeRate);
    for (int i = 0; i < kCount; ++i)
    {
        const float diff = std::abs(kSpeedPresets[static_cast<std::size_t>(i)] - safeRate);
        if (diff <= 1e-3f)
        {
            exactIdx = i;
        }
        if (diff < bestDiff)
        {
            bestDiff = diff;
            closestIdx = i;
        }
    }

    if (deltaSteps == 0)
    {
        return kSpeedPresets[static_cast<std::size_t>(closestIdx)];
    }

    if (exactIdx >= 0)
    {
        const int nextIdx = std::clamp(exactIdx + deltaSteps, 0, kCount - 1);
        return kSpeedPresets[static_cast<std::size_t>(nextIdx)];
    }

    if (safeRate <= kSpeedPresets.front())
    {
        const int nextIdx = std::clamp(deltaSteps, 0, kCount - 1);
        return kSpeedPresets[static_cast<std::size_t>(nextIdx)];
    }
    if (safeRate >= kSpeedPresets.back())
    {
        const int nextIdx = std::clamp((kCount - 1) + deltaSteps, 0, kCount - 1);
        return kSpeedPresets[static_cast<std::size_t>(nextIdx)];
    }

    int lowerIdx = 0;
    for (int i = 0; i < kCount - 1; ++i)
    {
        if (kSpeedPresets[static_cast<std::size_t>(i)] < safeRate &&
            safeRate < kSpeedPresets[static_cast<std::size_t>(i + 1)])
        {
            lowerIdx = i;
            break;
        }
    }

    const int nextIdx = (deltaSteps > 0)
        ? std::clamp(lowerIdx + deltaSteps, 0, kCount - 1)
        : std::clamp((lowerIdx + 1) + deltaSteps, 0, kCount - 1);
    return kSpeedPresets[static_cast<std::size_t>(nextIdx)];
}

bool ReplayTheater::Initialize(const ChartData& baseChart, const Replay& replay, int endMsOverride)
{
    m_initialized = false;
    m_workingChart = baseChart;
    m_replay = replay;
    m_keyframes.clear();
    m_markers.clear();
    m_allClickVectors.clear();
    for (auto& laneTimes : m_lanePressTimesMs)
    {
        laneTimes.clear();
    }

    if (!std::is_sorted(m_replay.inputs.begin(), m_replay.inputs.end(),
                        [](const SessionInput& a, const SessionInput& b) { return a.time < b.time; }))
    {
        std::stable_sort(m_replay.inputs.begin(), m_replay.inputs.end(),
                         [](const SessionInput& a, const SessionInput& b) { return a.time < b.time; });
    }

    const std::uint32_t sanitizedMods = SanitizeModFlags(m_replay.modFlags, false);
    if (sanitizedMods != 0u)
    {
        ApplyModsToChart(m_workingChart, sanitizedMods, m_replay.modSeed);
    }

    int computedDurationMs = 0;
    if (endMsOverride > 0)
    {
        computedDurationMs = endMsOverride;
    }
    else
    {
        const int chartEnd = ChartEndTime(m_workingChart);
        if (chartEnd > 0)
        {
            computedDurationMs = chartEnd + kChartTailSettleMs;
        }
        for (const auto& input : m_replay.inputs)
        {
            computedDurationMs = std::max(computedDurationMs, input.time);
        }
        computedDurationMs = std::max(computedDurationMs, std::max(0, m_replay.startMs));
    }
    m_totalDurationMs = std::max(0, computedDurationMs);

    // Record deduplicated lane press timestamps matching PlaySession::Submit semantics
    {
        std::array<bool, kTotalKeyboardLanes> simLaneDown{};
        int simTime = std::max(0, m_replay.startMs) - 10000;
        for (const auto& rawInput : m_replay.inputs)
        {
            const int effectiveTime = std::max(rawInput.time, simTime);
            simTime = effectiveTime;
            if (rawInput.kind == InputKind::LaneDown &&
                rawInput.lane >= 0 && rawInput.lane < kTotalKeyboardLanes &&
                !simLaneDown[static_cast<std::size_t>(rawInput.lane)])
            {
                simLaneDown[static_cast<std::size_t>(rawInput.lane)] = true;
                m_lanePressTimesMs[static_cast<std::size_t>(rawInput.lane)].push_back(effectiveTime);
            }
            else if (rawInput.kind == InputKind::LaneUp &&
                     rawInput.lane >= 0 && rawInput.lane < kTotalKeyboardLanes)
            {
                simLaneDown[static_cast<std::size_t>(rawInput.lane)] = false;
            }
        }
    }

    const float scaleX = SanitizePointerScale(m_replay.pointerScaleX);
    const float scaleY = SanitizePointerScale(m_replay.pointerScaleY);
    const int startMs = std::max(0, m_replay.startMs);

    m_session = PlaySession{};
    m_session.SetMods(sanitizedMods, m_replay.modSeed);
    m_session.Initialize(m_workingChart, false, startMs, 0);
    m_session.SetPointerScale(scaleX, scaleY);

    int prevFeverCount = 0;
    m_session.SetOnJudge([this, &prevFeverCount](const JudgmentEvent& ev)
    {
        const int markerMs = std::clamp(std::max(0, m_session.CurrentTimeMs()), 0, m_totalDurationMs);
        if (ev.result == JudgeResult::Miss)
        {
            m_markers.push_back(TimelineMarker{ markerMs, TimelineMarkerKind::Miss });
        }
        else if (ev.result == JudgeResult::Bad)
        {
            m_markers.push_back(TimelineMarker{ markerMs, TimelineMarkerKind::Bad });
        }

        const int curFeverCount = m_session.Score().GetFeverCount();
        if (curFeverCount > prevFeverCount)
        {
            prevFeverCount = curFeverCount;
            m_markers.push_back(TimelineMarker{ markerMs, TimelineMarkerKind::Fever });
        }
    });

    const std::size_t expectedKeyframes =
        static_cast<std::size_t>(m_totalDurationMs / kReplayKeyframeIntervalMs) + 2u;
    m_keyframes.reserve(expectedKeyframes);

    std::size_t cursor = 0;
    for (int kfTime = 0; kfTime <= m_totalDurationMs; kfTime += kReplayKeyframeIntervalMs)
    {
        while (cursor < m_replay.inputs.size() && m_replay.inputs[cursor].time <= kfTime)
        {
            m_session.Submit(m_replay.inputs[cursor++]);
        }
        m_keyframes.push_back(ReplayKeyframe{
            kfTime,
            cursor,
            m_session.CaptureSnapshot()
        });
    }

    if (m_keyframes.empty() || m_keyframes.back().timeMs < m_totalDurationMs)
    {
        while (cursor < m_replay.inputs.size() && m_replay.inputs[cursor].time <= m_totalDurationMs)
        {
            m_session.Submit(m_replay.inputs[cursor++]);
        }
        m_keyframes.push_back(ReplayKeyframe{
            m_totalDurationMs,
            cursor,
            m_session.CaptureSnapshot()
        });
    }

    // Sweep remaining tail time to capture any post-input auto-Miss markers without altering saved keyframes
    int sweepStart = std::max(0, m_session.CurrentTimeMs());
    for (int t = sweepStart; t < m_totalDurationMs; t += kTailMarkerStepMs)
    {
        m_session.Submit(SessionInput{ t, InputKind::Tick, 0, 0.5f, 0.5f });
    }
    m_session.Submit(SessionInput{ m_totalDurationMs, InputKind::Tick, 0, 0.5f, 0.5f });
    m_allClickVectors = m_session.ClickVectors();

    m_session.SetOnJudge(nullptr);
    std::stable_sort(m_markers.begin(), m_markers.end(),
                     [](const TimelineMarker& a, const TimelineMarker& b) { return a.timeMs < b.timeMs; });

    m_initialized = true;

    // Restore keyframe 0 and evaluate initial 0ms state
    m_currentTimeMs = -1;
    SeekToMs(0);
    return true;
}

void ReplayTheater::AdvanceToMs(int targetMs)
{
    if (!m_initialized)
    {
        return;
    }
    const int clampedMs = std::clamp(targetMs, 0, m_totalDurationMs);
    if (clampedMs == m_currentTimeMs)
    {
        return;
    }
    SeekToMs(clampedMs);
}

void ReplayTheater::SeekToMs(int targetMs)
{
    if (!m_initialized || m_keyframes.empty())
    {
        return;
    }

    const int clampedMs = std::clamp(targetMs, 0, m_totalDurationMs);
    auto upper = std::upper_bound(
        m_keyframes.begin(),
        m_keyframes.end(),
        clampedMs,
        [](int t, const ReplayKeyframe& kf) { return t < kf.timeMs; });

    const ReplayKeyframe& kf = (upper == m_keyframes.begin())
        ? m_keyframes.front()
        : *std::prev(upper);

    m_session.RestoreSnapshot(kf.snapshot);

    std::size_t cursor = kf.inputCursor;
    while (cursor < m_replay.inputs.size() && m_replay.inputs[cursor].time <= clampedMs)
    {
        m_session.Submit(m_replay.inputs[cursor++]);
    }

    m_session.Submit(SessionInput{ clampedMs, InputKind::Tick, 0, 0.5f, 0.5f });
    m_currentTimeMs = clampedMs;
}

InputTelemetryState ReplayTheater::BuildInputTelemetry(int windowMs) const
{
    InputTelemetryState state;
    if (!m_initialized)
    {
        return state;
    }

    const int safeWindowMs = std::max(1, windowMs);
    const int windowStartMs = m_currentTimeMs - safeWindowMs;

    state.laneDown = m_session.Lanes();
    state.cursorX = ClampNorm(m_session.MouseX());
    state.cursorY = ClampNorm(m_session.MouseY());
    state.mouseDown = m_session.MouseDown();
    state.rightMouseDown = m_session.RightMouseDown();

    int recentPresses = 0;
    for (std::size_t lane = 0; lane < static_cast<std::size_t>(kTotalKeyboardLanes); ++lane)
    {
        const auto& times = m_lanePressTimesMs[lane];
        const auto endIt = std::upper_bound(times.begin(), times.end(), m_currentTimeMs);
        state.lanePressCounts[lane] = static_cast<int>(std::distance(times.begin(), endIt));

        const auto winStartIt = std::lower_bound(times.begin(), endIt, windowStartMs);
        recentPresses += static_cast<int>(std::distance(winStartIt, endIt));
    }
    state.currentKps = static_cast<float>(recentPresses) * (1000.0f / static_cast<float>(safeWindowMs));

    const auto& clicks = m_session.ClickVectors();
    std::vector<ClickErrorSample> matching;
    for (const auto& sample : clicks)
    {
        if (sample.timeMs <= m_currentTimeMs && (m_currentTimeMs - sample.timeMs) <= safeWindowMs)
        {
            matching.push_back(sample);
        }
    }
    if (matching.size() > kMaxRecentClickVectors)
    {
        matching.erase(
            matching.begin(),
            matching.begin() + static_cast<std::ptrdiff_t>(matching.size() - kMaxRecentClickVectors));
    }
    state.recentClickVectors = std::move(matching);
    return state;
}

} // namespace sakura::game
