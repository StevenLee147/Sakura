// tests/test_v360_mods_and_hud.cpp — v3.6.0 GameplayMods, Replay v3, SuddenDeath/AllPerfectTrial abort, HUD anchors & target pace tests

#include "test_framework.h"

#include "core/config.h"
#include "game/gameplay_mods.h"
#include "game/play_session.h"
#include "game/replay.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>
#include <type_traits>
#include <vector>

namespace fs = std::filesystem;

using namespace sakura::game;
using sakura::core::Config;
using sakura::tests::Matchers::WithinAbs;

namespace
{

ChartData MakeMirrorDualZoneChart()
{
    ChartData chart;
    chart.version = 3;
    chart.timingPoints.push_back({0, 140.0f, 4, 4});

    chart.keyboardNotes = {
        {500, 0, NoteType::Tap, 0, 1},
        {800, 1, NoteType::Hold, 400, 0},
        {1300, 2, NoteType::Tap, 0, 2},
        {1600, 3, NoteType::Hold, 300, 0},
        {2000, kThumbLaneIndex, NoteType::Tap, 0, 0}
    };

    MouseNote cPlain;
    cPlain.time = 600;
    cPlain.x = 0.20f;
    cPlain.y = 0.35f;
    cPlain.type = NoteType::Circle;
    cPlain.requireLane = -1;

    MouseNote cLane0;
    cLane0.time = 900;
    cLane0.x = 0.75f;
    cLane0.y = 0.65f;
    cLane0.type = NoteType::Circle;
    cLane0.requireLane = 0;

    MouseNote cLane2;
    cLane2.time = 1200;
    cLane2.x = 0.375f;
    cLane2.y = 0.25f;
    cLane2.type = NoteType::Circle;
    cLane2.requireLane = 2;

    MouseNote cThumb;
    cThumb.time = 1500;
    cThumb.x = 0.625f;
    cThumb.y = 0.50f;
    cThumb.type = NoteType::Circle;
    cThumb.requireLane = kThumbLaneIndex; // 4

    MouseNote cRmb;
    cRmb.time = 1750;
    cRmb.x = 0.125f;
    cRmb.y = 0.80f;
    cRmb.type = NoteType::Circle;
    cRmb.requireLane = kSynergyRightClick; // 5

    MouseNote slider;
    slider.time = 2200;
    slider.x = 0.25f;
    slider.y = 0.40f;
    slider.type = NoteType::Slider;
    slider.sliderDuration = 600;
    slider.requireLane = 1;
    slider.linkId = 3;
    slider.sliderPath = {
        {0.35f, 0.45f},
        {0.55f, 0.60f},
        {0.85f, 0.30f}
    };

    chart.mouseNotes = {cPlain, cLane0, cLane2, cThumb, cRmb, slider};
    return chart;
}

ChartData MakeModdedReplayChart()
{
    ChartData chart;
    chart.version = 3;
    chart.timingPoints.push_back({0, 120.0f, 4, 4});
    chart.keyboardNotes = {
        {1000, 0, NoteType::Tap, 0, 0},
        {1400, 1, NoteType::Tap, 0, 0},
        {1600, 2, NoteType::Hold, 400, 0},
        {2200, 3, NoteType::Tap, 0, 0},
        {2500, kThumbLaneIndex, NoteType::Tap, 0, 0}
    };

    MouseNote circle;
    circle.time = 1150;
    circle.x = 0.35f;
    circle.y = 0.45f;
    circle.type = NoteType::Circle;
    circle.requireLane = 0;

    MouseNote slider;
    slider.time = 2700;
    slider.x = 0.55f;
    slider.y = 0.50f;
    slider.type = NoteType::Slider;
    slider.sliderDuration = 400;
    slider.sliderPath = {
        {0.65f, 0.55f},
        {0.75f, 0.60f}
    };

    chart.mouseNotes = {circle, slider};
    return chart;
}

} // namespace

