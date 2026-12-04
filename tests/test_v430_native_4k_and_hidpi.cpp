// tests/test_v430_native_4k_and_hidpi.cpp — v4.3.0 Per-Monitor V2 HiDPI coordinate engine, 4K adaptive tessellation & 4K UHD visual asset/manifest audit
// Pure C++20 cross-platform unit tests (zero SDL headers/dependencies; Windows MSVC & Linux ci-linux GCC compatible)

#include "test_framework.h"

#include "core/dpi_scale.h"
#include "utils/utf8_path.h"

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace fs = std::filesystem;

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

bool ReadBe32(std::string_view data, std::size_t offset, std::uint32_t& out) noexcept
{
    if (offset > data.size() || data.size() - offset < 4U)
        return false;
    const auto b0 = static_cast<std::uint32_t>(static_cast<std::uint8_t>(data[offset]));
    const auto b1 = static_cast<std::uint32_t>(static_cast<std::uint8_t>(data[offset + 1U]));
    const auto b2 = static_cast<std::uint32_t>(static_cast<std::uint8_t>(data[offset + 2U]));
    const auto b3 = static_cast<std::uint32_t>(static_cast<std::uint8_t>(data[offset + 3U]));
    out = (b0 << 24U) | (b1 << 16U) | (b2 << 8U) | b3;
    return true;
}

constexpr std::array<std::uint8_t, 8> kPngSignature = {
    0x89U, 0x50U, 0x4EU, 0x47U, 0x0DU, 0x0AU, 0x1AU, 0x0AU
};

bool HasPngSignature(std::string_view data) noexcept
{
    if (data.size() < kPngSignature.size())
        return false;
    for (std::size_t i = 0; i < kPngSignature.size(); ++i)
    {
        if (static_cast<std::uint8_t>(data[i]) != kPngSignature[i])
            return false;
    }
    return true;
}

bool IsAsciiChunkTag(std::string_view tag) noexcept
{
    if (tag.size() != 4U)
        return false;
    for (const char ch : tag)
    {
        const bool upper = (ch >= 'A' && ch <= 'Z');
        const bool lower = (ch >= 'a' && ch <= 'z');
        if (!upper && !lower)
            return false;
    }
    return true;
}

struct PngIhdrInfo
{
    std::uint32_t width             = 0;
    std::uint32_t height            = 0;
    std::uint8_t  bitDepth          = 0;
    std::uint8_t  colorType         = 0;
    std::uint8_t  compressionMethod = 0;
    std::uint8_t  filterMethod      = 0;
    std::uint8_t  interlaceMethod   = 0;
    std::size_t   idatChunkCount    = 0;
    std::size_t   idatPayloadBytes  = 0;
    bool          hasIhdr           = false;
    bool          hasIend           = false;
};

bool ParsePngIhdrAndChunks(std::string_view data, PngIhdrInfo& out) noexcept
{
    out = PngIhdrInfo{};
    if (!HasPngSignature(data))
        return false;

    std::size_t pos = kPngSignature.size();
    while (pos < data.size())
    {
        if (data.size() - pos < 12U)
            return false;

        std::uint32_t chunkLen = 0;
        if (!ReadBe32(data, pos, chunkLen) || chunkLen > 0x7FFFFFFFU)
            return false;

        const std::uint64_t totalChunkBytes = 12ULL + static_cast<std::uint64_t>(chunkLen);
        if (totalChunkBytes > static_cast<std::uint64_t>(data.size() - pos))
            return false;

        const std::string_view chunkType = data.substr(pos + 4U, 4U);
        if (!IsAsciiChunkTag(chunkType))
            return false;

        const std::size_t payloadPos = pos + 8U;
        if (!out.hasIhdr)
        {
            if (chunkType != "IHDR" || chunkLen != 13U)
                return false;
            if (!ReadBe32(data, payloadPos, out.width) ||
                !ReadBe32(data, payloadPos + 4U, out.height))
            {
                return false;
            }
            if (out.width == 0U || out.height == 0U)
                return false;

            out.bitDepth          = static_cast<std::uint8_t>(data[payloadPos + 8U]);
            out.colorType         = static_cast<std::uint8_t>(data[payloadPos + 9U]);
            out.compressionMethod = static_cast<std::uint8_t>(data[payloadPos + 10U]);
            out.filterMethod      = static_cast<std::uint8_t>(data[payloadPos + 11U]);
            out.interlaceMethod   = static_cast<std::uint8_t>(data[payloadPos + 12U]);
            out.hasIhdr           = true;
        }
        else if (chunkType == "IHDR")
        {
            return false;
        }
        else if (chunkType == "IDAT")
        {
            ++out.idatChunkCount;
            out.idatPayloadBytes += static_cast<std::size_t>(chunkLen);
        }
        else if (chunkType == "IEND")
        {
            if (chunkLen != 0U)
                return false;
            out.hasIend = true;
            break;
        }

        pos += static_cast<std::size_t>(totalChunkBytes);
    }

    return out.hasIhdr && out.hasIend && out.idatChunkCount >= 1U && out.idatPayloadBytes > 0U;
}

