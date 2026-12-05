// tests/test_v490_visual_qa_and_4k_perf.cpp — v4.9.0 VisualQaInspector UTF-8/glyph/rect gates, GlyphAtlas packing & CoverCache tests
// Pure C++20 cross-platform unit tests (zero SDL headers/dependencies; Windows MSVC /W4 & Linux GCC compatible)

#include "test_framework.h"

#include "core/cover_cache.h"
#include "core/glyph_atlas.h"
#include "ui/scroll_layout_math.h"
#include "ui/text_flow.h"
#include "ui/visual_qa_inspector.h"
#include "utils/file_io.h"
#include "utils/utf8_path.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace fs = std::filesystem;

using sakura::core::ComputeCoverCacheKey;
using sakura::core::CoverCacheEntryInfo;
using sakura::core::CoverCacheSourceMeta;
using sakura::core::DownsampleRgbaCoverSquare;
using sakura::core::GetDefaultHudAtlasCodepoints;
using sakura::core::GlyphPackInput;
using sakura::core::GlyphPackResult;
using sakura::core::IsAsciiAtlasTextCandidate;
using sakura::core::PackedGlyph;
using sakura::core::PackGlyphRects;
using sakura::tests::Matchers::WithinAbs;
using sakura::ui::ComputeEditorToolbarLayout;
using sakura::ui::ComputeSelectScreenLayout;
using sakura::ui::EditorToolbarLayout;
using sakura::ui::LayoutRect;
using sakura::ui::QaCorpusAuditResult;
using sakura::ui::QaIssue;
using sakura::ui::QaIssueKind;
using sakura::ui::QaRectAuditResult;
using sakura::ui::QaWidgetRect;
using sakura::ui::SelectScreenLayout;
using sakura::ui::SolveHorizontalToolbar;
using sakura::ui::ToolbarAnchor;
using sakura::ui::ToolbarSlotSpec;
using sakura::ui::VisualQaInspector;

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

struct ScopedV490TempDir
{
    fs::path dir;

    explicit ScopedV490TempDir(std::string_view tag)
    {
        const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
        const std::string relUtf8 = "build/qa/test_v490_" + std::string(tag) + "_" + std::to_string(stamp);
        dir = GetRepoRootPath() / sakura::utils::Utf8ToPath(relUtf8);
        std::error_code ec;
        fs::remove_all(dir, ec);
        fs::create_directories(dir, ec);
    }

    ~ScopedV490TempDir()
    {
        std::error_code ec;
        fs::remove_all(dir, ec);
    }
};

QaWidgetRect ToQaWidget(std::string id, LayoutRect r, int zLayer = 0, std::string parentId = {})
{
    return QaWidgetRect{
        std::move(id),
        r.x,
        r.y,
        r.width,
        r.height,
        zLayer,
        std::move(parentId),
        true
    };
}

} // namespace