TEST_CASE("Mirror involution and dual-zone completeness across 4K, thumb bar, circles, sliders and requireLane", "[mods][mirror][v360]")
{
    // Verify ModFlags bitmask helpers & constants
    REQUIRE(ModBit(ModFlags::None) == 0u);
    REQUIRE(ModBit(ModFlags::Mirror) == (1u << 0));
    REQUIRE(ModBit(ModFlags::Random) == (1u << 1));
    REQUIRE(ModBit(ModFlags::Hidden) == (1u << 2));
    REQUIRE(ModBit(ModFlags::FadeIn) == (1u << 3));
    REQUIRE(ModBit(ModFlags::SuddenDeath) == (1u << 4));
    REQUIRE(ModBit(ModFlags::AllPerfectTrial) == (1u << 5));
    REQUIRE(ModBit(ModFlags::AllKnownMask) == ((1u << 6) - 1u));

    const ModFlags combined = ModFlags::Mirror | ModFlags::Hidden;
    REQUIRE((combined & ModFlags::Mirror) == ModFlags::Mirror);
    REQUIRE(HasMod(ModBit(combined), ModFlags::Mirror));
    REQUIRE(HasMod(ModBit(combined), ModFlags::Hidden));
    REQUIRE(!HasMod(ModBit(combined), ModFlags::Random));

    const ChartData original = MakeMirrorDualZoneChart();
    ChartData mirrored = original;
    ApplyModsToChart(mirrored, ModBit(ModFlags::Mirror), 0u);

    // 4K lanes 0..3 -> 3 - lane; thumb bar lane == 4 untouched
    REQUIRE(mirrored.keyboardNotes.size() == original.keyboardNotes.size());
    REQUIRE(mirrored.keyboardNotes[0].lane == 3);
    REQUIRE(mirrored.keyboardNotes[1].lane == 2);
    REQUIRE(mirrored.keyboardNotes[2].lane == 1);
    REQUIRE(mirrored.keyboardNotes[3].lane == 0);
    REQUIRE(mirrored.keyboardNotes[4].lane == kThumbLaneIndex);

    for (std::size_t i = 0; i < original.keyboardNotes.size(); ++i)
    {
        REQUIRE(mirrored.keyboardNotes[i].time == original.keyboardNotes[i].time);
        REQUIRE(mirrored.keyboardNotes[i].duration == original.keyboardNotes[i].duration);
        REQUIRE(mirrored.keyboardNotes[i].type == original.keyboardNotes[i].type);
        REQUIRE(mirrored.keyboardNotes[i].linkId == original.keyboardNotes[i].linkId);
    }

    // MouseNote x & sliderPath points -> 1.0f - x; y untouched; requireLane 0..3 -> 3 - requireLane; 4 & 5 untouched
    REQUIRE(mirrored.mouseNotes.size() == original.mouseNotes.size());
    REQUIRE_THAT(mirrored.mouseNotes[0].x, WithinAbs(0.80, 1e-6));
    REQUIRE_THAT(mirrored.mouseNotes[0].y, WithinAbs(0.35, 1e-6));
    REQUIRE(mirrored.mouseNotes[0].requireLane == -1);

    REQUIRE_THAT(mirrored.mouseNotes[1].x, WithinAbs(0.25, 1e-6));
    REQUIRE_THAT(mirrored.mouseNotes[1].y, WithinAbs(0.65, 1e-6));
    REQUIRE(mirrored.mouseNotes[1].requireLane == 3);

    REQUIRE_THAT(mirrored.mouseNotes[2].x, WithinAbs(0.625, 1e-6));
    REQUIRE_THAT(mirrored.mouseNotes[2].y, WithinAbs(0.25, 1e-6));
    REQUIRE(mirrored.mouseNotes[2].requireLane == 1);

    REQUIRE_THAT(mirrored.mouseNotes[3].x, WithinAbs(0.375, 1e-6));
    REQUIRE_THAT(mirrored.mouseNotes[3].y, WithinAbs(0.50, 1e-6));
    REQUIRE(mirrored.mouseNotes[3].requireLane == kThumbLaneIndex);

    REQUIRE_THAT(mirrored.mouseNotes[4].x, WithinAbs(0.875, 1e-6));
    REQUIRE_THAT(mirrored.mouseNotes[4].y, WithinAbs(0.80, 1e-6));
    REQUIRE(mirrored.mouseNotes[4].requireLane == kSynergyRightClick);

    const auto& mirroredSlider = mirrored.mouseNotes[5];
    REQUIRE_THAT(mirroredSlider.x, WithinAbs(0.75, 1e-6));
    REQUIRE_THAT(mirroredSlider.y, WithinAbs(0.40, 1e-6));
    REQUIRE(mirroredSlider.requireLane == 2);
    REQUIRE(mirroredSlider.sliderPath.size() == 3u);
    REQUIRE_THAT(mirroredSlider.sliderPath[0].first, WithinAbs(0.65, 1e-6));
    REQUIRE_THAT(mirroredSlider.sliderPath[0].second, WithinAbs(0.45, 1e-6));
    REQUIRE_THAT(mirroredSlider.sliderPath[1].first, WithinAbs(0.45, 1e-6));
    REQUIRE_THAT(mirroredSlider.sliderPath[1].second, WithinAbs(0.60, 1e-6));
    REQUIRE_THAT(mirroredSlider.sliderPath[2].first, WithinAbs(0.15, 1e-6));
    REQUIRE_THAT(mirroredSlider.sliderPath[2].second, WithinAbs(0.30, 1e-6));

    // Involution: applying Mirror twice restores exact original chart
    ChartData restored = mirrored;
    ApplyModsToChart(restored, ModBit(ModFlags::Mirror), 0u);

    for (std::size_t i = 0; i < original.keyboardNotes.size(); ++i)
    {
        REQUIRE(restored.keyboardNotes[i].time == original.keyboardNotes[i].time);
        REQUIRE(restored.keyboardNotes[i].lane == original.keyboardNotes[i].lane);
        REQUIRE(restored.keyboardNotes[i].type == original.keyboardNotes[i].type);
        REQUIRE(restored.keyboardNotes[i].duration == original.keyboardNotes[i].duration);
        REQUIRE(restored.keyboardNotes[i].linkId == original.keyboardNotes[i].linkId);
    }

    for (std::size_t i = 0; i < original.mouseNotes.size(); ++i)
    {
        REQUIRE(restored.mouseNotes[i].time == original.mouseNotes[i].time);
        REQUIRE_THAT(restored.mouseNotes[i].x, WithinAbs(original.mouseNotes[i].x, 1e-6));
        REQUIRE_THAT(restored.mouseNotes[i].y, WithinAbs(original.mouseNotes[i].y, 1e-6));
        REQUIRE(restored.mouseNotes[i].type == original.mouseNotes[i].type);
        REQUIRE(restored.mouseNotes[i].sliderDuration == original.mouseNotes[i].sliderDuration);
        REQUIRE(restored.mouseNotes[i].requireLane == original.mouseNotes[i].requireLane);
        REQUIRE(restored.mouseNotes[i].linkId == original.mouseNotes[i].linkId);
        REQUIRE(restored.mouseNotes[i].sliderPath.size() == original.mouseNotes[i].sliderPath.size());
        for (std::size_t p = 0; p < original.mouseNotes[i].sliderPath.size(); ++p)
        {
            REQUIRE_THAT(restored.mouseNotes[i].sliderPath[p].first,
                         WithinAbs(original.mouseNotes[i].sliderPath[p].first, 1e-6));
            REQUIRE_THAT(restored.mouseNotes[i].sliderPath[p].second,
                         WithinAbs(original.mouseNotes[i].sliderPath[p].second, 1e-6));
        }
    }
}