void RequirePngExactDimensions(const fs::path& repoRoot,
                               std::string_view relativeUtf8Path,
                               std::uint32_t expectedWidth,
                               std::uint32_t expectedHeight)
{
    std::string pngBytes;
    const fs::path fullPath = repoRoot / sakura::utils::Utf8ToPath(relativeUtf8Path);
    REQUIRE(sakura::utils::ReadFileBytes(fullPath, pngBytes));

    PngIhdrInfo info{};
    REQUIRE(ParsePngIhdrAndChunks(pngBytes, info));
    REQUIRE(info.width == expectedWidth);
    REQUIRE(info.height == expectedHeight);
    REQUIRE(info.bitDepth == 8U);
    REQUIRE(info.compressionMethod == 0U);
    REQUIRE(info.filterMethod == 0U);
}

} // namespace

TEST_CASE("v4.3.0 HiDPI Coordinate Engine: 100% to 250% Per-Monitor V2 logical-to-norm invariance", "[core][hidpi][dpi][v430]")
{
    using namespace sakura::core;

    struct DpiScaleCase
    {
        int   percent;
        int   logicalW;
        int   logicalH;
        int   pixelW;
        int   pixelH;
        float displayScale;
    };

    constexpr std::array<DpiScaleCase, 6> kDpiCases = { {
        { 100, 1920, 1080, 1920, 1080, 1.00f },
        { 125, 3072, 1728, 3840, 2160, 1.25f },
        { 150, 2560, 1440, 3840, 2160, 1.50f },
        { 175, 2194, 1234, 3840, 2160, 1.75f },
        { 200, 1920, 1080, 3840, 2160, 2.00f },
        { 250, 1536,  864, 3840, 2160, 2.50f },
    } };

    for (const auto& tc : kDpiCases)
    {
        const DpiMetrics metrics = BuildDpiMetrics(
            tc.logicalW, tc.logicalH, tc.pixelW, tc.pixelH, tc.displayScale, 1.0f);

        REQUIRE(metrics.logicalWidth == tc.logicalW);
        REQUIRE(metrics.logicalHeight == tc.logicalH);
        REQUIRE(metrics.pixelWidth == tc.pixelW);
        REQUIRE(metrics.pixelHeight == tc.pixelH);

        const float expectedDensity = static_cast<float>(tc.pixelW) / static_cast<float>(tc.logicalW);
        REQUIRE(std::fabs(metrics.pixelDensity - expectedDensity) < 1e-3f);
        REQUIRE(std::fabs(metrics.displayScale - tc.displayScale) < 1e-6f);
        REQUIRE(std::fabs(metrics.userUiScale - 1.0f) < 1e-6f);

        const auto lw = static_cast<float>(tc.logicalW);
        const auto lh = static_cast<float>(tc.logicalH);

        // Top-left corner (0, 0) -> (0.0f, 0.0f)
        const DpiNormPoint topLeft = LogicalEventToNorm(0.0f, 0.0f, metrics);
        REQUIRE(std::fabs(topLeft.x - 0.0f) < 1e-6f);
        REQUIRE(std::fabs(topLeft.y - 0.0f) < 1e-6f);

        // Top-right & bottom-left corners
        const DpiNormPoint topRight = LogicalEventToNorm(lw, 0.0f, metrics);
        REQUIRE(std::fabs(topRight.x - 1.0f) < 1e-6f);
        REQUIRE(std::fabs(topRight.y - 0.0f) < 1e-6f);

        const DpiNormPoint bottomLeft = LogicalEventToNorm(0.0f, lh, metrics);
        REQUIRE(std::fabs(bottomLeft.x - 0.0f) < 1e-6f);
        REQUIRE(std::fabs(bottomLeft.y - 1.0f) < 1e-6f);

        // Bottom-right corner (logicalW, logicalH) -> (1.0f, 1.0f)
        const DpiNormPoint bottomRight = LogicalEventToNorm(lw, lh, metrics);
        REQUIRE(std::fabs(bottomRight.x - 1.0f) < 1e-6f);
        REQUIRE(std::fabs(bottomRight.y - 1.0f) < 1e-6f);

        // Window center -> (0.5f, 0.5f)
        const DpiNormPoint center = LogicalEventToNorm(0.5f * lw, 0.5f * lh, metrics);
        REQUIRE(std::fabs(center.x - 0.5f) < 1e-6f);
        REQUIRE(std::fabs(center.y - 0.5f) < 1e-6f);

        // Right-hand mouse playfield target (0.70f * logicalW, 0.49f * logicalH) -> (0.70f, 0.49f)
        const DpiNormPoint playfieldTarget = LogicalEventToNorm(0.70f * lw, 0.49f * lh, metrics);
        REQUIRE(std::fabs(playfieldTarget.x - 0.70f) < 1e-6f);
        REQUIRE(std::fabs(playfieldTarget.y - 0.49f) < 1e-6f);

        // Relative mouse deltas in logical space -> normalized deltas
        const DpiNormPoint zeroDelta = LogicalDeltaToNorm(0.0f, 0.0f, metrics);
        REQUIRE(std::fabs(zeroDelta.x - 0.0f) < 1e-6f);
        REQUIRE(std::fabs(zeroDelta.y - 0.0f) < 1e-6f);

        const DpiNormPoint relDelta = LogicalDeltaToNorm(0.25f * lw, -0.125f * lh, metrics);
        REQUIRE(std::fabs(relDelta.x - 0.25f) < 1e-6f);
        REQUIRE(std::fabs(relDelta.y - (-0.125f)) < 1e-6f);
    }

    // userUiScale strict clamping to [0.85f, 1.30f]
    REQUIRE(std::fabs(BuildDpiMetrics(1920, 1080, 3840, 2160, 2.0f, 0.10f).userUiScale - 0.85f) < 1e-6f);
    REQUIRE(std::fabs(BuildDpiMetrics(1920, 1080, 3840, 2160, 2.0f, 0.84f).userUiScale - 0.85f) < 1e-6f);
    REQUIRE(std::fabs(BuildDpiMetrics(1920, 1080, 3840, 2160, 2.0f, 0.85f).userUiScale - 0.85f) < 1e-6f);
    REQUIRE(std::fabs(BuildDpiMetrics(1920, 1080, 3840, 2160, 2.0f, 1.00f).userUiScale - 1.00f) < 1e-6f);
    REQUIRE(std::fabs(BuildDpiMetrics(1920, 1080, 3840, 2160, 2.0f, 1.18f).userUiScale - 1.18f) < 1e-6f);
    REQUIRE(std::fabs(BuildDpiMetrics(1920, 1080, 3840, 2160, 2.0f, 1.30f).userUiScale - 1.30f) < 1e-6f);
    REQUIRE(std::fabs(BuildDpiMetrics(1920, 1080, 3840, 2160, 2.0f, 1.31f).userUiScale - 1.30f) < 1e-6f);
    REQUIRE(std::fabs(BuildDpiMetrics(1920, 1080, 3840, 2160, 2.0f, 3.00f).userUiScale - 1.30f) < 1e-6f);

    // Zero and negative dimensions clamp safely (>= 1) without division by zero or NaN/Inf
    const DpiMetrics zeroMetrics = BuildDpiMetrics(0, 0, 0, 0, 0.0f, 0.25f);
    REQUIRE(zeroMetrics.logicalWidth >= 1);
    REQUIRE(zeroMetrics.logicalHeight >= 1);
    REQUIRE(zeroMetrics.pixelWidth >= 1);
    REQUIRE(zeroMetrics.pixelHeight >= 1);
    REQUIRE(std::isfinite(zeroMetrics.pixelDensity));
    REQUIRE(zeroMetrics.pixelDensity > 0.0f);
    REQUIRE(std::isfinite(zeroMetrics.displayScale));
    REQUIRE(zeroMetrics.displayScale > 0.0f);
    REQUIRE(std::fabs(zeroMetrics.userUiScale - 0.85f) < 1e-6f);

    const DpiNormPoint safeZeroNorm  = LogicalEventToNorm(120.0f, 80.0f, zeroMetrics);
    const DpiNormPoint safeZeroDelta = LogicalDeltaToNorm(16.0f, -8.0f, zeroMetrics);
    REQUIRE(std::isfinite(safeZeroNorm.x));
    REQUIRE(std::isfinite(safeZeroNorm.y));
    REQUIRE(std::isfinite(safeZeroDelta.x));
    REQUIRE(std::isfinite(safeZeroDelta.y));

    const DpiMetrics negMetrics = BuildDpiMetrics(-1920, -1080, -3840, -2160, -2.0f, 5.0f);
    REQUIRE(negMetrics.logicalWidth >= 1);
    REQUIRE(negMetrics.logicalHeight >= 1);
    REQUIRE(negMetrics.pixelWidth >= 1);
    REQUIRE(negMetrics.pixelHeight >= 1);
    REQUIRE(std::isfinite(negMetrics.pixelDensity));
    REQUIRE(negMetrics.pixelDensity > 0.0f);
    REQUIRE(std::isfinite(negMetrics.displayScale));
    REQUIRE(negMetrics.displayScale > 0.0f);
    REQUIRE(std::fabs(negMetrics.userUiScale - 1.30f) < 1e-6f);

    const DpiNormPoint safeNegNorm  = LogicalEventToNorm(-10.0f, 25.0f, negMetrics);
    const DpiNormPoint safeNegDelta = LogicalDeltaToNorm(-4.0f, 4.0f, negMetrics);
    REQUIRE(std::isfinite(safeNegNorm.x));
    REQUIRE(std::isfinite(safeNegNorm.y));
    REQUIRE(std::isfinite(safeNegDelta.x));
    REQUIRE(std::isfinite(safeNegDelta.y));

    // SnapPixelCoord integer pixel-grid alignment for crisp 4K/QHD text
    REQUIRE(std::fabs(SnapPixelCoord(0.0f) - 0.0f) < 1e-6f);
    REQUIRE(std::fabs(SnapPixelCoord(1920.0f) - 1920.0f) < 1e-6f);
    REQUIRE(std::fabs(SnapPixelCoord(3839.24f) - 3839.0f) < 1e-6f);
    REQUIRE(std::fabs(SnapPixelCoord(2159.78f) - 2160.0f) < 1e-6f);
    REQUIRE(std::fabs(SnapPixelCoord(-14.2f) - (-14.0f)) < 1e-6f);
    REQUIRE(std::fabs(SnapPixelCoord(-14.8f) - (-15.0f)) < 1e-6f);

    for (int i = -200; i <= 200; ++i)
    {
        const float rawCoord = static_cast<float>(i) * 19.137f;
        const float snapped  = SnapPixelCoord(rawCoord);
        REQUIRE(std::isfinite(snapped));
        REQUIRE(std::fabs(snapped - std::trunc(snapped)) < 1e-6f);
        REQUIRE(std::fabs(snapped - rawCoord) <= 0.500001f);
    }
}

