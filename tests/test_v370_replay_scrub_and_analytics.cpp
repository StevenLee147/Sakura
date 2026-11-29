// tests/test_v370_replay_scrub_and_analytics.cpp — v3.7.0 ReplayTheater 2000ms keyframe scrubbing, WSOLA 0.25x~2.0x & PerformanceAnalytics v2 tests

#include "test_framework.h"

#include "audio/fft.h"
#include "audio/time_stretcher.h"
#include "game/analytics.h"
#include "game/chart.h"
#include "game/chart_utils.h"
#include "game/gameplay_mods.h"
#include "game/play_session.h"
#include "game/replay.h"
#include "game/replay_theater.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <complex>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <numbers>
#include <span>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

namespace fs = std::filesystem;

using namespace sakura::game;
using sakura::audio::TimeStretcher;
using sakura::tests::Matchers::WithinAbs;
using sakura::tests::Matchers::WithinRel;

namespace
{

JudgmentSample MakeJudgmentSample(int timeMs,
                                  int hitErrorMs,
                                  JudgeResult result,
                                  bool isKeyboard,
                                  int lane,
                                  bool timed,
                                  float x = 0.5f,
                                  float y = 0.5f,
                                  bool isSynergy = false,
                                  int comboAfter = 0)
{
    JudgmentSample sample{};
    sample.timeMs = timeMs;
    sample.hitErrorMs = hitErrorMs;
    sample.result = result;
    sample.isKeyboard = isKeyboard;
    sample.lane = lane;
    sample.isSynergy = isSynergy;
    sample.comboAfter = comboAfter;
    sample.timed = timed;
    sample.x = x;
    sample.y = y;
    return sample;
}

KeyboardNote MakeKbNote(int timeMs, int lane, NoteType type, int durationMs = 0, int linkId = 0)
{
    KeyboardNote note{};
    note.time = timeMs;
    note.lane = lane;
    note.type = type;
    note.duration = durationMs;
    note.linkId = linkId;
    return note;
}

MouseNote MakeCircleNote(int timeMs, float x, float y, int linkId = 0, int requireLane = -1)
{
    MouseNote note{};
    note.time = timeMs;
    note.x = x;
    note.y = y;
    note.type = NoteType::Circle;
    note.linkId = linkId;
    note.requireLane = requireLane;
    return note;
}

MouseNote MakeSliderNote(int timeMs,
                         float x,
                         float y,
                         int sliderDurationMs,
                         std::vector<std::pair<float, float>> path,
                         int linkId = 0,
                         int requireLane = -1)
{
    MouseNote note{};
    note.time = timeMs;
    note.x = x;
    note.y = y;
    note.type = NoteType::Slider;
    note.sliderDuration = sliderDurationMs;
    note.sliderPath = std::move(path);
    note.linkId = linkId;
    note.requireLane = requireLane;
    return note;
}

SessionInput MakeSessionInput(int timeMs, InputKind kind, int lane = 0, float x = 0.5f, float y = 0.5f)
{
    SessionInput input{};
    input.time = timeMs;
    input.kind = kind;
    input.lane = lane;
    input.x = x;
    input.y = y;
    return input;
}

// Builds a >21,000ms dual-zone chart containing Tap, Hold, Circle, Slider, Thumb (lane == 4),
// cross-zone linkId chords, and requireLane modifiers, with active Holds/Sliders straddling
// 2000ms keyframe boundaries and scrub probe timestamps.
ChartData MakeTheaterDualZoneChart()
{
    ChartData chart;
    chart.version = 3;
    chart.timingPoints.push_back(TimingPoint{0, 150.0f, 4, 4});
    chart.svPoints.push_back(SVPoint{0, 1.0f, "linear"});
    chart.svPoints.push_back(SVPoint{10000, 1.25f, "linear"});

    chart.keyboardNotes = {
        MakeKbNote(1000, 0, NoteType::Tap, 0, 1),                 // [0] Link chord #1
        MakeKbNote(1500, kThumbLaneIndex, NoteType::Tap, 0, 0),   // [1] Thumb tap
        MakeKbNote(2200, 1, NoteType::Tap, 0, 0),                 // [2] Hit Great (+36ms)
        MakeKbNote(2800, 2, NoteType::Hold, 1500, 0),             // [3] Hold 2800..4300 (active @ 3200 & 4000)
        MakeKbNote(5000, 3, NoteType::Tap, 0, 0),                 // [4] Unhit -> Miss #1 (~5160ms)
        MakeKbNote(6200, 0, NoteType::Tap, 0, 2),                 // [5] Link chord #2
        MakeKbNote(8900, 1, NoteType::Tap, 0, 0),                 // [6] Hit Good (+65ms)
        MakeKbNote(9500, kThumbLaneIndex, NoteType::Tap, 0, 0),   // [7] Thumb tap
        MakeKbNote(11800, 3, NoteType::Hold, 1000, 0),            // [8] Hold 11800..12800 (active @ 12000 & 12345)
        MakeKbNote(13500, 2, NoteType::Tap, 0, 3),                // [9] Link chord #3
        MakeKbNote(16600, 0, NoteType::Tap, 0, 0)                 // [10] Hit Bad (+100ms)
    };

    chart.mouseNotes = {
        MakeCircleNote(1000, 0.30f, 0.40f, 1, -1),                // [0] Link chord #1
        MakeCircleNote(4600, 0.65f, 0.35f, 0, 0),                 // [1] requireLane == 0
        MakeCircleNote(6200, 0.45f, 0.55f, 2, -1),                // [2] Link chord #2
        MakeSliderNote(7200, 0.25f, 0.30f, 1200,
                       {{0.45f, 0.40f}, {0.65f, 0.50f}, {0.80f, 0.60f}}, 0, -1), // [3] Slider 7200..8400 (active @ 7650 & 8000)
        MakeCircleNote(10500, 0.75f, 0.25f, 0, -1),               // [4] Unhit -> Miss #2 (~10660ms)
        MakeCircleNote(13500, 0.55f, 0.45f, 3, -1),               // [5] Link chord #3
        MakeSliderNote(14900, 0.20f, 0.60f, 1200,
                       {{0.40f, 0.55f}, {0.60f, 0.50f}, {0.75f, 0.45f}}, 0, -1)  // [6] Slider 14900..16100 (active @ 15400 & 16000)
    };

    // 10 rapid cross-zone linkId chord pairs in [17050..18170] (skipping 18000ms boundary)
    // to fill Fever gauge to 100% and activate Fever before 18900ms scrub probe!
    static constexpr std::array<int, 10> kSynergyBurstTimes = {
        17050, 17170, 17290, 17410, 17530, 17650, 17770, 17890, 18050, 18170
    };
    for (std::size_t k = 0; k < kSynergyBurstTimes.size(); ++k)
    {
        const int t = kSynergyBurstTimes[k];
        const int lane = (k == 3u) ? kThumbLaneIndex : static_cast<int>(k % 4u);
        const int linkId = 10 + static_cast<int>(k);
        const float cx = 0.28f + 0.08f * static_cast<float>(k % 5u);
        const float cy = 0.32f + 0.10f * static_cast<float>(k % 4u);
        chart.keyboardNotes.push_back(MakeKbNote(t, lane, NoteType::Tap, 0, linkId));
        chart.mouseNotes.push_back(MakeCircleNote(t + 4, cx, cy, linkId, -1));
    }

    // Active Hold straddling 18900ms + closing notes beyond 21,000ms
    chart.keyboardNotes.push_back(MakeKbNote(18500, 1, NoteType::Hold, 1000, 0)); // Hold 18500..19500 (active @ 18900)
    chart.keyboardNotes.push_back(MakeKbNote(20300, 2, NoteType::Tap, 0, 30));
    chart.keyboardNotes.push_back(MakeKbNote(21200, 0, NoteType::Tap, 0, 0));

    chart.mouseNotes.push_back(MakeCircleNote(20300, 0.70f, 0.30f, 30, -1));

    return chart;
}

Replay RecordScriptedTheaterReplay(const ChartData& baseChart,
                                   std::uint32_t modFlags = 0u,
                                   std::uint32_t modSeed = 0u)
{
    ChartData working = baseChart;
    if (modFlags != 0u)
    {
        ApplyModsToChart(working, modFlags, modSeed);
    }

    struct ScheduledAction
    {
        int seq = 0;
        SessionInput input{};
    };
    std::vector<ScheduledAction> actions;
    int nextSeq = 0;
    auto push = [&](int timeMs, InputKind kind, int lane = 0, float x = 0.5f, float y = 0.5f)
    {
        actions.push_back(ScheduledAction{nextSeq++, MakeSessionInput(timeMs, kind, lane, x, y)});
    };

    const auto& kb = working.keyboardNotes;
    const auto& ms = working.mouseNotes;

    // [0] Link chord #1 @ 1000
    push(1000, InputKind::LaneDown, kb[0].lane);
    push(1005, InputKind::MouseDown, 0, ms[0].x + 0.012f, ms[0].y - 0.010f);
    push(1030, InputKind::MouseUp, 0, ms[0].x + 0.012f, ms[0].y - 0.010f);
    push(1035, InputKind::LaneUp, kb[0].lane);

    // [1] Thumb tap @ 1500
    push(1508, InputKind::LaneDown, kb[1].lane);
    push(1538, InputKind::LaneUp, kb[1].lane);

    // [2] Great tap @ 2200 (+36ms late)
    push(2236, InputKind::LaneDown, kb[2].lane);
    push(2266, InputKind::LaneUp, kb[2].lane);

    // [3] Hold @ 2800..4300 (active @ 3200 & 4000)
    push(2800, InputKind::LaneDown, kb[3].lane);
    push(4340, InputKind::LaneUp, kb[3].lane);

    // ms[1] Circle with requireLane @ 4600
    push(4590, InputKind::LaneDown, ms[1].requireLane);
    push(4602, InputKind::MouseDown, 0, ms[1].x - 0.015f, ms[1].y + 0.012f);
    push(4628, InputKind::MouseUp, 0, ms[1].x - 0.015f, ms[1].y + 0.012f);
    push(4638, InputKind::LaneUp, ms[1].requireLane);

    // kb[4] @ 5000 intentionally unhit -> Miss #1 around 5160ms

    // [5] Link chord #2 @ 6200
    push(6195, InputKind::LaneDown, kb[5].lane);
    push(6202, InputKind::MouseDown, 0, ms[2].x + 0.010f, ms[2].y + 0.010f);
    push(6228, InputKind::MouseUp, 0, ms[2].x + 0.010f, ms[2].y + 0.010f);
    push(6235, InputKind::LaneUp, kb[5].lane);

    // ms[3] Slider @ 7200..8400 (waypoints @ 7600, 8000, 8400)
    push(7200, InputKind::MouseDown, 0, ms[3].x, ms[3].y);
    push(7550, InputKind::Pointer, 0, ms[3].sliderPath[0].first, ms[3].sliderPath[0].second);
    push(7950, InputKind::Pointer, 0, ms[3].sliderPath[1].first, ms[3].sliderPath[1].second);
    push(8350, InputKind::Pointer, 0, ms[3].sliderPath[2].first, ms[3].sliderPath[2].second);
    push(8450, InputKind::MouseUp, 0, ms[3].sliderPath[2].first, ms[3].sliderPath[2].second);

    // kb[6] Good tap @ 8900 (+65ms late)
    push(8965, InputKind::LaneDown, kb[6].lane);
    push(8990, InputKind::LaneUp, kb[6].lane);

    // kb[7] Thumb tap @ 9500
    push(9500, InputKind::LaneDown, kb[7].lane);
    push(9535, InputKind::LaneUp, kb[7].lane);

    // ms[4] @ 10500 intentionally unhit -> Miss #2 around 10660ms

    // kb[8] Hold @ 11800..12800 (active @ 12000 & 12345)
    push(11810, InputKind::LaneDown, kb[8].lane);
    push(12840, InputKind::LaneUp, kb[8].lane);

    // kb[9] + ms[5] Link chord #3 @ 13500
    push(13500, InputKind::LaneDown, kb[9].lane);
    push(13505, InputKind::MouseDown, 0, ms[5].x - 0.010f, ms[5].y + 0.015f);
    push(13530, InputKind::MouseUp, 0, ms[5].x - 0.010f, ms[5].y + 0.015f);
    push(13538, InputKind::LaneUp, kb[9].lane);

    // ms[6] Slider @ 14900..16100 (waypoints @ 15300, 15700, 16100)
    push(14900, InputKind::MouseDown, 0, ms[6].x, ms[6].y);
    push(15250, InputKind::Pointer, 0, ms[6].sliderPath[0].first, ms[6].sliderPath[0].second);
    push(15650, InputKind::Pointer, 0, ms[6].sliderPath[1].first, ms[6].sliderPath[1].second);
    push(16050, InputKind::Pointer, 0, ms[6].sliderPath[2].first, ms[6].sliderPath[2].second);
    push(16150, InputKind::MouseUp, 0, ms[6].sliderPath[2].first, ms[6].sliderPath[2].second);

    // kb[10] Bad tap @ 16600 (+100ms late)
    push(16700, InputKind::LaneDown, kb[10].lane);
    push(16730, InputKind::LaneUp, kb[10].lane);

    // 10 cross-zone chord pairs: kb[11..20] & ms[7..16]
    for (std::size_t k = 0; k < 10u; ++k)
    {
        const auto& kNote = kb[11u + k];
        const auto& mNote = ms[7u + k];
        const float offsetX = (k % 2u == 0u) ? 0.018f : -0.016f;
        const float offsetY = (k % 3u == 0u) ? -0.014f : 0.015f;
        push(kNote.time, InputKind::LaneDown, kNote.lane);
        push(mNote.time, InputKind::MouseDown, 0, mNote.x + offsetX, mNote.y + offsetY);
        push(mNote.time + 20, InputKind::MouseUp, 0, mNote.x + offsetX, mNote.y + offsetY);
        push(kNote.time + 25, InputKind::LaneUp, kNote.lane);
    }

    // kb[21] Hold @ 18500..19500 (active @ 18900)
    push(18505, InputKind::LaneDown, kb[21].lane);
    push(19540, InputKind::LaneUp, kb[21].lane);

    // kb[22] + ms[17] Link chord @ 20300
    push(20300, InputKind::LaneDown, kb[22].lane);
    push(20305, InputKind::MouseDown, 0, ms[17].x - 0.012f, ms[17].y + 0.012f);
    push(20330, InputKind::MouseUp, 0, ms[17].x - 0.012f, ms[17].y + 0.012f);
    push(20338, InputKind::LaneUp, kb[22].lane);

    // kb[23] closing Tap @ 21200
    push(21205, InputKind::LaneDown, kb[23].lane);
    push(21235, InputKind::LaneUp, kb[23].lane);

    // Interleave regular 10ms frame ticks through 23,500ms so all notes finalize cleanly
    for (int t = 0; t <= 23500; t += 10)
    {
        actions.push_back(ScheduledAction{1000000 + t, MakeSessionInput(t, InputKind::Tick)});
    }

    std::stable_sort(actions.begin(), actions.end(), [](const ScheduledAction& a, const ScheduledAction& b)
    {
        if (a.input.time != b.input.time)
        {
            return a.input.time < b.input.time;
        }
        const bool aTick = (a.input.kind == InputKind::Tick);
        const bool bTick = (b.input.kind == InputKind::Tick);
        if (aTick != bTick)
        {
            return !aTick;
        }
        return a.seq < b.seq;
    });

    PlaySession recorder;
    recorder.SetMods(modFlags, modSeed);
    recorder.Initialize(working, false, 0, 0);
    for (const auto& item : actions)
    {
        recorder.Submit(item.input);
    }
    REQUIRE(recorder.Complete());

    Replay replay;
    replay.chartId = "v370_theater_dual_zone";
    replay.chartHash = Replay::Hash(baseChart);
    replay.difficulty = 3;
    replay.rate = 1.0f;
    replay.startMs = 0;
    replay.modFlags = modFlags;
    replay.modSeed = modSeed;
    replay.inputs = recorder.Recording();
    return replay;
}

void RunLinearPlaySessionToMs(const ChartData& baseChart,
                              const Replay& replay,
                              int targetMs,
                              int totalDurationMs,
                              ChartData& outWorkingChart,
                              PlaySession& outSession)
{
    const int clampedMs = std::clamp(targetMs, 0, totalDurationMs);
    outWorkingChart = baseChart;
    if (replay.modFlags != 0u)
    {
        ApplyModsToChart(outWorkingChart, replay.modFlags, replay.modSeed);
    }

    outSession = PlaySession{};
    outSession.SetMods(replay.modFlags, replay.modSeed);
    outSession.Initialize(outWorkingChart, false, replay.startMs, 0);
    outSession.SetPointerScale(replay.pointerScaleX, replay.pointerScaleY);

    for (const auto& input : replay.inputs)
    {
        if (input.time > clampedMs)
        {
            break;
        }
        outSession.Submit(input);
    }
    outSession.Submit(MakeSessionInput(clampedMs, InputKind::Tick));
}

void RequireExactSessionBitIdentity(const PlaySession& actual, const PlaySession& expected)
{
    const ScoreCalculator& aScore = actual.Score();
    const ScoreCalculator& eScore = expected.Score();

    REQUIRE(aScore.GetScore() == eScore.GetScore());
    REQUIRE(aScore.GetCombo() == eScore.GetCombo());
    REQUIRE(aScore.GetMaxCombo() == eScore.GetMaxCombo());
    REQUIRE(aScore.GetAccuracy() == eScore.GetAccuracy());
    REQUIRE(aScore.GetPerfectCount() == eScore.GetPerfectCount());
    REQUIRE(aScore.GetGreatCount() == eScore.GetGreatCount());
    REQUIRE(aScore.GetGoodCount() == eScore.GetGoodCount());
    REQUIRE(aScore.GetBadCount() == eScore.GetBadCount());
    REQUIRE(aScore.GetMissCount() == eScore.GetMissCount());
    REQUIRE(aScore.GetJudgedCount() == eScore.GetJudgedCount());
    REQUIRE(aScore.GetFeverEnergy() == eScore.GetFeverEnergy());
    REQUIRE(aScore.IsFeverActive() == eScore.IsFeverActive());
    REQUIRE(aScore.GetFeverRemainingMs() == eScore.GetFeverRemainingMs());
    REQUIRE(aScore.GetFeverCount() == eScore.GetFeverCount());
    REQUIRE(aScore.GetFeverBonus() == eScore.GetFeverBonus());
    REQUIRE(aScore.GetSynergyCount() == eScore.GetSynergyCount());
    REQUIRE(aScore.GetThumbHitCount() == eScore.GetThumbHitCount());

    REQUIRE(actual.Complete() == expected.Complete());
    REQUIRE(actual.Lanes() == expected.Lanes());
    REQUIRE(actual.MouseDown() == expected.MouseDown());
    REQUIRE(actual.RightMouseDown() == expected.RightMouseDown());
    REQUIRE(actual.MouseX() == expected.MouseX());
    REQUIRE(actual.MouseY() == expected.MouseY());
    REQUIRE(actual.ClickVectors().size() == expected.ClickVectors().size());

    const auto& aHolds = actual.Holds();
    const auto& eHolds = expected.Holds();
    REQUIRE(aHolds.size() == eHolds.size());
    for (std::size_t i = 0; i < aHolds.size(); ++i)
    {
        REQUIRE(aHolds[i].noteIndex == eHolds[i].noteIndex);
        REQUIRE(aHolds[i].isHeld == eHolds[i].isHeld);
        REQUIRE(aHolds[i].headJudged == eHolds[i].headJudged);
        REQUIRE(aHolds[i].headResult == eHolds[i].headResult);
        REQUIRE(aHolds[i].releaseTimeMs == eHolds[i].releaseTimeMs);
        REQUIRE(aHolds[i].lastHeldTimeMs == eHolds[i].lastHeldTimeMs);
        REQUIRE(aHolds[i].finalized == eHolds[i].finalized);
    }

    const auto& aSliders = actual.Sliders();
    const auto& eSliders = expected.Sliders();
    REQUIRE(aSliders.size() == eSliders.size());
    for (std::size_t i = 0; i < aSliders.size(); ++i)
    {
        REQUIRE(aSliders[i].noteIndex == eSliders[i].noteIndex);
        REQUIRE(aSliders[i].headJudged == eSliders[i].headJudged);
        REQUIRE(aSliders[i].headResult == eSliders[i].headResult);
        REQUIRE(aSliders[i].nextWaypointIndex == eSliders[i].nextWaypointIndex);
        REQUIRE(aSliders[i].isMissed == eSliders[i].isMissed);
        REQUIRE(aSliders[i].finalized == eSliders[i].finalized);
        REQUIRE(aSliders[i].lastDownTimeMs == eSliders[i].lastDownTimeMs);
    }
}

float EstimateDominantLeftChannelHz(const std::vector<float>& stereoPcm, int sampleRate)
{
    constexpr std::size_t kN = 1024u;
    const std::size_t totalFrames = stereoPcm.size() / 2u;
    const std::size_t startFrame = totalFrames / 4u;
    std::array<std::complex<float>, kN> spec{};
    for (std::size_t i = 0; i < kN && (startFrame + i) < totalFrames; ++i)
    {
        const float w = 0.5f * (1.0f - std::cos(
            2.0f * std::numbers::pi_v<float> * static_cast<float>(i) / static_cast<float>(kN)));
        spec[i] = stereoPcm[(startFrame + i) * 2u] * w;
    }
    sakura::audio::FFT(spec);
    std::size_t bestBin = 1u;
    float bestMag = 0.0f;
    for (std::size_t b = 1u; b < kN / 2u; ++b)
    {
        const float mag = std::abs(spec[b]);
        if (mag > bestMag)
        {
            bestMag = mag;
            bestBin = b;
        }
    }
    return static_cast<float>(bestBin) * static_cast<float>(sampleRate) / static_cast<float>(kN);
}

} // namespace

