// tests/test_v410_encoding_and_font_fallback.cpp — v4.1.0 UTF-8 路径桥接、多字符集嗅探转码、非 UTF-8 ZIP/osu 导入与 SFNT cmap 回退字形验证
// 纯 C++20 跨平台实现（零 SDL 头文件与运行时依赖，兼容 Windows MSVC 与 Linux ci-linux）

#include "test_framework.h"

#include "data/database.h"
#include "editor/editor_core.h"
#include "game/chart_converter.h"
#include "game/chart_loader.h"
#include "utils/archive.h"
#include "utils/encoding.h"
#include "utils/file_io.h"
#include "utils/utf8_path.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>
#include <system_error>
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

struct ScopedCjkTempDir
{
    fs::path dir;

    explicit ScopedCjkTempDir(std::string_view tag)
    {
        const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
        const std::string relUtf8 = "build/qa/" + std::string(tag) +
                                    "_樱华工坊 桜ノ詩 テスト_" + std::to_string(stamp);
        dir = GetRepoRootPath() / sakura::utils::Utf8ToPath(relUtf8);
        std::error_code ec;
        fs::remove_all(dir, ec);
        fs::create_directories(dir, ec);
    }

    ~ScopedCjkTempDir()
    {
        std::error_code ec;
        fs::remove_all(dir, ec);
    }
};

struct ScopedDbShutdownGuard
{
    ~ScopedDbShutdownGuard()
    {
        sakura::data::Database::GetInstance().Shutdown();
    }
};

void AppendLe16(std::string& out, std::uint16_t v)
{
    out.push_back(static_cast<char>(v & 0xFFU));
    out.push_back(static_cast<char>((v >> 8U) & 0xFFU));
}

void AppendLe32(std::string& out, std::uint32_t v)
{
    out.push_back(static_cast<char>(v & 0xFFU));
    out.push_back(static_cast<char>((v >> 8U) & 0xFFU));
    out.push_back(static_cast<char>((v >> 16U) & 0xFFU));
    out.push_back(static_cast<char>((v >> 24U) & 0xFFU));
}

void AppendBe16(std::string& out, std::uint16_t v)
{
    out.push_back(static_cast<char>((v >> 8U) & 0xFFU));
    out.push_back(static_cast<char>(v & 0xFFU));
}

std::string MakeMinimalPcmWavBytes(int sampleCount = 4410)
{
    std::string wav;
    const auto dataBytes = static_cast<std::uint32_t>(sampleCount * 2);
    wav.reserve(44U + dataBytes);
    wav.append("RIFF", 4);
    AppendLe32(wav, 36U + dataBytes);
    wav.append("WAVEfmt ", 8);
    AppendLe32(wav, 16U);
    AppendLe16(wav, 1U);     // PCM
    AppendLe16(wav, 1U);     // Mono
    AppendLe32(wav, 44100U); // Sample rate
    AppendLe32(wav, 88200U); // Byte rate
    AppendLe16(wav, 2U);     // Block align
    AppendLe16(wav, 16U);    // Bits per sample
    wav.append("data", 4);
    AppendLe32(wav, dataBytes);
    for (int i = 0; i < sampleCount; ++i)
    {
        const auto sample = static_cast<std::int16_t>(
            std::sin(static_cast<double>(i) * 6.283185307179586 * 440.0 / 44100.0) * 1200.0);
        AppendLe16(wav, static_cast<std::uint16_t>(sample));
    }
    return wav;
}

struct LegacyZipStoredEntry
{
    std::string   rawFilename;
    std::string   payload;
    std::uint16_t generalPurposeFlags = 0x0000U; // Bit 11 (0x0800 UTF-8) intentionally UNSET
};

