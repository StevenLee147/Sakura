// tests/test_v480_tempo_ai_and_importer_pro.cpp — v4.8.0 TempoDetector BPM/offset AI, ChartBookmark hash invariance & ImportExternalBatch Pro tests
// Pure C++20 cross-platform unit tests (zero SDL headers/dependencies; Windows MSVC /W4 /WX & Ubuntu GCC compatible)

#include "test_framework.h"

#include "audio/tempo_detector.h"
#include "editor/editor_core.h"
#include "game/chart.h"
#include "game/chart_converter.h"
#include "game/chart_loader.h"
#include "game/note.h"
#include "game/replay.h"
#include "utils/file_io.h"
#include "utils/utf8_path.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <numbers>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

namespace fs = std::filesystem;

using sakura::audio::TempoDetectionResult;
using sakura::audio::TempoDetector;
using sakura::game::BatchConversionResult;
using sakura::game::ChartBookmark;
using sakura::game::ChartConverter;
using sakura::game::ChartData;
using sakura::game::ChartLoader;
using sakura::game::DuplicatePolicy;
using sakura::game::KeyboardNote;
using sakura::game::MouseNote;
using sakura::game::NoteType;
using sakura::game::Replay;
using sakura::tests::Matchers::WithinAbs;

namespace
{

fs::path GetRepoRootPath()
{
#ifdef SAKURA_SOURCE_DIR
    return sakura::utils::Utf8ToPath(SAKURA_SOURCE_DIR);
#else
    return fs::current_path();
#endif
}

struct ScopedV480TempDir
{
    fs::path dir;

    explicit ScopedV480TempDir(std::string_view tag)
    {
        const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
        const std::string relUtf8 = "build/qa/test_v480_" + std::string(tag) + "_" + std::to_string(stamp);
        dir = GetRepoRootPath() / sakura::utils::Utf8ToPath(relUtf8);
        std::error_code ec;
        fs::remove_all(dir, ec);
        fs::create_directories(dir, ec);
    }