TEST_CASE("Random deterministic non-identity bijection across 32 seeds and Replay v3 round-trip with v1/v2 compatibility", "[mods][random][replay][v360]")
{
    // Seed helpers & SanitizeModFlags
    REQUIRE(EnsureNonZeroModSeed(0u, 0u) != 0u);
    REQUIRE(EnsureNonZeroModSeed(0u, 98765u) != 0u);
    REQUIRE(EnsureNonZeroModSeed(0xCAFEBABEu, 42u) == 0xCAFEBABEu);

    const std::uint32_t rawWithUnknown = 0xFF00AA00u | ModBit(ModFlags::Random) | ModBit(ModFlags::Hidden);
    const std::uint32_t normalSanitized = SanitizeModFlags(rawWithUnknown, false);
    REQUIRE((normalSanitized & ~ModBit(ModFlags::AllKnownMask)) == 0u);
    REQUIRE(HasMod(normalSanitized, ModFlags::Hidden));

    const std::uint32_t seasonSanitized = SanitizeModFlags(rawWithUnknown, true);
    REQUIRE((seasonSanitized & ~ModBit(ModFlags::AllKnownMask)) == 0u);
    REQUIRE(!HasMod(seasonSanitized, ModFlags::Random));
    REQUIRE(HasMod(seasonSanitized, ModFlags::Hidden));

    // 1. Across 32 seeds, BuildRandomLanePermutation(seed) is always a bijection of {0,1,2,3} and never identity
    static constexpr std::array<std::uint32_t, 32> kTestSeeds = {
        1u, 2u, 3u, 4u, 5u, 6u, 7u, 8u,
        9u, 10u, 11u, 12u, 13u, 14u, 15u, 16u,
        17u, 18u, 19u, 20u, 21u, 22u, 23u, 24u,
        42u, 255u, 1337u, 65535u, 0x12345678u, 0xDEADBEEFu, 0xCAFEBABEu, 0xFFFFFFFFu
    };
    static constexpr std::array<int, 4> kIdentity = {0, 1, 2, 3};

    for (const std::uint32_t seed : kTestSeeds)
    {
        const std::array<int, 4> perm = BuildRandomLanePermutation(seed);
        const std::array<int, 4> permRepeat = BuildRandomLanePermutation(seed);
        REQUIRE(perm == permRepeat);
        REQUIRE(perm != kIdentity);

        std::array<int, 4> sortedPerm = perm;
        std::sort(sortedPerm.begin(), sortedPerm.end());
        REQUIRE(sortedPerm == kIdentity);
    }

    // Also verify seed == 0u produces a valid non-identity bijection without crashing
    {
        const std::array<int, 4> zeroPerm = BuildRandomLanePermutation(0u);
        REQUIRE(zeroPerm != kIdentity);
        std::array<int, 4> sortedZero = zeroPerm;
        std::sort(sortedZero.begin(), sortedZero.end());
        REQUIRE(sortedZero == kIdentity);
    }

    // 2. Verify lane == 4 (thumb bar) and requireLane == 4 / 5 remain untouched under Random
    constexpr std::uint32_t kModSeed = 0xCAFEBABEu;
    constexpr std::uint32_t kRandomHiddenFlags = ModBit(ModFlags::Random) | ModBit(ModFlags::Hidden);
    const std::array<int, 4> expectedPerm = BuildRandomLanePermutation(kModSeed);

    {
        ChartData dualZone = MakeMirrorDualZoneChart();
        ApplyModsToChart(dualZone, ModBit(ModFlags::Random), kModSeed);
        REQUIRE(dualZone.keyboardNotes[0].lane == expectedPerm[0]);
        REQUIRE(dualZone.keyboardNotes[1].lane == expectedPerm[1]);
        REQUIRE(dualZone.keyboardNotes[2].lane == expectedPerm[2]);
        REQUIRE(dualZone.keyboardNotes[3].lane == expectedPerm[3]);
        REQUIRE(dualZone.keyboardNotes[4].lane == kThumbLaneIndex);
        REQUIRE(dualZone.mouseNotes[0].requireLane == -1);
        REQUIRE(dualZone.mouseNotes[1].requireLane == expectedPerm[0]);
        REQUIRE(dualZone.mouseNotes[2].requireLane == expectedPerm[2]);
        REQUIRE(dualZone.mouseNotes[3].requireLane == kThumbLaneIndex);
        REQUIRE(dualZone.mouseNotes[4].requireLane == kSynergyRightClick);
        REQUIRE(dualZone.mouseNotes[5].requireLane == expectedPerm[1]);
        REQUIRE_THAT(dualZone.mouseNotes[5].x, WithinAbs(0.25, 1e-6));
    }

    // 3. Play modded chart in PlaySession & round-trip through .skr Replay v3
    std::error_code ec;
    const fs::path qaDir = fs::current_path() / "build" / "qa" / "test_v360_mods_and_hud";
    fs::remove_all(qaDir, ec);
    fs::create_directories(qaDir, ec);

    const ChartData baseChart = MakeModdedReplayChart();
    const std::string baseHash = Replay::Hash(baseChart);

    ChartData originalPlayChart = baseChart;
    ApplyModsToChart(originalPlayChart, kRandomHiddenFlags, kModSeed);

    PlaySession originalSession;
    originalSession.SetMods(kRandomHiddenFlags, kModSeed);
    originalSession.Initialize(originalPlayChart, false);

    const int lane0 = originalPlayChart.keyboardNotes[0].lane;
    const int req0  = originalPlayChart.mouseNotes[0].requireLane;
    const int lane1 = originalPlayChart.keyboardNotes[1].lane;
    const int lane2 = originalPlayChart.keyboardNotes[2].lane;
    const int lane3 = originalPlayChart.keyboardNotes[3].lane;
    REQUIRE(originalPlayChart.keyboardNotes[4].lane == kThumbLaneIndex);
    REQUIRE(req0 == lane0);

    const std::vector<SessionInput> scriptedInputs = {
        {1000, InputKind::LaneDown, lane0},
        {1020, InputKind::LaneUp, lane0},
        {1145, InputKind::LaneDown, req0},
        {1150, InputKind::MouseDown, 0, 0.35f, 0.45f},
        {1170, InputKind::MouseUp, 0, 0.35f, 0.45f},
        {1175, InputKind::LaneUp, req0},
        {1432, InputKind::LaneDown, lane1}, // +32ms -> Great
        {1460, InputKind::LaneUp, lane1},
        {1600, InputKind::LaneDown, lane2},
        {1800, InputKind::Tick},
        {2010, InputKind::Tick},
        {2030, InputKind::LaneUp, lane2},
        {2205, InputKind::LaneDown, lane3},
        {2230, InputKind::LaneUp, lane3},
        {2500, InputKind::LaneDown, kThumbLaneIndex},
        {2530, InputKind::LaneUp, kThumbLaneIndex},
        {2700, InputKind::MouseDown, 0, 0.55f, 0.50f},
        {2900, InputKind::Pointer, 0, 0.65f, 0.55f},
        {2900, InputKind::Tick},
        {3100, InputKind::Pointer, 0, 0.75f, 0.60f},
        {3100, InputKind::Tick},
        {3130, InputKind::MouseUp, 0, 0.75f, 0.60f},
        {3300, InputKind::Tick}
    };

    for (const auto& input : scriptedInputs)
    {
        originalSession.Submit(input);
    }
    originalSession.Finish();

    REQUIRE(originalSession.Complete());
    REQUIRE(originalSession.Score().GetMissCount() == 0);
    REQUIRE(originalSession.Score().GetGreatCount() == 1);
    REQUIRE(originalSession.Score().GetPerfectCount() == 9);
    REQUIRE(originalSession.Score().GetScore() > 900000);

    const fs::path v3Path = qaDir / "modded_random_hidden_v3.skr";
    Replay v3Replay;
    v3Replay.chartId = "v360_mod_fixture";
    v3Replay.chartHash = baseHash;
    v3Replay.difficulty = 2;
    v3Replay.rate = 1.0f;
    v3Replay.modFlags = kRandomHiddenFlags;
    v3Replay.modSeed = kModSeed;
    v3Replay.inputs = originalSession.Recording();
    REQUIRE(v3Replay.Save(v3Path.string()));

    // Inspect raw JSON to confirm version == 3 and serialized mod fields
    {
        std::ifstream v3File(v3Path);
        REQUIRE(v3File.good());
        const auto v3Json = nlohmann::json::parse(v3File);
        REQUIRE(v3Json.at("format").get<std::string>() == "sakura-replay");
        REQUIRE(v3Json.at("version").get<int>() == 3);
        REQUIRE(v3Json.at("mod_flags").get<std::uint32_t>() == kRandomHiddenFlags);
        REQUIRE(v3Json.at("mod_seed").get<std::uint32_t>() == kModSeed);
    }

    const auto loadedV3 = Replay::Load(v3Path.string());
    REQUIRE(loadedV3.has_value());
    REQUIRE(loadedV3->chartHash == Replay::Hash(baseChart));
    REQUIRE(loadedV3->modFlags == kRandomHiddenFlags);
    REQUIRE(loadedV3->modSeed == kModSeed);

    ChartData replayPlayChart = baseChart;
    ApplyModsToChart(replayPlayChart, loadedV3->modFlags, loadedV3->modSeed);

    PlaySession replaySession;
    replaySession.SetMods(loadedV3->modFlags, loadedV3->modSeed);
    replaySession.Initialize(replayPlayChart, false);
    for (const auto& input : loadedV3->inputs)
    {
        replaySession.Submit(input);
    }
    replaySession.Finish();

    REQUIRE(replaySession.Score().GetScore() == originalSession.Score().GetScore());
    REQUIRE(replaySession.Score().GetPerfectCount() == originalSession.Score().GetPerfectCount());
    REQUIRE(replaySession.Score().GetGreatCount() == originalSession.Score().GetGreatCount());
    REQUIRE(replaySession.Score().GetGoodCount() == originalSession.Score().GetGoodCount());
    REQUIRE(replaySession.Score().GetBadCount() == originalSession.Score().GetBadCount());
    REQUIRE(replaySession.Score().GetMissCount() == originalSession.Score().GetMissCount());
    REQUIRE(replaySession.Score().GetMaxCombo() == originalSession.Score().GetMaxCombo());
    REQUIRE(replaySession.Score().GetHitErrors() == originalSession.Score().GetHitErrors());

    // 4. Legacy v1 & v2 compatibility when modFlags == 0 && modSeed == 0
    const fs::path legacyV1SavedPath = qaDir / "legacy_saved_v1.skr";
    Replay unmoddedV1;
    unmoddedV1.chartId = "legacy_v1";
    unmoddedV1.chartHash = baseHash;
    unmoddedV1.modFlags = 0u;
    unmoddedV1.modSeed = 0u;
    unmoddedV1.inputs = {
        {1000, InputKind::LaneDown, 0, 0.5f, 0.5f},
        {1020, InputKind::LaneUp, 0, 0.5f, 0.5f}
    };
    REQUIRE(unmoddedV1.Save(legacyV1SavedPath.string()));
    {
        std::ifstream f(legacyV1SavedPath);
        const auto j = nlohmann::json::parse(f);
        REQUIRE(j.at("version").get<int>() == 1);
    }
    const auto loadedSavedV1 = Replay::Load(legacyV1SavedPath.string());
    REQUIRE(loadedSavedV1.has_value());
    REQUIRE(loadedSavedV1->modFlags == 0u);
    REQUIRE(loadedSavedV1->modSeed == 0u);

    const fs::path legacyV2SavedPath = qaDir / "legacy_saved_v2.skr";
    Replay unmoddedV2 = unmoddedV1;
    unmoddedV2.inputs.push_back({1200, InputKind::LaneDown, kThumbLaneIndex, 0.5f, 0.5f});
    REQUIRE(unmoddedV2.Save(legacyV2SavedPath.string()));
    {
        std::ifstream f(legacyV2SavedPath);
        const auto j = nlohmann::json::parse(f);
        REQUIRE(j.at("version").get<int>() == 2);
    }
    const auto loadedSavedV2 = Replay::Load(legacyV2SavedPath.string());
    REQUIRE(loadedSavedV2.has_value());
    REQUIRE(loadedSavedV2->modFlags == 0u);
    REQUIRE(loadedSavedV2->modSeed == 0u);

    // Raw v1 & v2 JSON files without mod_flags / mod_seed keys load cleanly with modFlags == 0
    for (const int legacyVer : {1, 2})
    {
        const fs::path rawPath = qaDir / ("raw_v" + std::to_string(legacyVer) + ".skr");
        nlohmann::json rawJson = {
            {"format", "sakura-replay"},
            {"version", legacyVer},
            {"chart_id", "raw_legacy"},
            {"chart_hash", baseHash},
            {"difficulty", 1},
            {"rate", 1.0f},
            {"start_ms", 0},
            {"pointer_scale_x", 1.0f},
            {"pointer_scale_y", 1.0f},
            {"inputs", nlohmann::json::array({{500, 1, 0, 0.5f, 0.5f}, {530, 2, 0, 0.5f, 0.5f}})}
        };
        {
            std::ofstream out(rawPath, std::ios::binary);
            out << rawJson.dump();
        }
        const auto parsedLegacy = Replay::Load(rawPath.string());
        REQUIRE(parsedLegacy.has_value());
        REQUIRE(parsedLegacy->modFlags == 0u);
        REQUIRE(parsedLegacy->modSeed == 0u);
    }

    fs::remove_all(qaDir, ec);
}