std::string BuildStoredPkzipBuffer(const std::vector<LegacyZipStoredEntry>& entries)
{
    std::string blob;
    std::vector<std::uint32_t> localOffsets;
    std::vector<std::uint32_t> crcs;
    localOffsets.reserve(entries.size());
    crcs.reserve(entries.size());

    for (const auto& entry : entries)
    {
        localOffsets.push_back(static_cast<std::uint32_t>(blob.size()));
        const std::uint32_t crc = sakura::utils::ComputeCrc32(
            reinterpret_cast<const std::uint8_t*>(entry.payload.data()),
            entry.payload.size());
        crcs.push_back(crc);
        const auto sz     = static_cast<std::uint32_t>(entry.payload.size());
        const auto nameSz = static_cast<std::uint16_t>(entry.rawFilename.size());

        // Local file header (0x04034b50)
        AppendLe32(blob, 0x04034b50U);
        AppendLe16(blob, 20U);                       // version needed to extract
        AppendLe16(blob, entry.generalPurposeFlags); // GPBF (0x0000 = legacy non-UTF8)
        AppendLe16(blob, 0U);                        // method 0 = Store
        AppendLe16(blob, 0U);                        // mod time
        AppendLe16(blob, 0U);                        // mod date
        AppendLe32(blob, crc);
        AppendLe32(blob, sz);
        AppendLe32(blob, sz);
        AppendLe16(blob, nameSz);
        AppendLe16(blob, 0U);                        // extra field length
        blob.append(entry.rawFilename);
        blob.append(entry.payload);
    }

    const auto cdStart = static_cast<std::uint32_t>(blob.size());
    for (std::size_t i = 0; i < entries.size(); ++i)
    {
        const auto& entry = entries[i];
        const auto  sz     = static_cast<std::uint32_t>(entry.payload.size());
        const auto  nameSz = static_cast<std::uint16_t>(entry.rawFilename.size());

        // Central directory file header (0x02014b50)
        AppendLe32(blob, 0x02014b50U);
        AppendLe16(blob, 20U);                       // version made by
        AppendLe16(blob, 20U);                       // version needed
        AppendLe16(blob, entry.generalPurposeFlags); // GPBF (0x0000 = legacy non-UTF8)
        AppendLe16(blob, 0U);                        // method 0 = Store
        AppendLe16(blob, 0U);
        AppendLe16(blob, 0U);
        AppendLe32(blob, crcs[i]);
        AppendLe32(blob, sz);
        AppendLe32(blob, sz);
        AppendLe16(blob, nameSz);
        AppendLe16(blob, 0U); // extra len
        AppendLe16(blob, 0U); // comment len
        AppendLe16(blob, 0U); // disk number start
        AppendLe16(blob, 0U); // internal attrs
        AppendLe32(blob, 0U); // external attrs
        AppendLe32(blob, localOffsets[i]);
        blob.append(entry.rawFilename);
    }
    const auto cdSize = static_cast<std::uint32_t>(blob.size()) - cdStart;

    // End of central directory record (0x06054b50)
    AppendLe32(blob, 0x06054b50U);
    AppendLe16(blob, 0U);
    AppendLe16(blob, 0U);
    AppendLe16(blob, static_cast<std::uint16_t>(entries.size()));
    AppendLe16(blob, static_cast<std::uint16_t>(entries.size()));
    AppendLe32(blob, cdSize);
    AppendLe32(blob, cdStart);
    AppendLe16(blob, 0U);
    return blob;
}

// ── Lightweight zero-dependency SFNT TrueType/OpenType cmap parser ───────────

bool ReadSfntBe16(std::string_view data, std::size_t offset, std::uint16_t& out) noexcept
{
    if (offset > data.size() || data.size() - offset < 2U)
        return false;
    const auto b0 = static_cast<std::uint8_t>(data[offset]);
    const auto b1 = static_cast<std::uint8_t>(data[offset + 1U]);
    out = static_cast<std::uint16_t>((static_cast<std::uint16_t>(b0) << 8U) | b1);
    return true;
}

bool ReadSfntBe32(std::string_view data, std::size_t offset, std::uint32_t& out) noexcept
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

std::uint32_t LookupCmapFormat4(std::string_view data, std::size_t subPos, std::uint32_t codepoint) noexcept
{
    if (codepoint > 0xFFFFU)
        return 0U;

    std::uint16_t segCountX2 = 0;
    if (!ReadSfntBe16(data, subPos + 6U, segCountX2) || segCountX2 < 2U || (segCountX2 % 2U) != 0U)
        return 0U;

    const std::size_t segCount = static_cast<std::size_t>(segCountX2) / 2U;
    const std::size_t endCodeBase       = subPos + 14U;
    const std::size_t startCodeBase     = subPos + 16U + 2U * segCount;
    const std::size_t idDeltaBase       = subPos + 16U + 4U * segCount;
    const std::size_t idRangeOffsetBase = subPos + 16U + 6U * segCount;
    const std::size_t headerEnd         = subPos + 16U + 8U * segCount;
    if (headerEnd > data.size())
        return 0U;

    const auto cp16 = static_cast<std::uint16_t>(codepoint);
    std::size_t lo = 0;
    std::size_t hi = segCount;
    while (lo < hi)
    {
        const std::size_t mid = lo + (hi - lo) / 2U;
        std::uint16_t endCode = 0;
        if (!ReadSfntBe16(data, endCodeBase + 2U * mid, endCode))
            return 0U;
        if (endCode < cp16)
            lo = mid + 1U;
        else
            hi = mid;
    }
    if (lo >= segCount)
        return 0U;

    std::uint16_t endCode       = 0;
    std::uint16_t startCode     = 0;
    std::uint16_t idDelta       = 0;
    std::uint16_t idRangeOffset = 0;
    if (!ReadSfntBe16(data, endCodeBase + 2U * lo, endCode) ||
        !ReadSfntBe16(data, startCodeBase + 2U * lo, startCode) ||
        !ReadSfntBe16(data, idDeltaBase + 2U * lo, idDelta) ||
        !ReadSfntBe16(data, idRangeOffsetBase + 2U * lo, idRangeOffset))
    {
        return 0U;
    }

    if (cp16 < startCode || cp16 > endCode)
        return 0U;

    if (idRangeOffset == 0U)
        return static_cast<std::uint32_t>((static_cast<std::uint32_t>(cp16) + idDelta) & 0xFFFFU);

    const std::size_t roEntryAddr = idRangeOffsetBase + 2U * lo;
    const std::size_t glyphIndexOffset =
        roEntryAddr + static_cast<std::size_t>(idRangeOffset) +
        2U * static_cast<std::size_t>(cp16 - startCode);
    std::uint16_t rawGlyph = 0;
    if (!ReadSfntBe16(data, glyphIndexOffset, rawGlyph) || rawGlyph == 0U)
        return 0U;
    return static_cast<std::uint32_t>((static_cast<std::uint32_t>(rawGlyph) + idDelta) & 0xFFFFU);
}

