// tests/test_v420_icons_and_ui_atlas.cpp — v4.2.0 multi-frame ICO binary audit, 44-icon UI atlas verification & 1:1 square slot aspect math
// Pure C++20 cross-platform unit tests (zero SDL headers/dependencies; Windows MSVC & Linux ci-linux GCC compatible)

#include "test_framework.h"

#include "ui/icon_catalog.h"
#include "utils/utf8_path.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <set>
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

bool ReadLe16(std::string_view data, std::size_t offset, std::uint16_t& out) noexcept
{
    if (offset > data.size() || data.size() - offset < 2U)
        return false;
    const auto b0 = static_cast<std::uint16_t>(static_cast<std::uint8_t>(data[offset]));
    const auto b1 = static_cast<std::uint16_t>(static_cast<std::uint8_t>(data[offset + 1U]));
    out = static_cast<std::uint16_t>(b0 | static_cast<std::uint16_t>(b1 << 8U));
    return true;
}

bool ReadLe32(std::string_view data, std::size_t offset, std::uint32_t& out) noexcept
{
    if (offset > data.size() || data.size() - offset < 4U)
        return false;
    const auto b0 = static_cast<std::uint32_t>(static_cast<std::uint8_t>(data[offset]));
    const auto b1 = static_cast<std::uint32_t>(static_cast<std::uint8_t>(data[offset + 1U]));
    const auto b2 = static_cast<std::uint32_t>(static_cast<std::uint8_t>(data[offset + 2U]));
    const auto b3 = static_cast<std::uint32_t>(static_cast<std::uint8_t>(data[offset + 3U]));
    out = b0 | (b1 << 8U) | (b2 << 16U) | (b3 << 24U);
    return true;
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

struct ParsedPngInfo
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
    bool          exactEndAtIend    = false;
};

bool ParsePngStructure(std::string_view data, ParsedPngInfo& out) noexcept
{
    out = ParsedPngInfo{};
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
            out.hasIend        = true;
            pos               += 12U;
            out.exactEndAtIend = (pos == data.size());
            break;
        }

        pos += static_cast<std::size_t>(totalChunkBytes);
    }

    return out.hasIhdr && out.hasIend && out.idatChunkCount >= 1U;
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
    std::size_t idx = 0;
    while (idx < line.size() && (line[idx] == ' ' || line[idx] == '\t'))
        ++idx;
    return line.substr(idx);
}

std::vector<std::string_view> SplitLines(std::string_view text)
{
    text = StripUtf8Bom(text);
    std::vector<std::string_view> lines;
    std::size_t start = 0;
    while (start <= text.size())
    {
        std::size_t end = text.find('\n', start);
        if (end == std::string_view::npos)
            end = text.size();
        std::string_view line = text.substr(start, end - start);
        if (!line.empty() && line.back() == '\r')
            line.remove_suffix(1U);
        lines.push_back(line);
        if (end == text.size())
            break;
        start = end + 1U;
    }
    return lines;
}