TEST_CASE("v4.9.0 VisualQaInspector::AuditGlyphAndUtf8Corpus catches UTF-8 corruption, U+FFFD, control bytes & missing glyphs",
          "[ui][visual_qa][utf8][glyph][v490]")
{
    // 1. Core UI corpus passes 100% with zero issues when font chain covers all codepoints
    const auto& coreCorpus = VisualQaInspector::GetCoreUiCorpus();
    REQUIRE(!coreCorpus.empty());
    const QaCorpusAuditResult coreRes = VisualQaInspector::AuditGlyphAndUtf8Corpus(
        coreCorpus,
        [](std::uint32_t /*cp*/) { return true; });
    REQUIRE(coreRes.ok);
    REQUIRE(coreRes.scannedStrings == static_cast<int>(coreCorpus.size()));
    REQUIRE(coreRes.checkedCodepoints > 0);
    REQUIRE(coreRes.issues.empty());

    // 2. Truncated multi-byte UTF-8 sequence ("\xE6\xA8")
    const std::array<std::pair<std::string, std::string>, 1> truncatedEntries = { {
        { "qa.truncated_utf8", std::string("\xE6\xA8", 2) }
    } };
    const QaCorpusAuditResult truncRes = VisualQaInspector::AuditGlyphAndUtf8Corpus(
        truncatedEntries,
        [](std::uint32_t /*cp*/) { return true; });
    REQUIRE(!truncRes.ok);
    REQUIRE(!truncRes.issues.empty());
    REQUIRE(std::any_of(truncRes.issues.begin(), truncRes.issues.end(), [](const QaIssue& issue) {
        return issue.kind == QaIssueKind::InvalidUtf8 && issue.sourceId == "qa.truncated_utf8";
    }));

    // 3. U+FFFD replacement character ("\xEF\xBF\xBD")
    const std::array<std::pair<std::string, std::string>, 1> fffdEntries = { {
        { "qa.replacement_fffd", "Sakura " "\xEF\xBF\xBD" " Garble" }
    } };
    const QaCorpusAuditResult fffdRes = VisualQaInspector::AuditGlyphAndUtf8Corpus(
        fffdEntries,
        [](std::uint32_t /*cp*/) { return true; });
    REQUIRE(!fffdRes.ok);
    REQUIRE(!fffdRes.issues.empty());
    REQUIRE(std::any_of(fffdRes.issues.begin(), fffdRes.issues.end(), [](const QaIssue& issue) {
        return issue.kind == QaIssueKind::ReplacementChar &&
               issue.sourceId == "qa.replacement_fffd" &&
               issue.codepoint == 0xFFFDU;
    }));

    // 4. Control garble byte ("bad\x07str")
    const std::array<std::pair<std::string, std::string>, 1> ctrlEntries = { {
        { "qa.control_byte", "bad" "\x07" "str" }
    } };
    const QaCorpusAuditResult ctrlRes = VisualQaInspector::AuditGlyphAndUtf8Corpus(
        ctrlEntries,
        [](std::uint32_t /*cp*/) { return true; });
    REQUIRE(!ctrlRes.ok);
    REQUIRE(!ctrlRes.issues.empty());
    REQUIRE(std::any_of(ctrlRes.issues.begin(), ctrlRes.issues.end(), [](const QaIssue& issue) {
        return issue.kind == QaIssueKind::ControlGarble && issue.sourceId == "qa.control_byte";
    }));

    // 5. Missing glyph U+266A ('♪' = "\xE2\x99\xAA") reports MissingGlyph with hex "U+266A" in detail
    const std::array<std::pair<std::string, std::string>, 1> missingGlyphEntries = { {
        { "qa.missing_music_note", "Tempo " "\xE2\x99\xAA" " 180" }
    } };
    const QaCorpusAuditResult glyphRes = VisualQaInspector::AuditGlyphAndUtf8Corpus(
        missingGlyphEntries,
        [](std::uint32_t cp) { return cp != 0x266AU; });
    REQUIRE(!glyphRes.ok);
    REQUIRE(!glyphRes.issues.empty());
    REQUIRE(std::any_of(glyphRes.issues.begin(), glyphRes.issues.end(), [](const QaIssue& issue) {
        return issue.kind == QaIssueKind::MissingGlyph &&
               issue.sourceId == "qa.missing_music_note" &&
               issue.codepoint == 0x266AU &&
               issue.detail.find("U+266A") != std::string::npos;
    }));
}