std::uint32_t LookupCmapFormat12(std::string_view data, std::size_t subPos, std::uint32_t codepoint) noexcept
{
    std::uint32_t numGroups = 0;
    if (!ReadSfntBe32(data, subPos + 12U, numGroups))
        return 0U;

    const std::uint64_t groupsEnd = static_cast<std::uint64_t>(subPos) + 16ULL +
                                    static_cast<std::uint64_t>(numGroups) * 12ULL;
    if (groupsEnd > data.size())
        return 0U;

    std::size_t lo = 0;
    std::size_t hi = static_cast<std::size_t>(numGroups);
    while (lo < hi)
    {
        const std::size_t mid = lo + (hi - lo) / 2U;
        const std::size_t gPos = subPos + 16U + mid * 12U;
        std::uint32_t endChar = 0;
        if (!ReadSfntBe32(data, gPos + 4U, endChar))
            return 0U;
        if (endChar < codepoint)
            lo = mid + 1U;
        else
            hi = mid;
    }
    if (lo >= static_cast<std::size_t>(numGroups))
        return 0U;

    const std::size_t gPos = subPos + 16U + lo * 12U;
    std::uint32_t startChar    = 0;
    std::uint32_t endChar      = 0;
    std::uint32_t startGlyphId = 0;
    if (!ReadSfntBe32(data, gPos, startChar) ||
        !ReadSfntBe32(data, gPos + 4U, endChar) ||
        !ReadSfntBe32(data, gPos + 8U, startGlyphId))
    {
        return 0U;
    }

    if (codepoint < startChar || codepoint > endChar)
        return 0U;
    return startGlyphId + (codepoint - startChar);
}

std::uint32_t LookupSfntGlyphId(std::string_view sfntBytes, std::uint32_t codepoint) noexcept
{
    std::uint32_t sfntVersion = 0;
    std::uint16_t numTables   = 0;
    if (!ReadSfntBe32(sfntBytes, 0U, sfntVersion) || !ReadSfntBe16(sfntBytes, 4U, numTables))
        return 0U;
    if (sfntVersion != 0x00010000U && sfntVersion != 0x4F54544FU && sfntVersion != 0x74727565U)
        return 0U;
    if (12ULL + static_cast<std::uint64_t>(numTables) * 16ULL > sfntBytes.size())
        return 0U;

    std::uint32_t cmapOffset = 0;
    std::uint32_t cmapLength = 0;
    bool          foundCmap  = false;
    for (std::uint16_t i = 0; i < numTables; ++i)
    {
        const std::size_t recPos = 12U + static_cast<std::size_t>(i) * 16U;
        if (sfntBytes.substr(recPos, 4U) == "cmap")
        {
            if (!ReadSfntBe32(sfntBytes, recPos + 8U, cmapOffset) ||
                !ReadSfntBe32(sfntBytes, recPos + 12U, cmapLength))
            {
                return 0U;
            }
            foundCmap = true;
            break;
        }
    }
    if (!foundCmap || cmapOffset >= sfntBytes.size() || cmapLength < 4U)
        return 0U;

    std::uint16_t cmapNumSubtables = 0;
    if (!ReadSfntBe16(sfntBytes, static_cast<std::size_t>(cmapOffset) + 2U, cmapNumSubtables))
        return 0U;
    if (static_cast<std::uint64_t>(cmapOffset) + 4ULL + static_cast<std::uint64_t>(cmapNumSubtables) * 8ULL > sfntBytes.size())
        return 0U;

    // Prefer Format 12 first when present, then fall back to Format 4
    for (int pass = 0; pass < 2; ++pass)
    {
        for (std::uint16_t i = 0; i < cmapNumSubtables; ++i)
        {
            const std::size_t encPos = static_cast<std::size_t>(cmapOffset) + 4U + static_cast<std::size_t>(i) * 8U;
            std::uint16_t platformId = 0;
            std::uint16_t encodingId = 0;
            std::uint32_t relOffset  = 0;
            if (!ReadSfntBe16(sfntBytes, encPos, platformId) ||
                !ReadSfntBe16(sfntBytes, encPos + 2U, encodingId) ||
                !ReadSfntBe32(sfntBytes, encPos + 4U, relOffset))
            {
                continue;
            }

            const bool isUnicodeCmap = (platformId == 0U) ||
                                       (platformId == 3U && (encodingId == 1U || encodingId == 10U));
            if (!isUnicodeCmap)
                continue;

            const std::uint64_t subPos64 = static_cast<std::uint64_t>(cmapOffset) + relOffset;
            if (subPos64 + 4ULL > sfntBytes.size())
                continue;
            const auto subPos = static_cast<std::size_t>(subPos64);

            std::uint16_t format = 0;
            if (!ReadSfntBe16(sfntBytes, subPos, format))
                continue;

            if (pass == 0 && format == 12U)
            {
                const std::uint32_t gid = LookupCmapFormat12(sfntBytes, subPos, codepoint);
                if (gid > 0U)
                    return gid;
            }
            else if (pass == 1 && format == 4U)
            {
                const std::uint32_t gid = LookupCmapFormat4(sfntBytes, subPos, codepoint);
                if (gid > 0U)
                    return gid;
            }
        }
    }
    return 0U;
}

} // namespace