TEST_CASE("Hidden and FadeIn alpha curves plus SuddenDeath and AllPerfectTrial instant session abort", "[mods][alpha][abort][v360]")
{
    // 1. ComputeModNoteAlpha curves, monotonicity & Hidden | FadeIn narrow window
    constexpr std::uint32_t kNone = ModBit(ModFlags::None);
    constexpr std::uint32_t kHd   = ModBit(ModFlags::Hidden);
    constexpr std::uint32_t kFi   = ModBit(ModFlags::FadeIn);
    constexpr std::uint32_t kHdFi = kHd | kFi;

    for (int step = 0; step <= 100; ++step)
    {
        const float p = static_cast<float>(step) / 100.0f;
        REQUIRE_THAT(ComputeModNoteAlpha(kNone, p), WithinAbs(1.0, 1e-6));
    }

    // Hidden: 1.0 up to 0.42, smoothstep fade down to 0.0 at >= 0.70, monotonically non-increasing
    REQUIRE_THAT(ComputeModNoteAlpha(kHd, 0.00f), WithinAbs(1.0, 1e-5));
    REQUIRE_THAT(ComputeModNoteAlpha(kHd, 0.42f), WithinAbs(1.0, 1e-5));
    REQUIRE_THAT(ComputeModNoteAlpha(kHd, 0.56f), WithinAbs(0.5, 0.05));
    REQUIRE_THAT(ComputeModNoteAlpha(kHd, 0.70f), WithinAbs(0.0, 1e-5));
    REQUIRE_THAT(ComputeModNoteAlpha(kHd, 1.00f), WithinAbs(0.0, 1e-5));

    float prevHd = ComputeModNoteAlpha(kHd, 0.0f);
    for (int step = 1; step <= 100; ++step)
    {
        const float p = static_cast<float>(step) / 100.0f;
        const float cur = ComputeModNoteAlpha(kHd, p);
        REQUIRE(cur >= 0.0f);
        REQUIRE(cur <= 1.0f);
        REQUIRE(cur <= prevHd + 1e-5f);
        prevHd = cur;
    }

    // FadeIn: 0.0 up to 0.25, smoothstep fade up to 1.0 at >= 0.52, monotonically non-decreasing
    REQUIRE_THAT(ComputeModNoteAlpha(kFi, 0.00f), WithinAbs(0.0, 1e-5));
    REQUIRE_THAT(ComputeModNoteAlpha(kFi, 0.25f), WithinAbs(0.0, 1e-5));
    REQUIRE_THAT(ComputeModNoteAlpha(kFi, 0.385f), WithinAbs(0.5, 0.05));
    REQUIRE_THAT(ComputeModNoteAlpha(kFi, 0.52f), WithinAbs(1.0, 1e-5));
    REQUIRE_THAT(ComputeModNoteAlpha(kFi, 1.00f), WithinAbs(1.0, 1e-5));

    float prevFi = ComputeModNoteAlpha(kFi, 0.0f);
    for (int step = 1; step <= 100; ++step)
    {
        const float p = static_cast<float>(step) / 100.0f;
        const float cur = ComputeModNoteAlpha(kFi, p);
        REQUIRE(cur >= 0.0f);
        REQUIRE(cur <= 1.0f);
        REQUIRE(cur >= prevFi - 1e-5f);
        prevFi = cur;
    }

    // Hidden | FadeIn narrow mid-stage reading window: min(alphaHidden, alphaFadeIn)
    REQUIRE_THAT(ComputeModNoteAlpha(kHdFi, 0.00f), WithinAbs(0.0, 1e-5));
    REQUIRE_THAT(ComputeModNoteAlpha(kHdFi, 0.25f), WithinAbs(0.0, 1e-5));
    REQUIRE(ComputeModNoteAlpha(kHdFi, 0.47f) > 0.5f);
    REQUIRE_THAT(ComputeModNoteAlpha(kHdFi, 0.70f), WithinAbs(0.0, 1e-5));
    REQUIRE_THAT(ComputeModNoteAlpha(kHdFi, 1.00f), WithinAbs(0.0, 1e-5));

    for (int step = 0; step <= 100; ++step)
    {
        const float p = static_cast<float>(step) / 100.0f;
        const float expectedMin = std::min(ComputeModNoteAlpha(kHd, p), ComputeModNoteAlpha(kFi, p));
        REQUIRE_THAT(ComputeModNoteAlpha(kHdFi, p), WithinAbs(expectedMin, 1e-5));
    }

    auto makeFourTapChart = []()
    {
        ChartData c;
        c.timingPoints.push_back({0, 120.0f, 4, 4});
        c.keyboardNotes = {
            {1000, 0, NoteType::Tap, 0},
            {1500, 1, NoteType::Tap, 0},
            {2000, 2, NoteType::Tap, 0},
            {2500, 3, NoteType::Tap, 0}
        };
        return c;
    };

    // 2. SuddenDeath continues on Great / Good and aborts immediately on Bad
    {
        ChartData sdChart = makeFourTapChart();
        PlaySession sdSession;
        SessionAbortReason observedReason = SessionAbortReason::None;
        JudgeResult observedTrigger = JudgeResult::None;
        sdSession.SetOnAbort([&](SessionAbortReason reason, const JudgmentEvent& ev)
        {
            observedReason = reason;
            observedTrigger = ev.result;
        });
        sdSession.SetMods(ModBit(ModFlags::SuddenDeath), 0u);
        sdSession.Initialize(sdChart, false);

        REQUIRE(!sdSession.IsAborted());
        REQUIRE(sdSession.AbortReason() == SessionAbortReason::None);

        // Note 0 at 1000 hit at 1035 (+35ms -> Great)
        sdSession.Submit({1035, InputKind::LaneDown, 0});
        sdSession.Submit({1050, InputKind::LaneUp, 0});
        REQUIRE(sdSession.Score().GetGreatCount() == 1);
        REQUIRE(!sdSession.IsAborted());
        REQUIRE(sdSession.AbortReason() == SessionAbortReason::None);

        // Note 1 at 1500 hit at 1565 (+65ms -> Good)
        sdSession.Submit({1565, InputKind::LaneDown, 1});
        sdSession.Submit({1580, InputKind::LaneUp, 1});
        REQUIRE(sdSession.Score().GetGoodCount() == 1);
        REQUIRE(!sdSession.IsAborted());
        REQUIRE(sdSession.AbortReason() == SessionAbortReason::None);

        // Note 2 at 2000 hit at 2100 (+100ms -> Bad) -> instant SuddenDeath abort
        sdSession.Submit({2100, InputKind::LaneDown, 2});
        REQUIRE(sdSession.Score().GetBadCount() == 1);
        REQUIRE(sdSession.IsAborted());
        REQUIRE(sdSession.AbortReason() == SessionAbortReason::SuddenDeath);
        REQUIRE(observedReason == SessionAbortReason::SuddenDeath);
        REQUIRE(observedTrigger == JudgeResult::Bad);

        // Subsequent inputs after abort are ignored
        sdSession.Submit({2500, InputKind::LaneDown, 3});
        REQUIRE(sdSession.Score().GetJudgedCount() == 3);
    }

    // 3. SuddenDeath also aborts immediately on Miss
    {
        ChartData sdMissChart = makeFourTapChart();
        PlaySession sdMissSession;
        sdMissSession.SetMods(ModBit(ModFlags::SuddenDeath), 0u);
        sdMissSession.Initialize(sdMissChart, false);

        sdMissSession.Submit({1000, InputKind::LaneDown, 0}); // Perfect
        sdMissSession.Submit({1020, InputKind::LaneUp, 0});
        REQUIRE(!sdMissSession.IsAborted());

        // Advance past note 1 (1500 + 150ms miss window)
        sdMissSession.Submit({1700, InputKind::Tick});
        REQUIRE(sdMissSession.Score().GetMissCount() >= 1);
        REQUIRE(sdMissSession.IsAborted());
        REQUIRE(sdMissSession.AbortReason() == SessionAbortReason::SuddenDeath);
    }

    // 4. AllPerfectTrial aborts immediately on the very first Great
    {
        ChartData apChart = makeFourTapChart();
        PlaySession apSession;
        apSession.SetMods(ModBit(ModFlags::AllPerfectTrial), 0u);
        apSession.Initialize(apChart, false);

        // Note 0 Perfect -> continues
        apSession.Submit({1000, InputKind::LaneDown, 0});
        apSession.Submit({1020, InputKind::LaneUp, 0});
        REQUIRE(apSession.Score().GetPerfectCount() == 1);
        REQUIRE(!apSession.IsAborted());
        REQUIRE(apSession.AbortReason() == SessionAbortReason::None);

        // Note 1 Great (+35ms) -> instant AllPerfectTrial abort
        apSession.Submit({1535, InputKind::LaneDown, 1});
        REQUIRE(apSession.Score().GetGreatCount() == 1);
        REQUIRE(apSession.IsAborted());
        REQUIRE(apSession.AbortReason() == SessionAbortReason::AllPerfectTrial);
    }
}