TEST_CASE("v4.9.0 VisualQaInspector::AuditChartsDirectory passes built-in charts 100% and catches U+FFFD in temp info.json",
          "[ui][visual_qa][charts][utf8][v490]")
{
    // 1. All built-in charts under resources/charts pass with 0 issues
    const fs::path builtinChartsRoot = GetRepoRootPath() / sakura::utils::Utf8ToPath("resources/charts");
    REQUIRE(fs::is_directory(builtinChartsRoot));

    const QaCorpusAuditResult builtinAudit = VisualQaInspector::AuditChartsDirectory(
        builtinChartsRoot,
        [](std::uint32_t /*cp*/) { return true; });
    REQUIRE(builtinAudit.ok);
    REQUIRE(builtinAudit.scannedStrings > 0);
    REQUIRE(builtinAudit.checkedCodepoints > 0);
    REQUIRE(builtinAudit.issues.empty());

    // 2. Injecting U+FFFD into a temporary chart's info.json is immediately flagged
    ScopedV490TempDir temp("charts_fffd");
    const fs::path badChartDir = temp.dir / "garbled_song";
    std::error_code ec;
    fs::create_directories(badChartDir, ec);

    const std::string corruptedInfoJson =
        "{\n"
        "  \"version\": 4,\n"
        "  \"id\": \"garbled_song\",\n"
        "  \"title\": \"Corrupted " "\xEF\xBF\xBD" " Blossom\",\n"
        "  \"artist\": \"Sakura QA\",\n"
        "  \"charter\": \"QA\",\n"
        "  \"music_file\": \"music.ogg\",\n"
        "  \"bpm\": 128.0,\n"
        "  \"offset\": 0,\n"
        "  \"difficulties\": [\n"
        "    { \"name\": \"Normal\", \"level\": 5.0, \"chart_file\": \"normal.json\" }\n"
        "  ]\n"
        "}\n";
    REQUIRE(sakura::utils::AtomicWrite(badChartDir / "info.json", corruptedInfoJson));

    const std::string cleanChartJson =
        "{\n"
        "  \"version\": 4,\n"
        "  \"timing_points\": [{ \"time\": 0, \"bpm\": 128.0 }],\n"
        "  \"keyboard_notes\": [],\n"
        "  \"mouse_notes\": []\n"
        "}\n";
    REQUIRE(sakura::utils::AtomicWrite(badChartDir / "normal.json", cleanChartJson));

    const QaCorpusAuditResult tempAudit = VisualQaInspector::AuditChartsDirectory(
        temp.dir,
        [](std::uint32_t /*cp*/) { return true; });
    REQUIRE(!tempAudit.ok);
    REQUIRE(!tempAudit.issues.empty());
    REQUIRE(std::any_of(tempAudit.issues.begin(), tempAudit.issues.end(), [](const QaIssue& issue) {
        return issue.kind == QaIssueKind::ReplacementChar && issue.codepoint == 0xFFFDU;
    }));
}

