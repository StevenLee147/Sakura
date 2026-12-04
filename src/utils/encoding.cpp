#include "utils/encoding.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <type_traits>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <cerrno>
#include <iconv.h>
#endif

namespace sakura::utils
{

namespace
{

constexpr std::uint32_t UNICODE_REPLACEMENT_CHAR = 0xFFFDU;

constexpr std::array<std::uint16_t, 32> CP1252_C1_TABLE = {
    0x20ACU, 0xFFFDU, 0x201AU, 0x0192U, 0x201EU, 0x2026U, 0x2020U, 0x2021U,
    0x02C6U, 0x2030U, 0x0160U, 0x2039U, 0x0152U, 0xFFFDU, 0x017DU, 0xFFFDU,
    0xFFFDU, 0x2018U, 0x2019U, 0x201CU, 0x201DU, 0x2022U, 0x2013U, 0x2014U,
    0x02DCU, 0x2122U, 0x0161U, 0x203AU, 0x0153U, 0xFFFDU, 0x017EU, 0x0178U
};

constexpr bool IsUtf16PrintableAsciiPartner(std::uint8_t byte) noexcept
{
    return (byte >= 0x20U && byte <= 0x7EU) || byte == '\r' || byte == '\n' || byte == '\t';
}

constexpr bool IsAsciiLetter(std::uint8_t byte) noexcept
{
    return (byte >= 'A' && byte <= 'Z') || (byte >= 'a' && byte <= 'z');
}

constexpr bool IsDisallowedTextControl(std::uint8_t byte) noexcept
{
    return byte < 0x20U && byte != '\r' && byte != '\n' && byte != '\t';
}

constexpr bool IsDisallowedZipNameControl(std::uint8_t byte) noexcept
{
    return byte < 0x20U || byte == 0x7FU;
}

void AppendCp1252ByteAsUtf8(std::string& out, std::uint8_t byte)
{
    if (byte < 0x80U)
    {
        out.push_back(static_cast<char>(byte));
    }
    else if (byte < 0xA0U)
    {
        AppendUtf8Codepoint(out, CP1252_C1_TABLE[byte - 0x80U]);
    }
    else
    {
        AppendUtf8Codepoint(out, static_cast<std::uint32_t>(byte));
    }
}

struct EncodingScore
{
    std::int64_t score             = 0;
    std::size_t  invalidBytes      = 0;
    std::size_t  multiByteSequences = 0;
};

EncodingScore ScoreShiftJis(std::string_view bytes) noexcept
{
    EncodingScore res{};
    const std::size_t n = bytes.size();

    for (std::size_t i = 0; i < n;)
    {
        const auto b0 = static_cast<std::uint8_t>(bytes[i]);
        if (b0 <= 0x7FU)
        {
            ++i;
            continue;
        }

        const bool isStandardLead = (b0 >= 0x81U && b0 <= 0x9FU) || (b0 >= 0xE0U && b0 <= 0xEFU);
        const bool isCp932ExtLead = (b0 >= 0xFAU && b0 <= 0xFCU);
        if (isStandardLead || isCp932ExtLead)
        {
            if (i + 1 >= n)
            {
                ++res.invalidBytes;
                ++i;
                continue;
            }

            const auto b1        = static_cast<std::uint8_t>(bytes[i + 1]);
            const bool validTrail = (b1 >= 0x40U && b1 <= 0x7EU) || (b1 >= 0x80U && b1 <= 0xFCU);
            if (!validTrail)
            {
                res.invalidBytes += 2;
                ++i;
                continue;
            }

            ++res.multiByteSequences;
            if (b0 == 0x82U && b1 >= 0x9FU && b1 <= 0xF1U)
            {
                // Shift-JIS Hiragana
                res.score += 36;
            }
            else if (b0 == 0x83U && b1 >= 0x40U && b1 <= 0x96U && b1 != 0x7FU)
            {
                // Shift-JIS fullwidth Katakana
                res.score += 36;
            }
            else if (b0 == 0x81U && b1 >= 0x40U && b1 <= 0xACU && b1 != 0x7FU)
            {
                // Japanese punctuation and prolonged sound mark
                res.score += 26;
            }
            else if (b0 == 0x82U
                     && ((b1 >= 0x4FU && b1 <= 0x58U) || (b1 >= 0x60U && b1 <= 0x79U)
                         || (b1 >= 0x81U && b1 <= 0x9AU)))
            {
                // Fullwidth digits and Latin letters
                res.score += 18;
            }
            else if ((b0 == 0x88U && b1 >= 0x9FU && b1 <= 0xFCU)
                     || (b0 >= 0x89U && b0 <= 0x9FU && !(b0 == 0x98U && b1 >= 0x73U && b1 <= 0x9EU)))
            {
                // JIS X 0208 Level 1 common Kanji (0x889F..0x9FFC)
                res.score += 22;
            }
            else if (b0 >= 0xE0U && b0 <= 0xEAU)
            {
                // JIS X 0208 Level 2 Kanji
                res.score += 12;
            }
            else if (isStandardLead)
            {
                res.score += 6;
            }
            else
            {
                res.score += 2;
            }

            i += 2;
            continue;
        }

        if (b0 >= 0xA1U && b0 <= 0xDFU)
        {
            const bool prevKana = (i > 0)
                && (static_cast<std::uint8_t>(bytes[i - 1]) >= 0xA1U
                    && static_cast<std::uint8_t>(bytes[i - 1]) <= 0xDFU);
            const bool nextKana = (i + 1 < n)
                && (static_cast<std::uint8_t>(bytes[i + 1]) >= 0xA1U
                    && static_cast<std::uint8_t>(bytes[i + 1]) <= 0xDFU);
            if (prevKana || nextKana)
            {
                res.score += 8;
                ++res.multiByteSequences;
            }
            else
            {
                res.score += 1;
            }
            ++i;
            continue;
        }

        ++res.invalidBytes;
        ++i;
    }

    return res;
}

EncodingScore ScoreGb18030(std::string_view bytes) noexcept
{
    EncodingScore res{};
    const std::size_t n   = bytes.size();
    bool prevGb2312Hanzi  = false;

    for (std::size_t i = 0; i < n;)
    {
        const auto b0 = static_cast<std::uint8_t>(bytes[i]);
        if (b0 <= 0x7FU)
        {
            prevGb2312Hanzi = false;
            ++i;
            continue;
        }

        if (b0 >= 0x81U && b0 <= 0xFEU)
        {
            // 4-byte GB18030 sequence: [0x81..0xFE][0x30..0x39][0x81..0xFE][0x30..0x39]
            if (i + 3 < n)
            {
                const auto b1 = static_cast<std::uint8_t>(bytes[i + 1]);
                const auto b2 = static_cast<std::uint8_t>(bytes[i + 2]);
                const auto b3 = static_cast<std::uint8_t>(bytes[i + 3]);
                if (b1 >= 0x30U && b1 <= 0x39U && b2 >= 0x81U && b2 <= 0xFEU && b3 >= 0x30U && b3 <= 0x39U)
                {
                    res.multiByteSequences += 2;
                    res.score += 45;
                    prevGb2312Hanzi = false;
                    i += 4;
                    continue;
                }
            }

            // 2-byte GBK sequence: [0x81..0xFE][0x40..0x7E, 0x80..0xFE]
            if (i + 1 < n)
            {
                const auto b1         = static_cast<std::uint8_t>(bytes[i + 1]);
                const bool validTrail = (b1 >= 0x40U && b1 <= 0x7EU) || (b1 >= 0x80U && b1 <= 0xFEU);
                if (validTrail)
                {
                    ++res.multiByteSequences;
                    if (b0 >= 0xB0U && b0 <= 0xD7U && b1 >= 0xA1U && b1 <= 0xFEU
                        && !(b0 == 0xD7U && b1 >= 0xFAU))
                    {
                        // GB2312 Level 1 high-frequency Simplified Hanzi
                        res.score += prevGb2312Hanzi ? 36 : 28;
                        prevGb2312Hanzi = true;
                    }
                    else if (b0 >= 0xD8U && b0 <= 0xF7U && b1 >= 0xA1U && b1 <= 0xFEU)
                    {
                        // GB2312 Level 2 Hanzi
                        res.score += prevGb2312Hanzi ? 32 : 24;
                        prevGb2312Hanzi = true;
                    }
                    else if (b0 >= 0xA1U && b0 <= 0xA3U && b1 >= 0xA1U && b1 <= 0xFEU)
                    {
                        // GB2312 Chinese punctuation & fullwidth ASCII
                        res.score += 20;
                        prevGb2312Hanzi = false;
                    }
                    else if (b0 >= 0xA4U && b0 <= 0xA9U && b1 >= 0xA1U && b1 <= 0xFEU)
                    {
                        // GB2312 Kana / Greek / Cyrillic / Bopomofo / Box drawing
                        res.score += 6;
                        prevGb2312Hanzi = false;
                    }
                    else if ((b0 >= 0xAAU && b0 <= 0xAFU && b1 >= 0xA1U)
                             || (b0 >= 0xF8U && b0 <= 0xFEU && b1 >= 0xA1U)
                             || (b0 >= 0xA1U && b0 <= 0xA7U && b1 <= 0xA0U))
                    {
                        // GBK unassigned user-defined / PUA range
                        prevGb2312Hanzi = false;
                    }
                    else if (b0 >= 0x81U && b0 <= 0xA0U)
                    {
                        // GBK3 rare CJK ideographs
                        res.score += 6;
                        prevGb2312Hanzi = false;
                    }
                    else if (b1 >= 0x80U && b1 <= 0xA0U)
                    {
                        // GBK4 with trail 0x80..0xA0 (invalid in Big5)
                        res.score += 12;
                        prevGb2312Hanzi = false;
                    }
                    else
                    {
                        // GBK4 with trail 0x40..0x7E
                        res.score += 8;
                        prevGb2312Hanzi = false;
                    }

                    i += 2;
                    continue;
                }
            }
        }

        prevGb2312Hanzi = false;
        ++res.invalidBytes;
        ++i;
    }

    return res;
}

EncodingScore ScoreBig5(std::string_view bytes) noexcept
{
    EncodingScore res{};
    const std::size_t n = bytes.size();

    for (std::size_t i = 0; i < n;)
    {
        const auto b0 = static_cast<std::uint8_t>(bytes[i]);
        if (b0 <= 0x7FU)
        {
            ++i;
            continue;
        }

        if (b0 >= 0x81U && b0 <= 0xFEU && i + 1 < n)
        {
            const auto b1         = static_cast<std::uint8_t>(bytes[i + 1]);
            const bool validTrail = (b1 >= 0x40U && b1 <= 0x7EU) || (b1 >= 0xA1U && b1 <= 0xFEU);
            if (!validTrail)
            {
                res.invalidBytes += 2;
                ++i;
                continue;
            }

            ++res.multiByteSequences;
            if ((b0 >= 0xA4U && b0 <= 0xC5U) || (b0 == 0xC6U && b1 <= 0x7EU))
            {
                if (b1 >= 0x40U && b1 <= 0x7EU)
                {
                    // High-confidence Big5 Level 1 Traditional Hanzi with 0x40..0x7E trail
                    res.score += 34;
                }
                else if (b0 <= 0xAFU)
                {
                    // Big5 low-stroke high-frequency Hanzi (0xA4..0xAF; mostly unassigned/non-Hanzi in GB2312)
                    res.score += 30;
                }
                else
                {
                    res.score += 22;
                }
            }
            else if (b0 >= 0xA1U && b0 <= 0xA3U)
            {
                // Big5 punctuation and symbols (e.g. A1 41..7E)
                res.score += (b1 <= 0x7EU) ? 26 : 20;
            }
            else if (b0 >= 0xC9U && b0 <= 0xF9U)
            {
                // Big5 Level 2 Traditional Hanzi
                res.score += 14;
            }
            else
            {
                // Big5-HKSCS / ETen extension area
                res.score += 3;
            }

            i += 2;
            continue;
        }

        ++res.invalidBytes;
        ++i;
    }

    return res;
}

std::int64_t ScoreWindows1252(std::string_view bytes) noexcept
{
    std::int64_t score  = 10;
    const std::size_t n = bytes.size();

    for (std::size_t i = 0; i < n; ++i)
    {
        const auto b = static_cast<std::uint8_t>(bytes[i]);
        if (b < 0x80U)
        {
            continue;
        }

        if (b < 0xA0U && CP1252_C1_TABLE[b - 0x80U] == UNICODE_REPLACEMENT_CHAR)
        {
            // Undefined CP1252 slot (0x81, 0x8D, 0x8F, 0x90, 0x9D)
            score -= 15;
            continue;
        }

        const bool prevHigh = (i > 0) && (static_cast<std::uint8_t>(bytes[i - 1]) >= 0x80U);
        const bool nextHigh = (i + 1 < n) && (static_cast<std::uint8_t>(bytes[i + 1]) >= 0x80U);
        if (!prevHigh && !nextHigh && b >= 0xC0U)
        {
            const bool prevLetter = (i > 0) && IsAsciiLetter(static_cast<std::uint8_t>(bytes[i - 1]));
            const bool nextLetter = (i + 1 < n) && IsAsciiLetter(static_cast<std::uint8_t>(bytes[i + 1]));
            if (prevLetter || nextLetter)
            {
                // Isolated Latin-1 accented letter inside an ASCII word (e.g., "Se\xF1or", "na\xEFve")
                score += 12;
            }
        }
    }

    return score;
}

std::string DecodeUtf16ToUtf8(std::string_view payload, bool littleEndian)
{
    std::string out;
    out.reserve(payload.size() + payload.size() / 2);

    std::size_t i = 0;
    while (i + 1 < payload.size())
    {
        const auto b0 = static_cast<std::uint8_t>(payload[i]);
        const auto b1 = static_cast<std::uint8_t>(payload[i + 1]);
        const std::uint16_t u16 = littleEndian
            ? static_cast<std::uint16_t>(static_cast<std::uint16_t>(b0) | (static_cast<std::uint16_t>(b1) << 8U))
            : static_cast<std::uint16_t>((static_cast<std::uint16_t>(b0) << 8U) | static_cast<std::uint16_t>(b1));

        if (u16 >= 0xD800U && u16 <= 0xDBFFU)
        {
            if (i + 3 < payload.size())
            {
                const auto b2 = static_cast<std::uint8_t>(payload[i + 2]);
                const auto b3 = static_cast<std::uint8_t>(payload[i + 3]);
                const std::uint16_t u16Low = littleEndian
                    ? static_cast<std::uint16_t>(
                          static_cast<std::uint16_t>(b2) | (static_cast<std::uint16_t>(b3) << 8U))
                    : static_cast<std::uint16_t>(
                          (static_cast<std::uint16_t>(b2) << 8U) | static_cast<std::uint16_t>(b3));
                if (u16Low >= 0xDC00U && u16Low <= 0xDFFFU)
                {
                    const std::uint32_t cp = 0x10000U
                        + (((static_cast<std::uint32_t>(u16) - 0xD800U) << 10U)
                           | (static_cast<std::uint32_t>(u16Low) - 0xDC00U));
                    AppendUtf8Codepoint(out, cp);
                    i += 4;
                    continue;
                }
            }
            AppendUtf8Codepoint(out, UNICODE_REPLACEMENT_CHAR);
            i += 2;
            continue;
        }

        if (u16 >= 0xDC00U && u16 <= 0xDFFFU)
        {
            AppendUtf8Codepoint(out, UNICODE_REPLACEMENT_CHAR);
            i += 2;
            continue;
        }

        AppendUtf8Codepoint(out, static_cast<std::uint32_t>(u16));
        i += 2;
    }

    if (i < payload.size())
    {
        AppendUtf8Codepoint(out, UNICODE_REPLACEMENT_CHAR);
    }

    return out;
}

#ifdef _WIN32
std::string ConvertLegacyBytesToUtf8(std::string_view input, DetectedEncoding encoding)
{
    if (input.empty())
    {
        return {};
    }

    std::array<UINT, 2> codePages{};
    std::size_t cpCount = 0;
    switch (encoding)
    {
    case DetectedEncoding::Gb18030:
        codePages[0] = 54936U;
        codePages[1] = 936U;
        cpCount      = 2;
        break;
    case DetectedEncoding::ShiftJis:
        codePages[0] = 932U;
        cpCount      = 1;
        break;
    case DetectedEncoding::Big5:
        codePages[0] = 950U;
        cpCount      = 1;
        break;
    case DetectedEncoding::Windows1252:
    default:
        codePages[0] = 1252U;
        cpCount      = 1;
        break;
    }

    std::string result;
    constexpr std::size_t MAX_WIN32_CHUNK = 16U * 1024U * 1024U;
    std::size_t offset                    = 0;

    while (offset < input.size())
    {
        std::size_t chunkLen = input.size() - offset;
        if (chunkLen > MAX_WIN32_CHUNK)
        {
            chunkLen = MAX_WIN32_CHUNK;
            std::size_t adjusted = chunkLen;
            while (adjusted > MAX_WIN32_CHUNK - 16U
                   && static_cast<std::uint8_t>(input[offset + adjusted - 1]) >= 0x80U)
            {
                --adjusted;
            }
            if (static_cast<std::uint8_t>(input[offset + adjusted - 1]) < 0x80U)
            {
                chunkLen = adjusted;
            }
        }

        const char* srcPtr = input.data() + offset;
        const int srcLen   = static_cast<int>(chunkLen);

        int wideLen   = 0;
        UINT chosenCp = 0;
        for (std::size_t i = 0; i < cpCount; ++i)
        {
            const UINT cp = codePages[i];
            wideLen       = ::MultiByteToWideChar(cp, 0, srcPtr, srcLen, nullptr, 0);
            if (wideLen > 0)
            {
                chosenCp = cp;
                break;
            }
        }

        bool convertedOk = false;
        if (wideLen > 0 && chosenCp != 0)
        {
            std::wstring wide(static_cast<std::size_t>(wideLen), L'\0');
            const int convertedWide = ::MultiByteToWideChar(chosenCp, 0, srcPtr, srcLen, wide.data(), wideLen);
            if (convertedWide > 0)
            {
                const int utf8Len = ::WideCharToMultiByte(
                    CP_UTF8, 0, wide.data(), convertedWide, nullptr, 0, nullptr, nullptr);
                if (utf8Len > 0)
                {
                    const std::size_t prevSize = result.size();
                    result.resize(prevSize + static_cast<std::size_t>(utf8Len));
                    const int written = ::WideCharToMultiByte(
                        CP_UTF8, 0, wide.data(), convertedWide, result.data() + prevSize, utf8Len, nullptr, nullptr);
                    if (written > 0)
                    {
                        result.resize(prevSize + static_cast<std::size_t>(written));
                        convertedOk = true;
                    }
                    else
                    {
                        result.resize(prevSize);
                    }
                }
            }
        }

        if (!convertedOk)
        {
            for (std::size_t k = 0; k < chunkLen; ++k)
            {
                AppendCp1252ByteAsUtf8(result, static_cast<std::uint8_t>(srcPtr[k]));
            }
        }

        offset += chunkLen;
    }

    return result;
}
#else
std::string ConvertLegacyBytesToUtf8(std::string_view input, DetectedEncoding encoding)
{
    if (input.empty())
    {
        return {};
    }

    static constexpr std::array<const char*, 3> GB_NAMES    = { "GB18030", "GBK", "CP936" };
    static constexpr std::array<const char*, 3> SJIS_NAMES  = { "CP932", "SHIFT-JIS", "SHIFT_JIS" };
    static constexpr std::array<const char*, 3> BIG5_NAMES  = { "BIG5", "BIG5-HKSCS", "CP950" };
    static constexpr std::array<const char*, 3> LATIN_NAMES = { "CP1252", "WINDOWS-1252", "ISO-8859-1" };

    const char* const* candidates = LATIN_NAMES.data();
    std::size_t candidateCount    = LATIN_NAMES.size();
    switch (encoding)
    {
    case DetectedEncoding::Gb18030:
        candidates     = GB_NAMES.data();
        candidateCount = GB_NAMES.size();
        break;
    case DetectedEncoding::ShiftJis:
        candidates     = SJIS_NAMES.data();
        candidateCount = SJIS_NAMES.size();
        break;
    case DetectedEncoding::Big5:
        candidates     = BIG5_NAMES.data();
        candidateCount = BIG5_NAMES.size();
        break;
    case DetectedEncoding::Windows1252:
    default:
        candidates     = LATIN_NAMES.data();
        candidateCount = LATIN_NAMES.size();
        break;
    }

    const auto makeInvalidHandle = []<typename T>(T*) noexcept -> T {
        if constexpr (std::is_pointer_v<T>)
        {
            return reinterpret_cast<T>(static_cast<std::intptr_t>(-1));
        }
        else
        {
            return static_cast<T>(-1);
        }
    };
    const iconv_t invalidHandle = makeInvalidHandle(static_cast<iconv_t*>(nullptr));

    iconv_t cd = invalidHandle;
    for (std::size_t i = 0; i < candidateCount; ++i)
    {
        cd = ::iconv_open("UTF-8", candidates[i]);
        if (cd != invalidHandle)
        {
            break;
        }
    }

    if (cd == invalidHandle)
    {
        std::string fallback;
        fallback.reserve(input.size() * 2);
        for (const char ch : input)
        {
            AppendCp1252ByteAsUtf8(fallback, static_cast<std::uint8_t>(ch));
        }
        return fallback;
    }

    std::string result;
    result.reserve(input.size() + input.size() / 2 + 16);

    char* inPtr             = const_cast<char*>(input.data());
    std::size_t inBytesLeft = input.size();
    std::array<char, 4096> outBuf{};

    while (inBytesLeft > 0)
    {
        char* outPtr             = outBuf.data();
        std::size_t outBytesLeft = outBuf.size();

        const std::size_t rc       = ::iconv(cd, &inPtr, &inBytesLeft, &outPtr, &outBytesLeft);
        const std::size_t produced = outBuf.size() - outBytesLeft;
        if (produced > 0)
        {
            result.append(outBuf.data(), produced);
        }

        if (rc == static_cast<std::size_t>(-1))
        {
            if (errno == E2BIG)
            {
                continue;
            }
            AppendUtf8Codepoint(result, UNICODE_REPLACEMENT_CHAR);
            ::iconv(cd, nullptr, nullptr, nullptr, nullptr);
            if (errno == EINVAL)
            {
                break;
            }
            if (inBytesLeft > 0)
            {
                ++inPtr;
                --inBytesLeft;
            }
        }
    }

    for (;;)
    {
        char* outPtr               = outBuf.data();
        std::size_t outBytesLeft   = outBuf.size();
        const std::size_t rc       = ::iconv(cd, nullptr, nullptr, &outPtr, &outBytesLeft);
        const std::size_t produced = outBuf.size() - outBytesLeft;
        if (produced > 0)
        {
            result.append(outBuf.data(), produced);
        }
        if (rc != static_cast<std::size_t>(-1) || errno != E2BIG)
        {
            break;
        }
    }

    ::iconv_close(cd);
    return result;
}
#endif

std::string SanitizeAndEnsureValidUtf8(std::string_view candidate, bool stripAllControls)
{
    if (candidate.empty())
    {
        return {};
    }

    if (IsValidUtf8(candidate))
    {
        std::string clean;
        clean.reserve(candidate.size());
        for (const char ch : candidate)
        {
            const auto byte = static_cast<std::uint8_t>(ch);
            if (stripAllControls ? IsDisallowedZipNameControl(byte) : IsDisallowedTextControl(byte))
            {
                continue;
            }
            clean.push_back(ch);
        }
        return clean;
    }

    const std::vector<std::uint32_t> codepoints = DecodeUtf8Codepoints(candidate);
    std::string clean;
    clean.reserve(candidate.size());
    for (const std::uint32_t cp : codepoints)
    {
        if (cp <= 0x7FU)
        {
            const auto byte = static_cast<std::uint8_t>(cp);
            if (stripAllControls ? IsDisallowedZipNameControl(byte) : IsDisallowedTextControl(byte))
            {
                continue;
            }
        }
        AppendUtf8Codepoint(clean, cp);
    }
    return clean;
}

} // namespace

bool IsValidUtf8(std::string_view bytes) noexcept
{
    const std::size_t n = bytes.size();
    for (std::size_t i = 0; i < n;)
    {
        const auto b0 = static_cast<std::uint8_t>(bytes[i]);
        if (b0 <= 0x7FU)
        {
            ++i;
            continue;
        }

        if (b0 >= 0xC2U && b0 <= 0xDFU)
        {
            if (i + 1 >= n)
            {
                return false;
            }
            const auto b1 = static_cast<std::uint8_t>(bytes[i + 1]);
            if ((b1 & 0xC0U) != 0x80U)
            {
                return false;
            }
            i += 2;
            continue;
        }

        if (b0 >= 0xE0U && b0 <= 0xEFU)
        {
            if (i + 2 >= n)
            {
                return false;
            }
            const auto b1           = static_cast<std::uint8_t>(bytes[i + 1]);
            const auto b2           = static_cast<std::uint8_t>(bytes[i + 2]);
            const std::uint8_t low  = (b0 == 0xE0U) ? 0xA0U : 0x80U;
            const std::uint8_t high = (b0 == 0xEDU) ? 0x9FU : 0xBFU;
            if (b1 < low || b1 > high || (b2 & 0xC0U) != 0x80U)
            {
                return false;
            }
            i += 3;
            continue;
        }

        if (b0 >= 0xF0U && b0 <= 0xF4U)
        {
            if (i + 3 >= n)
            {
                return false;
            }
            const auto b1           = static_cast<std::uint8_t>(bytes[i + 1]);
            const auto b2           = static_cast<std::uint8_t>(bytes[i + 2]);
            const auto b3           = static_cast<std::uint8_t>(bytes[i + 3]);
            const std::uint8_t low  = (b0 == 0xF0U) ? 0x90U : 0x80U;
            const std::uint8_t high = (b0 == 0xF4U) ? 0x8FU : 0xBFU;
            if (b1 < low || b1 > high || (b2 & 0xC0U) != 0x80U || (b3 & 0xC0U) != 0x80U)
            {
                return false;
            }
            i += 4;
            continue;
        }

        return false;
    }

    return true;
}

void AppendUtf8Codepoint(std::string& out, std::uint32_t codepoint)
{
    if (codepoint > 0x10FFFFU || (codepoint >= 0xD800U && codepoint <= 0xDFFFU))
    {
        codepoint = UNICODE_REPLACEMENT_CHAR;
    }

    if (codepoint <= 0x7FU)
    {
        out.push_back(static_cast<char>(codepoint));
    }
    else if (codepoint <= 0x7FFU)
    {
        out.push_back(static_cast<char>(0xC0U | (codepoint >> 6U)));
        out.push_back(static_cast<char>(0x80U | (codepoint & 0x3FU)));
    }
    else if (codepoint <= 0xFFFFU)
    {
        out.push_back(static_cast<char>(0xE0U | (codepoint >> 12U)));
        out.push_back(static_cast<char>(0x80U | ((codepoint >> 6U) & 0x3FU)));
        out.push_back(static_cast<char>(0x80U | (codepoint & 0x3FU)));
    }
    else
    {
        out.push_back(static_cast<char>(0xF0U | (codepoint >> 18U)));
        out.push_back(static_cast<char>(0x80U | ((codepoint >> 12U) & 0x3FU)));
        out.push_back(static_cast<char>(0x80U | ((codepoint >> 6U) & 0x3FU)));
        out.push_back(static_cast<char>(0x80U | (codepoint & 0x3FU)));
    }
}

std::vector<std::uint32_t> DecodeUtf8Codepoints(std::string_view utf8)
{
    std::vector<std::uint32_t> out;
    out.reserve(utf8.size());

    const std::size_t n = utf8.size();
    for (std::size_t i = 0; i < n;)
    {
        const auto b0 = static_cast<std::uint8_t>(utf8[i]);
        if (b0 <= 0x7FU)
        {
            out.push_back(static_cast<std::uint32_t>(b0));
            ++i;
            continue;
        }

        if (b0 >= 0xC2U && b0 <= 0xDFU)
        {
            if (i + 1 < n && (static_cast<std::uint8_t>(utf8[i + 1]) & 0xC0U) == 0x80U)
            {
                const auto b1 = static_cast<std::uint8_t>(utf8[i + 1]);
                out.push_back(((static_cast<std::uint32_t>(b0) & 0x1FU) << 6U)
                              | (static_cast<std::uint32_t>(b1) & 0x3FU));
                i += 2;
            }
            else
            {
                out.push_back(UNICODE_REPLACEMENT_CHAR);
                ++i;
            }
            continue;
        }

        if (b0 >= 0xE0U && b0 <= 0xEFU)
        {
            const std::uint8_t low  = (b0 == 0xE0U) ? 0xA0U : 0x80U;
            const std::uint8_t high = (b0 == 0xEDU) ? 0x9FU : 0xBFU;
            if (i + 1 < n)
            {
                const auto b1 = static_cast<std::uint8_t>(utf8[i + 1]);
                if (b1 >= low && b1 <= high)
                {
                    if (i + 2 < n && (static_cast<std::uint8_t>(utf8[i + 2]) & 0xC0U) == 0x80U)
                    {
                        const auto b2 = static_cast<std::uint8_t>(utf8[i + 2]);
                        out.push_back(((static_cast<std::uint32_t>(b0) & 0x0FU) << 12U)
                                      | ((static_cast<std::uint32_t>(b1) & 0x3FU) << 6U)
                                      | (static_cast<std::uint32_t>(b2) & 0x3FU));
                        i += 3;
                    }
                    else
                    {
                        out.push_back(UNICODE_REPLACEMENT_CHAR);
                        i += 2;
                    }
                    continue;
                }
            }
            out.push_back(UNICODE_REPLACEMENT_CHAR);
            ++i;
            continue;
        }

        if (b0 >= 0xF0U && b0 <= 0xF4U)
        {
            const std::uint8_t low  = (b0 == 0xF0U) ? 0x90U : 0x80U;
            const std::uint8_t high = (b0 == 0xF4U) ? 0x8FU : 0xBFU;
            if (i + 1 < n)
            {
                const auto b1 = static_cast<std::uint8_t>(utf8[i + 1]);
                if (b1 >= low && b1 <= high)
                {
                    if (i + 2 < n && (static_cast<std::uint8_t>(utf8[i + 2]) & 0xC0U) == 0x80U)
                    {
                        if (i + 3 < n && (static_cast<std::uint8_t>(utf8[i + 3]) & 0xC0U) == 0x80U)
                        {
                            const auto b2 = static_cast<std::uint8_t>(utf8[i + 2]);
                            const auto b3 = static_cast<std::uint8_t>(utf8[i + 3]);
                            out.push_back(((static_cast<std::uint32_t>(b0) & 0x07U) << 18U)
                                          | ((static_cast<std::uint32_t>(b1) & 0x3FU) << 12U)
                                          | ((static_cast<std::uint32_t>(b2) & 0x3FU) << 6U)
                                          | (static_cast<std::uint32_t>(b3) & 0x3FU));
                            i += 4;
                        }
                        else
                        {
                            out.push_back(UNICODE_REPLACEMENT_CHAR);
                            i += 3;
                        }
                    }
                    else
                    {
                        out.push_back(UNICODE_REPLACEMENT_CHAR);
                        i += 2;
                    }
                    continue;
                }
            }
            out.push_back(UNICODE_REPLACEMENT_CHAR);
            ++i;
            continue;
        }

        out.push_back(UNICODE_REPLACEMENT_CHAR);
        ++i;
    }

    return out;
}

DetectedEncoding DetectTextEncoding(std::string_view rawBytes) noexcept
{
    if (rawBytes.empty())
    {
        return DetectedEncoding::Utf8;
    }

    // a) Check explicit BOMs first
    if (rawBytes.size() >= 3 && static_cast<std::uint8_t>(rawBytes[0]) == 0xEFU
        && static_cast<std::uint8_t>(rawBytes[1]) == 0xBBU && static_cast<std::uint8_t>(rawBytes[2]) == 0xBFU)
    {
        return DetectedEncoding::Utf8Bom;
    }
    if (rawBytes.size() >= 2 && static_cast<std::uint8_t>(rawBytes[0]) == 0xFFU
        && static_cast<std::uint8_t>(rawBytes[1]) == 0xFEU)
    {
        return DetectedEncoding::Utf16Le;
    }
    if (rawBytes.size() >= 2 && static_cast<std::uint8_t>(rawBytes[0]) == 0xFEU
        && static_cast<std::uint8_t>(rawBytes[1]) == 0xFFU)
    {
        return DetectedEncoding::Utf16Be;
    }

    // Detect BOM-less UTF-16LE / UTF-16BE via NUL-paired printable ASCII density (>= 35%)
    if (rawBytes.size() >= 4 && (rawBytes.size() % 2U) == 0U)
    {
        const std::size_t pairCount = rawBytes.size() / 2U;
        std::size_t leZeroAscii     = 0;
        std::size_t beZeroAscii     = 0;

        for (std::size_t p = 0; p < pairCount; ++p)
        {
            const auto evenByte = static_cast<std::uint8_t>(rawBytes[p * 2U]);
            const auto oddByte  = static_cast<std::uint8_t>(rawBytes[p * 2U + 1U]);
            if (oddByte == 0x00U && IsUtf16PrintableAsciiPartner(evenByte))
            {
                ++leZeroAscii;
            }
            if (evenByte == 0x00U && IsUtf16PrintableAsciiPartner(oddByte))
            {
                ++beZeroAscii;
            }
        }

        if (leZeroAscii >= beZeroAscii && leZeroAscii * 100U >= pairCount * 35U)
        {
            return DetectedEncoding::Utf16Le;
        }
        if (beZeroAscii > leZeroAscii && beZeroAscii * 100U >= pairCount * 35U)
        {
            return DetectedEncoding::Utf16Be;
        }
    }

    // b) Strict RFC 3629 UTF-8 validation
    if (IsValidUtf8(rawBytes))
    {
        return DetectedEncoding::Utf8;
    }

    // c) Statistical + structural scoring across ShiftJis, Gb18030, Big5, and Windows1252
    std::size_t nonAsciiBytes = 0;
    for (const char ch : rawBytes)
    {
        if (static_cast<std::uint8_t>(ch) >= 0x80U)
        {
            ++nonAsciiBytes;
        }
    }

    const EncodingScore sjis = ScoreShiftJis(rawBytes);
    const EncodingScore gb   = ScoreGb18030(rawBytes);
    const EncodingScore big5 = ScoreBig5(rawBytes);
    const std::int64_t cp1252Score = ScoreWindows1252(rawBytes);

    struct Candidate
    {
        DetectedEncoding encoding;
        EncodingScore    metrics;
    };

    const std::array<Candidate, 3> cjkCandidates = { {
        { DetectedEncoding::ShiftJis, sjis },
        { DetectedEncoding::Gb18030, gb },
        { DetectedEncoding::Big5, big5 }
    } };

    // Prefer structurally clean CJK candidates (zero invalid bytes)
    DetectedEncoding bestCleanEncoding = DetectedEncoding::Windows1252;
    std::int64_t bestCleanScore        = cp1252Score;
    for (const auto& cand : cjkCandidates)
    {
        if (cand.metrics.invalidBytes == 0 && cand.metrics.multiByteSequences > 0
            && cand.metrics.score > bestCleanScore)
        {
            bestCleanScore    = cand.metrics.score;
            bestCleanEncoding = cand.encoding;
        }
    }

    if (bestCleanEncoding != DetectedEncoding::Windows1252)
    {
        return bestCleanEncoding;
    }

    // Tolerate rare invalid bytes (<= 5% of non-ASCII bytes) in large real-world CJK files
    DetectedEncoding bestTolerantEncoding = DetectedEncoding::Windows1252;
    std::int64_t bestTolerantScore        = cp1252Score;
    for (const auto& cand : cjkCandidates)
    {
        if (cand.metrics.multiByteSequences > 0 && cand.metrics.invalidBytes * 20U <= nonAsciiBytes)
        {
            const std::int64_t penalized =
                cand.metrics.score - static_cast<std::int64_t>(cand.metrics.invalidBytes) * 60;
            if (penalized > bestTolerantScore)
            {
                bestTolerantScore    = penalized;
                bestTolerantEncoding = cand.encoding;
            }
        }
    }

    return bestTolerantEncoding;
}

std::string NormalizeToUtf8(std::string_view rawBytes, DetectedEncoding* outDetected)
{
    const DetectedEncoding detected = DetectTextEncoding(rawBytes);
    if (outDetected != nullptr)
    {
        *outDetected = detected;
    }

    if (rawBytes.empty())
    {
        return {};
    }

    std::string converted;
    switch (detected)
    {
    case DetectedEncoding::Utf8:
        return SanitizeAndEnsureValidUtf8(rawBytes, false);

    case DetectedEncoding::Utf8Bom:
    {
        const std::string_view payload = (rawBytes.size() >= 3) ? rawBytes.substr(3) : std::string_view{};
        return SanitizeAndEnsureValidUtf8(payload, false);
    }

    case DetectedEncoding::Utf16Le:
    {
        std::string_view payload = rawBytes;
        if (payload.size() >= 2 && static_cast<std::uint8_t>(payload[0]) == 0xFFU
            && static_cast<std::uint8_t>(payload[1]) == 0xFEU)
        {
            payload.remove_prefix(2);
        }
        converted = DecodeUtf16ToUtf8(payload, true);
        return SanitizeAndEnsureValidUtf8(converted, false);
    }

    case DetectedEncoding::Utf16Be:
    {
        std::string_view payload = rawBytes;
        if (payload.size() >= 2 && static_cast<std::uint8_t>(payload[0]) == 0xFEU
            && static_cast<std::uint8_t>(payload[1]) == 0xFFU)
        {
            payload.remove_prefix(2);
        }
        converted = DecodeUtf16ToUtf8(payload, false);
        return SanitizeAndEnsureValidUtf8(converted, false);
    }

    case DetectedEncoding::ShiftJis:
    case DetectedEncoding::Gb18030:
    case DetectedEncoding::Big5:
    case DetectedEncoding::Windows1252:
    default:
        converted = ConvertLegacyBytesToUtf8(rawBytes, detected);
        return SanitizeAndEnsureValidUtf8(converted, false);
    }
}

std::string NormalizeZipEntryName(std::string_view rawName, std::uint16_t generalPurposeFlags)
{
    if (rawName.empty())
    {
        return {};
    }

    const bool hasUtf8Flag = (generalPurposeFlags & 0x0800U) != 0U;
    if ((hasUtf8Flag && IsValidUtf8(rawName)) || IsValidUtf8(rawName))
    {
        std::string_view payload = rawName;
        if (payload.size() >= 3 && static_cast<std::uint8_t>(payload[0]) == 0xEFU
            && static_cast<std::uint8_t>(payload[1]) == 0xBBU && static_cast<std::uint8_t>(payload[2]) == 0xBFU)
        {
            payload.remove_prefix(3);
        }
        return SanitizeAndEnsureValidUtf8(payload, true);
    }

    const std::string normalized = NormalizeToUtf8(rawName, nullptr);
    return SanitizeAndEnsureValidUtf8(normalized, true);
}

} // namespace sakura::utils
