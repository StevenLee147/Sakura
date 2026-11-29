// tests/test_v400_atelier_waveform_and_batch.cpp — v4.0.0 Atelier WaveformCache, Dual-Zone Batch Ops, PlayabilityDoctor & .sakura Round-Trip Tests

#include "test_framework.h"

#include "editor/editor_command.h"
#include "editor/editor_core.h"
#include "editor/waveform_cache.h"
#include "game/chart.h"
#include "game/chart_loader.h"
#include "game/note.h"
#include "utils/archive.h"
#include "utils/file_io.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <numbers>
#include <set>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

namespace fs = std::filesystem;

using namespace sakura::editor;
using namespace sakura::game;
using sakura::tests::Matchers::WithinAbs;

namespace
{

void CallSelectKeyboardNotesInBox(EditorCore& core,
                                  int minTimeMs,
                                  int maxTimeMs,
                                  int minLane,
                                  int maxLane,
                                  bool additive = false)
{
    core.SelectKeyboardNotesInBox(minTimeMs, maxTimeMs, minLane, maxLane, additive);
}

void CallSelectMouseNotesInBox(EditorCore& core,
                               int minTimeMs,
                               int maxTimeMs,
                               float minX,
                               float maxX,
                               float minY,
                               float maxY,
                               bool additive = false)
{
    core.SelectMouseNotesInBox(minTimeMs, maxTimeMs, minX, maxX, minY, maxY, additive);
}

void SelectDualZoneBox(EditorCore& core,
                       int minTimeMs,
                       int maxTimeMs,
                       int minLane,
                       int maxLane,
                       float minX,
                       float maxX,
                       float minY,
                       float maxY)
{
    core.ClearSelection();
    core.SelectKeyboardNotesInBox(minTimeMs, maxTimeMs, minLane, maxLane, false);
    core.SelectMouseNotesInBox(minTimeMs, maxTimeMs, minX, maxX, minY, maxY, false);
}

IssueSeverity GetIssueSeverity(const PlayabilityIssue& issue)
{
    return issue.severity;
}

PlayabilityIssueKind GetIssueKind(const PlayabilityIssue& issue)
{
    return issue.kind;
}

int GetIssueTimeMs(const PlayabilityIssue& issue)
{
    return issue.timeMs;
}

const std::string& GetIssueMessage(const PlayabilityIssue& issue)
{
    return issue.message;
}

std::vector<PlayabilityIssue> RunPlayabilityDoctor(const ChartData& chart, const ChartInfo& info)
{
    return DiagnoseChartPlayability(chart, info);
}

bool HasIssue(const std::vector<PlayabilityIssue>& issues,
              PlayabilityIssueKind expectedKind,
              IssueSeverity expectedSeverity)
{
    for (const auto& issue : issues)
    {
        if (issue.kind == expectedKind && issue.severity == expectedSeverity)
        {
            return true;
        }
    }
    return false;
}

void WriteLE16(std::ofstream& out, std::uint16_t v)
{
    out.put(static_cast<char>(v & 0xFFu));
    out.put(static_cast<char>((v >> 8u) & 0xFFu));
}

void WriteLE32(std::ofstream& out, std::uint32_t v)
{
    out.put(static_cast<char>(v & 0xFFu));
    out.put(static_cast<char>((v >> 8u) & 0xFFu));
    out.put(static_cast<char>((v >> 16u) & 0xFFu));
    out.put(static_cast<char>((v >> 24u) & 0xFFu));
}

bool WriteStereoPcm16Wav(const fs::path& wavPath,
                         const std::vector<float>& interleavedStereo,
                         int sampleRate)
{
    if (interleavedStereo.empty() || (interleavedStereo.size() % 2u) != 0u || sampleRate <= 0)
    {
        return false;
    }
    if (wavPath.has_parent_path())
    {
        std::error_code ec;
        fs::create_directories(wavPath.parent_path(), ec);
    }
    std::ofstream out(wavPath, std::ios::binary);
    if (!out)
    {
        return false;
    }

    const std::size_t totalSamples = interleavedStereo.size();
    const auto dataBytes           = static_cast<std::uint32_t>(totalSamples * sizeof(std::int16_t));
    const std::uint32_t riffSize   = 36u + dataBytes;
    const auto sr                  = static_cast<std::uint32_t>(sampleRate);

    out.write("RIFF", 4);
    WriteLE32(out, riffSize);
    out.write("WAVE", 4);
    out.write("fmt ", 4);
    WriteLE32(out, 16u);
    WriteLE16(out, 1u);
    WriteLE16(out, 2u);
    WriteLE32(out, sr);
    WriteLE32(out, sr * 4u);
    WriteLE16(out, 4u);
    WriteLE16(out, 16u);
    out.write("data", 4);
    WriteLE32(out, dataBytes);

    for (const float sample : interleavedStereo)
    {
        const float clamped = std::clamp(sample, -1.0f, 1.0f);
        const auto pcm      = static_cast<std::int16_t>(std::lround(clamped * 32767.0f));
        WriteLE16(out, static_cast<std::uint16_t>(pcm));
    }
    return out.good();
}

// Synthesizes 48kHz stereo PCM containing an 80 Hz bass pulse [200ms..2200ms),
// a 6000 Hz treble burst [2600ms..4600ms), and periodic bass/treble markers across durationMs.
std::vector<float> SynthesizeBassAndTrebleStereoPcm(int durationMs, int sampleRate)
{
    const std::size_t totalFrames = static_cast<std::size_t>(
        (static_cast<std::uint64_t>(durationMs) * static_cast<std::uint64_t>(sampleRate)) / 1000ULL);
    std::vector<float> pcm(totalFrames * 2u, 0.0f);

    constexpr float kTwoPi = 2.0f * std::numbers::pi_v<float>;
    for (std::size_t f = 0; f < totalFrames; ++f)
    {
        const double timeSec = static_cast<double>(f) / static_cast<double>(sampleRate);
        const double timeMs  = timeSec * 1000.0;
        float mono           = 0.0f;

        if (timeMs >= 200.0 && timeMs < 2200.0)
        {
            mono = 0.80f * std::sin(kTwoPi * 80.0f * static_cast<float>(timeSec));
        }
        else if (timeMs >= 2600.0 && timeMs < 4600.0)
        {
            mono = 0.80f * std::sin(kTwoPi * 6000.0f * static_cast<float>(timeSec));
        }
        else if (timeMs >= 5000.0)
        {
            const int cycleMs = static_cast<int>(timeMs - 5000.0) % 4000;
            if (cycleMs < 800)
            {
                mono = 0.65f * std::sin(kTwoPi * 80.0f * static_cast<float>(timeSec));
            }
            else if (cycleMs >= 2000 && cycleMs < 2800)
            {
                mono = 0.65f * std::sin(kTwoPi * 6000.0f * static_cast<float>(timeSec));
            }
        }

        pcm[f * 2u]      = mono;
        pcm[f * 2u + 1u] = mono;
    }
    return pcm;
}

struct EditorStateSnapshot
{
    ChartInfo info;
    ChartData data;
};

EditorStateSnapshot CaptureEditorState(const EditorCore& core)
{
    return EditorStateSnapshot{ core.GetChartInfo(), core.GetChartData() };
}

void RequireExactChartStateEqual(const EditorStateSnapshot& actual,
                                 const EditorStateSnapshot& expected)
{
    REQUIRE(actual.info.id == expected.info.id);
    REQUIRE(actual.info.title == expected.info.title);
    REQUIRE_THAT(actual.info.bpm, WithinAbs(expected.info.bpm, 1e-4));
    REQUIRE(actual.info.offset == expected.info.offset);

    REQUIRE(actual.data.timingPoints.size() == expected.data.timingPoints.size());
    for (std::size_t i = 0; i < expected.data.timingPoints.size(); ++i)
    {
        REQUIRE(actual.data.timingPoints[i].time == expected.data.timingPoints[i].time);
        REQUIRE_THAT(actual.data.timingPoints[i].bpm, WithinAbs(expected.data.timingPoints[i].bpm, 1e-4));
        REQUIRE(actual.data.timingPoints[i].timeSigNumerator == expected.data.timingPoints[i].timeSigNumerator);
        REQUIRE(actual.data.timingPoints[i].timeSigDenominator == expected.data.timingPoints[i].timeSigDenominator);
    }

    REQUIRE(actual.data.svPoints.size() == expected.data.svPoints.size());
    for (std::size_t i = 0; i < expected.data.svPoints.size(); ++i)
    {
        REQUIRE(actual.data.svPoints[i].time == expected.data.svPoints[i].time);
        REQUIRE_THAT(actual.data.svPoints[i].speed, WithinAbs(expected.data.svPoints[i].speed, 1e-4));
        REQUIRE(actual.data.svPoints[i].easing == expected.data.svPoints[i].easing);
    }

    REQUIRE(actual.data.keyboardNotes.size() == expected.data.keyboardNotes.size());
    for (std::size_t i = 0; i < expected.data.keyboardNotes.size(); ++i)
    {
        const auto& a = actual.data.keyboardNotes[i];
        const auto& e = expected.data.keyboardNotes[i];
        REQUIRE(a.time == e.time);
        REQUIRE(a.lane == e.lane);
        REQUIRE(a.type == e.type);
        REQUIRE(a.duration == e.duration);
        REQUIRE(a.linkId == e.linkId);
    }

    REQUIRE(actual.data.mouseNotes.size() == expected.data.mouseNotes.size());
    for (std::size_t i = 0; i < expected.data.mouseNotes.size(); ++i)
    {
        const auto& a = actual.data.mouseNotes[i];
        const auto& e = expected.data.mouseNotes[i];
        REQUIRE(a.time == e.time);
        REQUIRE_THAT(a.x, WithinAbs(e.x, 1e-5));
        REQUIRE_THAT(a.y, WithinAbs(e.y, 1e-5));
        REQUIRE(a.type == e.type);
        REQUIRE(a.sliderDuration == e.sliderDuration);
        REQUIRE(a.linkId == e.linkId);
        REQUIRE(a.requireLane == e.requireLane);
        REQUIRE(a.sliderPath.size() == e.sliderPath.size());
        for (std::size_t p = 0; p < e.sliderPath.size(); ++p)
        {
            REQUIRE_THAT(a.sliderPath[p].first, WithinAbs(e.sliderPath[p].first, 1e-5));
            REQUIRE_THAT(a.sliderPath[p].second, WithinAbs(e.sliderPath[p].second, 1e-5));
        }
    }

    REQUIRE(actual.data.stageEvents.size() == expected.data.stageEvents.size());
    REQUIRE(actual.data.lyrics.size() == expected.data.lyrics.size());
}

void VerifyBinSliceFiniteAndBounded(const std::vector<WaveformBin>& bins)
{
    for (const auto& b : bins)
    {
        REQUIRE(std::isfinite(b.peak));
        REQUIRE(std::isfinite(b.rms));
        REQUIRE(std::isfinite(b.lowBand));
        REQUIRE(std::isfinite(b.highBand));
        REQUIRE(b.peak >= 0.0f);
        REQUIRE(b.rms >= 0.0f);
        REQUIRE(b.lowBand >= 0.0f);
        REQUIRE(b.highBand >= 0.0f);
        REQUIRE(b.peak + 1e-4f >= b.rms);
    }
}

} // namespace