void AuditMultiFrameIco(const fs::path& icoPath, std::string& outBytes)
{
    outBytes.clear();
    REQUIRE(sakura::utils::ReadFileBytes(icoPath, outBytes));
    REQUIRE(outBytes.size() > 6U);

    std::uint16_t idReserved = 0xFFFFU;
    std::uint16_t idType     = 0U;
    std::uint16_t idCount    = 0U;
    REQUIRE(ReadLe16(outBytes, 0U, idReserved));
    REQUIRE(ReadLe16(outBytes, 2U, idType));
    REQUIRE(ReadLe16(outBytes, 4U, idCount));
    REQUIRE(idReserved == 0U);
    REQUIRE(idType == 1U);
    REQUIRE(idCount >= 7U);

    const std::size_t dirEndOffset = 6U + static_cast<std::size_t>(idCount) * 16U;
    REQUIRE(outBytes.size() >= dirEndOffset);

    std::set<std::uint32_t> presentSquareSizes;
    for (std::uint16_t i = 0; i < idCount; ++i)
    {
        const std::size_t entryPos = 6U + static_cast<std::size_t>(i) * 16U;
        const auto rawWidthByte  = static_cast<std::uint8_t>(outBytes[entryPos]);
        const auto rawHeightByte = static_cast<std::uint8_t>(outBytes[entryPos + 1U]);
        const std::uint32_t frameW = (rawWidthByte == 0U) ? 256U : static_cast<std::uint32_t>(rawWidthByte);
        const std::uint32_t frameH = (rawHeightByte == 0U) ? 256U : static_cast<std::uint32_t>(rawHeightByte);
        REQUIRE(frameW == frameH);

        std::uint32_t dwBytesInRes  = 0U;
        std::uint32_t dwImageOffset = 0U;
        REQUIRE(ReadLe32(outBytes, entryPos + 8U, dwBytesInRes));
        REQUIRE(ReadLe32(outBytes, entryPos + 12U, dwImageOffset));
        REQUIRE(dwBytesInRes > 40U);
        REQUIRE(static_cast<std::size_t>(dwImageOffset) >= dirEndOffset);
        REQUIRE(static_cast<std::uint64_t>(dwImageOffset) + static_cast<std::uint64_t>(dwBytesInRes) <=
                static_cast<std::uint64_t>(outBytes.size()));

        const std::string_view payload(
            outBytes.data() + static_cast<std::size_t>(dwImageOffset),
            static_cast<std::size_t>(dwBytesInRes));

        bool validPayload = false;
        if (HasPngSignature(payload))
        {
            ParsedPngInfo pngInfo{};
            if (ParsePngStructure(payload, pngInfo))
            {
                validPayload = (pngInfo.width == frameW) &&
                               (pngInfo.height == frameH) &&
                               (pngInfo.idatPayloadBytes > 0U);
            }
        }
        else if (payload.size() >= 40U)
        {
            std::uint32_t biSize     = 0U;
            std::uint32_t rawDibW    = 0U;
            std::uint32_t rawDibH    = 0U;
            std::uint16_t biBitCount = 0U;
            if (ReadLe32(payload, 0U, biSize) &&
                ReadLe32(payload, 4U, rawDibW) &&
                ReadLe32(payload, 8U, rawDibH) &&
                ReadLe16(payload, 14U, biBitCount))
            {
                const auto biWidth  = static_cast<std::int32_t>(rawDibW);
                const auto biHeight = static_cast<std::int32_t>(rawDibH);
                const bool widthOk  = (biWidth == static_cast<std::int32_t>(frameW));
                const bool heightOk = (biHeight == static_cast<std::int32_t>(frameH * 2U)) ||
                                      (biHeight == static_cast<std::int32_t>(frameH)) ||
                                      (biHeight == -static_cast<std::int32_t>(frameH));
                validPayload = (biSize == 40U) && (biBitCount == 32U) && widthOk && heightOk;
            }
        }
        REQUIRE(validPayload);
        presentSquareSizes.insert(frameW);
    }

    constexpr std::array<std::uint32_t, 7> kRequiredFrameSizes = {
        16U, 24U, 32U, 48U, 64U, 128U, 256U
    };
    for (const std::uint32_t reqSize : kRequiredFrameSizes)
    {
        REQUIRE(presentSquareSizes.count(reqSize) == 1U);
    }
}

} // namespace

TEST_CASE("v4.2.0 ICO Binary Audit: multi-frame sakura.ico, sakura_chart.ico, and 512px app_icon.png", "[ui][icons][ico][v420]")
{
    const fs::path repoRoot = GetRepoRootPath();

    std::string sakuraIcoBytes;
    std::string sakuraChartIcoBytes;
    AuditMultiFrameIco(repoRoot / sakura::utils::Utf8ToPath("resources/images/sakura.ico"), sakuraIcoBytes);
    AuditMultiFrameIco(repoRoot / sakura::utils::Utf8ToPath("resources/images/sakura_chart.ico"), sakuraChartIcoBytes);

    // Main launcher crest and .sakura chart archive crest must have distinct visual designs
    REQUIRE(sakuraIcoBytes != sakuraChartIcoBytes);

    // Audit 512x512 RGBA app_icon.png
    std::string appIconBytes;
    REQUIRE(sakura::utils::ReadFileBytes(
        repoRoot / sakura::utils::Utf8ToPath("resources/images/app_icon.png"),
        appIconBytes));
    ParsedPngInfo appIconPng{};
    REQUIRE(ParsePngStructure(appIconBytes, appIconPng));
    REQUIRE(appIconPng.exactEndAtIend);
    REQUIRE(appIconPng.width == 512U);
    REQUIRE(appIconPng.height == 512U);
    REQUIRE(appIconPng.bitDepth == 8U);
    REQUIRE(appIconPng.colorType == 6U);
    REQUIRE(appIconPng.idatPayloadBytes > 64U);

    // Verify resources/windows/sakura.rc binds 101 -> sakura.ico and 102 -> sakura_chart.ico
    std::string rcText;
    REQUIRE(sakura::utils::ReadFileBytes(
        repoRoot / sakura::utils::Utf8ToPath("resources/windows/sakura.rc"),
        rcText));
    bool foundIcon101 = false;
    bool foundIcon102 = false;
    for (const std::string_view rawLine : SplitLines(rcText))
    {
        const std::string_view line = TrimLeftAscii(rawLine);
        if (line.empty() || line.starts_with("//"))
            continue;
        if (line.find("101") != std::string_view::npos &&
            line.find("ICON") != std::string_view::npos &&
            line.find("sakura.ico") != std::string_view::npos &&
            line.find("sakura_chart.ico") == std::string_view::npos)
        {
            foundIcon101 = true;
        }
        if (line.find("102") != std::string_view::npos &&
            line.find("ICON") != std::string_view::npos &&
            line.find("sakura_chart.ico") != std::string_view::npos)
        {
            foundIcon102 = true;
        }
    }
    REQUIRE(foundIcon101);
    REQUIRE(foundIcon102);

    // Verify installer/sakura.iss associates .sakura -> SakuraChartPackage and DefaultIcon -> ,1
    std::string issText;
    REQUIRE(sakura::utils::ReadFileBytes(
        repoRoot / sakura::utils::Utf8ToPath("installer/sakura.iss"),
        issText));
    bool foundDotSakuraAssoc   = false;
    bool foundChartDefaultIcon = false;
    for (const std::string_view rawLine : SplitLines(issText))
    {
        const std::string_view line = TrimLeftAscii(rawLine);
        if (line.empty() || line.starts_with(';'))
            continue;
        if (line.find(".sakura") != std::string_view::npos &&
            line.find("SakuraChartPackage") != std::string_view::npos)
        {
            foundDotSakuraAssoc = true;
        }
        if (line.find("SakuraChartPackage") != std::string_view::npos &&
            line.find("DefaultIcon") != std::string_view::npos &&
            line.find(",1") != std::string_view::npos &&
            line.find(",0") == std::string_view::npos)
        {
            foundChartDefaultIcon = true;
        }
    }
    REQUIRE(foundDotSakuraAssoc);
    REQUIRE(foundChartDefaultIcon);
}