TEST_CASE("v4.9.0 VisualQaInspector::AuditInteractiveRects validates multi-res layouts and detects overlap, OOB & degenerate rects",
          "[ui][visual_qa][layout][v490]")
{
    // 1. Clean SolvedHorizontalToolbar, EditorToolbarLayout & SelectScreenLayout across 720p, 1080p, UWQHD, and 4K UHD
    constexpr std::array<ToolbarSlotSpec, 5> kToolbarSlots = { {
        { 0, ToolbarAnchor::Left,   0.09f, 0.05f, 0.0f },
        { 1, ToolbarAnchor::Left,   0.18f, 0.08f, 1.0f },
        { 2, ToolbarAnchor::Center, 0.16f, 0.08f, 1.0f },
        { 3, ToolbarAnchor::Right,  0.14f, 0.07f, 1.0f },
        { 4, ToolbarAnchor::Right,  0.12f, 0.06f, 0.5f },
    } };
    const std::vector<LayoutRect> solvedBar = SolveHorizontalToolbar(
        LayoutRect{ 0.02f, 0.01f, 0.96f, 0.045f }, kToolbarSlots, 0.006f, 0.008f);
    REQUIRE(solvedBar.size() == kToolbarSlots.size());

    std::vector<QaWidgetRect> barWidgets;
    barWidgets.reserve(solvedBar.size());
    for (std::size_t i = 0; i < solvedBar.size(); ++i)
    {
        barWidgets.push_back(ToQaWidget("bar_slot_" + std::to_string(i), solvedBar[i]));
    }
    const QaRectAuditResult barAudit = VisualQaInspector::AuditInteractiveRects(barWidgets);
    REQUIRE(barAudit.ok);
    REQUIRE(barAudit.checkedWidgets == static_cast<int>(barWidgets.size()));
    REQUIRE(barAudit.issues.empty());

    constexpr std::array<std::pair<int, int>, 4> kResolutions = { {
        { 1280,  720 },
        { 1920, 1080 },
        { 3440, 1440 },
        { 3840, 2160 },
    } };

    for (const auto& [screenW, screenH] : kResolutions)
    {
        const SelectScreenLayout select = ComputeSelectScreenLayout(screenW, screenH);
        const std::array<QaWidgetRect, 9> selectWidgets = { {
            ToQaWidget("topBar",          select.topBar),
            ToQaWidget("filterBar",       select.filterBar),
            ToQaWidget("songListPanel",   select.songListPanel),
            ToQaWidget("songBanner",      select.songBanner),
            ToQaWidget("diffStrip",       select.diffStrip),
            ToQaWidget("rightTabStrip",   select.rightTabStrip),
            ToQaWidget("rightDetailPanel", select.rightTabContent),
            ToQaWidget("secondaryDock",   select.secondaryDock),
            ToQaWidget("heroStartButton", select.heroStartButton),
        } };
        const QaRectAuditResult selectAudit = VisualQaInspector::AuditInteractiveRects(selectWidgets);
        REQUIRE(selectAudit.ok);
        REQUIRE(selectAudit.issues.empty());

        const EditorToolbarLayout editorToolbar = ComputeEditorToolbarLayout(screenW, screenH);
        const std::array<QaWidgetRect, 8> editorWidgets = { {
            ToQaWidget("btnBack",    editorToolbar.btnBack),
            ToQaWidget("btnSave",    editorToolbar.btnSave),
            ToQaWidget("btnExport",  editorToolbar.btnExport),
            ToQaWidget("btnPublish", editorToolbar.btnPublish),
            ToQaWidget("btnPlay",    editorToolbar.btnPlay),
            ToQaWidget("btnPreview", editorToolbar.btnPreview),
            ToQaWidget("btnUndo",    editorToolbar.btnUndo),
            ToQaWidget("btnDoctor",  editorToolbar.btnDoctor),
        } };
        const QaRectAuditResult editorAudit = VisualQaInspector::AuditInteractiveRects(editorWidgets);
        REQUIRE(editorAudit.ok);
        REQUIRE(editorAudit.issues.empty());
    }

    // 2. Deliberate 2% horizontal sibling overlap is caught as WidgetOverlap
    const std::array<QaWidgetRect, 2> overlappingPair = { {
        QaWidgetRect{ "btn_left",  0.10f, 0.20f, 0.20f, 0.06f, 0, {}, true }, // x: 0.10 .. 0.30
        QaWidgetRect{ "btn_right", 0.28f, 0.20f, 0.20f, 0.06f, 0, {}, true }, // x: 0.28 .. 0.48 (2% overlap)
    } };
    const QaRectAuditResult overlapRes = VisualQaInspector::AuditInteractiveRects(overlappingPair);
    REQUIRE(!overlapRes.ok);
    REQUIRE(std::any_of(overlapRes.issues.begin(), overlapRes.issues.end(), [](const QaIssue& issue) {
        return issue.kind == QaIssueKind::WidgetOverlap &&
               (issue.detail.find("btn_left") != std::string::npos || issue.sourceId.find("btn_left") != std::string::npos) &&
               (issue.detail.find("btn_right") != std::string::npos || issue.sourceId.find("btn_right") != std::string::npos);
    }));

    // 3. Out-of-viewport widget (x + width > 1.0f) is caught as OutOfViewport
    const std::array<QaWidgetRect, 1> oobWidgets = { {
        QaWidgetRect{ "btn_out_of_bounds", 0.86f, 0.40f, 0.20f, 0.06f, 0, {}, true }
    } };
    const QaRectAuditResult oobRes = VisualQaInspector::AuditInteractiveRects(oobWidgets);
    REQUIRE(!oobRes.ok);
    REQUIRE(std::any_of(oobRes.issues.begin(), oobRes.issues.end(), [](const QaIssue& issue) {
        return issue.kind == QaIssueKind::OutOfViewport && issue.sourceId == "btn_out_of_bounds";
    }));

    // 4. Zero-width degenerate widget is caught as DegenerateRect
    const std::array<QaWidgetRect, 1> zeroWidthWidgets = { {
        QaWidgetRect{ "btn_zero_width", 0.25f, 0.50f, 0.0f, 0.05f, 0, {}, true }
    } };
    const QaRectAuditResult zeroRes = VisualQaInspector::AuditInteractiveRects(zeroWidthWidgets);
    REQUIRE(!zeroRes.ok);
    REQUIRE(std::any_of(zeroRes.issues.begin(), zeroRes.issues.end(), [](const QaIssue& issue) {
        return issue.kind == QaIssueKind::DegenerateRect && issue.sourceId == "btn_zero_width";
    }));
}