    ~ScopedV480TempDir()
    {
        std::error_code ec;
        fs::remove_all(dir, ec);
    }
};

// Synthesizes a 44100 Hz drum-kick click + low-end sine-decay track with beats at offsetMs + k * (60000 / bpm).
std::vector<float> SynthesizeDrumKickTrack(float bpm,
                                           int offsetMs,
                                           double durationSeconds = 20.0,
                                           int sampleRate         = 44100,
                                           int channels           = 1)
{
    const std::size_t totalFrames = static_cast<std::size_t>(std::llround(durationSeconds * static_cast<double>(sampleRate)));
    const std::size_t chCount     = static_cast<std::size_t>(std::max(1, channels));
    std::vector<float> pcm(totalFrames * chCount, 0.0f);

    const double beatPeriodSec = 60.0 / static_cast<double>(bpm);
    const double offsetSec     = static_cast<double>(offsetMs) * 0.001;
    const double kickLengthSec = std::min(0.090, beatPeriodSec * 0.45);
    constexpr double kTwoPi    = 2.0 * std::numbers::pi_v<double>;

    for (int beatIdx = 0;; ++beatIdx)
    {
        const double beatStartSec = offsetSec + static_cast<double>(beatIdx) * beatPeriodSec;
        if (beatStartSec >= durationSeconds)
        {
            break;
        }
        if (beatStartSec < 0.0)
        {
            continue;
        }

        const std::size_t startFrame = static_cast<std::size_t>(std::llround(beatStartSec * static_cast<double>(sampleRate)));
        const std::size_t kickFrames = static_cast<std::size_t>(std::llround(kickLengthSec * static_cast<double>(sampleRate)));

        for (std::size_t i = 0; i < kickFrames && (startFrame + i) < totalFrames; ++i)
        {
            const double dt = static_cast<double>(i) / static_cast<double>(sampleRate);

            // Crisp attack click transient (first ~4ms) + 808-style pitch-swept low-frequency kick body (150Hz -> 62Hz)
            const double clickEnv  = std::exp(-dt * 550.0);
            const double clickWave = 0.34 * std::sin(kTwoPi * 1100.0 * dt) * clickEnv;

            const double bodyEnv   = std::exp(-dt * 38.0);
            const double sweptPhase = kTwoPi * (62.0 * dt + 1.10 * (1.0 - std::exp(-dt * 85.0)));
            const double bodyWave  = 0.64 * std::sin(sweptPhase) * bodyEnv;

            const float sample = std::clamp(static_cast<float>(clickWave + bodyWave), -0.96f, 0.96f);
            const std::size_t baseIdx = (startFrame + i) * chCount;
            for (std::size_t c = 0; c < chCount; ++c)
            {
                pcm[baseIdx + c] = std::clamp(pcm[baseIdx + c] + sample, -0.98f, 0.98f);
            }
        }
    }

    return pcm;
}

void WriteLe16(std::ofstream& out, std::uint16_t value)
{
    out.put(static_cast<char>(value & 0xFFU));
    out.put(static_cast<char>((value >> 8U) & 0xFFU));
}

void WriteLe32(std::ofstream& out, std::uint32_t value)
{
    out.put(static_cast<char>(value & 0xFFU));
    out.put(static_cast<char>((value >> 8U) & 0xFFU));
    out.put(static_cast<char>((value >> 16U) & 0xFFU));
    out.put(static_cast<char>((value >> 24U) & 0xFFU));
}

bool WriteRiffPcm16Wav(const fs::path& wavPath,
                       const std::vector<float>& interleavedPcm,
                       int sampleRate,
                       int channels)
{
    if (interleavedPcm.empty() || sampleRate <= 0 || channels <= 0)
    {
        return false;
    }
    if ((interleavedPcm.size() % static_cast<std::size_t>(channels)) != 0U)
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

    const auto numChannels = static_cast<std::uint16_t>(channels);
    const auto sr          = static_cast<std::uint32_t>(sampleRate);
    const auto blockAlign  = static_cast<std::uint16_t>(numChannels * sizeof(std::int16_t));
    const auto byteRate    = sr * static_cast<std::uint32_t>(blockAlign);
    const auto dataBytes   = static_cast<std::uint32_t>(interleavedPcm.size() * sizeof(std::int16_t));
    const auto riffSize    = 36U + dataBytes;

    out.write("RIFF", 4);
    WriteLe32(out, riffSize);
    out.write("WAVE", 4);
    out.write("fmt ", 4);
    WriteLe32(out, 16U);
    WriteLe16(out, 1U); // PCM
    WriteLe16(out, numChannels);
    WriteLe32(out, sr);
    WriteLe32(out, byteRate);
    WriteLe16(out, blockAlign);
    WriteLe16(out, 16U);
    out.write("data", 4);
    WriteLe32(out, dataBytes);

    for (const float s : interleavedPcm)
    {
        const float clamped = std::clamp(s, -1.0f, 1.0f);
        const auto  pcm16   = static_cast<std::int16_t>(std::lround(clamped * 32767.0f));
        WriteLe16(out, static_cast<std::uint16_t>(pcm16));
    }
    return out.good();
}

template <typename TLoader = ChartLoader>
std::string InvokeComputeChartHash(TLoader& loader, const ChartData& data)
{
    if constexpr (requires { { TLoader::ComputeChartHash(data) } -> std::convertible_to<std::string>; })
    {
        (void)loader;
        return TLoader::ComputeChartHash(data);
    }
    else if constexpr (requires { { loader.ComputeChartHash(data) } -> std::convertible_to<std::string>; })
    {
        return loader.ComputeChartHash(data);
    }
    else if constexpr (requires { { TLoader::ComputeChartHash(data, 0) } -> std::convertible_to<std::string>; })
    {
        (void)loader;
        return TLoader::ComputeChartHash(data, 0);
    }
    else if constexpr (requires { { loader.ComputeChartHash(data, 0) } -> std::convertible_to<std::string>; })
    {
        return loader.ComputeChartHash(data, 0);
    }
    else
    {
        (void)loader;
        return Replay::Hash(data, 0);
    }
}

template <typename TLoader = ChartLoader>
bool InvokeSaveChartData(TLoader& loader, const fs::path& chartPath, const ChartData& data)
{
    const std::string utf8Path = sakura::utils::PathToGenericUtf8(chartPath);
    const std::string_view svPath(utf8Path);

    if constexpr (requires { { TLoader::SaveChartData(chartPath, data) } -> std::convertible_to<bool>; })
    {
        (void)loader;
        return TLoader::SaveChartData(chartPath, data);
    }
    else if constexpr (requires { { loader.SaveChartData(chartPath, data) } -> std::convertible_to<bool>; })
    {
        return loader.SaveChartData(chartPath, data);
    }
    else if constexpr (requires { { TLoader::SaveChartData(svPath, data) } -> std::convertible_to<bool>; })
    {
        (void)loader;
        return TLoader::SaveChartData(svPath, data);
    }
    else if constexpr (requires { { loader.SaveChartData(svPath, data) } -> std::convertible_to<bool>; })
    {
        return loader.SaveChartData(svPath, data);
    }
    else if constexpr (requires { { TLoader::SaveChartData(utf8Path, data) } -> std::convertible_to<bool>; })
    {
        (void)loader;
        return TLoader::SaveChartData(utf8Path, data);
    }
    else if constexpr (requires { { loader.SaveChartData(utf8Path, data) } -> std::convertible_to<bool>; })
    {
        return loader.SaveChartData(utf8Path, data);
    }
    else if constexpr (requires { { TLoader::SaveChartData(data, chartPath) } -> std::convertible_to<bool>; })
    {
        (void)loader;
        return TLoader::SaveChartData(data, chartPath);
    }
    else if constexpr (requires { { loader.SaveChartData(data, chartPath) } -> std::convertible_to<bool>; })
    {
        return loader.SaveChartData(data, chartPath);
    }
    else if constexpr (requires { { TLoader::SaveChartData(data, svPath) } -> std::convertible_to<bool>; })
    {
        (void)loader;
        return TLoader::SaveChartData(data, svPath);
    }
    else if constexpr (requires { { loader.SaveChartData(data, svPath) } -> std::convertible_to<bool>; })
    {
        return loader.SaveChartData(data, svPath);
    }
    else if constexpr (requires { { TLoader::SaveChartData(data, utf8Path) } -> std::convertible_to<bool>; })
    {
        (void)loader;
        return TLoader::SaveChartData(data, utf8Path);
    }
    else if constexpr (requires { { loader.SaveChartData(data, utf8Path) } -> std::convertible_to<bool>; })
    {
        return loader.SaveChartData(data, utf8Path);
    }
    else
    {
        (void)loader;
        sakura::editor::EditorCore core;
        core.NewChart("v480_bookmark_roundtrip", "Bookmark Roundtrip", 140.0f, 0);
        core.GetChartData() = data;
        return core.SaveChartTo(utf8Path, false);
    }
}

std::string MakeDummyOggBytes()
{
    std::string ogg = "OggS";
    ogg.resize(64U, '\0');
    ogg[5] = 0x02;
    return ogg;
}

bool HasValidPngHeader(const fs::path& pngPath)
{
    std::string bytes;
    if (!sakura::utils::ReadFileBytes(pngPath, bytes) || bytes.size() < 8U)
    {
        return false;
    }
    static constexpr std::array<std::uint8_t, 8> kPngSig = {
        0x89U, 0x50U, 0x4EU, 0x47U, 0x0DU, 0x0AU, 0x1AU, 0x0AU
    };
    for (std::size_t i = 0; i < kPngSig.size(); ++i)
    {
        if (static_cast<std::uint8_t>(bytes[i]) != kPngSig[i])
        {
            return false;
        }
    }
    return true;
}

} // namespace