// ═════════════════════════════════════════════════════════════════════════════
// Test 1: BOM, UTF-16, GB18030/GBK, and Shift-JIS detection & normalization
// ═════════════════════════════════════════════════════════════════════════════

TEST_CASE("v4.1.0 Encoding: BOM, UTF-16, GB18030/GBK, and Shift-JIS detection & normalization", "[v410][encoding]")
{
    using namespace sakura::utils;

    // 1. Strict RFC 3629 IsValidUtf8 verification
    REQUIRE(IsValidUtf8(""));
    REQUIRE(IsValidUtf8("Sakura v4.1.0 UTF-8 Pipeline"));
    REQUIRE(IsValidUtf8("残樱狂想曲 - 桜ノ詩 ★ ♪"));
    REQUIRE(IsValidUtf8("\xF0\x9F\x8C\xB8")); // U+1F338 CHERRY BLOSSOM (valid 4-byte UTF-8)

    // Reject overlong encodings, UTF-16 surrogates, out-of-range scalars, and truncated sequences
    REQUIRE(!IsValidUtf8("\xC0\xAF"));             // Overlong 2-byte '/'
    REQUIRE(!IsValidUtf8("\xE0\x80\xAF"));         // Overlong 3-byte
    REQUIRE(!IsValidUtf8("\xF0\x80\x80\xAF"));     // Overlong 4-byte
    REQUIRE(!IsValidUtf8("\xED\xA0\x80"));         // High surrogate U+D800
    REQUIRE(!IsValidUtf8("\xED\xBF\xBF"));         // Low surrogate U+DFFF
    REQUIRE(!IsValidUtf8("\xF4\x90\x80\x80"));     // Above U+10FFFF
    REQUIRE(!IsValidUtf8("\xE6\xA8"));             // Truncated 3-byte
    REQUIRE(!IsValidUtf8("\xF0\x9F\x8C"));         // Truncated 4-byte
    REQUIRE(!IsValidUtf8("\x80"));                 // Lone continuation byte

    // 2. UTF-8 BOM, UTF-16LE BOM, and UTF-16BE BOM detection & lossless normalization
    {
        const std::string expectedUtf8 = "残樱狂想曲 - 桜ノ詩";
        const std::string utf8WithBom  = std::string("\xEF\xBB\xBF", 3) + expectedUtf8;
        DetectedEncoding  det          = DetectedEncoding::Utf8;
        REQUIRE(DetectTextEncoding(utf8WithBom) == DetectedEncoding::Utf8Bom);
        const std::string norm = NormalizeToUtf8(utf8WithBom, &det);
        REQUIRE(det == DetectedEncoding::Utf8Bom);
        REQUIRE(norm == expectedUtf8);
        REQUIRE(IsValidUtf8(norm));
    }

    // UTF-16LE BOM + BMP CJK/symbol + surrogate pair (U+1F338 = D83C DF38)
    {
        std::string utf16Le("\xFF\xFE", 2);
        for (std::uint16_t cu : std::array<std::uint16_t, 8>{
                 0x685CU, 0x30CEU, 0x8A69U, 0x0020U, 0x2605U, 0x0020U, 0xD83CU, 0xDF38U })
        {
            AppendLe16(utf16Le, cu);
        }
        DetectedEncoding det = DetectedEncoding::Utf8;
        REQUIRE(DetectTextEncoding(utf16Le) == DetectedEncoding::Utf16Le);
        const std::string norm = NormalizeToUtf8(utf16Le, &det);
        REQUIRE(det == DetectedEncoding::Utf16Le);
        REQUIRE(norm == "桜ノ詩 ★ \xF0\x9F\x8C\xB8");
        REQUIRE(IsValidUtf8(norm));
    }

    // UTF-16BE BOM + BMP CJK/symbol + surrogate pair
    {
        std::string utf16Be("\xFE\xFF", 2);
        for (std::uint16_t cu : std::array<std::uint16_t, 10>{
                 0x6B8BU, 0x6A31U, 0x72C2U, 0x60F3U, 0x66F2U, 0x0020U, 0x266AU, 0x0020U, 0xD83CU, 0xDF38U })
        {
            AppendBe16(utf16Be, cu);
        }
        DetectedEncoding det = DetectedEncoding::Utf8;
        REQUIRE(DetectTextEncoding(utf16Be) == DetectedEncoding::Utf16Be);
        const std::string norm = NormalizeToUtf8(utf16Be, &det);
        REQUIRE(det == DetectedEncoding::Utf16Be);
        REQUIRE(norm == "残樱狂想曲 ♪ \xF0\x9F\x8C\xB8");
        REQUIRE(IsValidUtf8(norm));
    }

    // 3. Exact GBK byte literal for "残樱狂想曲 - 樱华工坊"
    {
        const std::string gbkBytes =
            "\xB2\xD0\xD3\xA3\xBF\xF1\xCF\xEB\xC7\xFA" " - " "\xD3\xA3\xBB\xAA\xB9\xA4\xB7\xBB";
        REQUIRE(!IsValidUtf8(gbkBytes));
        REQUIRE(DetectTextEncoding(gbkBytes) == DetectedEncoding::Gb18030);
        DetectedEncoding det = DetectedEncoding::Utf8;
        const std::string norm = NormalizeToUtf8(gbkBytes, &det);
        REQUIRE(det == DetectedEncoding::Gb18030);
        REQUIRE(norm == "残樱狂想曲 - 樱华工坊");
        REQUIRE(IsValidUtf8(norm));
    }

    // 4. Exact Shift-JIS byte literal for "桜ノ詩 - 初音ミク"
    {
        const std::string sjisBytes =
            "\x8D\xF7\x83\x6D\x8E\x8D" " - " "\x8F\x89\x89\xB9\x83\x7E\x83\x4E";
        REQUIRE(!IsValidUtf8(sjisBytes));
        REQUIRE(DetectTextEncoding(sjisBytes) == DetectedEncoding::ShiftJis);
        DetectedEncoding det = DetectedEncoding::Utf8;
        const std::string norm = NormalizeToUtf8(sjisBytes, &det);
        REQUIRE(det == DetectedEncoding::ShiftJis);
        REQUIRE(norm == "桜ノ詩 - 初音ミク");
        REQUIRE(IsValidUtf8(norm));
    }
}

