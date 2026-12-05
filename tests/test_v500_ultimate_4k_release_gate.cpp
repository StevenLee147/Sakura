// tests/test_v500_ultimate_4k_release_gate.cpp — v5.0.0 Final Acceptance Gate Suite
// Pure C++20 cross-platform unit tests (100% SDL-free; Windows MSVC /W4 /WX & Linux GCC ci-linux compatible)

#include "test_framework.h"

#include "core/cover_cache.h"
#include "core/glyph_atlas.h"
#include "core/updater.h"
#include "effects/stage_vfx_profile.h"
#include "net/http_client.h"
#include "ui/icon_catalog.h"
#include "ui/scroll_layout_math.h"
#include "ui/text_flow.h"
#include "ui/visual_qa_inspector.h"
#include "utils/archive.h"
#include "utils/file_io.h"
#include "utils/utf8_path.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#ifndef SAKURA_SOURCE_DIR
#define SAKURA_SOURCE_DIR "."
#endif

namespace fs = std::filesystem;

using sakura::core::ComputeCoverCacheKey;
using sakura::core::CoverCacheSourceMeta;
using sakura::core::DownsampleRgbaCoverSquare;
using sakura::core::GetDefaultHudAtlasCodepoints;
using sakura::core::GlyphPackInput;
using sakura::core::GlyphPackResult;
using sakura::core::PackGlyphRects;
using sakura::core::SemVer;
using sakura::core::StagedUpdateResult;
using sakura::core::UpdateCheckResult;
using sakura::core::UpdateInstallMode;
using sakura::core::Updater;
using sakura::effects::ComputeStageVfxProfile;
using sakura::effects::StageVfxInputs;
using sakura::effects::StageVfxParams;
using sakura::net::HttpRequest;
using sakura::net::HttpResponse;
using sakura::net::IHttpTransport;
using sakura::tests::Matchers::WithinAbs;
using sakura::ui::ComputeEditorToolbarLayout;
using sakura::ui::ComputeMenuHubLayout;
using sakura::ui::ComputeSafeAspectViewport;
using sakura::ui::ComputeSelectScreenLayout;
using sakura::ui::ComputeSquareIconRect;
using sakura::ui::EditorToolbarLayout;
using sakura::ui::LayoutRect;
using sakura::ui::MenuHubLayout;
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
using sakura::utils::Utf8ToPath;

