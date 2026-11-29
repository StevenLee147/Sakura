// analytics.cpp — 深度结算遥测分析引擎 v2 实现 (v3.7.0)
// 纯 C++20 跨平台实现（零 SDL 依赖）

#include "game/analytics.h"

#include <algorithm>
#include <cmath>
#include <cstddef>

namespace sakura::game
{

namespace
{

constexpr float       kScatterClampMs      = 150.0f;
constexpr std::size_t kMaxDriftCurvePoints = 64;
constexpr int         kDriftKernelRadius   = 4;
constexpr int         kMinWeakLaneNotes    = 5;
constexpr int         kPracticeLeadInMs    = 1000;
constexpr int         kPracticeTailMs      = 500;

float AccuracyWeight(JudgeResult r) noexcept
{
    switch (r)
    {
    case JudgeResult::Perfect: return 1.00f;
    case JudgeResult::Great:   return 0.70f;
    case JudgeResult::Good:    return 0.40f;
    case JudgeResult::Bad:     return 0.10f;
    case JudgeResult::Miss:    return 0.00f;
    default:                   return 0.00f;
    }
}

double LossWeight(JudgeResult r) noexcept
{
    switch (r)
    {
    case JudgeResult::Perfect: return 0.0;
    case JudgeResult::Great:   return 0.3;
    case JudgeResult::Good:    return 0.6;
    case JudgeResult::Bad:     return 0.9;
    case JudgeResult::Miss:    return 1.0;
    default:                   return 0.0;
    }
}

bool HasExplicitTimedSamples(const std::vector<JudgmentSample>& samples) noexcept
{
    for (const auto& s : samples)
    {
        if (s.timed)
        {
            return true;
        }
    }
    return false;
}

bool HasAnyNonZeroHitError(const std::vector<JudgmentSample>& samples) noexcept
{
    for (const auto& s : samples)
    {
        if (s.result != JudgeResult::None && s.result != JudgeResult::Miss && s.hitErrorMs != 0)
        {
            return true;
        }
    }
    return false;
}

bool IsEffectiveTimedHit(const JudgmentSample& s, bool explicitTimed, bool fallbackTreatHitsTimed) noexcept
{
    if (s.result == JudgeResult::None || s.result == JudgeResult::Miss)
    {
        return false;
    }
    if (explicitTimed)
    {
        return s.timed || s.hitErrorMs != 0;
    }
    return fallbackTreatHitsTimed;
}

void ComputeOffsetStats(const std::vector<float>& errors, float& outMean, float& outStdDev) noexcept
{
    if (errors.empty())
    {
        outMean = 0.0f;
        outStdDev = 0.0f;
        return;
    }

    double sum = 0.0;
    for (float e : errors)
    {
        sum += static_cast<double>(e);
    }
    const double mean = sum / static_cast<double>(errors.size());

    double sqSum = 0.0;
    for (float e : errors)
    {
        const double diff = static_cast<double>(e) - mean;
        sqSum += diff * diff;
    }
    const double variance = sqSum / static_cast<double>(errors.size());

    outMean = static_cast<float>(mean);
    outStdDev = static_cast<float>(std::sqrt(std::max(0.0, variance)));
}

} // namespace

ScatterTimelineReport PerformanceAnalytics::BuildScatterTimeline(
    const std::vector<JudgmentSample>& samples,
    int songDurationMs)
{
    ScatterTimelineReport report;
    if (samples.empty())
    {
        return report;
    }

    int maxSampleTimeMs = 0;
    for (const auto& s : samples)
    {
        if (s.result != JudgeResult::None)
        {
            maxSampleTimeMs = std::max(maxSampleTimeMs, s.timeMs);
        }
    }

    const int denomMs = (songDurationMs > 0)
        ? songDurationMs
        : std::max(1, maxSampleTimeMs);

    const bool explicitTimed = HasExplicitTimedSamples(samples);
    const bool fallbackTimed = !explicitTimed && HasAnyNonZeroHitError(samples);

    struct TimedSamplePair
    {
        int   timeMs = 0;
        float normT  = 0.0f;
        float errMs  = 0.0f;
    };
    std::vector<TimedSamplePair> timedHits;
    timedHits.reserve(samples.size());
    report.points.reserve(samples.size());

    for (const auto& s : samples)
    {
        if (s.result == JudgeResult::None)
        {
            continue;
        }

        const float normT = std::clamp(
            static_cast<float>(s.timeMs) / static_cast<float>(denomMs),
            0.0f,
            1.0f);

        if (s.result == JudgeResult::Miss)
        {
            const float clampedErr = s.timed
                ? std::clamp(static_cast<float>(s.hitErrorMs), -kScatterClampMs, kScatterClampMs)
                : -kScatterClampMs;
            report.points.push_back(ScatterPoint{
                s.timeMs,
                normT,
                clampedErr,
                s.result,
                s.isKeyboard,
                s.timed
            });
            continue;
        }

        if (!IsEffectiveTimedHit(s, explicitTimed, fallbackTimed))
        {
            continue;
        }

        const float rawErr = static_cast<float>(s.hitErrorMs);
        const float clampedErr = std::clamp(rawErr, -kScatterClampMs, kScatterClampMs);
        report.points.push_back(ScatterPoint{
            s.timeMs,
            normT,
            clampedErr,
            s.result,
            s.isKeyboard,
            true
        });
        timedHits.push_back(TimedSamplePair{ s.timeMs, normT, rawErr });
    }

    if (timedHits.empty())
    {
        return report;
    }

    std::stable_sort(timedHits.begin(), timedHits.end(),
                     [](const TimedSamplePair& a, const TimedSamplePair& b) { return a.timeMs < b.timeMs; });

    std::vector<float> allErrors;
    allErrors.reserve(timedHits.size());
    for (const auto& item : timedHits)
    {
        allErrors.push_back(item.errMs);
    }
    ComputeOffsetStats(allErrors, report.meanOffsetMs, report.stdDevMs);
    report.unstableRate = 10.0f * report.stdDevMs;

    const std::size_t hitCount = timedHits.size();
    std::vector<float> smoothed(hitCount, 0.0f);
    std::vector<float> kernelBuf;
    kernelBuf.reserve(static_cast<std::size_t>(kDriftKernelRadius * 2 + 1));
    for (std::size_t i = 0; i < hitCount; ++i)
    {
        const std::size_t lo = (i > static_cast<std::size_t>(kDriftKernelRadius))
            ? (i - static_cast<std::size_t>(kDriftKernelRadius))
            : 0u;
        const std::size_t hi = std::min(hitCount - 1u, i + static_cast<std::size_t>(kDriftKernelRadius));

        kernelBuf.clear();
        float meanAcc = 0.0f;
        for (std::size_t j = lo; j <= hi; ++j)
        {
            const float c = std::clamp(timedHits[j].errMs, -kScatterClampMs, kScatterClampMs);
            kernelBuf.push_back(c);
            meanAcc += c;
        }
        meanAcc /= static_cast<float>(kernelBuf.size());
        std::nth_element(kernelBuf.begin(), kernelBuf.begin() + static_cast<std::ptrdiff_t>(kernelBuf.size() / 2u), kernelBuf.end());
        const float medianVal = kernelBuf[kernelBuf.size() / 2u];
        smoothed[i] = std::clamp(0.5f * (meanAcc + medianVal), -kScatterClampMs, kScatterClampMs);
    }

    if (hitCount <= kMaxDriftCurvePoints)
    {
        report.driftCurve.reserve(hitCount);
        for (std::size_t i = 0; i < hitCount; ++i)
        {
            report.driftCurve.push_back(DriftSample{ timedHits[i].normT, smoothed[i] });
        }
    }
    else
    {
        report.driftCurve.reserve(kMaxDriftCurvePoints);
        for (std::size_t k = 0; k < kMaxDriftCurvePoints; ++k)
        {
            const std::size_t idx = (k * (hitCount - 1u)) / (kMaxDriftCurvePoints - 1u);
            report.driftCurve.push_back(DriftSample{ timedHits[idx].normT, smoothed[idx] });
        }
    }

    return report;
}

LaneAnalyticsReport PerformanceAnalytics::BuildLaneAnalytics(const std::vector<JudgmentSample>& samples)
{
    LaneAnalyticsReport report;
    for (int i = 0; i < kTotalKeyboardLanes; ++i)
    {
        report.lanes[static_cast<std::size_t>(i)].laneIndex = i;
    }
    report.mouseSummary.laneIndex = kTotalKeyboardLanes;

    struct BucketAccumulator
    {
        int                totalNotes   = 0;
        double             weightSum    = 0.0;
        int                perfectCount = 0;
        int                missCount    = 0;
        std::vector<float> hitErrors;
    };

    std::array<BucketAccumulator, kTotalKeyboardLanes> laneAcc{};
    BucketAccumulator mouseAcc{};

    const bool explicitTimed = HasExplicitTimedSamples(samples);
    const bool fallbackTimed = !explicitTimed;

    for (const auto& s : samples)
    {
        if (s.result == JudgeResult::None)
        {
            continue;
        }

        BucketAccumulator* target = nullptr;
        if (s.isKeyboard)
        {
            if (s.lane < 0 || s.lane >= kTotalKeyboardLanes)
            {
                continue;
            }
            target = &laneAcc[static_cast<std::size_t>(s.lane)];
        }
        else
        {
            target = &mouseAcc;
        }

        ++target->totalNotes;
        target->weightSum += static_cast<double>(AccuracyWeight(s.result));
        if (s.result == JudgeResult::Perfect)
        {
            ++target->perfectCount;
        }
        if (s.result == JudgeResult::Miss)
        {
            ++target->missCount;
        }
        if (IsEffectiveTimedHit(s, explicitTimed, fallbackTimed))
        {
            target->hitErrors.push_back(static_cast<float>(s.hitErrorMs));
        }
    }

    auto finalizeEntry = [](const BucketAccumulator& acc, LaneStatEntry& out)
    {
        out.totalNotes = acc.totalNotes;
        out.missCount = acc.missCount;
        if (acc.totalNotes <= 0)
        {
            out.weightedAccuracy = 100.0f;
            out.meanOffsetMs = 0.0f;
            out.stdDevMs = 0.0f;
            out.perfectRatio = 1.0f;
            return;
        }
        out.weightedAccuracy = static_cast<float>((acc.weightSum / static_cast<double>(acc.totalNotes)) * 100.0);
        out.perfectRatio = static_cast<float>(acc.perfectCount) / static_cast<float>(acc.totalNotes);
        ComputeOffsetStats(acc.hitErrors, out.meanOffsetMs, out.stdDevMs);
    };

    int weakestIdx = -1;
    float lowestAcc = 101.0f;
    for (int i = 0; i < kTotalKeyboardLanes; ++i)
    {
        auto& entry = report.lanes[static_cast<std::size_t>(i)];
        finalizeEntry(laneAcc[static_cast<std::size_t>(i)], entry);

        if (entry.totalNotes >= kMinWeakLaneNotes)
        {
            const bool strictlyWorse = (entry.weightedAccuracy < lowestAcc - 1e-5f);
            const bool tiedAcc = (std::abs(entry.weightedAccuracy - lowestAcc) <= 1e-5f);
            if (weakestIdx < 0 || strictlyWorse ||
                (tiedAcc && (entry.missCount > report.lanes[static_cast<std::size_t>(weakestIdx)].missCount ||
                             (entry.missCount == report.lanes[static_cast<std::size_t>(weakestIdx)].missCount &&
                              std::abs(entry.meanOffsetMs) > std::abs(report.lanes[static_cast<std::size_t>(weakestIdx)].meanOffsetMs) + 1e-5f))))
            {
                lowestAcc = entry.weightedAccuracy;
                weakestIdx = i;
            }
        }
    }

    finalizeEntry(mouseAcc, report.mouseSummary);
    report.weakestLaneIndex = weakestIdx;
    return report;
}

SpatialHeatmapReport PerformanceAnalytics::BuildMouseSpatialHeatmap(const std::vector<JudgmentSample>& samples)
{
    SpatialHeatmapReport report;
    for (int r = 0; r < 8; ++r)
    {
        for (int c = 0; c < 8; ++c)
        {
            auto& cell = report.grid[static_cast<std::size_t>(r)][static_cast<std::size_t>(c)];
            cell.col = c;
            cell.row = r;
            cell.populated = false;
            cell.noteCount = 0;
            cell.accuracy = 100.0f;
            cell.meanAbsTimingMs = 0.0f;
            cell.missCount = 0;
        }
    }

    struct CellAccum
    {
        double weightSum   = 0.0;
        double absErrorSum = 0.0;
        int    timedCount  = 0;
    };
    std::array<std::array<CellAccum, 8>, 8> accum{};

    const bool explicitTimed = HasExplicitTimedSamples(samples);
    const bool fallbackTimed = !explicitTimed;

    for (const auto& s : samples)
    {
        if (s.isKeyboard || s.result == JudgeResult::None)
        {
            continue;
        }

        const float safeX = std::isfinite(s.x) ? std::clamp(s.x, 0.0f, 1.0f) : 0.5f;
        const float safeY = std::isfinite(s.y) ? std::clamp(s.y, 0.0f, 1.0f) : 0.5f;
        const int col = std::clamp(static_cast<int>(safeX * 8.0f), 0, 7);
        const int row = std::clamp(static_cast<int>(safeY * 8.0f), 0, 7);

        auto& cell = report.grid[static_cast<std::size_t>(row)][static_cast<std::size_t>(col)];
        auto& acc = accum[static_cast<std::size_t>(row)][static_cast<std::size_t>(col)];

        cell.populated = true;
        ++cell.noteCount;
        ++report.totalMouseSamples;
        acc.weightSum += static_cast<double>(AccuracyWeight(s.result));

        if (s.result == JudgeResult::Miss)
        {
            ++cell.missCount;
        }
        if (IsEffectiveTimedHit(s, explicitTimed, fallbackTimed))
        {
            acc.absErrorSum += std::abs(static_cast<double>(s.hitErrorMs));
            ++acc.timedCount;
        }
    }

    float worstAccuracy = 101.0f;
    for (int r = 0; r < 8; ++r)
    {
        for (int c = 0; c < 8; ++c)
        {
            auto& cell = report.grid[static_cast<std::size_t>(r)][static_cast<std::size_t>(c)];
            if (!cell.populated || cell.noteCount <= 0)
            {
                continue;
            }

            const auto& acc = accum[static_cast<std::size_t>(r)][static_cast<std::size_t>(c)];
            cell.accuracy = static_cast<float>((acc.weightSum / static_cast<double>(cell.noteCount)) * 100.0);
            cell.meanAbsTimingMs = (acc.timedCount > 0)
                ? static_cast<float>(acc.absErrorSum / static_cast<double>(acc.timedCount))
                : 0.0f;

            const bool strictlyWorse = (cell.accuracy < worstAccuracy - 1e-5f);
            const bool tiedAcc = (std::abs(cell.accuracy - worstAccuracy) <= 1e-5f);
            if (report.worstRow < 0 || strictlyWorse)
            {
                worstAccuracy = cell.accuracy;
                report.worstRow = r;
                report.worstCol = c;
            }
            else if (tiedAcc)
            {
                const auto& curWorst = report.grid[static_cast<std::size_t>(report.worstRow)][static_cast<std::size_t>(report.worstCol)];
                if (cell.missCount > curWorst.missCount ||
                    (cell.missCount == curWorst.missCount && cell.noteCount > curWorst.noteCount) ||
                    (cell.missCount == curWorst.missCount && cell.noteCount == curWorst.noteCount &&
                     cell.meanAbsTimingMs > curWorst.meanAbsTimingMs + 1e-5f))
                {
                    report.worstRow = r;
                    report.worstCol = c;
                }
            }
        }
    }

    return report;
}

WeakWindowResult PerformanceAnalytics::FindWeakestWindow(
    const std::vector<JudgmentSample>& samples,
    int songDurationMs,
    int windowDurationMs)
{
    WeakWindowResult result;

    struct OrderedSample
    {
        int         timeMs      = 0;
        double      loss        = 0.0;
        double      accWeight   = 1.0;
        double      absOffsetMs = 0.0;
        bool        missOrBad   = false;
    };

    const bool explicitTimed = HasExplicitTimedSamples(samples);
    const bool fallbackTimed = !explicitTimed;

    std::vector<OrderedSample> ordered;
    ordered.reserve(samples.size());
    double totalSongLoss = 0.0;
    int maxSampleTimeMs = 0;

    for (const auto& s : samples)
    {
        if (s.result == JudgeResult::None)
        {
            continue;
        }
        const int clampedTime = std::max(0, s.timeMs);
        const double loss = LossWeight(s.result);
        const double accW = static_cast<double>(AccuracyWeight(s.result));
        const double absOff = IsEffectiveTimedHit(s, explicitTimed, fallbackTimed)
            ? std::abs(static_cast<double>(s.hitErrorMs))
            : 0.0;
        const bool missBad = (s.result == JudgeResult::Miss || s.result == JudgeResult::Bad);

        ordered.push_back(OrderedSample{ clampedTime, loss, accW, absOff, missBad });
        totalSongLoss += loss;
        maxSampleTimeMs = std::max(maxSampleTimeMs, clampedTime);
    }

    if (ordered.empty())
    {
        return result;
    }

    std::stable_sort(ordered.begin(), ordered.end(),
                     [](const OrderedSample& a, const OrderedSample& b) { return a.timeMs < b.timeMs; });

    const int winDur = (windowDurationMs > 0) ? windowDurationMs : 12000;
    const int effectiveSongMs = std::max({ 1, songDurationMs, maxSampleTimeMs });

    result.valid = true;

    // Short song (< windowDurationMs) gracefully selects the full song span
    if (effectiveSongMs <= winDur)
    {
        double sumAccW = 0.0;
        int missBadCnt = 0;
        for (const auto& item : ordered)
        {
            sumAccW += item.accWeight;
            if (item.missOrBad)
            {
                ++missBadCnt;
            }
        }
        const int count = static_cast<int>(ordered.size());
        result.windowStartMs = 0;
        result.windowEndMs = effectiveSongMs;
        result.practiceStartMs = 0;
        result.practiceEndMs = std::min(
            std::max(songDurationMs, result.windowEndMs),
            result.windowEndMs + kPracticeTailMs);
        if (result.practiceEndMs <= result.practiceStartMs)
        {
            result.practiceEndMs = result.practiceStartMs + std::max(1, effectiveSongMs);
        }
        result.totalLoss = static_cast<float>(totalSongLoss);
        result.localAccuracy = static_cast<float>((sumAccW / static_cast<double>(count)) * 100.0);
        result.noteCount = count;
        result.missAndBadCount = missBadCnt;
        return result;
    }

    const int maxWindowStart = effectiveSongMs - winDur;
    const bool isAllPerfect = (totalSongLoss <= 1e-9);

    // Build sorted candidate window start positions in [0, maxWindowStart] for O(N) two-pointer scan
    std::vector<int> candidateStarts;
    candidateStarts.reserve(ordered.size() + 2u);
    candidateStarts.push_back(0);
    for (const auto& item : ordered)
    {
        const int s = std::clamp(item.timeMs, 0, maxWindowStart);
        if (s != candidateStarts.back())
        {
            candidateStarts.push_back(s);
        }
    }
    if (candidateStarts.back() != maxWindowStart)
    {
        candidateStarts.push_back(maxWindowStart);
    }

    const std::size_t n = ordered.size();
    std::size_t lIdx = 0;
    std::size_t rIdx = 0;
    double runLoss = 0.0;
    double runAccW = 0.0;
    double runAbsOff = 0.0;
    int runMissBad = 0;

    bool hasBest = false;
    int bestStart = 0;
    double bestLoss = -1.0;
    float bestLocalAcc = 101.0f;
    int bestCount = -1;
    int bestMissBad = -1;
    double bestAbsOff = -1.0;

    for (int startMs : candidateStarts)
    {
        const int endMs = startMs + winDur;

        while (rIdx < n && ordered[rIdx].timeMs <= endMs)
        {
            runLoss += ordered[rIdx].loss;
            runAccW += ordered[rIdx].accWeight;
            runAbsOff += ordered[rIdx].absOffsetMs;
            if (ordered[rIdx].missOrBad)
            {
                ++runMissBad;
            }
            ++rIdx;
        }

        while (lIdx < rIdx && ordered[lIdx].timeMs < startMs)
        {
            runLoss -= ordered[lIdx].loss;
            runAccW -= ordered[lIdx].accWeight;
            runAbsOff -= ordered[lIdx].absOffsetMs;
            if (ordered[lIdx].missOrBad)
            {
                --runMissBad;
            }
            ++lIdx;
        }

        const int count = static_cast<int>(rIdx - lIdx);
        const double clampedLoss = std::max(0.0, runLoss);
        const float localAcc = (count > 0)
            ? static_cast<float>(std::clamp((runAccW / static_cast<double>(count)) * 100.0, 0.0, 100.0))
            : 100.0f;
        const double clampedAbsOff = std::max(0.0, runAbsOff);

        bool take = false;
        if (!hasBest)
        {
            take = true;
        }
        else if (!isAllPerfect)
        {
            if (clampedLoss > bestLoss + 1e-6)
            {
                take = true;
            }
            else if (std::abs(clampedLoss - bestLoss) <= 1e-6 && count > 0)
            {
                if (localAcc < bestLocalAcc - 1e-4f)
                {
                    take = true;
                }
                else if (std::abs(localAcc - bestLocalAcc) <= 1e-4f && runMissBad > bestMissBad)
                {
                    take = true;
                }
            }
        }
        else
        {
            if (count > bestCount)
            {
                take = true;
            }
            else if (count == bestCount && clampedAbsOff > bestAbsOff + 1e-6)
            {
                take = true;
            }
        }

        if (take)
        {
            hasBest = true;
            bestStart = startMs;
            bestLoss = clampedLoss;
            bestLocalAcc = localAcc;
            bestCount = count;
            bestMissBad = runMissBad;
            bestAbsOff = clampedAbsOff;
        }
    }

    const int bestEnd = bestStart + winDur;
    result.windowStartMs = bestStart;
    result.windowEndMs = bestEnd;
    result.practiceStartMs = std::max(0, bestStart - kPracticeLeadInMs);
    result.practiceEndMs = std::min(
        std::max(songDurationMs, bestEnd),
        bestEnd + kPracticeTailMs);
    if (result.practiceEndMs <= result.practiceStartMs)
    {
        result.practiceEndMs = result.practiceStartMs + winDur;
    }
    result.totalLoss = static_cast<float>(std::max(0.0, bestLoss));
    result.localAccuracy = bestLocalAcc;
    result.noteCount = std::max(0, bestCount);
    result.missAndBadCount = std::max(0, bestMissBad);
    return result;
}

} // namespace sakura::game