// ─────────────────────────────────────────────────────────────────────────────
// Suite 1: TempoDetector PCM & Non-ASCII UTF-8 WAV Accuracy
// ─────────────────────────────────────────────────────────────────────────────
TEST_CASE("v4.8.0 TempoDetector: 20s 44.1kHz drum-kick PCM BPM/offset accuracy & non-ASCII UTF-8 WAV decoding",
          "[audio][tempo][dsp][v480]")
{
    struct TempoFixture
    {
        float bpm;
        int   offsetMs;
    };

    constexpr std::array<TempoFixture, 3> kFixtures = { {
        { 128.0f, 135 },
        { 150.0f,  60 },
        { 180.0f, 210 },
    } };
    constexpr int kSampleRate = 44100;

    for (const auto& fx : kFixtures)
    {
        const std::vector<float> monoPcm = SynthesizeDrumKickTrack(fx.bpm, fx.offsetMs, 20.0, kSampleRate, 1);
        REQUIRE(monoPcm.size() == static_cast<std::size_t>(20 * kSampleRate));

        const TempoDetectionResult res = TempoDetector::AnalyzePcm(monoPcm, kSampleRate, 1);
        REQUIRE(res.ok);
        REQUIRE(res.error.empty());
        REQUIRE(std::isfinite(res.bpm));
        REQUIRE_THAT(res.bpm, WithinAbs(fx.bpm, 0.5));
        REQUIRE(std::abs(res.offsetMs - fx.offsetMs) <= 12);
        REQUIRE(res.confidence > 0.0f);
        REQUIRE(!res.candidates.empty());
        REQUIRE(res.candidates.size() <= 3U);
        REQUIRE_THAT(res.candidates.front().bpm, WithinAbs(res.bpm, 1e-4));
        REQUIRE(res.candidates.front().offsetMs == res.offsetMs);
    }

    // Temporary 16-bit RIFF .wav file with non-ASCII UTF-8 filename ("tempo_樱鼓_桜ノ拍_128bpm.wav")
    ScopedV480TempDir env("tempo_wav");
    const std::string utf8FileName =
        "tempo_\xE6\xA8\xB1\xE9\xBC\x93_\xE6\xA1\x9C\xE3\x83\x8E\xE6\x8B\x8D_128bpm.wav";
    const fs::path wavPath = env.dir / sakura::utils::Utf8ToPath(utf8FileName);

    const std::vector<float> stereoWavPcm = SynthesizeDrumKickTrack(128.0f, 135, 20.0, kSampleRate, 2);
    REQUIRE(WriteRiffPcm16Wav(wavPath, stereoWavPcm, kSampleRate, 2));
    REQUIRE(fs::is_regular_file(wavPath));

    const TempoDetectionResult wavResByPath = TempoDetector::AnalyzeAudioFile(wavPath);
    REQUIRE(wavResByPath.ok);
    REQUIRE_THAT(wavResByPath.bpm, WithinAbs(128.0, 0.5));
    REQUIRE(std::abs(wavResByPath.offsetMs - 135) <= 12);
    REQUIRE(wavResByPath.confidence > 0.0f);

    const std::string wavUtf8Str = sakura::utils::PathToUtf8(wavPath);
    const TempoDetectionResult wavResByUtf8 = TempoDetector::AnalyzeAudioFile(std::string_view(wavUtf8Str));
    REQUIRE(wavResByUtf8.ok);
    REQUIRE_THAT(wavResByUtf8.bpm, WithinAbs(128.0, 0.5));
    REQUIRE(std::abs(wavResByUtf8.offsetMs - 135) <= 12);
    REQUIRE_THAT(wavResByUtf8.bpm, WithinAbs(wavResByPath.bpm, 0.15));
    REQUIRE(std::abs(wavResByUtf8.offsetMs - wavResByPath.offsetMs) <= 2);

    // Degenerate / missing input resilience
    const std::vector<float> emptyPcm;
    const TempoDetectionResult emptyRes = TempoDetector::AnalyzePcm(emptyPcm, kSampleRate, 1);
    REQUIRE(!emptyRes.ok);

    const TempoDetectionResult missingRes = TempoDetector::AnalyzeAudioFile(env.dir / "nonexistent_audio.wav");
    REQUIRE(!missingRes.ok);
}