TEST_CASE("ReplayTheater 2000ms keyframe indexing, timeline markers and random scrubbing bit-identity",
          "[replay][theater][scrub][v370]")
{
    static_assert(kReplayKeyframeIntervalMs == 2000,
                  "kReplayKeyframeIntervalMs must equal 2000ms");
    REQUIRE(sizeof(TimelineMarker) > 0u);
    REQUIRE(sizeof(ClickErrorSample) > 0u);
    REQUIRE(sizeof(InputTelemetryState) > 0u);

    const ChartData baseChart = MakeTheaterDualZoneChart();
    REQUIRE(ChartEndTime(baseChart) > 20000);

    const Replay replay = RecordScriptedTheaterReplay(baseChart);

    ReplayTheater theater;
    REQUIRE(theater.Initialize(baseChart, replay));

    const int totalDurationMs = theater.GetTotalDurationMs();
    REQUIRE(totalDurationMs > 20000);
    REQUIRE(theater.GetKeyframeCount() >= 11u);

    // Verify TimelineMarker collection captures expected Miss, Bad and Fever timestamps
    const auto& markers = theater.GetMarkers();
    REQUIRE(!markers.empty());

    bool foundMissAround5000 = false;
    bool foundMissAround10500 = false;
    bool foundBadAround16600 = false;
    bool foundFeverMarker = false;
    for (const auto& marker : markers)
    {
        const int t = marker.timeMs;
        const TimelineMarkerKind kind = marker.kind;
        if (kind == TimelineMarkerKind::Miss && t >= 5000 && t <= 5200)
        {
            foundMissAround5000 = true;
        }
        if (kind == TimelineMarkerKind::Miss && t >= 10500 && t <= 10700)
        {
            foundMissAround10500 = true;
        }
        if (kind == TimelineMarkerKind::Bad && t >= 16600 && t <= 16750)
        {
            foundBadAround16600 = true;
        }
        if (kind == TimelineMarkerKind::Fever)
        {
            foundFeverMarker = true;
        }
    }
    REQUIRE(foundMissAround5000);
    REQUIRE(foundMissAround10500);
    REQUIRE(foundBadAround16600);
    REQUIRE(foundFeverMarker);

    // Scrub through the exact non-monotonic sequence and require 100% bit-identity vs fresh linear PlaySession
    const std::array<int, 7> scrubSequence = {
        15400, 3200, 18900, 0, 7650, 12345, totalDurationMs
    };

    for (const int targetMs : scrubSequence)
    {
        theater.SeekToMs(targetMs);
        REQUIRE(theater.GetCurrentTimeMs() == std::clamp(targetMs, 0, totalDurationMs));

        ChartData linearChart;
        PlaySession linearSession;
        RunLinearPlaySessionToMs(baseChart, replay, targetMs, totalDurationMs, linearChart, linearSession);

        RequireExactSessionBitIdentity(theater.Session(), linearSession);

        // Verify active holds/sliders and Fever state are genuinely exercised at mid-note scrub points
        if (targetMs == 3200 || targetMs == 12345 || targetMs == 18900)
        {
            REQUIRE(theater.Session().Holds().size() == 1u);
            REQUIRE(theater.Session().Holds()[0].isHeld);
        }
        if (targetMs == 7650 || targetMs == 15400)
        {
            REQUIRE(theater.Session().Sliders().size() == 1u);
            REQUIRE(!theater.Session().Sliders()[0].finalized);
        }
        if (targetMs == 18900)
        {
            REQUIRE(theater.Session().Score().IsFeverActive());
        }
        if (targetMs == totalDurationMs)
        {
            REQUIRE(theater.Session().Complete());
            REQUIRE(theater.Session().Score().GetMissCount() == 2);
            REQUIRE(theater.Session().Score().GetBadCount() == 1);
            REQUIRE(theater.Session().Score().GetGoodCount() == 1);
            REQUIRE(theater.Session().Score().GetGreatCount() == 1);
            REQUIRE(theater.Session().Score().GetPerfectCount() > 20);
        }
    }

    // Also verify out-of-bounds SeekToMs clamping and monotonic AdvanceToMs micro-stepping (16ms frame steps)
    theater.SeekToMs(-500);
    REQUIRE(theater.GetCurrentTimeMs() == 0);
    for (int t = 16; t <= 3200; t += 16)
    {
        theater.AdvanceToMs(t);
    }
    {
        ChartData linearChart;
        PlaySession linearSession;
        RunLinearPlaySessionToMs(baseChart, replay, 3200, totalDurationMs, linearChart, linearSession);
        RequireExactSessionBitIdentity(theater.Session(), linearSession);
    }

    theater.SeekToMs(totalDurationMs + 5000);
    REQUIRE(theater.GetCurrentTimeMs() == totalDurationMs);
}

