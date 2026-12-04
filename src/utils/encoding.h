#pragma once

// encoding.h — Multi-encoding detector and lossless UTF-8 normalizer (UTF-8/16, GB18030/GBK, Shift-JIS, Big5, CP1252)

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace sakura::utils
{

enum class DetectedEncoding
{
    Utf8,
    Utf8Bom,
    Utf16Le,
    Utf16Be,
    ShiftJis,
    Gb18030,
    Big5,
    Windows1252
};

// Strictly validates RFC 3629 UTF-8 (rejects overlong sequences, UTF-16 surrogates, and > U+10FFFF).
bool IsValidUtf8(std::string_view bytes) noexcept;

// Decodes UTF-8 into Unicode scalar codepoints (malformed sequences yield U+FFFD).
std::vector<std::uint32_t> DecodeUtf8Codepoints(std::string_view utf8);

// Appends a single Unicode scalar value encoded as UTF-8.
void AppendUtf8Codepoint(std::string& out, std::uint32_t codepoint);

// Detects text encoding via BOM, strict UTF-8 validation, and CJK double-byte statistical scoring.
DetectedEncoding DetectTextEncoding(std::string_view rawBytes) noexcept;

// Normalizes text/metadata bytes into valid UTF-8 (strips BOM, transcodes UTF-16/Shift-JIS/GB18030/Big5/CP1252).
std::string NormalizeToUtf8(std::string_view rawBytes, DetectedEncoding* outDetected = nullptr);

// Normalizes a raw PKZIP entry filename into valid UTF-8 when GPBF bit 11 (0x0800) is unset or bytes are non-UTF-8.
std::string NormalizeZipEntryName(std::string_view rawName, std::uint16_t generalPurposeFlags);

} // namespace sakura::utils