// ─────────────────────────────────────────────────────────────────────────────
// Suite 2: ChartBookmark Round-Trip & ComputeChartHash Invariance
// ─────────────────────────────────────────────────────────────────────────────
TEST_CASE("v4.8.0 ChartBookmark: ComputeChartHash 100% invariance and lossless JSON SaveChartData/LoadChartData round-trip",
          "[game][chart][bookmarks][hash][v480]")
{
    ScopedV480TempDir env("bookmarks");
    ChartLoader loader;

    ChartData chart;
    chart.version = 4;
    chart.timingPoints = {
        { 0, 140.0f, 4, 4 },
        { 3200, 165.0f, 4, 4 },
    };
    chart.svPoints = {
        { 0, 1.0f, "linear" },
        { 1600, 1.25f, "ease_in" },
    };

    KeyboardNote kbTap;
    kbTap.time     = 400;
    kbTap.lane     = 0;
    kbTap.type     = NoteType::Tap;
    kbTap.duration = 0;
    kbTap.linkId   = 1;

    KeyboardNote kbHold;
    kbHold.time     = 800;
    kbHold.lane     = 2;
    kbHold.type     = NoteType::Hold;
    kbHold.duration = 400;
    kbHold.linkId   = 0;

    KeyboardNote kbThumb;
    kbThumb.time     = 1600;
    kbThumb.lane     = sakura::game::kThumbLaneIndex;
    kbThumb.type     = NoteType::Tap;
    kbThumb.duration = 0;
    kbThumb.linkId   = 0;

    chart.keyboardNotes = { kbTap, kbHold, kbThumb };

    MouseNote msCircle;
    msCircle.time        = 400;
    msCircle.x           = 0.35f;
    msCircle.y           = 0.45f;
    msCircle.type        = NoteType::Circle;
    msCircle.linkId      = 1;
    msCircle.requireLane = -1;

    MouseNote msSlider;
    msSlider.time           = 1200;
    msSlider.x              = 0.28f;
    msSlider.y              = 0.32f;
    msSlider.type           = NoteType::Slider;
    msSlider.sliderDuration = 350;
    msSlider.sliderPath     = { { 0.52f, 0.48f }, { 0.74f, 0.66f } };

    chart.mouseNotes = { msCircle, msSlider };

    REQUIRE(loader.ValidateChartData(chart));
    REQUIRE(chart.bookmarks.empty());

    // Compute competitive chart hash BEFORE adding any bookmarks
    const std::string hashBefore       = InvokeComputeChartHash(loader, chart);
    const std::string replayHashBefore = Replay::Hash(chart, 0);
    REQUIRE(!hashBefore.empty());
    REQUIRE(!replayHashBefore.empty());

    // Add multiple section bookmarks (including UTF-8 CJK labels and distinct palette indices)
    chart.bookmarks = {
        ChartBookmark{    0, "Intro",                        0U },
        ChartBookmark{  800, "Verse A",                      1U },
        ChartBookmark{ 1600, "Build \xE6\xA8\xB1\xE8\xB5\xB7", 2U },
        ChartBookmark{ 3200, "Drop \xE6\xBB\xA1\xE5\xBC\x80",  3U },
    };

    // Competitive hash MUST remain 100% bit-for-bit identical after adding/modifying bookmarks
    const std::string hashAfter       = InvokeComputeChartHash(loader, chart);
    const std::string replayHashAfter = Replay::Hash(chart, 0);
    REQUIRE(hashAfter == hashBefore);
    REQUIRE(replayHashAfter == replayHashBefore);

    ChartData mutatedBookmarksChart = chart;
    mutatedBookmarksChart.bookmarks.push_back(ChartBookmark{ 4800, "Finale", 1U });
    REQUIRE(InvokeComputeChartHash(loader, mutatedBookmarksChart) == hashBefore);

    // Save via ChartLoader::SaveChartData and reload via ChartLoader::LoadChartData
    const fs::path chartJsonPath = env.dir / sakura::utils::Utf8ToPath("bookmark_roundtrip_\xE6\xA8\xB1.json");
    REQUIRE(InvokeSaveChartData(loader, chartJsonPath, chart));
    REQUIRE(fs::is_regular_file(chartJsonPath));

    const auto reloaded = loader.LoadChartData(sakura::utils::PathToGenericUtf8(chartJsonPath));
    REQUIRE(reloaded.has_value());
    REQUIRE(loader.ValidateChartData(*reloaded));
    REQUIRE(InvokeComputeChartHash(loader, *reloaded) == hashBefore);
    REQUIRE(Replay::Hash(*reloaded, 0) == replayHashBefore);

    REQUIRE(reloaded->keyboardNotes.size() == chart.keyboardNotes.size());
    REQUIRE(reloaded->mouseNotes.size() == chart.mouseNotes.size());
    REQUIRE(reloaded->bookmarks.size() == chart.bookmarks.size());

    for (std::size_t i = 0; i < chart.bookmarks.size(); ++i)
    {
        REQUIRE(reloaded->bookmarks[i].timeMs == chart.bookmarks[i].timeMs);
        REQUIRE(reloaded->bookmarks[i].label == chart.bookmarks[i].label);
        REQUIRE(reloaded->bookmarks[i].colorIndex == chart.bookmarks[i].colorIndex);
    }
}