// ═════════════════════════════════════════════════════════════════════════════
// Test 2: Legacy non-UTF8 ZIP filenames and Shift-JIS .osu import
// ═════════════════════════════════════════════════════════════════════════════

TEST_CASE("v4.1.0 Archive & ChartConverter: legacy non-UTF8 ZIP filenames and Shift-JIS .osu import", "[v410][archive][converter]")
{
    using namespace sakura::utils;
    using namespace sakura::game;

    ScopedCjkTempDir tempEnv("v410_osz");

    const std::string sjisWavName = "\x8D\xF7\x83\x6D\x8E\x8D.wav"; // "桜ノ詩.wav" in Shift-JIS
    REQUIRE(NormalizeZipEntryName(sjisWavName, 0x0000U) == "桜ノ詩.wav");

    const std::string wavBytes = MakeMinimalPcmWavBytes(4410);
    const std::string sjisOsuContent =
        "osu file format v14\r\n"
        "\r\n"
        "[General]\r\n"
        "AudioFilename: " "\x8D\xF7\x83\x6D\x8E\x8D.wav\r\n"
        "AudioLeadIn: 0\r\n"
        "PreviewTime: 500\r\n"
        "Mode: 3\r\n"
        "\r\n"
        "[Metadata]\r\n"
        "Title:" "\x8D\xF7\x83\x6D\x8E\x8D\r\n"
        "Artist:" "\x8F\x89\x89\xB9\x83\x7E\x83\x4E\r\n"
        "Creator:SakuraQA\r\n"
        "Version:Hard\r\n"
        "\r\n"
        "[Difficulty]\r\n"
        "HPDrainRate:5\r\n"
        "CircleSize:4\r\n"
        "OverallDifficulty:7\r\n"
        "ApproachRate:8\r\n"
        "SliderMultiplier:1.4\r\n"
        "SliderTickRate:1\r\n"
        "\r\n"
        "[TimingPoints]\r\n"
        "0,500,4,2,0,80,1,0\r\n"
        "\r\n"
        "[HitObjects]\r\n"
        "64,192,500,1,0,0:0:0:0:\r\n"
        "192,192,750,1,0,0:0:0:0:\r\n"
        "320,192,1000,128,0,1500:0:0:0:0:\r\n"
        "448,192,1750,1,2,0:0:0:0:\r\n"
        "64,192,2000,1,8,0:0:0:0:\r\n";

    const std::string zipBlob = BuildStoredPkzipBuffer({
        LegacyZipStoredEntry{ sjisWavName, wavBytes, 0x0000U },
        LegacyZipStoredEntry{ "sakura_no_uta_hard.osu", sjisOsuContent, 0x0000U },
    });

    const fs::path oszDir  = tempEnv.dir / Utf8ToPath("外部导入 残樱包 桜ノ詩 Package");
    const fs::path oszPath = oszDir / Utf8ToPath("桜ノ詩 初音ミク Legacy.osz");
    std::error_code ec;
    fs::create_directories(oszDir, ec);
    REQUIRE(!ec);
    REQUIRE(AtomicWrite(oszPath, zipBlob));

    // 1. Direct ExtractZipArchive verification with GPBF = 0x0000
    const fs::path extractedDir = tempEnv.dir / Utf8ToPath("解压输出 桜ノ詩 Unpacked");
    REQUIRE(ExtractZipArchive(oszPath, extractedDir));
    const fs::path extractedWav = extractedDir / Utf8ToPath("桜ノ詩.wav");
    REQUIRE(fs::is_regular_file(extractedWav, ec));
    std::string readWav;
    REQUIRE(ReadFileBytes(extractedWav, readWav));
    REQUIRE(readWav == wavBytes);

    // 2. End-to-end ChartConverter::ImportExternalPackage into CJK+Kana+space destination
    const fs::path destChartsRoot = tempEnv.dir / Utf8ToPath("用户曲库 樱华 桜ノ詩 Charts");
    const ConversionResult conv   = ChartConverter::ImportExternalPackage(oszPath, destChartsRoot);
    REQUIRE(conv.ok);
    REQUIRE(conv.convertedDifficulties == 1);
    REQUIRE(!conv.outputChartDir.empty());

    ChartLoader loader;
    const fs::path outChartDir = Utf8ToPath(conv.outputChartDir);
    const auto info = loader.LoadChartInfo(PathToUtf8(outChartDir / Utf8ToPath("info.json")));
    REQUIRE(info.has_value());
    REQUIRE(info->title == "桜ノ詩");
    REQUIRE(info->artist == "初音ミク");
    REQUIRE(info->charter == "SakuraQA");
    REQUIRE(!info->musicFile.empty());

    const fs::path importedMusic = Utf8ToPath(info->folderPath) / Utf8ToPath(info->musicFile);
    REQUIRE(fs::is_regular_file(importedMusic, ec));
    std::string importedMusicBytes;
    REQUIRE(ReadFileBytes(importedMusic, importedMusicBytes));
    REQUIRE(importedMusicBytes == wavBytes);

    REQUIRE(info->difficulties.size() == 1);
    const auto chartData = loader.LoadChartData(
        PathToUtf8(Utf8ToPath(info->folderPath) / Utf8ToPath(info->difficulties[0].chartFile)));
    REQUIRE(chartData.has_value());
    REQUIRE(loader.ValidateChartData(*chartData));
    REQUIRE(!chartData->keyboardNotes.empty());
}