TEST_CASE("ReplayTheater ModFlags::Random v3 replay scrubbing bit-identity, speed presets and input telemetry",
          "[replay][theater][mods][v370]")
{
    const ChartData baseChart = MakeTheaterDualZoneChart();
    constexpr std::uint32_t kModSeed = 0xCAFEBABEu;
    constexpr std::uint32_t kRandomMods = ModBit(ModFlags::Random) | ModBit(ModFlags::Hidden);
    const std::array<int, 4> expectedPerm = BuildRandomLanePermutation(kModSeed);

    const Replay rawModdedReplay = RecordScriptedTheaterReplay(baseChart, kRandomMods, kModSeed);

    // Round-trip through .skr v3 file inside workspace build/qa directory
    std::error_code ec;
    const fs::path qaDir = fs::current_path() / "build" / "qa" / "test_v370_replay_scrub";
    fs::remove_all(qaDir, ec);
    fs::create_directories(qaDir, ec);
    const fs::path skrPath = qaDir / "theater_random_v3.skr";

    REQUIRE(rawModdedReplay.Save(skrPath.string()));
    const auto loadedReplay = Replay::Load(skrPath.string());
    REQUIRE(loadedReplay.has_value());
    REQUIRE(loadedReplay->modFlags == kRandomMods);
    REQUIRE(loadedReplay->modSeed == kModSeed);

    ReplayTheater moddedTheater;
    REQUIRE(moddedTheater.Initialize(baseChart, *loadedReplay));

    // WorkingChart must reflect deterministic Random 4K permutation while preserving Thumb lane == 4
    const ChartData& workingChart = moddedTheater.WorkingChart();
    REQUIRE(workingChart.keyboardNotes.size() == baseChart.keyboardNotes.size());
    REQUIRE(workingChart.keyboardNotes[0].lane == expectedPerm[static_cast<std::size_t>(baseChart.keyboardNotes[0].lane)]);
    REQUIRE(workingChart.keyboardNotes[1].lane == kThumbLaneIndex);
    REQUIRE(workingChart.keyboardNotes[2].lane == expectedPerm[static_cast<std::size_t>(baseChart.keyboardNotes[2].lane)]);
    REQUIRE(workingChart.keyboardNotes[3].lane == expectedPerm[static_cast<std::size_t>(baseChart.keyboardNotes[3].lane)]);

    const int totalDurationMs = moddedTheater.GetTotalDurationMs();
    REQUIRE(totalDurationMs > 20000);
    REQUIRE(moddedTheater.GetKeyframeCount() >= 11u);

    const std::array<int, 7> scrubSequence = {
        15400, 3200, 18900, 0, 7650, 12345, totalDurationMs
    };
    for (const int targetMs : scrubSequence)
    {
        moddedTheater.SeekToMs(targetMs);
        ChartData linearChart;
        PlaySession linearSession;
        RunLinearPlaySessionToMs(baseChart, *loadedReplay, targetMs, totalDurationMs, linearChart, linearSession);
        RequireExactSessionBitIdentity(moddedTheater.Session(), linearSession);
    }

    // Verify InputTelemetryState while a Hold is actively held at 3200ms and during dual-zone burst at 17920ms
    moddedTheater.SeekToMs(3200);
    const InputTelemetryState holdTelemetry = moddedTheater.BuildInputTelemetry(1200);
    const std::size_t heldLaneIdx = static_cast<std::size_t>(workingChart.keyboardNotes[3].lane);
    REQUIRE(holdTelemetry.laneDown[heldLaneIdx]);
    REQUIRE(holdTelemetry.lanePressCounts[heldLaneIdx] >= 1);

    moddedTheater.SeekToMs(17920);
    const InputTelemetryState telemetry = moddedTheater.BuildInputTelemetry(1200);
    REQUIRE(telemetry.currentKps > 0.0f);
    REQUIRE(!telemetry.recentClickVectors.empty());
    REQUIRE(telemetry.recentClickVectors.size() <= 8u);
    REQUIRE(std::abs(telemetry.recentClickVectors.back().clickX - telemetry.recentClickVectors.back().targetX) > 0.005f);

    // Verify kSpeedPresets & StepSpeedPreset clamping across [0.25x .. 2.00x]
    REQUIRE(ReplayTheater::kSpeedPresets.size() == 7u);
    REQUIRE_THAT(ReplayTheater::kSpeedPresets.front(), WithinAbs(0.25, 1e-5));
    REQUIRE_THAT(ReplayTheater::kSpeedPresets.back(), WithinAbs(2.00, 1e-5));
    REQUIRE_THAT(ReplayTheater::StepSpeedPreset(1.00f, -1), WithinAbs(0.75, 1e-5));
    REQUIRE_THAT(ReplayTheater::StepSpeedPreset(0.75f, -2), WithinAbs(0.25, 1e-5));
    REQUIRE_THAT(ReplayTheater::StepSpeedPreset(0.25f, -3), WithinAbs(0.25, 1e-5));
    REQUIRE_THAT(ReplayTheater::StepSpeedPreset(1.00f, +1), WithinAbs(1.25, 1e-5));
    REQUIRE_THAT(ReplayTheater::StepSpeedPreset(1.25f, +2), WithinAbs(2.00, 1e-5));
    REQUIRE_THAT(ReplayTheater::StepSpeedPreset(2.00f, +4), WithinAbs(2.00, 1e-5));

    fs::remove_all(qaDir, ec);
}