// ─────────────────────────────────────────────────────────────────────────────
// Suite 3: ChartConverter::ImportExternalBatch, Conflict Policy & Default Cover
// ─────────────────────────────────────────────────────────────────────────────
TEST_CASE("v4.8.0 ChartConverter::ImportExternalBatch: .sm/.osu/subfolder batch import, PNG default cover & SkipExisting",
          "[game][converter][batch][cover][v480]")
{
    ScopedV480TempDir env("batch_import");
    const fs::path batchSourceDir = env.dir / sakura::utils::Utf8ToPath("batch_sources");
    const fs::path destChartsRoot = env.dir / sakura::utils::Utf8ToPath("dest_charts");
    fs::create_directories(batchSourceDir);
    fs::create_directories(destChartsRoot);

    // 1. Minimal StepMania .sm chart directly inside batchSourceDir (no banner/background image)
    const char* smText = R"sm(#TITLE:Aurora Step V480;
#ARTIST:Sakura Step Lab;
#CREDIT:StepArchitect;
#MUSIC:sm_audio.ogg;
#OFFSET:0.000;
#SAMPLESTART:0.500;
#BPMS:0.000=145.000;
#NOTES:
     dance-single:
     StepArchitect:
     Medium:
     6:
     0.5,0.5,0.5,0.5,0.5:
1000
0100
0010
0001
,
2001
0100
3010
0000
;
)sm";
    REQUIRE(sakura::utils::AtomicWrite(batchSourceDir / "aurora_step_v480.sm", smText));
    REQUIRE(sakura::utils::AtomicWrite(batchSourceDir / "sm_audio.ogg", MakeDummyOggBytes()));

    // 2. Minimal osu! .osu chart directly inside batchSourceDir (without any cover/background image)
    const char* osuText = R"osu(osu file format v14