// ═════════════════════════════════════════════════════════════════════════════
// Test 3: Database, ChartLoader, and EditorCore round-trip in CJK+Kana dirs
// ═════════════════════════════════════════════════════════════════════════════

TEST_CASE("v4.1.0 Utf8Path: Database, ChartLoader, and EditorCore round-trip in CJK+Kana directories", "[v410][utf8_path]")
{
    using namespace sakura::utils;
    using namespace sakura::game;

    ScopedCjkTempDir      tempEnv("v410_roundtrip");
    ScopedDbShutdownGuard dbGuard;

    auto& db = sakura::data::Database::GetInstance();
    db.Shutdown();

    // 1. Database Initialize + SaveScore + GetBestScore in CJK + Kana + spaces path
    const fs::path dbDir  = tempEnv.dir / Utf8ToPath("玩家数据 樱华道场 桜ノ詩 データ");
    const fs::path dbPath = dbDir / Utf8ToPath("sakura 成绩库.db");
    std::error_code ec;
    fs::create_directories(dbDir, ec);
    REQUIRE(!ec);

    REQUIRE(db.Initialize(PathToUtf8(dbPath)));
    REQUIRE(db.IsOpen());
    REQUIRE(fs::is_regular_file(dbPath, ec));

    GameResult saved{};
    saved.chartId         = "sakura_v410_utf8_song";
    saved.chartTitle      = "残樱狂想曲 · 桜ノ詩";
    saved.chartHash       = "sha256_v410_utf8_verify";
    saved.difficulty      = "樱华 Expert";
    saved.difficultyLevel = 11.5f;
    saved.score           = 996800;
    saved.accuracy        = 99.72f;
    saved.maxCombo        = 428;
    saved.grade           = Grade::SS;
    saved.perfectCount    = 425;
    saved.greatCount      = 3;
    saved.isFullCombo     = true;
    saved.playedAt        = 1796500000LL;
    REQUIRE(db.SaveScore(saved));

    const auto best = db.GetBestScore(saved.chartId, saved.difficulty, saved.chartHash);
    REQUIRE(best.has_value());
    REQUIRE(best->score == 996800);
    REQUIRE(best->chartTitle == "残樱狂想曲 · 桜ノ詩");
    REQUIRE(best->difficulty == "樱华 Expert");
    REQUIRE(best->isFullCombo);

    const fs::path backupDbPath = dbDir / Utf8ToPath("备份 桜ノ詩 backup.db");
    REQUIRE(db.BackupTo(PathToUtf8(backupDbPath)));
    REQUIRE(fs::is_regular_file(backupDbPath, ec));
    db.Shutdown();

    // 2. EditorCore save & reload + ChartLoader::ScanCharts in CJK + Kana + spaces directory
    const fs::path chartsRoot = tempEnv.dir / Utf8ToPath("自制谱面 樱华工坊 桜ノ詩 Studio");
    const fs::path chartDir   = chartsRoot / Utf8ToPath("残樱狂想曲 桜ノ詩 新建验证");
    fs::create_directories(chartDir, ec);
    REQUIRE(!ec);

    const std::string wavBytes = MakeMinimalPcmWavBytes(2205);
    const fs::path    wavPath  = chartDir / Utf8ToPath("桜ノ詩 音源.wav");
    REQUIRE(AtomicWrite(wavPath, wavBytes));

    {
        sakura::editor::EditorCore editor;
        editor.NewChart("sakura_v410_editor_chart",
                        "残樱狂想曲 - 桜ノ詩",
                        156.0f,
                        24,
                        "樱华 Master",
                        "master.json",
                        PathToUtf8(chartDir));
        editor.GetChartInfo().artist    = "初音ミク & 樱华工坊";
        editor.GetChartInfo().charter   = "星野 かなで";
        editor.GetChartInfo().musicFile = "桜ノ詩 音源.wav";
        editor.GetChartInfo().coverFile.clear();
        editor.GetChartInfo().backgroundFile.clear();

        editor.SetNoteTool(sakura::editor::NoteToolType::Tap);
        REQUIRE(editor.PlaceKeyboardNote(500, 0));
        REQUIRE(editor.PlaceKeyboardNote(1000, 2));
        REQUIRE(editor.PlaceMouseNote(750, 0.5f, 0.5f, NoteType::Circle));
        editor.AddLyricLine(LyricLine{ 500, 1500, "桜ノ詩が響く夜", "残樱回响之夜" });
        REQUIRE(editor.SaveChart());
    }

    {
        sakura::editor::EditorCore reloaded;
        REQUIRE(reloaded.LoadChart(PathToUtf8(chartDir), "master.json"));
        REQUIRE(reloaded.GetChartInfo().id == "sakura_v410_editor_chart");
        REQUIRE(reloaded.GetChartInfo().title == "残樱狂想曲 - 桜ノ詩");
        REQUIRE(reloaded.GetChartInfo().artist == "初音ミク & 樱华工坊");
        REQUIRE(reloaded.GetChartInfo().offset == 24);
        REQUIRE(reloaded.GetChartData().keyboardNotes.size() == 2);
        REQUIRE(reloaded.GetChartData().mouseNotes.size() == 1);
        REQUIRE(reloaded.GetChartData().lyrics.size() == 1);
        REQUIRE(reloaded.GetChartData().lyrics[0].text == "桜ノ詩が響く夜");
        REQUIRE(reloaded.GetChartData().lyrics[0].subText == "残樱回响之夜");
    }

    ChartLoader loader;
    const auto  scanned = loader.ScanCharts(PathToUtf8(chartsRoot));
    REQUIRE(scanned.size() == 1);
    REQUIRE(IsValidUtf8(scanned[0].folderPath));
    REQUIRE(scanned[0].id == "sakura_v410_editor_chart");
    REQUIRE(scanned[0].title == "残樱狂想曲 - 桜ノ詩");
    REQUIRE(scanned[0].artist == "初音ミク & 樱华工坊");
    REQUIRE(scanned[0].musicFile == "桜ノ詩 音源.wav");
    REQUIRE(fs::is_regular_file(Utf8ToPath(scanned[0].folderPath) / Utf8ToPath(scanned[0].musicFile), ec));

    std::string verifyWav;
    REQUIRE(ReadFileBytesUtf8Path(
        PathToUtf8(Utf8ToPath(scanned[0].folderPath) / Utf8ToPath(scanned[0].musicFile)),
        verifyWav));
    REQUIRE(verifyWav == wavBytes);
}