TEST_CASE("WSOLA TimeStretcher 0.25x to 2.0x stereo 48kHz duration ratio, finiteness, clipping and RMS stability",
          "[audio][wsola][v370]")
{
    constexpr int kSampleRate = 48000;
    constexpr int kChannels = 2;
    constexpr int kInputFrames = kSampleRate; // 1.0s stereo 48kHz
    constexpr float kLeftFreqHz = 468.75f;    // Exact bin 10 of 1024-pt FFT at 48kHz
    constexpr float kRightFreqHz = 609.375f;  // Exact bin 13 of 1024-pt FFT at 48kHz

    std::vector<float> inputPcm(static_cast<std::size_t>(kInputFrames * kChannels));
    for (int f = 0; f < kInputFrames; ++f)
    {
        const float t = static_cast<float>(f) / static_cast<float>(kSampleRate);
        const float left = 0.62f * std::sin(2.0f * std::numbers::pi_v<float> * kLeftFreqHz * t)
                         + 0.18f * std::sin(4.0f * std::numbers::pi_v<float> * kLeftFreqHz * t);
        const float right = 0.62f * std::sin(2.0f * std::numbers::pi_v<float> * kRightFreqHz * t)
                          + 0.18f * std::cos(2.0f * std::numbers::pi_v<float> * kLeftFreqHz * t);
        inputPcm[static_cast<std::size_t>(f * 2)]     = left;
        inputPcm[static_cast<std::size_t>(f * 2 + 1)] = right;
    }

    static constexpr std::array<float, 4> kRates = {0.25f, 0.50f, 1.00f, 2.00f};
    for (const float rate : kRates)
    {
        const std::vector<float> stretched = TimeStretcher::StretchInterleaved(
            inputPcm, kChannels, kSampleRate, rate);

        REQUIRE(!stretched.empty());
        REQUIRE((stretched.size() % static_cast<std::size_t>(kChannels)) == 0u);

        const std::size_t outFrames = stretched.size() / static_cast<std::size_t>(kChannels);
        const double expectedFrameRatio = 1.0 / static_cast<double>(rate);
        const double actualFrameRatio = static_cast<double>(outFrames) / static_cast<double>(kInputFrames);

        if (std::abs(rate - 1.00f) < 1e-5f)
        {
            REQUIRE(stretched.size() == inputPcm.size());
        }
        REQUIRE_THAT(actualFrameRatio, WithinRel(expectedFrameRatio, 0.025));

        bool allFinite = true;
        float maxAbsSample = 0.0f;
        double sumSqLeft = 0.0;
        double sumSqRight = 0.0;
        for (std::size_t f = 0; f < outFrames; ++f)
        {
            const float sL = stretched[f * 2u];
            const float sR = stretched[f * 2u + 1u];
            if (!std::isfinite(sL) || !std::isfinite(sR))
            {
                allFinite = false;
                break;
            }
            maxAbsSample = std::max(maxAbsSample, std::max(std::abs(sL), std::abs(sR)));
            sumSqLeft += static_cast<double>(sL) * static_cast<double>(sL);
            sumSqRight += static_cast<double>(sR) * static_cast<double>(sR);
        }

        REQUIRE(allFinite);
        REQUIRE(maxAbsSample <= 1.05f);

        const double rmsLeft = std::sqrt(sumSqLeft / static_cast<double>(outFrames));
        const double rmsRight = std::sqrt(sumSqRight / static_cast<double>(outFrames));
        REQUIRE(rmsLeft > 0.20);
        REQUIRE(rmsRight > 0.20);

        // Pitch must remain locked near 468.75Hz across 0.25x ~ 2.0x
        REQUIRE_THAT(EstimateDominantLeftChannelHz(stretched, kSampleRate), WithinAbs(kLeftFreqHz, 55.0));
    }
}