[General]
AudioFilename: osu_audio.ogg
AudioLeadIn: 0
PreviewTime: 500
Mode: 3

[Metadata]
Title:Crimson Pulse V480
Artist:Sakura Mania Lab
Creator:ManiaMapper
Version:4K Hyper

[Difficulty]
HPDrainRate:5
CircleSize:4
OverallDifficulty:7
ApproachRate:8
SliderMultiplier:1.4
SliderTickRate:1

[Events]

[TimingPoints]
0,400,4,2,0,80,1,0

[HitObjects]
64,192,400,1,0,0:0:0:0:
192,192,600,1,0,0:0:0:0:
320,192,800,128,0,1200:0:0:0:0:
448,192,1400,1,2,0:0:0:0:
64,192,1600,1,0,0:0:0:0:
448,192,1600,1,8,0:0:0:0:
)osu";
    REQUIRE(sakura::utils::AtomicWrite(batchSourceDir / "crimson_pulse_v480.osu", osuText));
    REQUIRE(sakura::utils::AtomicWrite(batchSourceDir / "osu_audio.ogg", MakeDummyOggBytes()));

    // 3. Subfolder Phira chart package (info.yml + RPE chart.json + music.ogg, also without cover image)
    const fs::path subPkgDir = batchSourceDir / sakura::utils::Utf8ToPath("moonlight_subpkg_v480");
    fs::create_directories(subPkgDir);
    const char* subInfoYml = R"yaml(id: moonlight_subpkg_v480