// ─────────────────────────────────────────────────────────────────────────────
// Test 1: WaveformCache Multi-MIP & Low/High Band Separation + WAV Round-Trip
// ─────────────────────────────────────────────────────────────────────────────
TEST_CASE("WaveformCache 6-level MIP pyramid, 80Hz/6kHz spectral band separation, SampleViewport spans & WAV round-trip",
          "[editor][waveform][v400]")
{
    static_assert(WaveformCache::kBaseBinDurationMs == 2,
                  "Base MIP bin duration must be 2ms");
    static_assert(WaveformCache::kMipLevelCount == 6,
                  "WaveformCache must provide 6 MIP levels (2ms..64ms)");

    constexpr int kSampleRate = 48000;
    constexpr int kChannels   = 2;
    constexpr int kDurationMs = 32000;

    const std::vector<float> stereoPcm = SynthesizeBassAndTrebleStereoPcm(kDurationMs, kSampleRate);
    const std::size_t frameCount       = stereoPcm.size() / static_cast<std::size_t>(kChannels);

    WaveformCache cache;
    REQUIRE(!cache.IsLoaded());
    REQUIRE(cache.BuildFromPcm(stereoPcm.data(), frameCount, kChannels, kSampleRate));
    REQUIRE(cache.IsLoaded());
    REQUIRE(cache.GetDurationMs() == kDurationMs);

    // Out-of-range MIP level queries must safely return empty
    REQUIRE(cache.GetMipBins(-1).empty());
    REQUIRE(cache.GetMipBins(WaveformCache::kMipLevelCount).empty());

    // Verify all 6 MIP levels (2ms, 4ms, 8ms, 16ms, 32ms, 64ms) populate cleanly and halve pyramid counts
    const std::size_t expectedLevel0Bins = static_cast<std::size_t>(kDurationMs / WaveformCache::kBaseBinDurationMs);
    REQUIRE(cache.GetMipBins(0).size() == expectedLevel0Bins);

    for (int level = 0; level < WaveformCache::kMipLevelCount; ++level)
    {
        const auto& mipBins = cache.GetMipBins(level);
        REQUIRE(!mipBins.empty());
        VerifyBinSliceFiniteAndBounded(mipBins);

        if (level > 0)
        {
            const std::size_t prevCount = cache.GetMipBins(level - 1).size();
            REQUIRE(mipBins.size() == (prevCount + 1u) / 2u);
        }

        const int binDurationMs = WaveformCache::kBaseBinDurationMs << level;
        const std::size_t bassStart   = static_cast<std::size_t>(500 / binDurationMs);
        const std::size_t bassEnd     = static_cast<std::size_t>(1900 / binDurationMs);
        const std::size_t trebleStart = static_cast<std::size_t>(2900 / binDurationMs);
        const std::size_t trebleEnd   = static_cast<std::size_t>(4300 / binDurationMs);

        double bassLowSum    = 0.0;
        double bassHighSum   = 0.0;
        double trebleLowSum  = 0.0;
        double trebleHighSum = 0.0;

        for (std::size_t i = bassStart; i < bassEnd && i < mipBins.size(); ++i)
        {
            REQUIRE(mipBins[i].lowBand > mipBins[i].highBand);
            bassLowSum  += mipBins[i].lowBand;
            bassHighSum += mipBins[i].highBand;
        }
        for (std::size_t i = trebleStart; i < trebleEnd && i < mipBins.size(); ++i)
        {
            REQUIRE(mipBins[i].highBand > mipBins[i].lowBand);
            trebleLowSum  += mipBins[i].lowBand;
            trebleHighSum += mipBins[i].highBand;
        }

        REQUIRE(bassLowSum > bassHighSum * 5.0);
        REQUIRE(trebleHighSum > trebleLowSum * 5.0);
    }

    // SampleViewport across micro (500ms), normal (4000ms), and macro (30000ms) spans + OOB safety
    std::vector<WaveformBin> viewportBins;

    // 1. Micro span (500ms inside 80 Hz bass segment; T=12.5ms so 2ms zero-crossing bin peak >= 0.8*sin(2*pi*80*0.001) ~= 0.385)
    cache.SampleViewport(600, 1100, 250, viewportBins);
    REQUIRE(viewportBins.size() == 250u);
    VerifyBinSliceFiniteAndBounded(viewportBins);
    float maxBassMicroPeak = 0.0f;
    for (const auto& b : viewportBins)
    {
        REQUIRE(b.peak > 0.35f);
        REQUIRE(b.lowBand > b.highBand);
        maxBassMicroPeak = std::max(maxBassMicroPeak, b.peak);
    }
    REQUIRE(maxBassMicroPeak > 0.78f);

    // Micro span (500ms inside 6000 Hz treble burst)
    cache.SampleViewport(3000, 3500, 250, viewportBins);
    REQUIRE(viewportBins.size() == 250u);
    VerifyBinSliceFiniteAndBounded(viewportBins);
    for (const auto& b : viewportBins)
    {
        REQUIRE(b.peak > 0.50f);
        REQUIRE(b.highBand > b.lowBand);
    }

    // 2. Normal span (4000ms straddling both 80 Hz bass [400..2200] and 6000 Hz treble [2600..4400])
    cache.SampleViewport(400, 4400, 250, viewportBins);
    REQUIRE(viewportBins.size() == 250u);
    VerifyBinSliceFiniteAndBounded(viewportBins);
    REQUIRE(viewportBins[40].lowBand > viewportBins[40].highBand);   // ~1040ms (bass)
    REQUIRE(viewportBins[200].highBand > viewportBins[200].lowBand); // ~3600ms (treble)

    // 3. Macro span (30000ms full overview)
    cache.SampleViewport(0, 30000, 300, viewportBins);
    REQUIRE(viewportBins.size() == 300u);
    VerifyBinSliceFiniteAndBounded(viewportBins);
    float macroMaxPeak = 0.0f;
    for (const auto& b : viewportBins)
    {
        macroMaxPeak = std::max(macroMaxPeak, b.peak);
    }
    REQUIRE(macroMaxPeak > 0.70f);

    // 4. Out-of-bounds negative / past-EOF & degenerate viewport spans
    cache.SampleViewport(-2000, 35000, 185, viewportBins);
    REQUIRE(viewportBins.size() == 185u);
    VerifyBinSliceFiniteAndBounded(viewportBins);
    REQUIRE_THAT(viewportBins.front().peak, WithinAbs(0.0, 1e-6));
    REQUIRE_THAT(viewportBins.back().peak, WithinAbs(0.0, 1e-6));

    cache.SampleViewport(2000, 1000, 64, viewportBins);
    REQUIRE(viewportBins.size() == 64u);
    VerifyBinSliceFiniteAndBounded(viewportBins);
    cache.SampleViewport(0, 1000, 0, viewportBins);
    REQUIRE(viewportBins.empty());

    // 5. .wav LoadFromAudioFile round-trip inside workspace build/qa
    std::error_code ec;
    const fs::path qaDir = fs::current_path() / "build" / "qa" / "test_v400_waveform";
    fs::remove_all(qaDir, ec);
    fs::create_directories(qaDir, ec);

    const fs::path wavPath             = qaDir / "bass_treble_48k.wav";
    const std::vector<float> shortPcm  = SynthesizeBassAndTrebleStereoPcm(5000, kSampleRate);
    REQUIRE(WriteStereoPcm16Wav(wavPath, shortPcm, kSampleRate));

    WaveformCache wavCache;
    REQUIRE(wavCache.LoadFromAudioFile(wavPath.string()));
    REQUIRE(wavCache.IsLoaded());
    REQUIRE(wavCache.GetDurationMs() == 5000);
    for (int level = 0; level < WaveformCache::kMipLevelCount; ++level)
    {
        REQUIRE(!wavCache.GetMipBins(level).empty());
    }

    wavCache.SampleViewport(700, 1200, 100, viewportBins);
    REQUIRE(viewportBins.size() == 100u);
    REQUIRE(viewportBins[50].lowBand > viewportBins[50].highBand);

    wavCache.SampleViewport(3100, 3600, 100, viewportBins);
    REQUIRE(viewportBins.size() == 100u);
    REQUIRE(viewportBins[50].highBand > viewportBins[50].lowBand);

    REQUIRE(!wavCache.LoadFromAudioFile((qaDir / "nonexistent.wav").string()));
    fs::remove_all(qaDir, ec);
}