TEST_CASE("v4.9.0 GlyphAtlas::PackGlyphRects packs 95 ASCII glyphs into 1024x1024 with 2px bleed margin & zero overlap",
          "[core][glyph_atlas][perf][4k][v490]")
{
    const std::vector<std::uint32_t> codepoints = GetDefaultHudAtlasCodepoints();
    REQUIRE(codepoints.size() == 95U);
    REQUIRE(codepoints.front() == 0x20U);
    REQUIRE(codepoints.back() == 0x7EU);

    std::vector<GlyphPackInput> inputs;
    inputs.reserve(codepoints.size());
    for (const std::uint32_t cp : codepoints)
    {
        const int w = 22 + static_cast<int>(cp % 21U); // 4K HUD glyph width 22..42 px
        const int h = 44 + static_cast<int>(cp % 15U); // 4K HUD glyph height 44..58 px
        inputs.push_back(GlyphPackInput{
            cp,
            w,
            h,
            w + 2
        });
    }

    constexpr int kAtlasSize = 1024;
    constexpr int kPaddingPx = 2;
    const GlyphPackResult packed = PackGlyphRects(inputs, kAtlasSize, kAtlasSize, kPaddingPx);
    REQUIRE(packed.ok);
    REQUIRE(packed.atlasWidth == kAtlasSize);
    REQUIRE(packed.atlasHeight == kAtlasSize);
    REQUIRE(packed.paddingPx == kPaddingPx);
    REQUIRE(packed.glyphs.size() == 95U);

    for (const PackedGlyph& g : packed.glyphs)
    {
        REQUIRE(g.width > 0);
        REQUIRE(g.height > 0);
        REQUIRE(g.pixelX >= 0);
        REQUIRE(g.pixelY >= 0);
        REQUIRE(g.pixelX + g.width <= kAtlasSize);
        REQUIRE(g.pixelY + g.height <= kAtlasSize);

        REQUIRE(std::isfinite(g.u0) && std::isfinite(g.v0));
        REQUIRE(std::isfinite(g.u1) && std::isfinite(g.v1));
        REQUIRE(g.u0 >= 0.0f && g.u0 <= 1.0f);
        REQUIRE(g.v0 >= 0.0f && g.v0 <= 1.0f);
        REQUIRE(g.u1 >= 0.0f && g.u1 <= 1.0f);
        REQUIRE(g.v1 >= 0.0f && g.v1 <= 1.0f);
        REQUIRE(g.u0 < g.u1);
        REQUIRE(g.v0 < g.v1);
    }

    // Verify zero pairwise overlap including the >= 2px bleed-prevention margin
    for (std::size_t i = 0; i < packed.glyphs.size(); ++i)
    {
        for (std::size_t j = i + 1; j < packed.glyphs.size(); ++j)
        {
            const PackedGlyph& a = packed.glyphs[i];
            const PackedGlyph& b = packed.glyphs[j];
            const bool separatedWithMargin =
                (a.pixelX + a.width  + kPaddingPx <= b.pixelX) ||
                (b.pixelX + b.width  + kPaddingPx <= a.pixelX) ||
                (a.pixelY + a.height + kPaddingPx <= b.pixelY) ||
                (b.pixelY + b.height + kPaddingPx <= a.pixelY);
            REQUIRE(separatedWithMargin);
        }
    }

    // Oversized glyph exceeding atlas bounds must cleanly fail rather than overflow
    const std::array<GlyphPackInput, 1> oversized = { {
        GlyphPackInput{ 0x41U, 2048, 64, 2050 }
    } };
    REQUIRE(!PackGlyphRects(oversized, kAtlasSize, kAtlasSize, kPaddingPx).ok);

    // IsAsciiAtlasTextCandidate checks
    REQUIRE(IsAsciiAtlasTextCandidate("0987654"));
    REQUIRE(IsAsciiAtlasTextCandidate("99.64% +2.8ms PERFECT x512"));
    REQUIRE(IsAsciiAtlasTextCandidate("240 FPS | B:4 V:96"));
    REQUIRE(!IsAsciiAtlasTextCandidate("Sakura-" "\xE6\xA8\xB1"));
    REQUIRE(!IsAsciiAtlasTextCandidate("BPM " "\xE2\x99\xAA" " 124"));
    REQUIRE(!IsAsciiAtlasTextCandidate("LINE1\nLINE2"));
}