TEST_CASE("v4.2.0 IconCatalog & UI Atlas: all 44 semantic icons exist as >=128x128 RGBA PNGs", "[ui][icons][atlas][v420]")
{
    static_assert(sakura::ui::kIconCount == 44U);
    REQUIRE(sakura::ui::kIconCount == 44U);

    const auto& noneMeta = sakura::ui::GetIconMetadata(sakura::ui::IconId::None);
    REQUIRE(noneMeta.id == sakura::ui::IconId::None);
    REQUIRE(noneMeta.slug.empty());
    REQUIRE(noneMeta.assetPath.empty());

    const fs::path repoRoot = GetRepoRootPath();
    const auto&    allIcons = sakura::ui::GetAllIcons();
    REQUIRE(allIcons.size() == 44U);

    std::set<std::uint8_t> seenIds;
    std::set<std::string>  seenSlugs;

    for (const auto& meta : allIcons)
    {
        REQUIRE(meta.id != sakura::ui::IconId::None);
        REQUIRE(meta.id != sakura::ui::IconId::Count);
        const auto rawId = static_cast<std::uint8_t>(meta.id);
        REQUIRE(rawId >= 1U);
        REQUIRE(static_cast<std::size_t>(rawId) <= sakura::ui::kIconCount);
        REQUIRE(seenIds.insert(rawId).second);

        REQUIRE(!meta.slug.empty());
        REQUIRE(seenSlugs.insert(std::string(meta.slug)).second);

        const std::string expectedAssetPath = "resources/images/ui/icons/" + std::string(meta.slug) + ".png";
        REQUIRE(meta.assetPath == expectedAssetPath);
        REQUIRE(!meta.a11yLabel.empty());

        const auto& directLookup = sakura::ui::GetIconMetadata(meta.id);
        REQUIRE(directLookup.id == meta.id);
        REQUIRE(directLookup.slug == meta.slug);
        REQUIRE(directLookup.assetPath == meta.assetPath);
        REQUIRE(directLookup.a11yLabel == meta.a11yLabel);

        std::string iconPngBytes;
        const fs::path iconFilePath = repoRoot / sakura::utils::Utf8ToPath(meta.assetPath);
        REQUIRE(sakura::utils::ReadFileBytes(iconFilePath, iconPngBytes));

        ParsedPngInfo pngInfo{};
        REQUIRE(ParsePngStructure(iconPngBytes, pngInfo));
        REQUIRE(pngInfo.exactEndAtIend);
        REQUIRE(pngInfo.width >= 128U);
        REQUIRE(pngInfo.height >= 128U);
        REQUIRE(pngInfo.bitDepth == 8U);
        REQUIRE(pngInfo.colorType == 6U);
        REQUIRE(pngInfo.idatPayloadBytes > 64U);
    }

    REQUIRE(seenIds.size() == 44U);
    REQUIRE(seenSlugs.size() == 44U);
}