// ─────────────────────────────────────────────────────────────────────────────
// Test 2: Dual-Zone Box Selection, Batch Ops & 100% Undo/Redo Reversibility
// ─────────────────────────────────────────────────────────────────────────────
TEST_CASE("EditorCore dual-zone box selection, copy/paste linkId remapping, H/V mirror, time scale, chord bind, offset undo & full reversibility",
          "[editor][batch][undo][v400]")
{
    EditorCore core;
    core.NewChart("v400_batch_chart", "Atelier Batch Suite", 120.0f, 0, "Expert", "expert.json");
    core.SetBeatSnap(4); // 120 BPM -> 500ms/beat, 2000ms/measure (4/4)

    // Construct a rich dual-zone chart:
    // Keyboard: Tap@1000(L0), Hold@1500(L1, dur=500), Tap@2000(L2), Thumb@2500(L4)
    core.SetNoteTool(NoteToolType::Tap);
    REQUIRE(core.PlaceKeyboardNote(1000, 0));
    core.SetNoteTool(NoteToolType::Hold);
    REQUIRE(core.PlaceKeyboardNote(1500, 1, 500));
    core.SetNoteTool(NoteToolType::Tap);
    REQUIRE(core.PlaceKeyboardNote(2000, 2));
    REQUIRE(core.PlaceKeyboardNote(2500, kThumbLaneIndex));

    // Mouse: Circle@1000(0.25, 0.35), Circle@2000(0.65, 0.40), Slider@2500(0.30,0.30 -> 0.55,0.65 -> 0.75,0.45)
    REQUIRE(core.PlaceMouseNote(1000, 0.25f, 0.35f, NoteType::Circle));
    REQUIRE(core.PlaceMouseNote(2000, 0.65f, 0.40f, NoteType::Circle));
    REQUIRE(core.StartSlider(2500, 0.30f, 0.30f));
    core.AddSliderPoint(0.55f, 0.65f);
    core.AddSliderPoint(0.75f, 0.45f);
    core.FinalizeSlider();

    // Bind the 1000ms kb+mouse pair so the baseline chart already owns an active linkId > 0
    SelectDualZoneBox(core, 950, 1050, 0, 0, 0.20f, 0.30f, 0.30f, 0.40f);
    REQUIRE(core.GetSelectedKbNote() == 0);
    REQUIRE(core.GetSelectedMouseNote() == 0);
    (void)core.BindSelectionLinkChord();
    const int baselineLinkId = core.GetChartData().keyboardNotes[0].linkId;
    REQUIRE(baselineLinkId > 0);
    REQUIRE(core.GetChartData().mouseNotes[0].linkId == baselineLinkId);
    REQUIRE(core.GetChartData().keyboardNotes[2].linkId == 0);
    REQUIRE(core.GetChartData().mouseNotes[1].linkId == 0);

    // Verify individual box selection filtering excludes out-of-box notes
    core.ClearSelection();
    CallSelectKeyboardNotesInBox(core, 1450, 2050, 1, 2, false);
    REQUIRE(core.GetSelectedKbNote() == 1);
    core.ClearSelection();
    CallSelectMouseNotesInBox(core, 1950, 2050, 0.60f, 0.70f, 0.35f, 0.45f, false);
    REQUIRE(core.GetSelectedMouseNote() == 1);
    core.ClearSelection();

    // Record baseline rich chart state and history depth
    struct TrackedStep
    {
        int                 undoDepth = 0;
        EditorStateSnapshot state;
    };
    std::vector<TrackedStep> historyStates;
    const int baseUndoDepth = core.GetUndoCount();
    historyStates.push_back(TrackedStep{ baseUndoDepth, CaptureEditorState(core) });

    auto pushCheckpoint = [&]()
    {
        REQUIRE(core.GetUndoCount() > historyStates.back().undoDepth);
        historyStates.push_back(TrackedStep{ core.GetUndoCount(), CaptureEditorState(core) });
    };

    // Step 1: Box-select the 2000ms pair -> BindSelectionLinkChord (bind, toggle unbind, re-bind)
    SelectDualZoneBox(core, 1950, 2050, 2, 2, 0.60f, 0.70f, 0.35f, 0.45f);
    (void)core.BindSelectionLinkChord();
    const int secondLinkId = core.GetChartData().keyboardNotes[2].linkId;
    REQUIRE(secondLinkId > 0);
    REQUIRE(secondLinkId != baselineLinkId);
    REQUIRE(core.GetChartData().mouseNotes[1].linkId == secondLinkId);
    REQUIRE(core.GetChartData().keyboardNotes[0].linkId == baselineLinkId);
    pushCheckpoint();

    // Calling BindSelectionLinkChord again on an already-linked chord unbinds to 0
    SelectDualZoneBox(core, 1950, 2050, 2, 2, 0.60f, 0.70f, 0.35f, 0.45f);
    (void)core.BindSelectionLinkChord();
    REQUIRE(core.GetChartData().keyboardNotes[2].linkId == 0);
    REQUIRE(core.GetChartData().mouseNotes[1].linkId == 0);
    pushCheckpoint();

    // Re-bind the 2000ms chord so Copy/Paste exercises multi-chord linkId remapping
    SelectDualZoneBox(core, 1950, 2050, 2, 2, 0.60f, 0.70f, 0.35f, 0.45f);
    (void)core.BindSelectionLinkChord();
    const int activeSecondLinkId = core.GetChartData().keyboardNotes[2].linkId;
    REQUIRE(activeSecondLinkId > 0);
    REQUIRE(core.GetChartData().mouseNotes[1].linkId == activeSecondLinkId);
    pushCheckpoint();

    // Step 2: CopySelection on [1000ms..2000ms] dual-zone phrase & PasteSelection(false) at 4000ms
    SelectDualZoneBox(core, 950, 2050, 0, 3, 0.20f, 0.70f, 0.30f, 0.45f);
    (void)core.CopySelection();
    core.SetCurrentTimeMs(4000);
    (void)core.PasteSelection(false);
    REQUIRE(core.GetChartData().keyboardNotes.size() == 7u); // 4 original + 3 pasted (4000, 4500, 5000)
    REQUIRE(core.GetChartData().mouseNotes.size() == 5u);    // 3 original + 2 pasted (4000, 5000)

    // Verify original linkIds untouched and pasted linkIds remapped without collision
    REQUIRE(core.GetChartData().keyboardNotes[0].linkId == baselineLinkId);
    REQUIRE(core.GetChartData().mouseNotes[0].linkId == baselineLinkId);
    REQUIRE(core.GetChartData().keyboardNotes[2].linkId == activeSecondLinkId);
    REQUIRE(core.GetChartData().mouseNotes[1].linkId == activeSecondLinkId);

    const auto& pastedKb0 = core.GetChartData().keyboardNotes[4];
    const auto& pastedKb1 = core.GetChartData().keyboardNotes[5];
    const auto& pastedKb2 = core.GetChartData().keyboardNotes[6];
    const auto& pastedMs0 = core.GetChartData().mouseNotes[3];
    const auto& pastedMs1 = core.GetChartData().mouseNotes[4];

    REQUIRE(pastedKb0.time == 4000);
    REQUIRE(pastedKb1.time == 4500);
    REQUIRE(pastedKb1.type == NoteType::Hold);
    REQUIRE(pastedKb1.duration == 500);
    REQUIRE(pastedKb2.time == 5000);
    REQUIRE(pastedMs0.time == 4000);
    REQUIRE(pastedMs1.time == 5000);
    REQUIRE(pastedKb0.linkId > 0);
    REQUIRE(pastedKb0.linkId == pastedMs0.linkId);
    REQUIRE(pastedKb0.linkId != baselineLinkId);
    REQUIRE(pastedKb0.linkId != activeSecondLinkId);
    REQUIRE(pastedKb2.linkId > 0);
    REQUIRE(pastedKb2.linkId == pastedMs1.linkId);
    REQUIRE(pastedKb2.linkId != baselineLinkId);
    REQUIRE(pastedKb2.linkId != activeSecondLinkId);
    REQUIRE(pastedKb2.linkId != pastedKb0.linkId);
    pushCheckpoint();

    // Step 3: PasteSelection(true) snap-to-measure near 8060ms -> snaps to measure boundary (multiple of 2000ms)
    core.SetCurrentTimeMs(8060);
    (void)core.PasteSelection(true);
    REQUIRE(core.GetChartData().keyboardNotes.size() == 10u);
    REQUIRE(core.GetChartData().mouseNotes.size() == 7u);
    const int snappedAnchorMs = core.GetChartData().keyboardNotes[7].time;
    REQUIRE((snappedAnchorMs % 2000) == 0);
    REQUIRE(core.GetChartData().keyboardNotes[8].time == snappedAnchorMs + 500);
    REQUIRE(core.GetChartData().keyboardNotes[9].time == snappedAnchorMs + 1000);
    REQUIRE(core.GetChartData().keyboardNotes[7].linkId == core.GetChartData().mouseNotes[5].linkId);
    REQUIRE(core.GetChartData().keyboardNotes[7].linkId != pastedKb0.linkId);
    pushCheckpoint();

    // Step 4: SelectAllNotes + MirrorSelectionHorizontal (4K: 3 - lane, Thumb lane 4 invariant, Mouse x -> 1 - x)
    (void)core.SelectAllNotes();
    (void)core.MirrorSelectionHorizontal();
    REQUIRE(core.GetChartData().keyboardNotes[0].lane == 3); // was 0
    REQUIRE(core.GetChartData().keyboardNotes[1].lane == 2); // was 1
    REQUIRE(core.GetChartData().keyboardNotes[2].lane == 1); // was 2
    REQUIRE(core.GetChartData().keyboardNotes[3].lane == kThumbLaneIndex); // thumb stays 4
    REQUIRE_THAT(core.GetChartData().mouseNotes[0].x, WithinAbs(0.75, 1e-5)); // 1.0 - 0.25
    REQUIRE_THAT(core.GetChartData().mouseNotes[0].y, WithinAbs(0.35, 1e-5)); // y unchanged
    REQUIRE_THAT(core.GetChartData().mouseNotes[2].x, WithinAbs(0.70, 1e-5)); // slider head 1.0 - 0.30
    REQUIRE_THAT(core.GetChartData().mouseNotes[2].sliderPath.back().first, WithinAbs(0.25, 1e-5)); // 1.0 - 0.75
    pushCheckpoint();

    // Step 5: SelectAllNotes + MirrorSelectionVertical (Mouse y -> 1 - y, x & lanes unchanged)
    (void)core.SelectAllNotes();
    (void)core.MirrorSelectionVertical();
    REQUIRE(core.GetChartData().keyboardNotes[0].lane == 3);
    REQUIRE_THAT(core.GetChartData().mouseNotes[0].x, WithinAbs(0.75, 1e-5));
    REQUIRE_THAT(core.GetChartData().mouseNotes[0].y, WithinAbs(0.65, 1e-5)); // 1.0 - 0.35
    REQUIRE_THAT(core.GetChartData().mouseNotes[2].y, WithinAbs(0.70, 1e-5)); // 1.0 - 0.30
    REQUIRE_THAT(core.GetChartData().mouseNotes[2].sliderPath.back().second, WithinAbs(0.55, 1e-5)); // 1.0 - 0.45
    pushCheckpoint();

    // Step 6: ScaleSelectionTime(0.5f) on the measure-pasted phrase [snappedAnchorMs .. snappedAnchorMs + 1000]
    SelectDualZoneBox(core, snappedAnchorMs - 50, snappedAnchorMs + 1050, 0, 4, 0.0f, 1.0f, 0.0f, 1.0f);
    (void)core.ScaleSelectionTime(0.5f);
    REQUIRE(core.GetChartData().keyboardNotes[7].time == snappedAnchorMs);
    REQUIRE(core.GetChartData().keyboardNotes[8].time == snappedAnchorMs + 250);
    REQUIRE(core.GetChartData().keyboardNotes[8].duration == 250);
    REQUIRE(core.GetChartData().keyboardNotes[9].time == snappedAnchorMs + 500);
    REQUIRE(core.GetChartData().mouseNotes[5].time == snappedAnchorMs);
    REQUIRE(core.GetChartData().mouseNotes[6].time == snappedAnchorMs + 500);
    pushCheckpoint();

    // Step 7: ScaleSelectionTime(2.0f) expands the phrase back to [snappedAnchorMs .. snappedAnchorMs + 1000]
    SelectDualZoneBox(core, snappedAnchorMs - 50, snappedAnchorMs + 550, 0, 4, 0.0f, 1.0f, 0.0f, 1.0f);
    (void)core.ScaleSelectionTime(2.0f);
    REQUIRE(core.GetChartData().keyboardNotes[7].time == snappedAnchorMs);
    REQUIRE(core.GetChartData().keyboardNotes[8].time == snappedAnchorMs + 500);
    REQUIRE(core.GetChartData().keyboardNotes[8].duration == 500);
    REQUIRE(core.GetChartData().keyboardNotes[9].time == snappedAnchorMs + 1000);
    REQUIRE(core.GetChartData().mouseNotes[6].time == snappedAnchorMs + 1000);
    pushCheckpoint();

    // Step 8: DeleteSelection removes the selected phrase cleanly
    SelectDualZoneBox(core, snappedAnchorMs - 50, snappedAnchorMs + 1050, 0, 4, 0.0f, 1.0f, 0.0f, 1.0f);
    (void)core.DeleteSelection();
    REQUIRE(core.GetChartData().keyboardNotes.size() == 7u);
    REQUIRE(core.GetChartData().mouseNotes.size() == 5u);
    pushCheckpoint();

    // Step 9: Short Hold scaled by 0.5f clamps duration at >= 30ms minimum floor
    core.SetNoteTool(NoteToolType::Hold);
    REQUIRE(core.PlaceKeyboardNote(12000, 0, 40));
    pushCheckpoint();
    CallSelectKeyboardNotesInBox(core, 11950, 12050, 0, 0, false);
    REQUIRE(core.ScaleSelectionTime(0.5f));
    REQUIRE(core.GetChartData().keyboardNotes.back().duration == 30);
    pushCheckpoint();

    // Step 10: SetChartOffsetWithUndo updates ChartInfo::offset with full undo support
    core.SetChartOffsetWithUndo(42);
    REQUIRE(core.GetChartInfo().offset == 42);
    pushCheckpoint();

    // Walk Undo() step-by-step all the way back to historyStates[0] and verify 100% field-by-field equality
    for (std::size_t idx = historyStates.size() - 1u; idx > 0u; --idx)
    {
        const int targetDepth = historyStates[idx - 1u].undoDepth;
        while (core.GetUndoCount() > targetDepth)
        {
            REQUIRE(core.CanUndo());
            core.Undo();
        }
        REQUIRE(core.GetUndoCount() == targetDepth);
        RequireExactChartStateEqual(CaptureEditorState(core), historyStates[idx - 1u].state);
    }

    // Walk Redo() step-by-step all the way forward and verify 100% field-by-field equality at every state
    for (std::size_t idx = 1u; idx < historyStates.size(); ++idx)
    {
        const int targetDepth = historyStates[idx].undoDepth;
        while (core.GetUndoCount() < targetDepth)
        {
            REQUIRE(core.CanRedo());
            core.Redo();
        }
        REQUIRE(core.GetUndoCount() == targetDepth);
        RequireExactChartStateEqual(CaptureEditorState(core), historyStates[idx].state);
    }

    // Finally Undo() all the way to empty NewChart and Redo() all the way back to final state
    while (core.CanUndo())
    {
        core.Undo();
    }
    REQUIRE(core.GetChartData().keyboardNotes.empty());
    REQUIRE(core.GetChartData().mouseNotes.empty());
    REQUIRE(core.GetChartInfo().offset == 0);

    while (core.CanRedo())
    {
        core.Redo();
    }
    RequireExactChartStateEqual(CaptureEditorState(core), historyStates.back().state);
}