TEST_CASE("Leaderboard mod eligibility, HUD anchor presets, target pace math and Config v3.6 defaults", "[mods][hud][pace][config][v360]")
{
    // 1. FormatModBadge & EvaluateModEligibility
    REQUIRE(FormatModBadge(0u, "+").empty());
    const std::string mrHdBadge = FormatModBadge(ModBit(ModFlags::Mirror) | ModBit(ModFlags::Hidden), "+");
    REQUIRE(mrHdBadge.find("MR") != std::string::npos);
    REQUIRE(mrHdBadge.find("HD") != std::string::npos);

    const std::array<std::uint32_t, 7> kFullRankedMods = {
        ModBit(ModFlags::None),
        ModBit(ModFlags::Mirror),
        ModBit(ModFlags::Hidden),
        ModBit(ModFlags::FadeIn),
        ModBit(ModFlags::SuddenDeath),
        ModBit(ModFlags::AllPerfectTrial),
        ModBit(ModFlags::Mirror) | ModBit(ModFlags::Hidden) | ModBit(ModFlags::FadeIn) | ModBit(ModFlags::AllPerfectTrial)
    };

    for (const std::uint32_t flags : kFullRankedMods)
    {
        const auto elig = EvaluateModEligibility(flags, 1.0f, false, false);
        REQUIRE(elig.rankedEligible);
        REQUIRE(elig.seasonEligible);
        REQUIRE(!elig.hasRandomBadge);
    }

    // Random -> rankedEligible && !seasonEligible && hasRandomBadge
    {
        const auto rdElig = EvaluateModEligibility(
            ModBit(ModFlags::Random) | ModBit(ModFlags::Hidden), 1.0f, false, false);
        REQUIRE(rdElig.rankedEligible);
        REQUIRE(!rdElig.seasonEligible);
        REQUIRE(rdElig.hasRandomBadge);
        REQUIRE(rdElig.modBadge == "RD+HD");
    }

    // failedByMod -> !rankedEligible
    {
        const auto failedSd = EvaluateModEligibility(ModBit(ModFlags::SuddenDeath), 1.0f, false, true);
        REQUIRE(!failedSd.rankedEligible);
        REQUIRE(!failedSd.seasonEligible);

        const auto failedAp = EvaluateModEligibility(ModBit(ModFlags::AllPerfectTrial), 1.0f, false, true);
        REQUIRE(!failedAp.rankedEligible);
        REQUIRE(!failedAp.seasonEligible);
    }

    // Assisted or non-1.0x rate -> !rankedEligible
    {
        const auto assistedElig = EvaluateModEligibility(ModBit(ModFlags::Mirror), 1.0f, true, false);
        REQUIRE(!assistedElig.rankedEligible);
        const auto slowRateElig = EvaluateModEligibility(ModBit(ModFlags::Hidden), 0.75f, false, false);
        REQUIRE(!slowRateElig.rankedEligible);
    }

    // 2. HudAnchorPreset key round-trip & strict [0.0f, 1.0f] normalized bounds
    struct PresetExpectation
    {
        HudAnchorPreset preset;
        std::string_view key;
        double expectedComboX;
        double expectedComboY;
        double expectedJudgeX;
        double expectedJudgeY;
        double expectedScale;
        double expectedAlpha;
        bool expectedPopBounce;
    };

    static constexpr std::array<PresetExpectation, 4> kPresets = {{
        {HudAnchorPreset::CenterStage, "center_stage", 0.425, 0.42, 0.425, 0.50, 1.00, 0.95, true},
        {HudAnchorPreset::AboveKeyboard, "above_keyboard", 0.225, 0.53, 0.225, 0.61, 0.95, 0.92, true},
        {HudAnchorPreset::MouseCenter, "mouse_center", 0.700, 0.46, 0.700, 0.53, 0.90, 0.62, true},
        {HudAnchorPreset::Minimal, "minimal", 0.425, 0.085, 0.425, 0.135, 0.72, 0.85, false}
    }};

    for (const auto& item : kPresets)
    {
        REQUIRE(std::string_view(HudAnchorPresetToKey(item.preset)) == item.key);
        REQUIRE(ParseHudAnchorPreset(item.key) == item.preset);

        const HudAnchorLayout layout = ComputeHudAnchorLayout(item.preset);
        REQUIRE(layout.comboX >= 0.0f);
        REQUIRE(layout.comboX <= 1.0f);
        REQUIRE(layout.comboY >= 0.0f);
        REQUIRE(layout.comboY <= 1.0f);
        REQUIRE(layout.judgeX >= 0.0f);
        REQUIRE(layout.judgeX <= 1.0f);
        REQUIRE(layout.judgeY >= 0.0f);
        REQUIRE(layout.judgeY <= 1.0f);
        REQUIRE(layout.fontScale >= 0.0f);
        REQUIRE(layout.fontScale <= 1.0f);
        REQUIRE(layout.alpha >= 0.0f);
        REQUIRE(layout.alpha <= 1.0f);
        REQUIRE(layout.allowPopBounce == item.expectedPopBounce);

        REQUIRE_THAT(layout.comboX, WithinAbs(item.expectedComboX, 1e-4));
        REQUIRE_THAT(layout.comboY, WithinAbs(item.expectedComboY, 1e-4));
        REQUIRE_THAT(layout.judgeX, WithinAbs(item.expectedJudgeX, 1e-4));
        REQUIRE_THAT(layout.judgeY, WithinAbs(item.expectedJudgeY, 1e-4));
        REQUIRE_THAT(layout.fontScale, WithinAbs(item.expectedScale, 1e-4));
        REQUIRE_THAT(layout.alpha, WithinAbs(item.expectedAlpha, 1e-4));
    }
    REQUIRE(ParseHudAnchorPreset("nonexistent_anchor") == HudAnchorPreset::CenterStage);

    // 3. PaceTargetMode & ComputeTargetPaceDelta for Off, S (95%), SS (99%), PB, and missing-PB -> S fallback
    REQUIRE(std::string_view(PaceTargetModeToKey(PaceTargetMode::Off)) == "off");
    REQUIRE(std::string_view(PaceTargetModeToKey(PaceTargetMode::S)) == "s");
    REQUIRE(std::string_view(PaceTargetModeToKey(PaceTargetMode::SS)) == "ss");
    REQUIRE(std::string_view(PaceTargetModeToKey(PaceTargetMode::PB)) == "pb");
    REQUIRE(ParsePaceTargetMode("off") == PaceTargetMode::Off);
    REQUIRE(ParsePaceTargetMode("s") == PaceTargetMode::S);
    REQUIRE(ParsePaceTargetMode("ss") == PaceTargetMode::SS);
    REQUIRE(ParsePaceTargetMode("pb") == PaceTargetMode::PB);
    REQUIRE(ParsePaceTargetMode("invalid_pace") == PaceTargetMode::Off);

    {
        const PaceDeltaResult paceOff = ComputeTargetPaceDelta(PaceTargetMode::Off, 97.0f, 500000, 50, 100, false, 0.0f, 0);
        REQUIRE(!paceOff.visible);
        REQUIRE(paceOff.effectiveMode == PaceTargetMode::Off);
        REQUIRE(!paceOff.degradedFromMissingPb);
    }

    // S target (95.0%)
    {
        const PaceDeltaResult sAhead = ComputeTargetPaceDelta(PaceTargetMode::S, 96.25f, 480000, 50, 100, false, 0.0f, 0);
        REQUIRE(sAhead.visible);
        REQUIRE(sAhead.effectiveMode == PaceTargetMode::S);
        REQUIRE(!sAhead.degradedFromMissingPb);
        REQUIRE_THAT(sAhead.deltaAccuracy, WithinAbs(+1.25, 1e-4));

        const PaceDeltaResult sBehind = ComputeTargetPaceDelta(PaceTargetMode::S, 93.50f, 440000, 50, 100, false, 0.0f, 0);
        REQUIRE(!sBehind.degradedFromMissingPb);
        REQUIRE_THAT(sBehind.deltaAccuracy, WithinAbs(-1.50, 1e-4));
    }

    // SS target (99.0%)
    {
        const PaceDeltaResult ssAhead = ComputeTargetPaceDelta(PaceTargetMode::SS, 99.60f, 498000, 50, 100, false, 0.0f, 0);
        REQUIRE(ssAhead.visible);
        REQUIRE(ssAhead.effectiveMode == PaceTargetMode::SS);
        REQUIRE(!ssAhead.degradedFromMissingPb);
        REQUIRE_THAT(ssAhead.deltaAccuracy, WithinAbs(+0.60, 1e-4));

        const PaceDeltaResult ssBehind = ComputeTargetPaceDelta(PaceTargetMode::SS, 98.10f, 485000, 50, 100, false, 0.0f, 0);
        REQUIRE(!ssBehind.degradedFromMissingPb);
        REQUIRE_THAT(ssBehind.deltaAccuracy, WithinAbs(-0.90, 1e-4));
    }

    // PB target with existing local PB
    {
        const PaceDeltaResult pbAhead = ComputeTargetPaceDelta(
            PaceTargetMode::PB, 98.00f, 475000, 50, 100, true, 97.40f, 920000);
        REQUIRE(pbAhead.visible);
        REQUIRE(pbAhead.effectiveMode == PaceTargetMode::PB);
        REQUIRE(!pbAhead.degradedFromMissingPb);
        REQUIRE_THAT(pbAhead.deltaAccuracy, WithinAbs(+0.60, 1e-4));
        REQUIRE(pbAhead.expectedScoreNow == 460000);
        REQUIRE(pbAhead.deltaScore == +15000);

        const PaceDeltaResult pbBehind = ComputeTargetPaceDelta(
            PaceTargetMode::PB, 96.00f, 440000, 50, 100, true, 97.40f, 920000);
        REQUIRE(!pbBehind.degradedFromMissingPb);
        REQUIRE_THAT(pbBehind.deltaAccuracy, WithinAbs(-1.40, 1e-4));
        REQUIRE(pbBehind.deltaScore == -20000);
    }

    // PB target without local PB -> graceful fallback to S (95.0%) with degradedFromMissingPb == true
    {
        const PaceDeltaResult noPbAhead = ComputeTargetPaceDelta(
            PaceTargetMode::PB, 96.40f, 480000, 50, 100, false, 0.0f, 0);
        REQUIRE(noPbAhead.visible);
        REQUIRE(noPbAhead.effectiveMode == PaceTargetMode::S);
        REQUIRE(noPbAhead.degradedFromMissingPb);
        REQUIRE_THAT(noPbAhead.deltaAccuracy, WithinAbs(+1.40, 1e-4));
        REQUIRE(noPbAhead.label.find("No PB") != std::string::npos);

        const PaceDeltaResult noPbBehind = ComputeTargetPaceDelta(
            PaceTargetMode::PB, 94.20f, 450000, 50, 100, false, 0.0f, 0);
        REQUIRE(noPbBehind.degradedFromMissingPb);
        REQUIRE_THAT(noPbBehind.deltaAccuracy, WithinAbs(-0.80, 1e-4));
    }

    // 4. Config v3.6 keys & defaults
    REQUIRE(std::string_view(sakura::core::ConfigKeys::kGameplayModFlags) == "gameplay.mod_flags");
    REQUIRE(std::string_view(sakura::core::ConfigKeys::kHudAnchorPreset) == "hud.anchor_preset");
    REQUIRE(std::string_view(sakura::core::ConfigKeys::kHudShowMsDelta) == "hud.show_ms_delta");
    REQUIRE(std::string_view(sakura::core::ConfigKeys::kHudTargetPaceMode) == "hud.target_pace_mode");
    REQUIRE(std::string_view(sakura::core::ConfigKeys::kHudApAutoRetry) == "hud.ap_trial_auto_retry");

    std::error_code ec;
    const fs::path qaDir = fs::current_path() / "build" / "qa" / "test_v360_config";
    fs::remove_all(qaDir, ec);
    fs::create_directories(qaDir, ec);

    auto& cfg = Config::GetInstance();
    const auto savedRoot = cfg.GetRoot();
    const fs::path cfgPath = qaDir / "test_v360_settings.json";
    fs::remove(cfgPath, ec);

    REQUIRE(cfg.Load(cfgPath.string()));
    REQUIRE(cfg.Get<int>(sakura::core::ConfigKeys::kGameplayModFlags, -1) == 0);
    REQUIRE(cfg.Get<std::string>(sakura::core::ConfigKeys::kHudAnchorPreset, "") == "center_stage");
    REQUIRE(cfg.Get<bool>(sakura::core::ConfigKeys::kHudShowMsDelta, false) == true);
    REQUIRE(cfg.Get<std::string>(sakura::core::ConfigKeys::kHudTargetPaceMode, "") == "off");
    REQUIRE(cfg.Get<bool>(sakura::core::ConfigKeys::kHudApAutoRetry, true) == false);

    cfg.Set(sakura::core::ConfigKeys::kGameplayModFlags, static_cast<int>(ModBit(ModFlags::Mirror) | ModBit(ModFlags::Hidden)));
    cfg.Set(sakura::core::ConfigKeys::kHudAnchorPreset, std::string("mouse_center"));
    cfg.Set(sakura::core::ConfigKeys::kHudShowMsDelta, false);
    cfg.Set(sakura::core::ConfigKeys::kHudTargetPaceMode, std::string("ss"));
    cfg.Set(sakura::core::ConfigKeys::kHudApAutoRetry, true);
    REQUIRE(cfg.Save());
    REQUIRE(cfg.Load(cfgPath.string()));
    REQUIRE(cfg.Get<int>(sakura::core::ConfigKeys::kGameplayModFlags, 0) ==
            static_cast<int>(ModBit(ModFlags::Mirror) | ModBit(ModFlags::Hidden)));
    REQUIRE(cfg.Get<std::string>(sakura::core::ConfigKeys::kHudAnchorPreset, "") == "mouse_center");
    REQUIRE(cfg.Get<bool>(sakura::core::ConfigKeys::kHudShowMsDelta, true) == false);
    REQUIRE(cfg.Get<std::string>(sakura::core::ConfigKeys::kHudTargetPaceMode, "") == "ss");
    REQUIRE(cfg.Get<bool>(sakura::core::ConfigKeys::kHudApAutoRetry, false) == true);

    cfg.Restore(savedRoot);
    fs::remove_all(qaDir, ec);
}