namespace
{

QaWidgetRect MakeInteractiveWidget(std::string id, LayoutRect rect, int zLayer = 0, std::string parentId = {})
{
    return QaWidgetRect{
        std::move(id),
        rect.x,
        rect.y,
        rect.width,
        rect.height,
        zLayer,
        std::move(parentId),
        true
    };
}

void RequireZeroLayoutQaIssues(const QaRectAuditResult& audit, std::size_t expectedWidgets)
{
    REQUIRE(audit.ok);
    REQUIRE(audit.checkedWidgets == static_cast<int>(expectedWidgets));
    const bool hasOverlap = std::any_of(audit.issues.begin(), audit.issues.end(), [](const QaIssue& issue) {
        return issue.kind == QaIssueKind::WidgetOverlap;
    });
    const bool hasOutOfViewport = std::any_of(audit.issues.begin(), audit.issues.end(), [](const QaIssue& issue) {
        return issue.kind == QaIssueKind::OutOfViewport;
    });
    const bool hasDegenerate = std::any_of(audit.issues.begin(), audit.issues.end(), [](const QaIssue& issue) {
        return issue.kind == QaIssueKind::DegenerateRect;
    });
    REQUIRE(!hasOverlap);
    REQUIRE(!hasOutOfViewport);
    REQUIRE(!hasDegenerate);
    REQUIRE(audit.issues.empty());
}

bool ReadLe16(std::string_view data, std::size_t offset, std::uint16_t& out) noexcept
{
    if (offset > data.size() || data.size() - offset < 2U)
    {
        return false;
    }
    const auto b0 = static_cast<std::uint16_t>(static_cast<std::uint8_t>(data[offset]));
    const auto b1 = static_cast<std::uint16_t>(static_cast<std::uint8_t>(data[offset + 1U]));
    out = static_cast<std::uint16_t>(b0 | static_cast<std::uint16_t>(b1 << 8U));
    return true;
}

bool ReadLe32(std::string_view data, std::size_t offset, std::uint32_t& out) noexcept
{
    if (offset > data.size() || data.size() - offset < 4U)
    {
        return false;
    }
    const auto b0 = static_cast<std::uint32_t>(static_cast<std::uint8_t>(data[offset]));
    const auto b1 = static_cast<std::uint32_t>(static_cast<std::uint8_t>(data[offset + 1U]));
    const auto b2 = static_cast<std::uint32_t>(static_cast<std::uint8_t>(data[offset + 2U]));
    const auto b3 = static_cast<std::uint32_t>(static_cast<std::uint8_t>(data[offset + 3U]));
    out = b0 | (b1 << 8U) | (b2 << 16U) | (b3 << 24U);
    return true;
}

constexpr std::array<std::uint8_t, 8> kPngSignature = {
    0x89U, 0x50U, 0x4EU, 0x47U, 0x0DU, 0x0AU, 0x1AU, 0x0AU
};

bool StartsWithPngSignature(std::string_view bytes) noexcept
{
    if (bytes.size() < kPngSignature.size())
    {
        return false;
    }
    for (std::size_t i = 0U; i < kPngSignature.size(); ++i)
    {
        if (static_cast<std::uint8_t>(bytes[i]) != kPngSignature[i])
        {
            return false;
        }
    }
    return true;
}

std::string_view StripUtf8Bom(std::string_view text) noexcept
{
    if (text.size() >= 3U &&
        static_cast<std::uint8_t>(text[0]) == 0xEFU &&
        static_cast<std::uint8_t>(text[1]) == 0xBBU &&
        static_cast<std::uint8_t>(text[2]) == 0xBFU)
    {
        return text.substr(3U);
    }
    return text;
}

std::string_view TrimLeftAscii(std::string_view line) noexcept
{
    std::size_t pos = 0U;
    while (pos < line.size() && (line[pos] == ' ' || line[pos] == '\t'))
    {
        ++pos;
    }
    return line.substr(pos);
}

std::vector<std::string_view> SplitNonEmptyLines(std::string_view rawText)
{
    std::string_view text = StripUtf8Bom(rawText);
    std::vector<std::string_view> lines;
    std::size_t start = 0U;
    while (start <= text.size())
    {
        std::size_t end = text.find('\n', start);
        if (end == std::string_view::npos)
        {
            end = text.size();
        }
        std::string_view line = text.substr(start, end - start);
        if (!line.empty() && line.back() == '\r')
        {
            line.remove_suffix(1U);
        }
        line = TrimLeftAscii(line);
        if (!line.empty())
        {
            lines.push_back(line);
        }
        if (end == text.size())
        {
            break;
        }
        start = end + 1U;
    }
    return lines;
}

void VerifyIcoBinaryHeaderAndFrames(const fs::path& icoPath, std::string& outRawBytes)
{
    outRawBytes.clear();
    REQUIRE(fs::is_regular_file(icoPath));
    REQUIRE(sakura::utils::ReadFileBytes(icoPath, outRawBytes));
    REQUIRE(outRawBytes.size() > 6U);

    // ICONDIR (6 bytes): idReserved (0), idType (1 = ICO), idCount (>= 7)
    std::uint16_t idReserved = 0xFFFFU;
    std::uint16_t idType     = 0U;
    std::uint16_t idCount    = 0U;
    REQUIRE(ReadLe16(outRawBytes, 0U, idReserved));
    REQUIRE(ReadLe16(outRawBytes, 2U, idType));
    REQUIRE(ReadLe16(outRawBytes, 4U, idCount));
    REQUIRE(idReserved == 0U);
    REQUIRE(idType == 1U);
    REQUIRE(idCount >= 7U);

    const std::size_t dirEndOffset = 6U + static_cast<std::size_t>(idCount) * 16U;
    REQUIRE(outRawBytes.size() >= dirEndOffset);

    std::set<std::uint32_t> frameSizes;
    for (std::uint16_t idx = 0U; idx < idCount; ++idx)
    {
        const std::size_t entryOffset = 6U + static_cast<std::size_t>(idx) * 16U;
        const auto bWidth  = static_cast<std::uint8_t>(outRawBytes[entryOffset]);
        const auto bHeight = static_cast<std::uint8_t>(outRawBytes[entryOffset + 1U]);
        const std::uint32_t widthPx  = (bWidth == 0U) ? 256U : static_cast<std::uint32_t>(bWidth);
        const std::uint32_t heightPx = (bHeight == 0U) ? 256U : static_cast<std::uint32_t>(bHeight);
        REQUIRE(widthPx == heightPx);

        std::uint32_t bytesInRes  = 0U;
        std::uint32_t imageOffset = 0U;
        REQUIRE(ReadLe32(outRawBytes, entryOffset + 8U, bytesInRes));
        REQUIRE(ReadLe32(outRawBytes, entryOffset + 12U, imageOffset));
        REQUIRE(bytesInRes >= 40U);
        REQUIRE(static_cast<std::size_t>(imageOffset) >= dirEndOffset);
        REQUIRE(static_cast<std::uint64_t>(imageOffset) + static_cast<std::uint64_t>(bytesInRes) <=
                static_cast<std::uint64_t>(outRawBytes.size()));

        const std::string_view framePayload(
            outRawBytes.data() + static_cast<std::size_t>(imageOffset),
            static_cast<std::size_t>(bytesInRes));

        bool validFrameHeader = StartsWithPngSignature(framePayload);
        if (!validFrameHeader && framePayload.size() >= 40U)
        {
            std::uint32_t biSize = 0U;
            if (ReadLe32(framePayload, 0U, biSize))
            {
                validFrameHeader = (biSize == 40U);
            }
        }
        REQUIRE(validFrameHeader);
        frameSizes.insert(widthPx);
    }

    constexpr std::array<std::uint32_t, 7> kExpectedSizes = {
        16U, 24U, 32U, 48U, 64U, 128U, 256U
    };
    for (const std::uint32_t expected : kExpectedSizes)
    {
        REQUIRE(frameSizes.count(expected) == 1U);
    }
}

struct ScopedV500TempDir
{
    fs::path dir;