name: Moonlight Subfolder V480
composer: Kotori Soundworks
charter: Subfolder Architect
song: music.ogg
chart: chart.json
level: IN Lv.12.0
previewStart: 0.5
)yaml";
    const char* subRpeJson = R"json({
        "META": {
            "RPEVersion": 150,
            "name": "Moonlight Subfolder V480",
            "composer": "Kotori Soundworks",
            "charter": "Subfolder Architect",
            "song": "music.ogg",
            "level": "IN Lv.12.0",
            "offset": 0
        },
        "BPMList": [{ "startTime": [0, 0, 1], "bpm": 150.0 }],
        "judgeLineList": [
            {
                "Name": "Main",
                "bpmfactor": 1.0,
                "eventLayers": [{}],
                "notes": [
                    { "type": 1, "startTime": [1, 0, 1], "endTime": [1, 0, 1], "positionX": -280.0, "above": 1, "isFake": 0 },
                    { "type": 2, "startTime": [2, 0, 1], "endTime": [3, 0, 1], "positionX":  120.0, "above": 1, "isFake": 0 },
                    { "type": 3, "startTime": [4, 0, 1], "endTime": [4, 0, 1], "positionX":  260.0, "above": 1, "isFake": 0 },
                    { "type": 1, "startTime": [5, 0, 1], "endTime": [5, 0, 1], "positionX": -160.0, "above": 1, "isFake": 0 }
                ]
            }
        ]
    })json";
    REQUIRE(sakura::utils::AtomicWrite(subPkgDir / "info.yml", subInfoYml));
    REQUIRE(sakura::utils::AtomicWrite(subPkgDir / "chart.json", subRpeJson));
    REQUIRE(sakura::utils::AtomicWrite(subPkgDir / "music.ogg", MakeDummyOggBytes()));

    // First batch run with OverwriteAlways
    const BatchConversionResult firstRun = ChartConverter::ImportExternalBatch(
        { batchSourceDir }, destChartsRoot, DuplicatePolicy::OverwriteAlways);
    REQUIRE(firstRun.importedCharts >= 2);
    REQUIRE(firstRun.convertedDifficulties >= 2);
    REQUIRE(firstRun.generatedCovers >= 1);
    REQUIRE(firstRun.skippedDuplicates == 0);

    // Verify cover.png exists in imported chart folder(s) with valid 8-byte PNG signature \x89PNG\r\n\x1a\n
    ChartLoader loader;
    const auto importedInfos = loader.ScanCharts(sakura::utils::PathToGenericUtf8(destChartsRoot));
    REQUIRE(static_cast<int>(importedInfos.size()) >= 2);

    int verifiedPngCovers = 0;
    for (const auto& info : importedInfos)
    {
        const fs::path chartDir  = sakura::utils::Utf8ToPath(info.folderPath);
        const fs::path coverPath = chartDir / sakura::utils::Utf8ToPath(info.coverFile.empty() ? "cover.png" : info.coverFile);
        if (fs::is_regular_file(coverPath))
        {
            REQUIRE(HasValidPngHeader(coverPath));
            ++verifiedPngCovers;
        }
        const fs::path defaultCoverPath = chartDir / "cover.png";
        if (fs::is_regular_file(defaultCoverPath))
        {
            REQUIRE(HasValidPngHeader(defaultCoverPath));
        }
    }
    REQUIRE(verifiedPngCovers >= 1);

    // Direct GenerateDefaultCoverPng verification
    const fs::path directCoverPath = env.dir / sakura::utils::Utf8ToPath("direct_default_cover.png");
    REQUIRE(ChartConverter::GenerateDefaultCoverPng(
        directCoverPath, "\xE6\x9C\x88\xE5\xA4\x9C\xE5\xA2\xA8\xE6\xA8\xB1", "Sakura Atelier"));
    REQUIRE(HasValidPngHeader(directCoverPath));

    // Second batch run with SkipExisting must skip already-imported charts and increment skippedDuplicates
    const BatchConversionResult secondRun = ChartConverter::ImportExternalBatch(
        { batchSourceDir }, destChartsRoot, DuplicatePolicy::SkipExisting);
    REQUIRE(secondRun.skippedDuplicates > firstRun.skippedDuplicates);
    REQUIRE(secondRun.skippedDuplicates >= firstRun.importedCharts);
    REQUIRE(secondRun.importedCharts == 0);
}