TEST_CASE("v4.3.0 4K Adaptive Tessellation & Stroke Clamping: monotonic bounded segments", "[core][renderer][tessellation][v430]")
{
    using namespace sakura::core;

    constexpr std::array<float, 4> kShortSides = { 720.0f, 1080.0f, 1440.0f, 2160.0f };
    constexpr std::array<float, 5> kNormRadii  = { 0.004f, 0.025f, 0.045f, 0.090f, 0.220f };

    for (const float normR : kNormRadii)
    {
        int prevSeg = 0;
        for (const float shortSide : kShortSides)
        {
            const int seg = ComputeAdaptiveArcSegments(normR * shortSide, 12, 160);
            REQUIRE(seg >= 12);
            REQUIRE(seg <= 160);
            REQUIRE((seg % 2) == 0);
            REQUIRE(seg >= prevSeg);
            prevSeg = seg;
        }
    }

    // Gameplay-scale circles and rings must tessellate noticeably smoother at 4K (2160p) than 720p
    const int noteSeg720p = ComputeAdaptiveArcSegments(0.030f * 720.0f, 12, 160);
    const int noteSeg4k   = ComputeAdaptiveArcSegments(0.030f * 2160.0f, 12, 160);
    REQUIRE(noteSeg4k > noteSeg720p);
    REQUIRE(noteSeg4k >= noteSeg720p + 4);

    const int haloSeg720p = ComputeAdaptiveArcSegments(0.045f * 720.0f, 12, 160);
    const int haloSeg4k   = ComputeAdaptiveArcSegments(0.045f * 2160.0f, 12, 160);
    REQUIRE(haloSeg4k > haloSeg720p);
    REQUIRE(haloSeg4k >= haloSeg720p + 4);

    // Continuous radius sweep: monotonic non-decreasing, strictly bounded, and even inside bounds
    int prevDefaultSeg = ComputeAdaptiveArcSegments(-25.0f, 12, 160);
    REQUIRE(prevDefaultSeg == 12);

    int prevCustomSeg = ComputeAdaptiveArcSegments(-25.0f, 16, 128);
    REQUIRE(prevCustomSeg == 16);

    for (int step = -20; step <= 1600; ++step)
    {
        const float pixelRadius = static_cast<float>(step) * 0.75f;

        const int segDefault = ComputeAdaptiveArcSegments(pixelRadius, 12, 160);
        REQUIRE(segDefault >= 12);
        REQUIRE(segDefault <= 160);
        REQUIRE((segDefault % 2) == 0);
        REQUIRE(segDefault >= prevDefaultSeg);
        prevDefaultSeg = segDefault;

        const int segCustom = ComputeAdaptiveArcSegments(pixelRadius, 16, 128);
        REQUIRE(segCustom >= 16);
        REQUIRE(segCustom <= 128);
        REQUIRE((segCustom % 2) == 0);
        REQUIRE(segCustom >= prevCustomSeg);
        prevCustomSeg = segCustom;

        const int segOddBounds = ComputeAdaptiveArcSegments(pixelRadius, 15, 95);
        REQUIRE(segOddBounds >= 15);
        REQUIRE(segOddBounds <= 95);
        if (segOddBounds > 15 && segOddBounds < 95)
            REQUIRE((segOddBounds % 2) == 0);
    }

    REQUIRE(ComputeAdaptiveArcSegments(0.0f, 12, 160) == 12);
    REQUIRE(ComputeAdaptiveArcSegments(2400.0f, 12, 160) == 160);

    // ClampMinStrokePixels physical pixel floor enforcement (>= 1.0f by default)
    REQUIRE(std::fabs(ClampMinStrokePixels(-3.0f) - 1.0f) < 1e-6f);
    REQUIRE(std::fabs(ClampMinStrokePixels(0.0f) - 1.0f) < 1e-6f);
    REQUIRE(std::fabs(ClampMinStrokePixels(0.36f) - 1.0f) < 1e-6f);
    REQUIRE(std::fabs(ClampMinStrokePixels(0.99f) - 1.0f) < 1e-6f);
    REQUIRE(std::fabs(ClampMinStrokePixels(1.0f) - 1.0f) < 1e-6f);
    REQUIRE(std::fabs(ClampMinStrokePixels(2.16f) - 2.16f) < 1e-5f);
    REQUIRE(std::fabs(ClampMinStrokePixels(5.50f) - 5.50f) < 1e-5f);

    REQUIRE(std::fabs(ClampMinStrokePixels(0.60f, 1.5f) - 1.5f) < 1e-6f);
    REQUIRE(std::fabs(ClampMinStrokePixels(2.75f, 1.5f) - 2.75f) < 1e-5f);
}