    ScopedV500TempDir()
    {
        const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
        const std::string relPath = "build/qa/test_v500_" + std::to_string(stamp);
        dir = Utf8ToPath(SAKURA_SOURCE_DIR) / Utf8ToPath(relPath);
        std::error_code ec;
        fs::remove_all(dir, ec);
        fs::create_directories(dir, ec);
    }

    void Cleanup() noexcept
    {
        if (!dir.empty())
        {
            std::error_code ec;
            fs::remove_all(dir, ec);
        }
    }

    ~ScopedV500TempDir()
    {
        Cleanup();
    }
};

class MockV500HttpTransport final : public IHttpTransport
{
public:
    std::string sumsUrl;
    std::string sumsBody;
    std::string zipUrl;
    std::string zipBody;

    HttpResponse Send(const HttpRequest& request) override
    {
        HttpResponse res;
        if (request.url == sumsUrl)
        {
            res.statusCode = 200;
            res.body       = sumsBody;
            if (request.onProgress)
            {
                request.onProgress(sumsBody.size(), sumsBody.size());
            }
            return res;
        }
        if (request.url == zipUrl)
        {
            res.statusCode = 200;
            res.body       = zipBody;
            if (request.onProgress)
            {
                const std::size_t mid = zipBody.size() / 2U;
                request.onProgress(mid, zipBody.size());
                request.onProgress(zipBody.size(), zipBody.size());
            }
            return res;
        }
        res.statusCode = 404;
        res.error      = "Not Found";
        return res;
    }
};

} // namespace