// ─────────────────────────────────────────────────────────────────────────────
// Test 3: PlayabilityDoctor All 6 Rules + Official Song Library Zero-Error Audit
// ─────────────────────────────────────────────────────────────────────────────
TEST_CASE("PlayabilityDoctor detects all 6 ergonomic/structural rules and passes entire official library with 0 Errors",
          "[editor][doctor][charts][v400]")
{
    ChartInfo baseInfo{};
    baseInfo.id    = "doctor_synthetic";
    baseInfo.title = "Playability Doctor Synthetic Fixture";
    baseInfo.bpm   = 150.0f;

    auto makeBaseChart = []()
    {
        ChartData c{};
        c.version = 4;
        c.timingPoints.push_back(TimingPoint{ 0, 150.0f, 4, 4 });
        return c;
    };

    // Clean dual-zone chart must produce zero issues
    {
        ChartData clean = makeBaseChart();
        clean.keyboardNotes.push_back(KeyboardNote{ 1000, 0, NoteType::Tap, 0, 1 });
        clean.keyboardNotes.push_back(KeyboardNote{ 1500, 2, NoteType::Hold, 400, 0 });
        clean.mouseNotes.push_back(MouseNote{ 1000, 0.35f, 0.45f, NoteType::Circle, 0, {}, 1, -1 });
        clean.mouseNotes.push_back(MouseNote{ 2200, 0.55f, 0.55f, NoteType::Circle, 0, {}, 0, -1 });
        const auto cleanIssues = RunPlayabilityDoctor(clean, baseInfo);
        REQUIRE(cleanIssues.empty());
    }

    // Rule 1: DuplicateNoteOverlap (Error) — |dt| < 5ms on same lane AND note inside active Hold
    {
        ChartData c = makeBaseChart();
        c.keyboardNotes.push_back(KeyboardNote{ 1000, 1, NoteType::Tap, 0, 0 });
        c.keyboardNotes.push_back(KeyboardNote{ 1002, 1, NoteType::Tap, 0, 0 });
        const auto issuesA = RunPlayabilityDoctor(c, baseInfo);
        REQUIRE(HasIssue(issuesA, PlayabilityIssueKind::DuplicateNoteOverlap, IssueSeverity::Error));

        ChartData cHold = makeBaseChart();
        cHold.keyboardNotes.push_back(KeyboardNote{ 2000, 2, NoteType::Hold, 600, 0 });
        cHold.keyboardNotes.push_back(KeyboardNote{ 2300, 2, NoteType::Tap, 0, 0 });
        const auto issuesB = RunPlayabilityDoctor(cHold, baseInfo);
        REQUIRE(HasIssue(issuesB, PlayabilityIssueKind::DuplicateNoteOverlap, IssueSeverity::Error));
    }

    // Rule 2: ExtremeJackStrain (Warning) — same-lane consecutive hits with dt = 25ms (< 45ms, >= 5ms)
    {
        ChartData c = makeBaseChart();
        c.keyboardNotes.push_back(KeyboardNote{ 1000, 0, NoteType::Tap, 0, 0 });
        c.keyboardNotes.push_back(KeyboardNote{ 1025, 0, NoteType::Tap, 0, 0 });
        c.keyboardNotes.push_back(KeyboardNote{ 1050, 0, NoteType::Tap, 0, 0 });
        const auto issues = RunPlayabilityDoctor(c, baseInfo);
        REQUIRE(HasIssue(issues, PlayabilityIssueKind::ExtremeJackStrain, IssueSeverity::Warning));
    }

    // Rule 3: MouseOverlapCollision (Warning) — dt = 60ms < 120ms & Euclidean distance ~0.014f < 0.044f
    {
        ChartData c = makeBaseChart();
        c.mouseNotes.push_back(MouseNote{ 1000, 0.50f, 0.50f, NoteType::Circle, 0, {}, 0, -1 });
        c.mouseNotes.push_back(MouseNote{ 1060, 0.51f, 0.51f, NoteType::Circle, 0, {}, 0, -1 });
        const auto issues = RunPlayabilityDoctor(c, baseInfo);
        REQUIRE(HasIssue(issues, PlayabilityIssueKind::MouseOverlapCollision, IssueSeverity::Warning));
    }

    // Rule 4: ExcessiveCursorVelocity — Warning (> 4.5f) & Error (> 6.8f)
    {
        ChartData cWarn = makeBaseChart();
        // dist = 0.56f in 100ms -> v = 5.60f screen-widths/s (Warning)
        cWarn.mouseNotes.push_back(MouseNote{ 1000, 0.20f, 0.50f, NoteType::Circle, 0, {}, 0, -1 });
        cWarn.mouseNotes.push_back(MouseNote{ 1100, 0.76f, 0.50f, NoteType::Circle, 0, {}, 0, -1 });
        const auto warnIssues = RunPlayabilityDoctor(cWarn, baseInfo);
        REQUIRE(HasIssue(warnIssues, PlayabilityIssueKind::ExcessiveCursorVelocity, IssueSeverity::Warning));

        ChartData cErr = makeBaseChart();
        // dist = hypot(0.76, 0.60) = 0.968f in 80ms -> v = 12.10f screen-widths/s (Error)
        cErr.mouseNotes.push_back(MouseNote{ 2000, 0.12f, 0.20f, NoteType::Circle, 0, {}, 0, -1 });
        cErr.mouseNotes.push_back(MouseNote{ 2080, 0.88f, 0.80f, NoteType::Circle, 0, {}, 0, -1 });
        const auto errIssues = RunPlayabilityDoctor(cErr, baseInfo);
        REQUIRE(HasIssue(errIssues, PlayabilityIssueKind::ExcessiveCursorVelocity, IssueSeverity::Error));
    }

    // Rule 5: OutOfSafeBounds (Error) — x = 0.01f and x = 0.99f outside [0.06f, 0.94f]
    {
        ChartData cLeft = makeBaseChart();
        cLeft.mouseNotes.push_back(MouseNote{ 1000, 0.01f, 0.50f, NoteType::Circle, 0, {}, 0, -1 });
        const auto leftIssues = RunPlayabilityDoctor(cLeft, baseInfo);
        REQUIRE(HasIssue(leftIssues, PlayabilityIssueKind::OutOfSafeBounds, IssueSeverity::Error));

        ChartData cRight = makeBaseChart();
        MouseNote oobSlider{};
        oobSlider.time           = 2000;
        oobSlider.x              = 0.50f;
        oobSlider.y              = 0.50f;
        oobSlider.type           = NoteType::Slider;
        oobSlider.sliderDuration = 500;
        oobSlider.sliderPath     = { { 0.50f, 0.50f }, { 0.99f, 0.50f } };
        cRight.mouseNotes.push_back(oobSlider);
        const auto rightIssues = RunPlayabilityDoctor(cRight, baseInfo);
        REQUIRE(HasIssue(rightIssues, PlayabilityIssueKind::OutOfSafeBounds, IssueSeverity::Error));
    }

    // Rule 6: OrphanLinkId (Warning) — unmatched linkId > 0 and out-of-window partner
    {
        ChartData cOrphan = makeBaseChart();
        cOrphan.keyboardNotes.push_back(KeyboardNote{ 1000, 1, NoteType::Tap, 0, 7 });
        const auto orphanIssues = RunPlayabilityDoctor(cOrphan, baseInfo);
        REQUIRE(HasIssue(orphanIssues, PlayabilityIssueKind::OrphanLinkId, IssueSeverity::Warning));

        ChartData cDesync = makeBaseChart();
        cDesync.keyboardNotes.push_back(KeyboardNote{ 1000, 2, NoteType::Tap, 0, 8 });
        cDesync.mouseNotes.push_back(MouseNote{ 2500, 0.50f, 0.50f, NoteType::Circle, 0, {}, 8, -1 });
        const auto desyncIssues = RunPlayabilityDoctor(cDesync, baseInfo);
        REQUIRE(HasIssue(desyncIssues, PlayabilityIssueKind::OrphanLinkId, IssueSeverity::Warning));
    }

    // Combined multi-issue timestamp ascending order check
    {
        ChartData combined = makeBaseChart();
        combined.mouseNotes.push_back(MouseNote{ 800, 0.01f, 0.50f, NoteType::Circle, 0, {}, 0, -1 });
        combined.keyboardNotes.push_back(KeyboardNote{ 1500, 0, NoteType::Tap, 0, 0 });
        combined.keyboardNotes.push_back(KeyboardNote{ 1525, 0, NoteType::Tap, 0, 0 });
        combined.keyboardNotes.push_back(KeyboardNote{ 3000, 1, NoteType::Tap, 0, 0 });
        combined.keyboardNotes.push_back(KeyboardNote{ 3001, 1, NoteType::Tap, 0, 0 });
        combined.keyboardNotes.push_back(KeyboardNote{ 4200, 2, NoteType::Tap, 0, 99 });
        const auto issues = RunPlayabilityDoctor(combined, baseInfo);
        REQUIRE(issues.size() >= 4u);
        for (std::size_t i = 1u; i < issues.size(); ++i)
        {
            REQUIRE(GetIssueTimeMs(issues[i]) >= GetIssueTimeMs(issues[i - 1u]));
            REQUIRE(!GetIssueMessage(issues[i]).empty());
        }
    }

    // Official Built-in Song Library Audit: 0 IssueSeverity::Error across all official charts
    const std::string officialRoot = std::string(SAKURA_SOURCE_DIR) + "/resources/charts";
    ChartLoader loader;
    const std::vector<ChartInfo> officialCharts = loader.ScanCharts(officialRoot);
    REQUIRE(officialCharts.size() >= 21u);

    std::size_t auditedDifficulties = 0u;
    std::string firstErrorDetail;
    std::size_t totalOfficialErrors = 0u;

    for (const auto& chart : officialCharts)
    {
        REQUIRE(!chart.difficulties.empty());
        for (const auto& diff : chart.difficulties)
        {
            const std::string diffPath = chart.folderPath + "/" + diff.chartFile;
            const auto dataOpt         = loader.LoadChartData(diffPath);
            REQUIRE(dataOpt.has_value());
            REQUIRE(loader.ValidateChartData(*dataOpt));

            const auto issues = RunPlayabilityDoctor(*dataOpt, chart);
            for (const auto& issue : issues)
            {
                if (GetIssueSeverity(issue) == IssueSeverity::Error)
                {
                    ++totalOfficialErrors;
                    if (firstErrorDetail.empty())
                    {
                        firstErrorDetail = chart.id + "/" + diff.chartFile + " @ "
                                         + std::to_string(GetIssueTimeMs(issue)) + "ms: "
                                         + GetIssueMessage(issue);
                    }
                }
            }
            ++auditedDifficulties;
        }
    }

    REQUIRE(auditedDifficulties >= 60u);
    if (totalOfficialErrors != 0u)
    {
        sakura::tests::Fail("totalOfficialErrors == 0", __FILE__, __LINE__, firstErrorDetail);
    }
}