TEST_CASE("PerformanceAnalytics v2 per-lane stats, scatter drift timeline and 8x8 mouse spatial heatmap",
          "[analytics][heatmap][lanes][v370]")
{
    std::vector<JudgmentSample> samples;

    // Lane 0 (A): 6 Perfect hits, offsets {+4, +6, +4, +6, +5, +5} -> mean +5.0ms, 100% acc
    const std::array<int, 6> lane0Offsets = {4, 6, 4, 6, 5, 5};
    for (std::size_t i = 0; i < lane0Offsets.size(); ++i)
    {
        samples.push_back(MakeJudgmentSample(
            1000 + static_cast<int>(i) * 400, lane0Offsets[i], JudgeResult::Perfect, true, 0, true));
    }

    // Lane 1 (S): 6 Perfect hits, constant offset -10ms -> mean -10.0ms, stdDev 0.0ms, 100% acc
    for (int i = 0; i < 6; ++i)
    {
        samples.push_back(MakeJudgmentSample(
            4000 + i * 400, -10, JudgeResult::Perfect, true, 1, true));
    }

    // Lane 2 (D): 2 Perfect (0ms) + 2 Good (-60ms) + 2 Miss (untimed) -> 46.6667% acc, weakest lane!
    samples.push_back(MakeJudgmentSample(7000, 0, JudgeResult::Perfect, true, 2, true));
    samples.push_back(MakeJudgmentSample(7400, 0, JudgeResult::Perfect, true, 2, true));
    samples.push_back(MakeJudgmentSample(7800, -60, JudgeResult::Good, true, 2, true));
    samples.push_back(MakeJudgmentSample(8200, -60, JudgeResult::Good, true, 2, true));
    samples.push_back(MakeJudgmentSample(8600, 0, JudgeResult::Miss, true, 2, false));
    samples.push_back(MakeJudgmentSample(9000, 0, JudgeResult::Miss, true, 2, false));

    // Lane 3 (F): 3 Perfect (+10ms) + 3 Great (+30ms) -> 85.0% acc, mean +20.0ms
    for (int i = 0; i < 3; ++i)
    {
        samples.push_back(MakeJudgmentSample(10000 + i * 350, 10, JudgeResult::Perfect, true, 3, true));
        samples.push_back(MakeJudgmentSample(11200 + i * 350, 30, JudgeResult::Great, true, 3, true));
    }

    // Lane 4 (Thumb / Space): 5 Perfect (-4ms) + 1 Great (-34ms) -> 95.0% acc, mean -9.0ms
    for (int i = 0; i < 5; ++i)
    {
        samples.push_back(MakeJudgmentSample(
            13000 + i * 300, -4, JudgeResult::Perfect, true, kThumbLaneIndex, true));
    }
    samples.push_back(MakeJudgmentSample(14800, -34, JudgeResult::Great, true, kThumbLaneIndex, true));

    // Mouse samples across 4 quadrants including exact boundary (0.0f, 0.0f) and (1.0f, 1.0f):
    // 1. Top-left boundary (0.0f, 0.0f) -> grid[0][0]: 2 Perfect (+6ms, -6ms), acc = 100%, meanAbs = 6ms
    samples.push_back(MakeJudgmentSample(16000, +6, JudgeResult::Perfect, false, 0, true, 0.0f, 0.0f));
    samples.push_back(MakeJudgmentSample(16400, -6, JudgeResult::Perfect, false, 0, true, 0.0f, 0.0f));

    // 2. Top-right corner (0.92f, 0.08f) -> grid[0][7]: 1 Bad (-100ms) + 4 Miss -> 5 notes, acc = 2.0%, worst cell!
    samples.push_back(MakeJudgmentSample(17000, -100, JudgeResult::Bad, false, 0, true, 0.92f, 0.08f));
    for (int i = 0; i < 4; ++i)
    {
        samples.push_back(MakeJudgmentSample(17300 + i * 250, 0, JudgeResult::Miss, false, 0, false, 0.92f, 0.08f));
    }

    // 3. Bottom-left quadrant (0.18f, 0.82f) -> grid[6][1]: 2 Great (+32ms, -36ms), acc = 70%, meanAbs = 34ms
    samples.push_back(MakeJudgmentSample(19000, +32, JudgeResult::Great, false, 0, true, 0.18f, 0.82f));
    samples.push_back(MakeJudgmentSample(19400, -36, JudgeResult::Great, false, 0, true, 0.18f, 0.82f));

    // 4. Bottom-right exact boundary (1.0f, 1.0f) -> clamped safely to grid[7][7]: 3 Perfect (+12, -8, +8), acc = 100%
    samples.push_back(MakeJudgmentSample(20500, +12, JudgeResult::Perfect, false, 0, true, 1.0f, 1.0f));
    samples.push_back(MakeJudgmentSample(20900, -8, JudgeResult::Perfect, false, 0, true, 1.0f, 1.0f));
    samples.push_back(MakeJudgmentSample(21300, +8, JudgeResult::Perfect, false, 0, true, 1.0f, 1.0f));

    // ── 1. Verify BuildLaneAnalytics ─────────────────────────────────────────
    const LaneAnalyticsReport laneAnalytics = PerformanceAnalytics::BuildLaneAnalytics(samples);
    REQUIRE(laneAnalytics.lanes.size() == static_cast<std::size_t>(kTotalKeyboardLanes));
    REQUIRE(laneAnalytics.weakestLaneIndex == 2);

    REQUIRE(laneAnalytics.lanes[0].totalNotes == 6);
    REQUIRE_THAT(laneAnalytics.lanes[0].weightedAccuracy, WithinAbs(100.0, 1e-3));
    REQUIRE_THAT(laneAnalytics.lanes[0].meanOffsetMs, WithinAbs(+5.0, 1e-3));
    REQUIRE_THAT(laneAnalytics.lanes[0].perfectRatio, WithinAbs(1.0, 1e-4));
    REQUIRE(laneAnalytics.lanes[0].missCount == 0);

    REQUIRE(laneAnalytics.lanes[1].totalNotes == 6);
    REQUIRE_THAT(laneAnalytics.lanes[1].weightedAccuracy, WithinAbs(100.0, 1e-3));
    REQUIRE_THAT(laneAnalytics.lanes[1].meanOffsetMs, WithinAbs(-10.0, 1e-3));
    REQUIRE_THAT(laneAnalytics.lanes[1].stdDevMs, WithinAbs(0.0, 1e-3));
    REQUIRE(laneAnalytics.lanes[1].missCount == 0);

    REQUIRE(laneAnalytics.lanes[2].totalNotes == 6);
    REQUIRE_THAT(laneAnalytics.lanes[2].weightedAccuracy, WithinAbs(46.6667, 0.05));
    REQUIRE_THAT(laneAnalytics.lanes[2].meanOffsetMs, WithinAbs(-30.0, 1e-3));
    REQUIRE(laneAnalytics.lanes[2].missCount == 2);

    REQUIRE(laneAnalytics.lanes[3].totalNotes == 6);
    REQUIRE_THAT(laneAnalytics.lanes[3].weightedAccuracy, WithinAbs(85.0, 1e-3));
    REQUIRE_THAT(laneAnalytics.lanes[3].meanOffsetMs, WithinAbs(+20.0, 1e-3));
    REQUIRE_THAT(laneAnalytics.lanes[3].perfectRatio, WithinAbs(0.5, 1e-4));

    REQUIRE(laneAnalytics.lanes[4].totalNotes == 6);
    REQUIRE_THAT(laneAnalytics.lanes[4].weightedAccuracy, WithinAbs(95.0, 1e-3));
    REQUIRE_THAT(laneAnalytics.lanes[4].meanOffsetMs, WithinAbs(-9.0, 1e-3));

    // Mouse summary: 12 total mouse notes, 4 misses, weighted accuracy = 6.5 / 12 * 100 = 54.1667%
    REQUIRE(laneAnalytics.mouseSummary.totalNotes == 12);
    REQUIRE(laneAnalytics.mouseSummary.missCount == 4);
    REQUIRE_THAT(laneAnalytics.mouseSummary.weightedAccuracy, WithinAbs(54.1667, 0.05));

    // Minimum >= 5 notes rule for weakestLaneIndex: a lane with only 2 missed notes is ignored
    {
        std::vector<JudgmentSample> minThresholdSamples;
        minThresholdSamples.push_back(MakeJudgmentSample(500, 0, JudgeResult::Miss, true, 0, false));
        minThresholdSamples.push_back(MakeJudgmentSample(800, 0, JudgeResult::Miss, true, 0, false));
        for (int i = 0; i < 6; ++i)
        {
            minThresholdSamples.push_back(MakeJudgmentSample(1200 + i * 200, 0, JudgeResult::Great, true, 3, true));
            minThresholdSamples.push_back(MakeJudgmentSample(2600 + i * 200, 0, JudgeResult::Perfect, true, 1, true));
        }
        const LaneAnalyticsReport thresholdCheck = PerformanceAnalytics::BuildLaneAnalytics(minThresholdSamples);
        REQUIRE(thresholdCheck.weakestLaneIndex == 3);
    }

    // ── 2. Verify BuildMouseSpatialHeatmap (8x8) ─────────────────────────────
    const SpatialHeatmapReport heatmap = PerformanceAnalytics::BuildMouseSpatialHeatmap(samples);
    REQUIRE(heatmap.grid.size() == 8u);
    REQUIRE(heatmap.grid[0].size() == 8u);
    REQUIRE(heatmap.totalMouseSamples == 12);

    // Unvisited interior cells remain unpopulated
    REQUIRE(!heatmap.grid[3][3].populated);
    REQUIRE(heatmap.grid[3][3].noteCount == 0);

    // Top-left boundary (0.0, 0.0) -> grid[0][0]
    REQUIRE(heatmap.grid[0][0].populated);
    REQUIRE(heatmap.grid[0][0].noteCount == 2);
    REQUIRE_THAT(heatmap.grid[0][0].accuracy, WithinAbs(100.0, 1e-3));
    REQUIRE_THAT(heatmap.grid[0][0].meanAbsTimingMs, WithinAbs(6.0, 1e-3));
    REQUIRE(heatmap.grid[0][0].missCount == 0);

    // Top-right corner (0.92, 0.08) -> row 0, col 7 (worst cell)
    REQUIRE(heatmap.grid[0][7].populated);
    REQUIRE(heatmap.grid[0][7].noteCount == 5);
    REQUIRE_THAT(heatmap.grid[0][7].accuracy, WithinAbs(2.0, 1e-3));
    REQUIRE(heatmap.grid[0][7].missCount == 4);
    REQUIRE(heatmap.worstRow == 0);
    REQUIRE(heatmap.worstCol == 7);

    // Bottom-left quadrant (0.18, 0.82) -> row 6, col 1
    REQUIRE(heatmap.grid[6][1].populated);
    REQUIRE(heatmap.grid[6][1].noteCount == 2);
    REQUIRE_THAT(heatmap.grid[6][1].accuracy, WithinAbs(70.0, 1e-3));
    REQUIRE_THAT(heatmap.grid[6][1].meanAbsTimingMs, WithinAbs(34.0, 1e-3));

    // Bottom-right exact boundary (1.0, 1.0) -> safely clamped to row 7, col 7
    REQUIRE(heatmap.grid[7][7].populated);
    REQUIRE(heatmap.grid[7][7].noteCount == 3);
    REQUIRE_THAT(heatmap.grid[7][7].accuracy, WithinAbs(100.0, 1e-3));
    REQUIRE_THAT(heatmap.grid[7][7].meanAbsTimingMs, WithinAbs(28.0 / 3.0, 1e-2));

    // ── 3. Verify BuildScatterTimeline (meanOffsetMs, unstableRate, driftCurve & ±150ms clamping) ──
    std::vector<JudgmentSample> driftSamples;
    constexpr int kScatterSongMs = 30000;
    // Early half: 20 timed Perfect hits at +10ms; Late half: 20 timed Great hits at -30ms (late drift)
    for (int i = 0; i < 20; ++i)
    {
        driftSamples.push_back(MakeJudgmentSample(1000 + i * 600, +10, JudgeResult::Perfect, true, i % 4, true));
    }
    for (int i = 0; i < 20; ++i)
    {
        driftSamples.push_back(MakeJudgmentSample(16000 + i * 600, -30, JudgeResult::Great, true, i % 4, true));
    }
    // Untimed misses should not corrupt timed meanOffsetMs / unstableRate
    driftSamples.push_back(MakeJudgmentSample(14500, 0, JudgeResult::Miss, true, 0, false));
    driftSamples.push_back(MakeJudgmentSample(29000, 0, JudgeResult::Miss, false, 0, false, 0.5f, 0.5f));

    const ScatterTimelineReport scatter = PerformanceAnalytics::BuildScatterTimeline(driftSamples, kScatterSongMs);
    // Mean of twenty +10ms and twenty -30ms = -10.0ms; population stdDev = 20.0ms -> UR = 200.0
    REQUIRE_THAT(scatter.meanOffsetMs, WithinAbs(-10.0, 1e-3));
    REQUIRE_THAT(scatter.stdDevMs, WithinAbs(20.0, 1e-3));
    REQUIRE_THAT(scatter.unstableRate, WithinAbs(200.0, 1e-2));
    REQUIRE(scatter.driftCurve.size() >= 2u);
    REQUIRE(scatter.driftCurve.front().smoothedErrorMs > 0.0f);
    REQUIRE(scatter.driftCurve.back().smoothedErrorMs < 0.0f);

    // Extreme hitErrorMs & out-of-range timestamps clamp safely to [-150, +150] and normTime in [0, 1]
    std::vector<JudgmentSample> clampSamples = {
        MakeJudgmentSample(-200, +240, JudgeResult::Bad, true, 0, true),
        MakeJudgmentSample(35000, -240, JudgeResult::Bad, true, 1, true)
    };
    const ScatterTimelineReport clampedScatter = PerformanceAnalytics::BuildScatterTimeline(clampSamples, kScatterSongMs);
    REQUIRE(clampedScatter.points.size() == 2u);
    REQUIRE_THAT(clampedScatter.points[0].normTime, WithinAbs(0.0, 1e-5));
    REQUIRE_THAT(clampedScatter.points[1].normTime, WithinAbs(1.0, 1e-5));
    REQUIRE_THAT(clampedScatter.points[0].clampedErrorMs, WithinAbs(+150.0, 1e-3));
    REQUIRE_THAT(clampedScatter.points[1].clampedErrorMs, WithinAbs(-150.0, 1e-3));
}