TEST_CASE("v5.0.0 Gate 1: Six-resolution & ultrawide layout/VFX matrix passes zero-overlap QA",
          "[v500][gate][layout][vfx][4k]")
{
    constexpr std::array<std::pair<int, int>, 6> kCanonicalResolutions = { {
        {  960,  540 }, // qHD 16:9 minimum baseline
        { 1280,  720 }, // HD 720p
        { 1920, 1080 }, // FHD 1080p
        { 2560, 1440 }, // QHD 1440p
        { 3440, 1440 }, // UWQHD 21:9 ultrawide
        { 3840, 2160 }, // 4K UHD
    } };

    constexpr std::array<ToolbarSlotSpec, 5> kToolbarSpecs = { {
        { 0, ToolbarAnchor::Left,   0.09f, 0.05f, 0.0f },
        { 1, ToolbarAnchor::Left,   0.18f, 0.08f, 1.0f },
        { 2, ToolbarAnchor::Center, 0.16f, 0.08f, 1.0f },
        { 3, ToolbarAnchor::Right,  0.14f, 0.07f, 1.0f },
        { 4, ToolbarAnchor::Right,  0.12f, 0.06f, 0.5f },
    } };

    for (const auto& [screenW, screenH] : kCanonicalResolutions)
    {
        // 1. Safe-aspect viewport audit & symmetric centering (including 3440x1440 21:9 ultrawide)
        const LayoutRect safeVp = ComputeSafeAspectViewport(screenW, screenH);
        const std::array<QaWidgetRect, 1> safeVpWidgets = { {
            MakeInteractiveWidget("safeAspectViewport", safeVp)
        } };
        RequireZeroLayoutQaIssues(VisualQaInspector::AuditInteractiveRects(safeVpWidgets), safeVpWidgets.size());

        const float leftMargin  = safeVp.x;
        const float rightMargin = 1.0f - (safeVp.x + safeVp.width);
        REQUIRE(std::abs(leftMargin - rightMargin) < 1e-4f);
        REQUIRE_THAT(safeVp.y, WithinAbs(0.0, 1e-6));
        REQUIRE_THAT(safeVp.height, WithinAbs(1.0, 1e-6));

        if (screenW == 3440 && screenH == 1440)
        {
            REQUIRE(leftMargin > 0.05f);
            REQUIRE(safeVp.width < 0.90f);
        }
        else
        {
            REQUIRE_THAT(leftMargin, WithinAbs(0.0, 1e-6));
            REQUIRE_THAT(safeVp.width, WithinAbs(1.0, 1e-6));
        }

        // 2. SelectScreenLayout interactive zones audit
        const SelectScreenLayout select = ComputeSelectScreenLayout(screenW, screenH);
        const std::array<QaWidgetRect, 9> selectTopZones = { {
            MakeInteractiveWidget("topBar",          select.topBar),
            MakeInteractiveWidget("filterBar",       select.filterBar),
            MakeInteractiveWidget("songListPanel",   select.songListPanel),
            MakeInteractiveWidget("songBanner",      select.songBanner),
            MakeInteractiveWidget("diffStrip",       select.diffStrip),
            MakeInteractiveWidget("rightTabStrip",   select.rightTabStrip),
            MakeInteractiveWidget("rightTabContent", select.rightTabContent),
            MakeInteractiveWidget("secondaryDock",   select.secondaryDock),
            MakeInteractiveWidget("heroStartButton", select.heroStartButton),
        } };
        RequireZeroLayoutQaIssues(VisualQaInspector::AuditInteractiveRects(selectTopZones), selectTopZones.size());

        const std::array<QaWidgetRect, 10> selectLeafZones = { {
            MakeInteractiveWidget("topBar",          select.topBar),
            MakeInteractiveWidget("sourceRow",       select.sourceRow),
            MakeInteractiveWidget("searchRow",       select.searchRow),
            MakeInteractiveWidget("songListPanel",   select.songListPanel),
            MakeInteractiveWidget("songBanner",      select.songBanner),
            MakeInteractiveWidget("diffStrip",       select.diffStrip),
            MakeInteractiveWidget("rightTabStrip",   select.rightTabStrip),
            MakeInteractiveWidget("rightTabContent", select.rightTabContent),
            MakeInteractiveWidget("secondaryDock",   select.secondaryDock),
            MakeInteractiveWidget("heroStartButton", select.heroStartButton),
        } };
        RequireZeroLayoutQaIssues(VisualQaInspector::AuditInteractiveRects(selectLeafZones), selectLeafZones.size());

        const float selectLeftOuter  = select.filterBar.x;
        const float selectRightOuter = 1.0f - (select.rightPanel.x + select.rightPanel.width);
        REQUIRE(std::abs(selectLeftOuter - selectRightOuter) < 1e-4f);
        REQUIRE(select.songListPanel.height >= 0.78f);

        // 3. MenuHubLayout & EditorToolbarLayout collision-free verification
        const MenuHubLayout menuHub = ComputeMenuHubLayout(screenW, screenH);
        const std::array<QaWidgetRect, 8> menuWidgets = { {
            MakeInteractiveWidget("topBar",      menuHub.topBar),
            MakeInteractiveWidget("brandHeader", menuHub.brandHeader),
            MakeInteractiveWidget("navColumn",   menuHub.navColumn),
            MakeInteractiveWidget("seasonCard",  menuHub.seasonCard),
            MakeInteractiveWidget("dailyCard",   menuHub.dailyCard),
            MakeInteractiveWidget("marketCard",  menuHub.marketCard),
            MakeInteractiveWidget("b30Card",     menuHub.b30Card),
            MakeInteractiveWidget("footerBar",   menuHub.footerBar),
        } };
        RequireZeroLayoutQaIssues(VisualQaInspector::AuditInteractiveRects(menuWidgets), menuWidgets.size());

        const EditorToolbarLayout editorBar = ComputeEditorToolbarLayout(screenW, screenH);
        const std::array<QaWidgetRect, 12> editorWidgets = { {
            MakeInteractiveWidget("btnBack",        editorBar.btnBack),
            MakeInteractiveWidget("btnDiffPrev",    editorBar.btnDiffPrev),
            MakeInteractiveWidget("diffLabel",      editorBar.diffLabel),
            MakeInteractiveWidget("btnDiffNext",    editorBar.btnDiffNext),
            MakeInteractiveWidget("btnHeaderProps", editorBar.btnHeaderProps),
            MakeInteractiveWidget("btnSave",        editorBar.btnSave),
            MakeInteractiveWidget("btnExport",      editorBar.btnExport),
            MakeInteractiveWidget("btnPublish",     editorBar.btnPublish),
            MakeInteractiveWidget("btnPlay",        editorBar.btnPlay),
            MakeInteractiveWidget("btnPreview",     editorBar.btnPreview),
            MakeInteractiveWidget("btnUndo",        editorBar.btnUndo),
            MakeInteractiveWidget("btnDoctor",      editorBar.btnDoctor),
        } };
        RequireZeroLayoutQaIssues(VisualQaInspector::AuditInteractiveRects(editorWidgets), editorWidgets.size());

        // 4. SolveHorizontalToolbar within safe-aspect viewport
        const LayoutRect barBounds{
            safeVp.x + 0.02f * safeVp.width,
            0.008f,
            0.96f * safeVp.width,
            0.040f
        };
        const std::vector<LayoutRect> solvedSlots = SolveHorizontalToolbar(barBounds, kToolbarSpecs, 0.006f, 0.008f);
        REQUIRE(solvedSlots.size() == kToolbarSpecs.size());

        std::vector<QaWidgetRect> toolbarWidgets;
        toolbarWidgets.reserve(solvedSlots.size());
        for (std::size_t idx = 0U; idx < solvedSlots.size(); ++idx)
        {
            toolbarWidgets.push_back(MakeInteractiveWidget("toolbar_slot_" + std::to_string(idx), solvedSlots[idx]));
        }
        RequireZeroLayoutQaIssues(VisualQaInspector::AuditInteractiveRects(toolbarWidgets), toolbarWidgets.size());
    }

    // 5. Monotonic 4K StageVfxProfile scaling across 540p -> 720p -> 1080p -> 1440p/UWQHD -> 4K UHD
    const StageVfxParams vfx540  = ComputeStageVfxProfile(StageVfxInputs{  960,  540, 100, false, false, false });
    const StageVfxParams vfx720  = ComputeStageVfxProfile(StageVfxInputs{ 1280,  720, 100, false, false, false });
    const StageVfxParams vfx1080 = ComputeStageVfxProfile(StageVfxInputs{ 1920, 1080, 100, false, false, false });
    const StageVfxParams vfx1440 = ComputeStageVfxProfile(StageVfxInputs{ 2560, 1440, 100, false, false, false });
    const StageVfxParams vfxUw   = ComputeStageVfxProfile(StageVfxInputs{ 3440, 1440, 100, false, false, false });
    const StageVfxParams vfx2160 = ComputeStageVfxProfile(StageVfxInputs{ 3840, 2160, 100, false, false, false });

    REQUIRE(vfx2160.sliderSubdivisions >= vfx1440.sliderSubdivisions);
    REQUIRE(vfx1440.sliderSubdivisions >= vfx1080.sliderSubdivisions);
    REQUIRE(vfx1080.sliderSubdivisions >= vfx720.sliderSubdivisions);
    REQUIRE(vfx720.sliderSubdivisions >= vfx540.sliderSubdivisions);
    REQUIRE(vfx2160.sliderSubdivisions > vfx720.sliderSubdivisions);
    REQUIRE(vfxUw.sliderSubdivisions == vfx1440.sliderSubdivisions);

    REQUIRE(vfx2160.approachRingSegments >= vfx1440.approachRingSegments);
    REQUIRE(vfx1440.approachRingSegments >= vfx1080.approachRingSegments);
    REQUIRE(vfx1080.approachRingSegments >= vfx720.approachRingSegments);
    REQUIRE(vfx2160.linkArcSamples >= vfx1080.linkArcSamples);
    REQUIRE(vfx1080.linkArcSamples >= vfx720.linkArcSamples);

    // 6. 4K HUD GlyphAtlas packing & 256px CoverCache downsampling sanity
    const std::vector<std::uint32_t> hudCodepoints = GetDefaultHudAtlasCodepoints();
    REQUIRE(hudCodepoints.size() == 95U);
    std::vector<GlyphPackInput> glyphInputs;
    glyphInputs.reserve(hudCodepoints.size());
    for (const std::uint32_t cp : hudCodepoints)
    {
        glyphInputs.push_back(GlyphPackInput{ cp, 28, 52, 30 });
    }
    const GlyphPackResult atlasPack = PackGlyphRects(glyphInputs, 1024, 1024, 2);
    REQUIRE(atlasPack.ok);
    REQUIRE(atlasPack.glyphs.size() == 95U);

    const CoverCacheSourceMeta coverMeta{ "resources/charts/shattered_threshold_omega/cover.png", 262144ULL, 1733356800LL, 256 };
    REQUIRE(!ComputeCoverCacheKey(coverMeta).empty());
    const std::vector<std::uint8_t> srcRgba(16U * 16U * 4U, 200U);
    const std::vector<std::uint8_t> thumbRgba = DownsampleRgbaCoverSquare(srcRgba.data(), 16, 16, 8);
    REQUIRE(thumbRgba.size() == 8U * 8U * 4U);
}