TEST_CASE("v4.2.0 ComputeSquareIconRect: exact 1:1 pixel aspect preservation across 16:9, 4K, 21:9, 16:10, and 5:4", "[ui][icons][layout][v420]")
{
    using sakura::ui::ComputeSquareIconRect;
    using sakura::ui::LayoutRect;

    struct ResolutionCase
    {
        int width;
        int height;
    };

    constexpr std::array<ResolutionCase, 5> kResolutions = { {
        { 1920, 1080 }, // 16:9 FHD
        { 3840, 2160 }, // 16:9 4K UHD
        { 3440, 1440 }, // 21:9 Ultrawide
        { 2560, 1600 }, // 16:10 WQXGA
        { 1280, 1024 }  // 5:4 SXGA
    } };

    constexpr std::array<float, 3> kScales = { 0.5f, 1.0f, 1.25f };

    for (const auto& res : kResolutions)
    {
        const auto screenW = static_cast<float>(res.width);
        const auto screenH = static_cast<float>(res.height);

        const std::array<LayoutRect, 4> slots = { {
            { 0.12f, 0.18f, 0.24f, 0.06f },               // Wide slot
            { 0.65f, 0.10f, 0.03f, 0.22f },               // Tall slot
            { 0.40f, 0.42f, 0.08f, 0.08f },               // Normalized-square slot
            { 0.25f, 0.55f, 64.0f / screenW, 64.0f / screenH } // Exact pixel-square slot
        } };

        for (const LayoutRect& slot : slots)
        {
            const float slotCenterX  = slot.x + slot.width * 0.5f;
            const float slotCenterY  = slot.y + slot.height * 0.5f;
            const float baseSidePx   = std::min(slot.width * screenW, slot.height * screenH);
            const LayoutRect defRect = ComputeSquareIconRect(slot, res.width, res.height);
            const LayoutRect oneRect = ComputeSquareIconRect(slot, res.width, res.height, 1.0f);
            REQUIRE(std::fabs(defRect.x - oneRect.x) < 1e-6f);
            REQUIRE(std::fabs(defRect.y - oneRect.y) < 1e-6f);
            REQUIRE(std::fabs(defRect.width - oneRect.width) < 1e-6f);
            REQUIRE(std::fabs(defRect.height - oneRect.height) < 1e-6f);

            for (const float scale : kScales)
            {
                const LayoutRect out = ComputeSquareIconRect(slot, res.width, res.height, scale);
                REQUIRE(!out.IsEmpty());

                const float outPxW = out.width * screenW;
                const float outPxH = out.height * screenH;
                REQUIRE(std::fabs(outPxW - outPxH) < 0.05f);

                const float outCenterX = out.x + out.width * 0.5f;
                const float outCenterY = out.y + out.height * 0.5f;
                REQUIRE(std::fabs(outCenterX - slotCenterX) < 1e-5f);
                REQUIRE(std::fabs(outCenterY - slotCenterY) < 1e-5f);

                if (scale <= 1.0f)
                {
                    const float expectedSidePx = baseSidePx * scale;
                    REQUIRE(std::fabs(outPxW - expectedSidePx) < 0.05f);
                    REQUIRE(std::fabs(outPxH - expectedSidePx) < 0.05f);
                    REQUIRE(out.x >= slot.x - 1e-5f);
                    REQUIRE(out.y >= slot.y - 1e-5f);
                    REQUIRE(out.x + out.width <= slot.x + slot.width + 1e-5f);
                    REQUIRE(out.y + out.height <= slot.y + slot.height + 1e-5f);
                }
                else
                {
                    REQUIRE(outPxW >= baseSidePx - 0.05f);
                    REQUIRE(outPxW <= baseSidePx * scale + 0.05f);
                }
            }
        }
    }

    // Graceful zero-rect handling for invalid zero or negative screen/slot dimensions
    const LayoutRect validSlot{ 0.20f, 0.30f, 0.10f, 0.08f };
    const std::array<LayoutRect, 8> invalidResults = { {
        ComputeSquareIconRect(validSlot, 0, 1080, 1.0f),
        ComputeSquareIconRect(validSlot, 1920, 0, 1.0f),
        ComputeSquareIconRect(validSlot, -1920, 1080, 1.0f),
        ComputeSquareIconRect(validSlot, 1920, -1080, 1.0f),
        ComputeSquareIconRect(LayoutRect{ 0.2f, 0.3f, 0.0f, 0.08f }, 1920, 1080, 1.0f),
        ComputeSquareIconRect(LayoutRect{ 0.2f, 0.3f, 0.10f, 0.0f }, 1920, 1080, 1.0f),
        ComputeSquareIconRect(LayoutRect{ 0.2f, 0.3f, -0.10f, 0.08f }, 1920, 1080, 1.0f),
        ComputeSquareIconRect(LayoutRect{ 0.2f, 0.3f, 0.10f, -0.08f }, 1920, 1080, 1.0f)
    } };

    for (const LayoutRect& emptyOut : invalidResults)
    {
        REQUIRE(emptyOut.IsEmpty());
        REQUIRE(emptyOut.width <= 0.0f);
        REQUIRE(emptyOut.height <= 0.0f);
    }
}