TEST_CASE("PerformanceAnalytics v2 12-second sliding window FindWeakestWindow with lead-in, AP fallback and short-song clamp",
          "[analytics][weak_window][v370]")
{
    // 1. 45,000ms song with 3 distinct error clusters; heaviest cluster spans [24000ms..31000ms]
    //    (straddling the 22.5s midpoint to verify true sliding window vs static quartering)
    constexpr int kLongSongMs = 45000;
    std::vector<JudgmentSample> songSamples;
    for (int t = 1000; t <= 44000; t += 1000)
    {
        songSamples.push_back(MakeJudgmentSample(t, 0, JudgeResult::Perfect, true, (t / 1000) % 4, true));
    }

    // Cluster A (mild, ~5000..7500ms): 3 Great (0.90) + 1 Good (0.60) = 1.50 loss
    songSamples.push_back(MakeJudgmentSample(5200, +32, JudgeResult::Great, true, 0, true));
    songSamples.push_back(MakeJudgmentSample(5800, -35, JudgeResult::Great, true, 1, true));
    songSamples.push_back(MakeJudgmentSample(6400, +38, JudgeResult::Great, true, 2, true));
    songSamples.push_back(MakeJudgmentSample(7200, -62, JudgeResult::Good, true, 3, true));

    // Cluster B (severe bottleneck, 24000..31000ms, 7s span <= 12s): 6 Miss (6.0) + 3 Bad (2.7) + 2 Good (1.2) = 9.90 loss
    const std::array<int, 6> clusterBMissTimes = {24200, 25100, 26300, 27800, 29400, 30800};
    for (const int t : clusterBMissTimes)
    {
        songSamples.push_back(MakeJudgmentSample(t, 0, JudgeResult::Miss, true, 2, false));
    }
    songSamples.push_back(MakeJudgmentSample(24600, -95, JudgeResult::Bad, false, 0, true, 0.85f, 0.15f));
    songSamples.push_back(MakeJudgmentSample(27100, +105, JudgeResult::Bad, true, 1, true));
    songSamples.push_back(MakeJudgmentSample(30100, -102, JudgeResult::Bad, false, 0, true, 0.80f, 0.20f));
    songSamples.push_back(MakeJudgmentSample(25600, -65, JudgeResult::Good, true, 3, true));
    songSamples.push_back(MakeJudgmentSample(28600, +68, JudgeResult::Good, true, 0, true));

    // Cluster C (moderate, ~39000..42000ms): 2 Miss (2.0) + 1 Bad (0.9) = 2.90 loss
    songSamples.push_back(MakeJudgmentSample(39300, 0, JudgeResult::Miss, true, 1, false));
    songSamples.push_back(MakeJudgmentSample(40600, -98, JudgeResult::Bad, true, 2, true));
    songSamples.push_back(MakeJudgmentSample(41800, 0, JudgeResult::Miss, false, 0, false, 0.25f, 0.75f));

    std::sort(songSamples.begin(), songSamples.end(), [](const JudgmentSample& a, const JudgmentSample& b)
    {
        return a.timeMs < b.timeMs;
    });

    const WeakWindowResult weak = PerformanceAnalytics::FindWeakestWindow(songSamples, kLongSongMs, 12000);
    REQUIRE(weak.valid);
    REQUIRE(weak.practiceStartMs >= 0);
    REQUIRE(weak.practiceEndMs <= kLongSongMs);
    REQUIRE(weak.practiceStartMs == std::max(0, weak.windowStartMs - 1000));
    // Practice interval must include 1000ms lead-in before Cluster B (24200ms) and cover through 30800ms
    REQUIRE(weak.practiceStartMs <= 23200);
    REQUIRE(weak.practiceStartMs >= 17800);
    REQUIRE(weak.practiceEndMs >= 30800);
    REQUIRE((weak.practiceEndMs - weak.practiceStartMs) >= 13000);
    REQUIRE_THAT(weak.totalLoss, WithinAbs(9.90, 1e-2));
    REQUIRE(weak.missAndBadCount == 9);

    // 2. All-Perfect (zero-loss) fallback: locks onto dense/high-jitter burst in [16000..22000ms]
    std::vector<JudgmentSample> apSamples;
    for (int t = 1500; t <= 43500; t += 3000)
    {
        apSamples.push_back(MakeJudgmentSample(t, +2, JudgeResult::Perfect, true, 0, true));
    }
    for (int i = 0; i < 24; ++i)
    {
        const int jitter = (i % 2 == 0) ? +22 : -22;
        apSamples.push_back(MakeJudgmentSample(16000 + i * 250, jitter, JudgeResult::Perfect, true, i % 4, true));
    }
    std::sort(apSamples.begin(), apSamples.end(), [](const JudgmentSample& a, const JudgmentSample& b)
    {
        return a.timeMs < b.timeMs;
    });

    const WeakWindowResult apWeak = PerformanceAnalytics::FindWeakestWindow(apSamples, kLongSongMs, 12000);
    REQUIRE(apWeak.valid);
    REQUIRE(apWeak.practiceStartMs >= 0);
    REQUIRE(apWeak.practiceEndMs <= kLongSongMs);
    REQUIRE(apWeak.practiceStartMs <= 15000);
    REQUIRE(apWeak.practiceEndMs >= 21750);
    REQUIRE_THAT(apWeak.totalLoss, WithinAbs(0.0, 1e-5));

    // 3. Short song (< 12,000ms) clamping: strictly clamped to [0, songDurationMs]
    constexpr int kShortSongMs = 8000;
    std::vector<JudgmentSample> shortSamples = {
        MakeJudgmentSample(400, 0, JudgeResult::Miss, true, 0, false),
        MakeJudgmentSample(950, -105, JudgeResult::Bad, true, 1, true),
        MakeJudgmentSample(3500, 0, JudgeResult::Perfect, true, 2, true),
        MakeJudgmentSample(7600, 0, JudgeResult::Miss, false, 0, false, 0.5f, 0.5f)
    };
    const WeakWindowResult shortWeak = PerformanceAnalytics::FindWeakestWindow(shortSamples, kShortSongMs, 12000);
    REQUIRE(shortWeak.valid);
    REQUIRE(shortWeak.practiceStartMs == 0);
    REQUIRE(shortWeak.practiceEndMs == kShortSongMs);

    // Empty sample safety check
    const std::vector<JudgmentSample> emptySamples;
    const WeakWindowResult emptyWeak = PerformanceAnalytics::FindWeakestWindow(emptySamples, kShortSongMs, 12000);
    REQUIRE(!emptyWeak.valid);
    REQUIRE(emptyWeak.practiceStartMs == 0);
    REQUIRE(emptyWeak.practiceEndMs == 0);
}