TEST_CASE("v5.0.0 Gate 2: Multi-frame ICO binary headers, 44 UIIcon PNGs, and Inno Setup associations",
          "[v500][gate][icons][ico][installer]")
{
    // 1. Multi-frame ICO binary headers & frame payload offsets (16, 24, 32, 48, 64, 128, 256)
    const fs::path appIcoPath   = Utf8ToPath(SAKURA_SOURCE_DIR "/resources/images/sakura.ico");
    const fs::path chartIcoPath = Utf8ToPath(SAKURA_SOURCE_DIR "/resources/images/sakura_chart.ico");

    std::string appIcoBytes;
    std::string chartIcoBytes;
    VerifyIcoBinaryHeaderAndFrames(appIcoPath, appIcoBytes);
    VerifyIcoBinaryHeaderAndFrames(chartIcoPath, chartIcoBytes);
    REQUIRE(appIcoBytes != chartIcoBytes);

    // 2. All 44 semantic UI icons exist under SAKURA_SOURCE_DIR and start with valid 8-byte PNG signature
    const fs::path repoRoot = Utf8ToPath(SAKURA_SOURCE_DIR);
    static_assert(sakura::ui::kIconCount == 44U);
    const auto& allIcons = sakura::ui::GetAllIcons();
    REQUIRE(allIcons.size() == 44U);

    for (const auto& iconMeta : allIcons)
    {
        REQUIRE(iconMeta.id != sakura::ui::IconId::None);
        REQUIRE(!iconMeta.slug.empty());
        REQUIRE(!iconMeta.assetPath.empty());
        REQUIRE(!iconMeta.a11yLabel.empty());

        const fs::path iconPath = repoRoot / Utf8ToPath(iconMeta.assetPath);
        REQUIRE(fs::is_regular_file(iconPath));

        std::string pngBytes;
        REQUIRE(sakura::utils::ReadFileBytes(iconPath, pngBytes));
        REQUIRE(StartsWithPngSignature(pngBytes));
    }

    const LayoutRect iconSquare = ComputeSquareIconRect(LayoutRect{ 0.10f, 0.10f, 0.08f, 0.05f }, 3840, 2160, 1.0f);
    REQUIRE_THAT(iconSquare.width * 3840.0f, WithinAbs(iconSquare.height * 2160.0f, 1e-2));

    // 3. Windows resource manifest (sakura.rc) & Inno Setup file associations (sakura.iss)
    std::string rcBytes;
    REQUIRE(sakura::utils::ReadFileBytes(Utf8ToPath(SAKURA_SOURCE_DIR "/resources/windows/sakura.rc"), rcBytes));

    bool rcHasAppIco   = false;
    bool rcHasChartIco = false;
    for (const std::string_view line : SplitNonEmptyLines(rcBytes))
    {
        if (line.starts_with("//"))
        {
            continue;
        }
        if (line.find("ICON") != std::string_view::npos &&
            line.find("sakura.ico") != std::string_view::npos &&
            line.find("sakura_chart.ico") == std::string_view::npos)
        {
            rcHasAppIco = true;
        }
        if (line.find("ICON") != std::string_view::npos &&
            line.find("sakura_chart.ico") != std::string_view::npos)
        {
            rcHasChartIco = true;
        }
    }
    REQUIRE(rcHasAppIco);
    REQUIRE(rcHasChartIco);

    std::string issBytes;
    REQUIRE(sakura::utils::ReadFileBytes(Utf8ToPath(SAKURA_SOURCE_DIR "/installer/sakura.iss"), issBytes));

    bool hasChangesAssociations = false;
    bool hasSakuraPkgAssoc      = false;
    bool hasSakuraPkgIconIndex1 = false;
    bool hasPezAssoc            = false;
    bool hasOszAssoc            = false;
    bool hasSmAssoc             = false;

    for (const std::string_view line : SplitNonEmptyLines(issBytes))
    {
        if (line.front() == ';')
        {
            continue;
        }
        if (line == "ChangesAssociations=yes")
        {
            hasChangesAssociations = true;
        }
        if (line.find(".sakura") != std::string_view::npos &&
            line.find("SakuraChartPackage") != std::string_view::npos)
        {
            hasSakuraPkgAssoc = true;
        }
        if (line.find("SakuraChartPackage") != std::string_view::npos &&
            line.find("DefaultIcon") != std::string_view::npos &&
            line.find(",1") != std::string_view::npos)
        {
            hasSakuraPkgIconIndex1 = true;
        }
        if (line.find(".pez") != std::string_view::npos &&
            line.find("SakuraExternalChartPackage") != std::string_view::npos)
        {
            hasPezAssoc = true;
        }
        if (line.find(".osz") != std::string_view::npos &&
            line.find("SakuraExternalChartPackage") != std::string_view::npos)
        {
            hasOszAssoc = true;
        }
        if (line.find(".sm") != std::string_view::npos &&
            line.find("SakuraExternalChartPackage") != std::string_view::npos)
        {
            hasSmAssoc = true;
        }
    }

    REQUIRE(hasChangesAssociations);
    REQUIRE(hasSakuraPkgAssoc);
    REQUIRE(hasSakuraPkgIconIndex1);
    REQUIRE(hasPezAssoc);
    REQUIRE(hasOszAssoc);
    REQUIRE(hasSmAssoc);
}