// ═════════════════════════════════════════════════════════════════════════════
// Test 4: SFNT cmap binary verification for all mandatory UI symbols
// ═════════════════════════════════════════════════════════════════════════════

TEST_CASE("v4.1.0 Fallback Font: SFNT cmap binary verification for all UI symbols", "[v410][font][cmap]")
{
    using namespace sakura::utils;

    const fs::path fontsDir     = GetRepoRootPath() / "resources" / "fonts";
    const fs::path primaryPath  = fontsDir / "NotoSansSC-Regular.ttf";
    const fs::path fallbackPath = fontsDir / "SakuraFallback-Regular.ttf";

    std::error_code ec;
    REQUIRE(fs::is_regular_file(primaryPath, ec));
    REQUIRE(fs::is_regular_file(fallbackPath, ec));

    std::string primaryBytes;
    std::string fallbackBytes;
    REQUIRE(ReadFileBytes(primaryPath, primaryBytes));
    REQUIRE(ReadFileBytes(fallbackPath, fallbackBytes));
    REQUIRE(primaryBytes.size() > 1024U);
    REQUIRE(fallbackBytes.size() > 256U);

    // Sanity check SFNT cmap parser: ASCII/CJK hit > 0 and noncharacter U+10FFFE == 0
    REQUIRE(LookupSfntGlyphId(primaryBytes, static_cast<std::uint32_t>('A')) > 0U);
    REQUIRE(LookupSfntGlyphId(primaryBytes, 0x6A31U) > 0U); // '樱'
    REQUIRE(LookupSfntGlyphId(primaryBytes, 0x10FFFEU) == 0U);
    REQUIRE(LookupSfntGlyphId(fallbackBytes, 0x10FFFEU) == 0U);

    // Mandatory UI symbols: ★ ☆ ▶ ⏸ ■ ♪ ✓ ✕ ⚠ ● ○ ◌ ◎ ✦ ◆ ← → ↑ ↓
    static constexpr std::array<std::uint32_t, 19> kMandatoryUiSymbols = {
        0x2605U, // ★
        0x2606U, // ☆
        0x25B6U, // ▶
        0x23F8U, // ⏸
        0x25A0U, // ■
        0x266AU, // ♪
        0x2713U, // ✓
        0x2715U, // ✕
        0x26A0U, // ⚠
        0x25CFU, // ●
        0x25CBU, // ○
        0x25CCU, // ◌
        0x25CEU, // ◎
        0x2726U, // ✦
        0x25C6U, // ◆
        0x2190U, // ←
        0x2192U, // →
        0x2191U, // ↑
        0x2193U  // ↓
    };

    const auto decodedUi = DecodeUtf8Codepoints("★☆▶⏸■♪✓✕⚠●○◌◎✦◆←→↑↓");
    REQUIRE(decodedUi.size() == kMandatoryUiSymbols.size());

    int fallbackResolvedCount = 0;
    for (std::size_t i = 0; i < kMandatoryUiSymbols.size(); ++i)
    {
        const std::uint32_t cp = kMandatoryUiSymbols[i];
        REQUIRE(decodedUi[i] == cp);
        const std::uint32_t primaryGid  = LookupSfntGlyphId(primaryBytes, cp);
        const std::uint32_t fallbackGid = LookupSfntGlyphId(fallbackBytes, cp);
        if (fallbackGid > 0U)
            ++fallbackResolvedCount;
        const std::uint32_t chainGid = (primaryGid > 0U) ? primaryGid : fallbackGid;
        REQUIRE(chainGid > 0U);
    }
    REQUIRE(fallbackResolvedCount > 0);

    // Also verify CJK + Japanese kanji/kana sample characters in the combined font chain
    for (const std::uint32_t cp : DecodeUtf8Codepoints("樱华道场桜ノ詩新建验证初音ミク"))
    {
        const std::uint32_t chainGid = LookupSfntGlyphId(primaryBytes, cp) > 0U
                                           ? LookupSfntGlyphId(primaryBytes, cp)
                                           : LookupSfntGlyphId(fallbackBytes, cp);
        REQUIRE(chainGid > 0U);
    }
}
