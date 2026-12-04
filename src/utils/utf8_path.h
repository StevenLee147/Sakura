#pragma once

// utf8_path.h — Cross-platform UTF-8 <-> std::filesystem::path bridge (zero ACP corruption)

#include <filesystem>
#include <string>
#include <string_view>

namespace sakura::utils
{

// Constructs a std::filesystem::path from a UTF-8 byte sequence without Windows ACP locale misinterpretation.
std::filesystem::path Utf8ToPath(std::string_view utf8);

// Extracts a UTF-8 std::string from a std::filesystem::path using native separators.
std::string PathToUtf8(const std::filesystem::path& path);

// Extracts a lexically normalized UTF-8 std::string using generic forward-slash ('/') separators.
std::string PathToGenericUtf8(const std::filesystem::path& path);

// Reads raw binary bytes from a file path given as UTF-8.
bool ReadFileBytesUtf8Path(std::string_view utf8Path, std::string& outBytes);

// Reads raw binary bytes from a std::filesystem::path.
bool ReadFileBytes(const std::filesystem::path& path, std::string& outBytes);

} // namespace sakura::utils