TEST_CASE("v4.9.0 CoverCache deterministic keys, LRU byte/count eviction & center-cropped box-filter RGBA downsampling",
          "[core][cover_cache][perf][v490]")
{
    // 1. Deterministic cache key sensitivity across path, size, mtime, and target thumbnail dimension
    const CoverCacheSourceMeta baseMeta{
        "resources/charts/sakura_awakening/cover.png",
        524288ULL,
        1733356800LL,
        256
    };
    const std::string keyA1 = ComputeCoverCacheKey(baseMeta);
    const std::string keyA2 = ComputeCoverCacheKey(baseMeta);
    REQUIRE(!keyA1.empty());
    REQUIRE(keyA1 == keyA2);
    REQUIRE(keyA1.find('/') == std::string::npos);
    REQUIRE(keyA1.find('\\') == std::string::npos);

    CoverCacheSourceMeta diffPath = baseMeta;
    diffPath.normalizedPathUtf8 = "resources/charts/sakura_breath/cover.png";
    REQUIRE(ComputeCoverCacheKey(diffPath) != keyA1);

    CoverCacheSourceMeta diffSize = baseMeta;
    diffSize.fileSizeBytes += 1ULL;
    REQUIRE(ComputeCoverCacheKey(diffSize) != keyA1);

    CoverCacheSourceMeta diffMtime = baseMeta;
    diffMtime.lastWriteEpochTicks += 1LL;
    REQUIRE(ComputeCoverCacheKey(diffMtime) != keyA1);

    CoverCacheSourceMeta diffThumb = baseMeta;
    diffThumb.targetThumbPx = 512;
    REQUIRE(ComputeCoverCacheKey(diffThumb) != keyA1);

    // 2. Pure LRU eviction policy (entry-count cap & total-byte budget)
    const std::array<CoverCacheEntryInfo, 4> entries = { {
        { "k_tick_30", 1000U, 30ULL },
        { "k_tick_10", 1000U, 10ULL },
        { "k_tick_40", 1000U, 40ULL },
        { "k_tick_20", 1000U, 20ULL },
    } };

    const std::vector<std::string> noEvict = SelectCoverCacheEvictions(entries, 8U, 10000U);
    REQUIRE(noEvict.empty());

    const std::vector<std::string> evictByCount = SelectCoverCacheEvictions(entries, 2U, 10000U);
    REQUIRE(evictByCount.size() == 2U);
    REQUIRE(evictByCount[0] == "k_tick_10");
    REQUIRE(evictByCount[1] == "k_tick_20");

    const std::vector<std::string> evictByBytes = SelectCoverCacheEvictions(entries, 10U, 2500U);
    REQUIRE(evictByBytes.size() == 2U);
    REQUIRE(evictByBytes[0] == "k_tick_10");
    REQUIRE(evictByBytes[1] == "k_tick_20");

    // 3. High-quality box-integrated center-crop square RGBA downsampling
    REQUIRE(DownsampleRgbaCoverSquare(nullptr, 16, 16, 4).empty());
    const std::array<std::uint8_t, 16> dummyPixel{};
    REQUIRE(DownsampleRgbaCoverSquare(dummyPixel.data(), 0, 2, 2).empty());
    REQUIRE(DownsampleRgbaCoverSquare(dummyPixel.data(), 2, 2, 0).empty());

    // Uniform 16x16 RGBA color preserved cleanly at 4x4
    std::vector<std::uint8_t> solidSrc(16U * 16U * 4U, 0U);
    for (std::size_t px = 0; px < 16U * 16U; ++px)
    {
        solidSrc[px * 4U + 0U] = 242U;
        solidSrc[px * 4U + 1U] = 136U;
        solidSrc[px * 4U + 2U] = 184U;
        solidSrc[px * 4U + 3U] = 255U;
    }
    const std::vector<std::uint8_t> solidDst = DownsampleRgbaCoverSquare(solidSrc.data(), 16, 16, 4);
    REQUIRE(solidDst.size() == 4U * 4U * 4U);
    for (std::size_t px = 0; px < 4U * 4U; ++px)
    {
        REQUIRE_THAT(solidDst[px * 4U + 0U], WithinAbs(242.0, 1.0));
        REQUIRE_THAT(solidDst[px * 4U + 1U], WithinAbs(136.0, 1.0));
        REQUIRE_THAT(solidDst[px * 4U + 2U], WithinAbs(184.0, 1.0));
        REQUIRE_THAT(solidDst[px * 4U + 3U], WithinAbs(255.0, 1.0));
    }

    // 16x8 wide image: side letterbox bars [0..3] & [12..15] are red (255,0,0), center 8x8 [4..11] is green (0,255,0)
    std::vector<std::uint8_t> wideSrc(16U * 8U * 4U, 0U);
    for (int y = 0; y < 8; ++y)
    {
        for (int x = 0; x < 16; ++x)
        {
            const std::size_t base = static_cast<std::size_t>(y * 16 + x) * 4U;
            const bool inCenterSquare = (x >= 4 && x < 12);
            wideSrc[base + 0U] = inCenterSquare ? 0U   : 255U;
            wideSrc[base + 1U] = inCenterSquare ? 255U : 0U;
            wideSrc[base + 2U] = 0U;
            wideSrc[base + 3U] = 255U;
        }
    }
    const std::vector<std::uint8_t> croppedDst = DownsampleRgbaCoverSquare(wideSrc.data(), 16, 8, 4);
    REQUIRE(croppedDst.size() == 4U * 4U * 4U);
    for (std::size_t px = 0; px < 4U * 4U; ++px)
    {
        REQUIRE_THAT(croppedDst[px * 4U + 0U], WithinAbs(0.0, 1.0));
        REQUIRE_THAT(croppedDst[px * 4U + 1U], WithinAbs(255.0, 1.0));
        REQUIRE_THAT(croppedDst[px * 4U + 2U], WithinAbs(0.0, 1.0));
        REQUIRE_THAT(croppedDst[px * 4U + 3U], WithinAbs(255.0, 1.0));
    }
}
