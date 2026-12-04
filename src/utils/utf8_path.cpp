#include "utils/utf8_path.h"

#include <cstddef>
#include <cstdint>
#include <exception>
#include <fstream>
#include <limits>
#include <system_error>

namespace sakura::utils
{

std::filesystem::path Utf8ToPath(std::string_view utf8)
{
    if (utf8.empty())
    {
        return std::filesystem::path{};
    }

    try
    {
        return std::filesystem::path(
            std::u8string_view(reinterpret_cast<const char8_t*>(utf8.data()), utf8.size()));
    }
    catch (const std::exception&)
    {
        std::u8string sanitized;
        sanitized.reserve(utf8.size());
        for (std::size_t i = 0; i < utf8.size();)
        {
            const auto b0 = static_cast<std::uint8_t>(utf8[i]);
            if (b0 <= 0x7FU)
            {
                sanitized.push_back(static_cast<char8_t>(b0));
                ++i;
            }
            else if (b0 >= 0xC2U && b0 <= 0xDFU && i + 1 < utf8.size()
                     && (static_cast<std::uint8_t>(utf8[i + 1]) & 0xC0U) == 0x80U)
            {
                sanitized.push_back(static_cast<char8_t>(b0));
                sanitized.push_back(static_cast<char8_t>(static_cast<std::uint8_t>(utf8[i + 1])));
                i += 2;
            }
            else if (b0 >= 0xE0U && b0 <= 0xEFU && i + 2 < utf8.size())
            {
                const auto b1            = static_cast<std::uint8_t>(utf8[i + 1]);
                const auto b2            = static_cast<std::uint8_t>(utf8[i + 2]);
                const std::uint8_t low   = (b0 == 0xE0U) ? 0xA0U : 0x80U;
                const std::uint8_t high  = (b0 == 0xEDU) ? 0x9FU : 0xBFU;
                if (b1 >= low && b1 <= high && (b2 & 0xC0U) == 0x80U)
                {
                    sanitized.push_back(static_cast<char8_t>(b0));
                    sanitized.push_back(static_cast<char8_t>(b1));
                    sanitized.push_back(static_cast<char8_t>(b2));
                    i += 3;
                }
                else
                {
                    sanitized.push_back(u8'?');
                    ++i;
                }
            }
            else if (b0 >= 0xF0U && b0 <= 0xF4U && i + 3 < utf8.size())
            {
                const auto b1            = static_cast<std::uint8_t>(utf8[i + 1]);
                const auto b2            = static_cast<std::uint8_t>(utf8[i + 2]);
                const auto b3            = static_cast<std::uint8_t>(utf8[i + 3]);
                const std::uint8_t low   = (b0 == 0xF0U) ? 0x90U : 0x80U;
                const std::uint8_t high  = (b0 == 0xF4U) ? 0x8FU : 0xBFU;
                if (b1 >= low && b1 <= high && (b2 & 0xC0U) == 0x80U && (b3 & 0xC0U) == 0x80U)
                {
                    sanitized.push_back(static_cast<char8_t>(b0));
                    sanitized.push_back(static_cast<char8_t>(b1));
                    sanitized.push_back(static_cast<char8_t>(b2));
                    sanitized.push_back(static_cast<char8_t>(b3));
                    i += 4;
                }
                else
                {
                    sanitized.push_back(u8'?');
                    ++i;
                }
            }
            else
            {
                sanitized.push_back(u8'?');
                ++i;
            }
        }
        return std::filesystem::path(std::u8string_view(sanitized));
    }
}

std::string PathToUtf8(const std::filesystem::path& path)
{
    if (path.empty())
    {
        return {};
    }
    const std::u8string u8 = path.u8string();
    if (u8.empty())
    {
        return {};
    }
    return std::string(reinterpret_cast<const char*>(u8.data()), u8.size());
}

std::string PathToGenericUtf8(const std::filesystem::path& path)
{
    if (path.empty())
    {
        return {};
    }
    const std::u8string u8 = path.lexically_normal().generic_u8string();
    if (u8.empty())
    {
        return {};
    }
    return std::string(reinterpret_cast<const char*>(u8.data()), u8.size());
}

bool ReadFileBytes(const std::filesystem::path& path, std::string& outBytes)
{
    outBytes.clear();
    if (path.empty())
    {
        return false;
    }

    std::error_code ec;
    if (std::filesystem::is_directory(path, ec))
    {
        return false;
    }

    std::ifstream stream(path, std::ios::binary | std::ios::ate);
    if (!stream.is_open())
    {
        return false;
    }

    const std::streampos endPos = stream.tellg();
    if (endPos > std::streampos(0))
    {
        const auto rawSize = static_cast<std::uintmax_t>(endPos);
        if (rawSize > static_cast<std::uintmax_t>(std::numeric_limits<std::size_t>::max()))
        {
            return false;
        }

        stream.seekg(0, std::ios::beg);
        if (!stream.good())
        {
            return false;
        }

        const auto targetSize = static_cast<std::size_t>(rawSize);
        outBytes.resize(targetSize);

        constexpr std::size_t MAX_READ_CHUNK = static_cast<std::size_t>(64U) * 1024U * 1024U;
        std::size_t offset                   = 0;
        while (offset < targetSize)
        {
            const std::size_t remaining = targetSize - offset;
            const std::size_t toRead    = (remaining > MAX_READ_CHUNK) ? MAX_READ_CHUNK : remaining;
            stream.read(outBytes.data() + offset, static_cast<std::streamsize>(toRead));
            const std::streamsize got = stream.gcount();
            if (got <= 0 || stream.bad())
            {
                outBytes.clear();
                return false;
            }
            offset += static_cast<std::size_t>(got);
        }
        return true;
    }

    if (endPos == std::streampos(0))
    {
        return true;
    }

    stream.clear();
    stream.seekg(0, std::ios::beg);
    char buffer[8192];
    while (stream.read(buffer, static_cast<std::streamsize>(sizeof(buffer))) || stream.gcount() > 0)
    {
        if (stream.bad())
        {
            outBytes.clear();
            return false;
        }
        outBytes.append(buffer, static_cast<std::size_t>(stream.gcount()));
    }
    if (stream.bad())
    {
        outBytes.clear();
        return false;
    }
    return true;
}

bool ReadFileBytesUtf8Path(std::string_view utf8Path, std::string& outBytes)
{
    return ReadFileBytes(Utf8ToPath(utf8Path), outBytes);
}

} // namespace sakura::utils