TEST_CASE("v5.0.0 Gate 3: Updater v4.9.0 -> v5.0.0 SHA-256 staging, hot-swap userdata protection, and tamper rejection",
          "[v500][gate][updater][sha256]")
{
    // 1. SemVer ordering verification
    const auto semV490    = SemVer::Parse("v4.9.0");
    const auto semV500Rc1 = SemVer::Parse("v5.0.0-rc.1");
    const auto semV500    = SemVer::Parse("v5.0.0");
    const auto semPlain5  = SemVer::Parse("5.0.0");
    REQUIRE(semV490.has_value());
    REQUIRE(semV500Rc1.has_value());
    REQUIRE(semV500.has_value());
    REQUIRE(semPlain5.has_value());
    REQUIRE(*semV490 < *semV500);
    REQUIRE(*semV490 < *semV500Rc1);
    REQUIRE(*semV500Rc1 < *semV500);
    REQUIRE(*semV500 == *semPlain5);
    REQUIRE(!(*semV500 < *semV490));

    // 2. Synthetic v5.0.0 portable release ZIP, SHA-256 staging, userdata protection, and 1-byte tamper rejection
    fs::path createdTempDir;
    {
        ScopedV500TempDir temp;
        createdTempDir = temp.dir;
        REQUIRE(fs::is_directory(temp.dir));

        const fs::path zipSrcRoot = temp.dir / "zip_src";
        const fs::path innerRoot  = zipSrcRoot / "Sakura-v5.0.0-windows-x64";
        std::error_code ec;
        fs::create_directories(innerRoot, ec);
        REQUIRE(!ec);
        REQUIRE(sakura::utils::AtomicWrite(innerRoot / "Sakura.exe", "MZ-SAKURA-PORTABLE-V500-ULTIMATE-EXE"));
        REQUIRE(sakura::utils::AtomicWrite(
            innerRoot / "VERSION.json",
            R"({"version":"5.0.0","channel":"stable"})"));

        const fs::path zipArchivePath = temp.dir / "Sakura-v5.0.0-win64.zip";
        REQUIRE(sakura::utils::CreateZipArchive(zipSrcRoot, zipArchivePath));

        std::string zipBinary;
        REQUIRE(sakura::utils::ReadFileBytes(zipArchivePath, zipBinary));
        REQUIRE(zipBinary.size() > 32U);

        const std::string realZipSha256 = sakura::utils::ComputeSha256Hex(zipBinary);
        REQUIRE(realZipSha256.size() == 64U);

        const std::string zipUrl   = "https://updates.sakura.test/v5.0.0/Sakura-v5.0.0-win64.zip";
        const std::string setupUrl = "https://updates.sakura.test/v5.0.0/Sakura-v5.0.0-win64-setup.exe";
        const std::string sumsUrl  = "https://updates.sakura.test/v5.0.0/Sakura-v5.0.0-SHA256SUMS.txt";

        const nlohmann::json releasePayload = {
            { "tag_name", "v5.0.0" },
            { "html_url", "https://github.com/StevenLee147/Sakura/releases/tag/v5.0.0" },
            { "body", "Sakura v5.0.0 Ultimate Native 4K & Flagship Polish Release" },
            { "assets", nlohmann::json::array({
                { { "name", "Sakura-v5.0.0-win64.zip" },       { "browser_download_url", zipUrl } },
                { { "name", "Sakura-v5.0.0-win64-setup.exe" }, { "browser_download_url", setupUrl } },
                { { "name", "Sakura-v5.0.0-SHA256SUMS.txt" },  { "browser_download_url", sumsUrl } }
            }) }
        };

        const UpdateCheckResult check = Updater::ParseReleaseJson(releasePayload.dump(), "v4.9.0");
        REQUIRE(check.ok);
        REQUIRE(check.hasUpdate);
        REQUIRE(check.latestVer == "v5.0.0");
        REQUIRE(check.portableZipUrl == zipUrl);
        REQUIRE(check.installerExeUrl == setupUrl);
        REQUIRE(check.sha256SumsUrl == sumsUrl);

        const UpdateCheckResult alreadyLatest = Updater::ParseReleaseJson(releasePayload.dump(), "v5.0.0");
        REQUIRE(alreadyLatest.ok);
        REQUIRE(!alreadyLatest.hasUpdate);

        auto transport      = std::make_shared<MockV500HttpTransport>();
        transport->sumsUrl  = sumsUrl;
        transport->sumsBody = realZipSha256 + " *Sakura-v5.0.0-win64.zip\r\n";
        transport->zipUrl   = zipUrl;
        transport->zipBody  = zipBinary;

        const fs::path appDir       = temp.dir / "live_app";
        const fs::path stagingOkDir = temp.dir / "staging_v500_ok";
        fs::create_directories(appDir / "userdata", ec);
        REQUIRE(sakura::utils::AtomicWrite(appDir / "userdata" / "sakura.db", "SQLITE3-PLAYER-DATA"));

        float lastProgress = 0.0f;
        const StagedUpdateResult ok = Updater::GetInstance().DownloadAndStageUpdate(
            check,
            UpdateInstallMode::Portable,
            appDir,
            stagingOkDir,
            transport,
            [&lastProgress](float p) { lastProgress = p; },
            5000U);

        REQUIRE(ok.ok && ok.sha256Verified);
        REQUIRE(ok.sha256Hex == realZipSha256);
        REQUIRE_THAT(lastProgress, WithinAbs(1.0, 1e-4));
        REQUIRE(!ok.payloadPath.empty());
        REQUIRE(fs::is_regular_file(fs::path(ok.payloadPath) / "Sakura.exe"));
        REQUIRE(fs::is_regular_file(fs::path(ok.payloadPath) / "VERSION.json"));
        REQUIRE(!ok.scriptPath.empty());
        REQUIRE(fs::is_regular_file(fs::path(ok.scriptPath)));

        const std::string hotSwapPs1 = Updater::BuildHotSwapPowerShellScript(
            5000U,
            appDir,
            fs::path(ok.payloadPath),
            UpdateInstallMode::Portable,
            true);
        REQUIRE(hotSwapPs1.find("userdata") != std::string::npos);
        REQUIRE(hotSwapPs1.find("portable.txt") != std::string::npos);
        REQUIRE(hotSwapPs1.find(".update_backup") != std::string::npos);
        REQUIRE(hotSwapPs1.find("5000") != std::string::npos);
        REQUIRE(hotSwapPs1.find("Sakura.exe") != std::string::npos);

        std::string writtenScript;
        REQUIRE(sakura::utils::ReadFileBytes(fs::path(ok.scriptPath), writtenScript));
        REQUIRE(writtenScript.find("userdata") != std::string::npos);

        // 1-byte corrupted ZIP payload must fail SHA-256 verification and clean up staging artifacts
        std::string corruptedZip = zipBinary;
        corruptedZip[corruptedZip.size() / 2U] = static_cast<char>(
            static_cast<unsigned char>(corruptedZip[corruptedZip.size() / 2U]) ^ 0xFFU);
        REQUIRE(corruptedZip != zipBinary);
        REQUIRE(sakura::utils::ComputeSha256Hex(corruptedZip) != realZipSha256);

        transport->zipBody = corruptedZip;
        const fs::path stagingBadDir = temp.dir / "staging_v500_corrupted";
        const StagedUpdateResult bad = Updater::GetInstance().DownloadAndStageUpdate(
            check,
            UpdateInstallMode::Portable,
            appDir,
            stagingBadDir,
            transport,
            {},
            5000U);

        REQUIRE(!bad.ok && !bad.sha256Verified);
        REQUIRE(!bad.error.empty());
        REQUIRE(!fs::exists(stagingBadDir / "Sakura-v5.0.0-win64.zip"));
    }
    REQUIRE(!fs::exists(createdTempDir));
}