TEST_CASE("v4.3.0 4K UHD Visual Assets & Manifest Audit: 3840x2160 backdrop, 512px emblems, PerMonitorV2", "[assets][4k][hidpi][manifest][v430]")
{
    const fs::path repoRoot = GetRepoRootPath();

    // Native 4K UHD (3840x2160) master backdrop
    RequirePngExactDimensions(
        repoRoot, "resources/images/backgrounds/moonlit_sakura_bg.png", 3840U, 2160U);

    // 512x512 crest and grade rank emblems
    RequirePngExactDimensions(
        repoRoot, "resources/images/ui/sakura_crest.png", 512U, 512U);

    constexpr std::array<std::string_view, 6> kRankEmblems = {
        "resources/images/ui/rank_ss.png",
        "resources/images/ui/rank_s.png",
        "resources/images/ui/rank_a.png",
        "resources/images/ui/rank_b.png",
        "resources/images/ui/rank_c.png",
        "resources/images/ui/rank_d.png",
    };
    for (const std::string_view emblemPath : kRankEmblems)
    {
        RequirePngExactDimensions(repoRoot, emblemPath, 512U, 512U);
    }

    // High-density 4K particle sprites
    RequirePngExactDimensions(
        repoRoot, "resources/images/particles/petal_primary.png", 256U, 256U);
    RequirePngExactDimensions(
        repoRoot, "resources/images/particles/petal_slender.png", 256U, 256U);
    RequirePngExactDimensions(
        repoRoot, "resources/images/particles/glow_streak.png", 768U, 192U);

    // Windows application manifest must declare PerMonitorV2 DPI awareness and UTF-8 code page
    std::string manifestText;
    REQUIRE(sakura::utils::ReadFileBytes(
        repoRoot / sakura::utils::Utf8ToPath("resources/windows/sakura.manifest"),
        manifestText));
    REQUIRE(!manifestText.empty());
    REQUIRE(manifestText.find("PerMonitorV2") != std::string::npos);
    REQUIRE(manifestText.find("UTF-8") != std::string::npos);
}