// ─────────────────────────────────────────────────────────────────────────────
// Test 4: .sakura Multi-Difficulty Export / Extract / Validate Round-Trip
// ─────────────────────────────────────────────────────────────────────────────
TEST_CASE("EditorCore multi-difficulty .sakura archive export, extraction, ChartLoader & PlayabilityDoctor round-trip",
          "[editor][archive][sakura][v400]")
{
    std::error_code ec;
    const fs::path qaRoot = fs::current_path() / "build" / "qa" / "test_v400_sakura_roundtrip";
    fs::remove_all(qaRoot, ec);

    const fs::path srcChartDir  = qaRoot / "atelier_v400_pkg";
    const fs::path sakuraFile   = qaRoot / "atelier_v400_pkg.sakura";
    const fs::path extractedDir = qaRoot / "extracted_pkg";
    fs::create_directories(srcChartDir, ec);

    // Write valid 48kHz stereo WAV audio + minimal valid 1x1 PNG cover
    const std::vector<float> audioPcm = SynthesizeBassAndTrebleStereoPcm(6000, 48000);
    REQUIRE(WriteStereoPcm16Wav(srcChartDir / "music.wav", audioPcm, 48000));

    static constexpr std::array<unsigned char, 69> kMinimalPng = {
        0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A, 0x00, 0x00, 0x00, 0x0D,
        0x49, 0x48, 0x44, 0x52, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x01,
        0x08, 0x02, 0x00, 0x00, 0x00, 0x90, 0x77, 0x53, 0xDE, 0x00, 0x00, 0x00,
        0x0C, 0x49, 0x44, 0x41, 0x54, 0x08, 0xD7, 0x63, 0xF8, 0xCF, 0xC0, 0x00,
        0x00, 0x03, 0x01, 0x01, 0x00, 0x18, 0xDD, 0x8D, 0xB0, 0x00, 0x00, 0x00,
        0x00, 0x49, 0x45, 0x4E, 0x44, 0xAE, 0x42, 0x60, 0x82
    };
    {
        std::ofstream pngOut(srcChartDir / "cover.png", std::ios::binary);
        pngOut.write(reinterpret_cast<const char*>(kMinimalPng.data()),
                     static_cast<std::streamsize>(kMinimalPng.size()));
        REQUIRE(pngOut.good());
    }

    // Author Difficulty 1 (Normal) in EditorCore
    EditorCore core;
    core.NewChart("atelier_v400_pkg",
                  "Sakura Atelier Finale",
                  150.0f,
                  15,
                  "Normal",
                  "normal.json",
                  srcChartDir.string());
    core.GetChartInfo().artist         = "Sakura Sound Team";
    core.GetChartInfo().charter        = "Atelier v4.0";
    core.GetChartInfo().musicFile      = "music.wav";
    core.GetChartInfo().coverFile      = "cover.png";
    core.GetChartInfo().backgroundFile = "cover.png";
    core.GetChartInfo().previewTime    = 800;
    core.GetChartInfo().difficulties[0].level = 6.5f;

    core.SetNoteTool(NoteToolType::Tap);
    REQUIRE(core.PlaceKeyboardNote(800, 0));
    core.SetNoteTool(NoteToolType::Hold);
    REQUIRE(core.PlaceKeyboardNote(1600, 2, 400));
    core.SetNoteTool(NoteToolType::Tap);
    REQUIRE(core.PlaceKeyboardNote(2400, kThumbLaneIndex));

    REQUIRE(core.PlaceMouseNote(800, 0.35f, 0.45f, NoteType::Circle));
    REQUIRE(core.StartSlider(2800, 0.30f, 0.40f));
    core.AddSliderPoint(0.50f, 0.55f);
    core.AddSliderPoint(0.70f, 0.45f);
    core.FinalizeSlider();

    SelectDualZoneBox(core, 750, 850, 0, 0, 0.30f, 0.40f, 0.40f, 0.50f);
    (void)core.BindSelectionLinkChord();

    StageEvent ev{};
    ev.time      = 800;
    ev.duration  = 600;
    ev.type      = "pulse";
    ev.intensity = 0.6f;
    core.AddStageEvent(ev);

    LyricLine lyric{};
    lyric.time    = 800;
    lyric.endTime = 3200;
    lyric.text    = "夜樱绽放之时";
    lyric.subText = "When night sakura blooms";
    core.AddLyricLine(lyric);

    REQUIRE(core.SaveChart());

    // Author Difficulty 2 (Expert) by mirroring + adding notes and saving to expert.json
    (void)core.SelectAllNotes();
    (void)core.MirrorSelectionHorizontal();
    core.SetNoteTool(NoteToolType::Tap);
    REQUIRE(core.PlaceKeyboardNote(3600, 1));
    REQUIRE(core.PlaceMouseNote(3600, 0.60f, 0.50f, NoteType::Circle));
    {
        DifficultyInfo expertDiff{};
        expertDiff.name      = "Expert";
        expertDiff.level     = 12.5f;
        expertDiff.chartFile = "expert.json";
        core.GetChartInfo().difficulties.push_back(expertDiff);
    }
    REQUIRE(core.SaveChartTo((srcChartDir / "expert.json").string(), true));
    REQUIRE(core.GetChartInfo().difficulties.size() == 2u);

    // Package into .sakura archive & compute SHA-256
    REQUIRE(sakura::utils::CreateZipArchive(srcChartDir, sakuraFile));
    REQUIRE(fs::is_regular_file(sakuraFile));
    {
        std::ifstream pkgIn(sakuraFile, std::ios::binary);
        const std::string pkgBytes((std::istreambuf_iterator<char>(pkgIn)),
                                   std::istreambuf_iterator<char>());
        REQUIRE(!pkgBytes.empty());
        const std::string sha256 = sakura::utils::ComputeSha256Hex(pkgBytes);
        REQUIRE(sha256.size() == 64u);
    }

    // Extract .sakura archive into clean destination and verify via ChartLoader + ValidateChartData + PlayabilityDoctor
    REQUIRE(sakura::utils::ExtractZipArchive(sakuraFile, extractedDir));

    ChartLoader loader;
    const auto loadedInfo = loader.LoadChartInfo((extractedDir / "info.json").string());
    REQUIRE(loadedInfo.has_value());
    REQUIRE(loadedInfo->id == "atelier_v400_pkg");
    REQUIRE(loadedInfo->title == "Sakura Atelier Finale");
    REQUIRE(loadedInfo->offset == 15);
    REQUIRE(loadedInfo->difficulties.size() == 2u);

    for (const auto& diff : loadedInfo->difficulties)
    {
        const auto loadedData = loader.LoadChartData((extractedDir / diff.chartFile).string());
        REQUIRE(loadedData.has_value());
        REQUIRE(loader.ValidateChartData(*loadedData));
        REQUIRE(static_cast<int>(loadedData->keyboardNotes.size()) == diff.noteCount);
        REQUIRE(static_cast<int>(loadedData->mouseNotes.size()) == diff.mouseNoteCount);
        REQUIRE(diff.holdCount == 1);
        REQUIRE(diff.thumbCount == 1);
        REQUIRE(diff.synergyCount >= 2);
        REQUIRE(loadedData->stageEvents.size() == 1u);
        REQUIRE(loadedData->lyrics.size() == 1u);

        const auto issues = RunPlayabilityDoctor(*loadedData, *loadedInfo);
        for (const auto& issue : issues)
        {
            REQUIRE(GetIssueSeverity(issue) != IssueSeverity::Error);
        }
    }

    WaveformCache extractedWave;
    REQUIRE(extractedWave.LoadFromAudioFile((extractedDir / loadedInfo->musicFile).string()));
    REQUIRE(extractedWave.IsLoaded());
    REQUIRE(extractedWave.GetDurationMs() == 6000);

    fs::remove_all(qaRoot, ec);
}