TEST_CASE("v5.0.0 Gate 4: Core UI corpus, 21 built-in charts, and 5 flagship docs pass strict UTF-8 zero-garble audit",
          "[v500][gate][utf8][corpus][docs]")
{
    // 1. Core UI corpus strict UTF-8 & glyph-callback audit
    const auto& coreCorpus = VisualQaInspector::GetCoreUiCorpus();
    REQUIRE(!coreCorpus.empty());
    const QaCorpusAuditResult coreAudit = VisualQaInspector::AuditGlyphAndUtf8Corpus(
        coreCorpus,
        [](std::uint32_t) { return true; });
    REQUIRE(coreAudit.ok);
    REQUIRE(coreAudit.scannedStrings == static_cast<int>(coreCorpus.size()));
    REQUIRE(coreAudit.checkedCodepoints > 0);
    REQUIRE(coreAudit.issues.empty());

    // 2. All 21 built-in charts under resources/charts pass strict UTF-8 & JSON string audit
    const fs::path chartsDir = Utf8ToPath(SAKURA_SOURCE_DIR "/resources/charts");
    REQUIRE(fs::is_directory(chartsDir));

    std::size_t builtinChartCount = 0U;
    std::error_code dirEc;
    for (fs::directory_iterator it(chartsDir, dirEc); !dirEc && it != fs::directory_iterator{}; it.increment(dirEc))
    {
        std::error_code subEc;
        if (it->is_directory(subEc) && !subEc &&
            fs::is_regular_file(it->path() / Utf8ToPath("info.json"), subEc) && !subEc)
        {
            ++builtinChartCount;
        }
    }
    REQUIRE(builtinChartCount >= 21U);

    const QaCorpusAuditResult chartsAudit = VisualQaInspector::AuditChartsDirectory(
        chartsDir,
        [](std::uint32_t) { return true; });
    REQUIRE(chartsAudit.ok);
    REQUIRE(chartsAudit.scannedStrings > 50);
    REQUIRE(chartsAudit.checkedCodepoints > 0);
    REQUIRE(chartsAudit.issues.empty());

    // 3. Raw byte UTF-8 zero-garble audit across all 5 flagship documentation files
    constexpr std::array<std::string_view, 5> kFlagshipDocs = {
        "README.md",
        "doc/ROADMAP.md",
        "doc/PLAYER_GUIDE.md",
        "doc/ARCHITECTURE.md",
        "doc/CHART_FORMAT_SPEC.md",
    };

    const fs::path repoRoot = Utf8ToPath(SAKURA_SOURCE_DIR);
    std::vector<std::pair<std::string, std::string>> docEntries;
    docEntries.reserve(kFlagshipDocs.size());

    for (const std::string_view relDoc : kFlagshipDocs)
    {
        const fs::path docPath = repoRoot / Utf8ToPath(relDoc);
        REQUIRE(fs::is_regular_file(docPath));

        std::string rawDocBytes;
        REQUIRE(sakura::utils::ReadFileBytes(docPath, rawDocBytes));
        REQUIRE(!rawDocBytes.empty());
        docEntries.emplace_back(std::string(relDoc), std::move(rawDocBytes));
    }

    const QaCorpusAuditResult docsAudit = VisualQaInspector::AuditGlyphAndUtf8Corpus(
        docEntries,
        [](std::uint32_t) { return true; });
    REQUIRE(docsAudit.ok);
    REQUIRE(docsAudit.scannedStrings == static_cast<int>(kFlagshipDocs.size()));
    REQUIRE(docsAudit.checkedCodepoints > 1000);
    REQUIRE(docsAudit.issues.empty());
}
