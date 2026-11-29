#include "core/auth_store.h"

#include "core/paths.h"
#include "utils/file_io.h"
#include "utils/logger.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <limits>
#include <nlohmann/json.hpp>
#include <system_error>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <wincrypt.h>
#include <dpapi.h>
#endif

namespace sakura::core
{

namespace
{

constexpr std::string_view kDefaultServerUrl = "https://steven-lee.tech:233";
constexpr std::string_view kAuthEntropy      = "Sakura::AuthStore::v2.1";
constexpr std::string_view kDpapiPrefix      = "dpapi:";
constexpr std::string_view kObfPrefix        = "obf:";
constexpr char kBase64Alphabet[]             = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

constexpr std::uint32_t Rotr32(std::uint32_t value, unsigned int shift) noexcept
{
    return (value >> shift) | (value << (32u - shift));
}

std::array<std::uint8_t, 32> Sha256(const std::uint8_t* data, std::size_t len)
{
    static constexpr std::array<std::uint32_t, 64> kRoundConstants = {
        0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u, 0x3956c25bu, 0x59f111f1u, 0x923f82a4u, 0xab1c5ed5u,
        0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u, 0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u,
        0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu, 0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
        0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u, 0xc6e00bf3u, 0xd5a79147u, 0x06ca6351u, 0x14292967u,
        0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u, 0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u,
        0xa2bfe8a1u, 0xa81a664bu, 0xc24b8b70u, 0xc76c51a3u, 0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
        0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u, 0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu, 0x682e6ff3u,
        0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u, 0x90beffafu, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u
    };

    std::array<std::uint32_t, 8> state = {
        0x6a09e667u, 0xbb67ae85u, 0x3c6ef372u, 0xa54ff53au,
        0x510e527fu, 0x9b05688cu, 0x1f83d9abu, 0x5be0cd19u
    };

    const std::uint64_t bitLen = static_cast<std::uint64_t>(len) * 8ull;
    const std::size_t   rem    = (len + 1u) % 64u;
    const std::size_t   padZeros = (rem <= 56u) ? (56u - rem) : (120u - rem);
    std::vector<std::uint8_t> msg(len + 1u + padZeros + 8u, 0u);
    if (len > 0 && data != nullptr)
    {
        std::memcpy(msg.data(), data, len);
    }
    msg[len] = 0x80u;
    for (std::size_t i = 0; i < 8u; ++i)
    {
        msg[msg.size() - 8u + i] = static_cast<std::uint8_t>((bitLen >> ((7u - i) * 8u)) & 0xFFu);
    }

    std::array<std::uint32_t, 64> w{};
    for (std::size_t chunk = 0; chunk < msg.size(); chunk += 64u)
    {
        for (std::size_t i = 0; i < 16u; ++i)
        {
            const std::size_t idx = chunk + i * 4u;
            w[i] = (static_cast<std::uint32_t>(msg[idx]) << 24u)
                 | (static_cast<std::uint32_t>(msg[idx + 1u]) << 16u)
                 | (static_cast<std::uint32_t>(msg[idx + 2u]) << 8u)
                 | static_cast<std::uint32_t>(msg[idx + 3u]);
        }
        for (std::size_t i = 16u; i < 64u; ++i)
        {
            const std::uint32_t s0 = Rotr32(w[i - 15u], 7u) ^ Rotr32(w[i - 15u], 18u) ^ (w[i - 15u] >> 3u);
            const std::uint32_t s1 = Rotr32(w[i - 2u], 17u) ^ Rotr32(w[i - 2u], 19u) ^ (w[i - 2u] >> 10u);
            w[i] = w[i - 16u] + s0 + w[i - 7u] + s1;
        }

        std::uint32_t a = state[0];
        std::uint32_t b = state[1];
        std::uint32_t c = state[2];
        std::uint32_t d = state[3];
        std::uint32_t e = state[4];
        std::uint32_t f = state[5];
        std::uint32_t g = state[6];
        std::uint32_t h = state[7];

        for (std::size_t i = 0; i < 64u; ++i)
        {
            const std::uint32_t sum1 = Rotr32(e, 6u) ^ Rotr32(e, 11u) ^ Rotr32(e, 25u);
            const std::uint32_t ch   = (e & f) ^ ((~e) & g);
            const std::uint32_t t1   = h + sum1 + ch + kRoundConstants[i] + w[i];
            const std::uint32_t sum0 = Rotr32(a, 2u) ^ Rotr32(a, 13u) ^ Rotr32(a, 22u);
            const std::uint32_t maj  = (a & b) ^ (a & c) ^ (b & c);
            const std::uint32_t t2   = sum0 + maj;

            h = g;
            g = f;
            f = e;
            e = d + t1;
            d = c;
            c = b;
            b = a;
            a = t1 + t2;
        }

        state[0] += a;
        state[1] += b;
        state[2] += c;
        state[3] += d;
        state[4] += e;
        state[5] += f;
        state[6] += g;
        state[7] += h;
    }

    std::array<std::uint8_t, 32> digest{};
    for (std::size_t i = 0; i < 8u; ++i)
    {
        digest[i * 4u + 0u] = static_cast<std::uint8_t>((state[i] >> 24u) & 0xFFu);
        digest[i * 4u + 1u] = static_cast<std::uint8_t>((state[i] >> 16u) & 0xFFu);
        digest[i * 4u + 2u] = static_cast<std::uint8_t>((state[i] >> 8u) & 0xFFu);
        digest[i * 4u + 3u] = static_cast<std::uint8_t>(state[i] & 0xFFu);
    }
    return digest;
}

std::string Base64Encode(const std::uint8_t* data, std::size_t len)
{
    if (data == nullptr || len == 0)
    {
        return {};
    }

    std::string out;
    out.reserve(((len + 2u) / 3u) * 4u);

    std::size_t i = 0;
    while (i + 3u <= len)
    {
        const std::uint32_t triple = (static_cast<std::uint32_t>(data[i]) << 16u)
                                   | (static_cast<std::uint32_t>(data[i + 1u]) << 8u)
                                   | static_cast<std::uint32_t>(data[i + 2u]);
        out.push_back(kBase64Alphabet[(triple >> 18u) & 0x3Fu]);
        out.push_back(kBase64Alphabet[(triple >> 12u) & 0x3Fu]);
        out.push_back(kBase64Alphabet[(triple >> 6u) & 0x3Fu]);
        out.push_back(kBase64Alphabet[triple & 0x3Fu]);
        i += 3u;
    }

    const std::size_t rem = len - i;
    if (rem == 1u)
    {
        const std::uint32_t triple = static_cast<std::uint32_t>(data[i]) << 16u;
        out.push_back(kBase64Alphabet[(triple >> 18u) & 0x3Fu]);
        out.push_back(kBase64Alphabet[(triple >> 12u) & 0x3Fu]);
        out.push_back('=');
        out.push_back('=');
    }
    else if (rem == 2u)
    {
        const std::uint32_t triple = (static_cast<std::uint32_t>(data[i]) << 16u)
                                   | (static_cast<std::uint32_t>(data[i + 1u]) << 8u);
        out.push_back(kBase64Alphabet[(triple >> 18u) & 0x3Fu]);
        out.push_back(kBase64Alphabet[(triple >> 12u) & 0x3Fu]);
        out.push_back(kBase64Alphabet[(triple >> 6u) & 0x3Fu]);
        out.push_back('=');
    }

    return out;
}

int DecodeBase64Char(unsigned char c) noexcept
{
    if (c >= 'A' && c <= 'Z') return static_cast<int>(c - 'A');
    if (c >= 'a' && c <= 'z') return static_cast<int>(c - 'a') + 26;
    if (c >= '0' && c <= '9') return static_cast<int>(c - '0') + 52;
    if (c == '+') return 62;
    if (c == '/') return 63;
    return -1;
}

std::optional<std::vector<std::uint8_t>> Base64Decode(std::string_view input)
{
    if (input.empty())
    {
        return std::vector<std::uint8_t>{};
    }
    if ((input.size() % 4u) != 0u)
    {
        return std::nullopt;
    }

    std::vector<std::uint8_t> out;
    out.reserve((input.size() / 4u) * 3u);

    for (std::size_t pos = 0; pos < input.size(); pos += 4u)
    {
        const bool isLastGroup = (pos + 4u == input.size());
        const unsigned char c0 = static_cast<unsigned char>(input[pos]);
        const unsigned char c1 = static_cast<unsigned char>(input[pos + 1u]);
        const unsigned char c2 = static_cast<unsigned char>(input[pos + 2u]);
        const unsigned char c3 = static_cast<unsigned char>(input[pos + 3u]);

        const int v0 = DecodeBase64Char(c0);
        const int v1 = DecodeBase64Char(c1);
        if (v0 < 0 || v1 < 0)
        {
            return std::nullopt;
        }

        if (c2 == '=')
        {
            if (!isLastGroup || c3 != '=' || (v1 & 0x0F) != 0)
            {
                return std::nullopt;
            }
            out.push_back(static_cast<std::uint8_t>((v0 << 2) | (v1 >> 4)));
        }
        else if (c3 == '=')
        {
            const int v2 = DecodeBase64Char(c2);
            if (!isLastGroup || v2 < 0 || (v2 & 0x03) != 0)
            {
                return std::nullopt;
            }
            out.push_back(static_cast<std::uint8_t>((v0 << 2) | (v1 >> 4)));
            out.push_back(static_cast<std::uint8_t>(((v1 & 0x0F) << 4) | (v2 >> 2)));
        }
        else
        {
            const int v2 = DecodeBase64Char(c2);
            const int v3 = DecodeBase64Char(c3);
            if (v2 < 0 || v3 < 0)
            {
                return std::nullopt;
            }
            out.push_back(static_cast<std::uint8_t>((v0 << 2) | (v1 >> 4)));
            out.push_back(static_cast<std::uint8_t>(((v1 & 0x0F) << 4) | (v2 >> 2)));
            out.push_back(static_cast<std::uint8_t>(((v2 & 0x03) << 6) | v3));
        }
    }

    return out;
}

std::uint32_t ComputeObfuscationTag(std::string_view plaintext)
{
    std::string macInput;
    macInput.reserve(kAuthEntropy.size() + 14u + plaintext.size());
    macInput.append(kAuthEntropy);
    macInput.append("|auth-tag-v21|");
    const std::uint64_t len64 = static_cast<std::uint64_t>(plaintext.size());
    for (unsigned int i = 0; i < 8u; ++i)
    {
        macInput.push_back(static_cast<char>((len64 >> (i * 8u)) & 0xFFu));
    }
    macInput.append(plaintext);

    const auto digest = Sha256(reinterpret_cast<const std::uint8_t*>(macInput.data()), macInput.size());
    return static_cast<std::uint32_t>(digest[0])
         | (static_cast<std::uint32_t>(digest[1]) << 8u)
         | (static_cast<std::uint32_t>(digest[2]) << 16u)
         | (static_cast<std::uint32_t>(digest[3]) << 24u);
}

std::array<std::uint8_t, 32> DeriveStreamBlock(std::uint32_t counter)
{
    std::string seed;
    seed.reserve(kAuthEntropy.size() + 16u);
    seed.append(kAuthEntropy);
    seed.append("|xor-stream|");
    seed.push_back(static_cast<char>(counter & 0xFFu));
    seed.push_back(static_cast<char>((counter >> 8u) & 0xFFu));
    seed.push_back(static_cast<char>((counter >> 16u) & 0xFFu));
    seed.push_back(static_cast<char>((counter >> 24u) & 0xFFu));
    return Sha256(reinterpret_cast<const std::uint8_t*>(seed.data()), seed.size());
}

std::string ObfuscateSecret(std::string_view plaintext)
{
    if (plaintext.empty())
    {
        return {};
    }

    const std::uint32_t tag      = ComputeObfuscationTag(plaintext);
    const auto          tagBlock = DeriveStreamBlock(0u);

    std::vector<std::uint8_t> payload(4u + plaintext.size());
    payload[0] = static_cast<std::uint8_t>((tag & 0xFFu) ^ tagBlock[0]);
    payload[1] = static_cast<std::uint8_t>(((tag >> 8u) & 0xFFu) ^ tagBlock[1]);
    payload[2] = static_cast<std::uint8_t>(((tag >> 16u) & 0xFFu) ^ tagBlock[2]);
    payload[3] = static_cast<std::uint8_t>(((tag >> 24u) & 0xFFu) ^ tagBlock[3]);

    std::array<std::uint8_t, 32> streamBlock{};
    for (std::size_t i = 0; i < plaintext.size(); ++i)
    {
        if ((i % 32u) == 0u)
        {
            streamBlock = DeriveStreamBlock(static_cast<std::uint32_t>((i / 32u) + 1u));
        }
        const auto plainByte = static_cast<std::uint8_t>(plaintext[i]);
        payload[4u + i]      = static_cast<std::uint8_t>(plainByte ^ streamBlock[i % 32u]);
    }

    return std::string(kObfPrefix) + Base64Encode(payload.data(), payload.size());
}

std::optional<std::string> DeobfuscateSecret(std::string_view encodedPayload)
{
    if (encodedPayload.empty())
    {
        LOG_WARN("AuthStore: empty obfuscated payload");
        return std::nullopt;
    }

    const auto decodedOpt = Base64Decode(encodedPayload);
    if (!decodedOpt.has_value() || decodedOpt->size() < 5u)
    {
        LOG_WARN("AuthStore: invalid or truncated obfuscated secret");
        return std::nullopt;
    }

    const auto& bytes    = *decodedOpt;
    const auto  tagBlock = DeriveStreamBlock(0u);
    const std::uint32_t storedTag =
          static_cast<std::uint32_t>(static_cast<std::uint8_t>(bytes[0] ^ tagBlock[0]))
        | (static_cast<std::uint32_t>(static_cast<std::uint8_t>(bytes[1] ^ tagBlock[1])) << 8u)
        | (static_cast<std::uint32_t>(static_cast<std::uint8_t>(bytes[2] ^ tagBlock[2])) << 16u)
        | (static_cast<std::uint32_t>(static_cast<std::uint8_t>(bytes[3] ^ tagBlock[3])) << 24u);

    const std::size_t plainLen = bytes.size() - 4u;
    std::string plaintext(plainLen, '\0');
    std::array<std::uint8_t, 32> streamBlock{};
    for (std::size_t i = 0; i < plainLen; ++i)
    {
        if ((i % 32u) == 0u)
        {
            streamBlock = DeriveStreamBlock(static_cast<std::uint32_t>((i / 32u) + 1u));
        }
        plaintext[i] = static_cast<char>(static_cast<std::uint8_t>(bytes[4u + i] ^ streamBlock[i % 32u]));
    }

    const std::uint32_t expectedTag = ComputeObfuscationTag(plaintext);
    if (storedTag != expectedTag)
    {
        LOG_WARN("AuthStore: obfuscated secret failed 32-bit integrity verification");
        return std::nullopt;
    }

    return plaintext;
}

std::string NormalizeServerUrl(std::string url)
{
    while (!url.empty() && (url.front() == ' ' || url.front() == '\t' || url.front() == '\r' || url.front() == '\n'))
    {
        url.erase(url.begin());
    }
    while (!url.empty() && (url.back() == '/' || url.back() == ' ' || url.back() == '\t' || url.back() == '\r' || url.back() == '\n'))
    {
        url.pop_back();
    }
    if (url.empty())
    {
        return std::string(kDefaultServerUrl);
    }
    if (url.find("://") == std::string::npos)
    {
        const bool isLocal = (url.rfind("127.0.0.1", 0) == 0 || url.rfind("localhost", 0) == 0);
        url = (isLocal ? "http://" : "https://") + url;
    }
    return url;
}

std::string JsonStringOr(const nlohmann::json& obj, const char* key, std::string_view fallback = {})
{
    if (!obj.is_object() || !obj.contains(key) || !obj[key].is_string())
    {
        return std::string(fallback);
    }
    return obj[key].get<std::string>();
}

bool JsonBoolOr(const nlohmann::json& obj, const char* key, bool fallback)
{
    if (!obj.is_object() || !obj.contains(key))
    {
        return fallback;
    }
    if (obj[key].is_boolean())
    {
        return obj[key].get<bool>();
    }
    if (obj[key].is_number_integer())
    {
        return obj[key].get<long long>() != 0;
    }
    return fallback;
}

double JsonDoubleOr(const nlohmann::json& obj, const char* key, double fallback)
{
    if (!obj.is_object() || !obj.contains(key) || !obj[key].is_number())
    {
        return fallback;
    }
    return obj[key].get<double>();
}

long long JsonInt64Or(const nlohmann::json& obj, const char* key, long long fallback)
{
    if (!obj.is_object() || !obj.contains(key) || !obj[key].is_number_integer())
    {
        return fallback;
    }
    return obj[key].get<long long>();
}

std::string TrimEnvValue(std::string s)
{
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t' || s.front() == '\r' || s.front() == '\n'))
    {
        s.erase(s.begin());
    }
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r' || s.back() == '\n'))
    {
        s.pop_back();
    }
    return s;
}

std::string ReadEnvVar(const char* name)
{
    if (name == nullptr || *name == '\0')
    {
        return {};
    }
#ifdef _MSC_VER
    char* buffer       = nullptr;
    std::size_t length = 0;
    if (_dupenv_s(&buffer, &length, name) != 0 || buffer == nullptr)
    {
        return {};
    }
    std::string value(buffer);
    std::free(buffer);
    return value;
#else
    const char* value = std::getenv(name);
    return (value != nullptr) ? std::string(value) : std::string{};
#endif
}

bool IsDisabledRoamingEnvValue(std::string_view value)
{
    std::string lowered;
    lowered.reserve(value.size());
    for (char ch : value)
    {
        if (ch >= 'A' && ch <= 'Z')
        {
            lowered.push_back(static_cast<char>(ch - 'A' + 'a'));
        }
        else
        {
            lowered.push_back(ch);
        }
    }
    return lowered == "0" || lowered == "false" || lowered == "off";
}

bool AreSameStorePath(const std::filesystem::path& a, const std::filesystem::path& b)
{
    if (a.empty() || b.empty())
    {
        return a.empty() && b.empty();
    }

    std::error_code ecExistsA;
    std::error_code ecExistsB;
    if (std::filesystem::exists(a, ecExistsA) && !ecExistsA
        && std::filesystem::exists(b, ecExistsB) && !ecExistsB)
    {
        std::error_code ecEq;
        const bool sameFile = std::filesystem::equivalent(a, b, ecEq);
        if (!ecEq)
        {
            return sameFile;
        }
    }

    std::error_code ecA;
    std::error_code ecB;
    std::filesystem::path normA = std::filesystem::weakly_canonical(a, ecA);
    std::filesystem::path normB = std::filesystem::weakly_canonical(b, ecB);
    if (ecA)
    {
        std::error_code absEc;
        normA = std::filesystem::absolute(a, absEc).lexically_normal();
    }
    else
    {
        normA = normA.lexically_normal();
    }
    if (ecB)
    {
        std::error_code absEc;
        normB = std::filesystem::absolute(b, absEc).lexically_normal();
    }
    else
    {
        normB = normB.lexically_normal();
    }

#ifdef _WIN32
    const std::wstring sA = normA.native();
    const std::wstring sB = normB.native();
    return CompareStringOrdinal(
               sA.data(), static_cast<int>(sA.size()),
               sB.data(), static_cast<int>(sB.size()),
               TRUE) == CSTR_EQUAL;
#else
    return normA == normB;
#endif
}

std::string SanitizeProtectedSecretForDisk(std::string_view candidate)
{
    if (candidate.empty())
    {
        return {};
    }
    if (candidate.starts_with(kDpapiPrefix) || candidate.starts_with(kObfPrefix))
    {
        return std::string(candidate);
    }
    return AuthStore::ProtectSecret(candidate);
}

bool HasValidSessionCredentials(const AuthSessionData& session)
{
    if (session.activeUserId.empty())
    {
        return false;
    }
    const bool hasPasswordCred = !session.profile.isGuest
        && session.rememberPassword
        && !session.password.empty();
    return !session.accessToken.empty()
        || !session.refreshToken.empty()
        || hasPasswordCred;
}

nlohmann::json SerializeAccountEntry(const SavedAccountEntry& entry)
{
    const bool allowRememberPwd  = !entry.isGuest && entry.rememberPassword;
    const std::string safeEncPwd = allowRememberPwd
        ? SanitizeProtectedSecretForDisk(entry.encryptedPassword)
        : std::string{};

    nlohmann::json out = {
        { "user_id",                 entry.userId },
        { "username",                entry.username },
        { "is_guest",                entry.isGuest },
        { "total_pp",                entry.totalPP },
        { "sakura_rating",           entry.sakuraRating },
        { "dan_badge",               entry.danBadge },
        { "server_url",              entry.serverUrl },
        { "encrypted_access_token",  SanitizeProtectedSecretForDisk(entry.encryptedAccessToken) },
        { "encrypted_refresh_token", SanitizeProtectedSecretForDisk(entry.encryptedRefreshToken) },
        { "expires_at",              entry.expiresAt },
        { "last_used_at",            entry.lastUsedAt }
    };
    if (allowRememberPwd && !safeEncPwd.empty())
    {
        out["remember_password"]  = true;
        out["encrypted_password"] = safeEncPwd;
    }
    return out;
}

SavedAccountEntry DeserializeAccountEntry(const nlohmann::json& obj, std::string_view fallbackServerUrl)
{
    SavedAccountEntry entry;
    entry.userId                = JsonStringOr(obj, "user_id", "");
    entry.username              = JsonStringOr(obj, "username", "");
    entry.isGuest               = JsonBoolOr(obj, "is_guest", true);
    entry.totalPP               = JsonDoubleOr(obj, "total_pp", 0.0);
    entry.sakuraRating          = JsonDoubleOr(obj, "sakura_rating", 0.0);
    entry.danBadge              = JsonStringOr(obj, "dan_badge", "");
    const std::string rawUrl    = JsonStringOr(obj, "server_url", fallbackServerUrl);
    entry.serverUrl             = rawUrl.empty() ? std::string(fallbackServerUrl) : NormalizeServerUrl(rawUrl);
    entry.encryptedAccessToken  = JsonStringOr(obj, "encrypted_access_token", "");
    entry.encryptedRefreshToken = JsonStringOr(obj, "encrypted_refresh_token", "");
    entry.rememberPassword      = !entry.isGuest && JsonBoolOr(obj, "remember_password", false);
    entry.encryptedPassword     = entry.rememberPassword
        ? JsonStringOr(obj, "encrypted_password", "")
        : std::string{};
    entry.expiresAt             = JsonInt64Or(obj, "expires_at", 0LL);
    entry.lastUsedAt            = JsonInt64Or(obj, "last_used_at", 0LL);
    return entry;
}

void SortAndTrimAccountVector(std::vector<SavedAccountEntry>& accounts)
{
    std::stable_sort(accounts.begin(), accounts.end(),
        [](const SavedAccountEntry& a, const SavedAccountEntry& b)
        {
            return a.lastUsedAt > b.lastUsedAt;
        });

    if (accounts.size() > AuthStore::MAX_SAVED_ACCOUNTS)
    {
        accounts.resize(AuthStore::MAX_SAVED_ACCOUNTS);
    }
}

SavedAccountEntry MergeSavedAccountEntries(const SavedAccountEntry& primaryEntry,
                                           const SavedAccountEntry& roamingEntry)
{
    if (roamingEntry.lastUsedAt > primaryEntry.lastUsedAt)
    {
        SavedAccountEntry merged = roamingEntry;
        if (!merged.isGuest && merged.rememberPassword && merged.encryptedPassword.empty()
            && !primaryEntry.isGuest && primaryEntry.rememberPassword && !primaryEntry.encryptedPassword.empty())
        {
            merged.encryptedPassword = primaryEntry.encryptedPassword;
        }
        if (merged.isGuest || !merged.rememberPassword)
        {
            merged.rememberPassword = false;
            merged.encryptedPassword.clear();
        }
        return merged;
    }

    if (primaryEntry.lastUsedAt > roamingEntry.lastUsedAt)
    {
        SavedAccountEntry merged = primaryEntry;
        if (!merged.isGuest && merged.rememberPassword && merged.encryptedPassword.empty()
            && !roamingEntry.isGuest && roamingEntry.rememberPassword && !roamingEntry.encryptedPassword.empty())
        {
            merged.encryptedPassword = roamingEntry.encryptedPassword;
        }
        if (merged.isGuest || !merged.rememberPassword)
        {
            merged.rememberPassword = false;
            merged.encryptedPassword.clear();
        }
        return merged;
    }

    SavedAccountEntry merged = primaryEntry;
    if (merged.encryptedAccessToken.empty() && !roamingEntry.encryptedAccessToken.empty())
    {
        merged.encryptedAccessToken = roamingEntry.encryptedAccessToken;
        if (merged.expiresAt == 0)
        {
            merged.expiresAt = roamingEntry.expiresAt;
        }
    }
    if (merged.encryptedRefreshToken.empty() && !roamingEntry.encryptedRefreshToken.empty())
    {
        merged.encryptedRefreshToken = roamingEntry.encryptedRefreshToken;
    }
    if (!merged.isGuest && merged.encryptedPassword.empty()
        && !roamingEntry.isGuest && roamingEntry.rememberPassword && !roamingEntry.encryptedPassword.empty())
    {
        merged.rememberPassword  = true;
        merged.encryptedPassword = roamingEntry.encryptedPassword;
    }
    if (merged.isGuest || !merged.rememberPassword)
    {
        merged.rememberPassword = false;
        merged.encryptedPassword.clear();
    }
    return merged;
}

bool ParseSessionFile(const std::filesystem::path& filePath,
                      std::string_view fallbackServerUrl,
                      AuthSessionData& outSession,
                      bool isRoaming)
{
    try
    {
        std::ifstream ifs(filePath, std::ios::binary);
        if (!ifs.is_open())
        {
            if (isRoaming)
            {
                LOG_WARN("AuthStore: failed to open roaming auth session store: {}", filePath.generic_string());
            }
            else
            {
                LOG_ERROR("AuthStore: failed to open auth session store: {}", filePath.generic_string());
            }
            return false;
        }

        const nlohmann::json root = nlohmann::json::parse(ifs, nullptr, true, true);
        if (!root.is_object())
        {
            LOG_WARN("AuthStore: root JSON in {} is not an object", filePath.generic_string());
            return false;
        }

        AuthSessionData parsed;
        parsed.serverUrl    = NormalizeServerUrl(JsonStringOr(root, "server_url", fallbackServerUrl));
        parsed.activeUserId = JsonStringOr(root, "active_user_id", "");
        parsed.expiresAt    = JsonInt64Or(root, "expires_at", 0LL);

        const std::string rootEncAccess  = JsonStringOr(root, "encrypted_access_token", "");
        const std::string rootEncRefresh = JsonStringOr(root, "encrypted_refresh_token", "");
        const bool        rootRemember   = JsonBoolOr(root, "remember_password", false);
        const std::string rootEncPwd     = JsonStringOr(root, "encrypted_password", "");

        if (!rootEncAccess.empty())
        {
            parsed.accessToken = AuthStore::UnprotectSecret(rootEncAccess).value_or(std::string{});
        }
        if (!rootEncRefresh.empty())
        {
            parsed.refreshToken = AuthStore::UnprotectSecret(rootEncRefresh).value_or(std::string{});
        }

        if (root.contains("profile") && root["profile"].is_object())
        {
            parsed.profile = DeserializeAccountEntry(root["profile"], parsed.serverUrl);
        }

        if (root.contains("saved_accounts") && root["saved_accounts"].is_array())
        {
            for (const auto& item : root["saved_accounts"])
            {
                if (!item.is_object())
                {
                    continue;
                }
                SavedAccountEntry entry = DeserializeAccountEntry(item, parsed.serverUrl);
                if (entry.userId.empty())
                {
                    continue;
                }
                auto dup = std::find_if(parsed.savedAccounts.begin(), parsed.savedAccounts.end(),
                    [&](const SavedAccountEntry& existing) { return existing.userId == entry.userId; });
                if (dup != parsed.savedAccounts.end())
                {
                    *dup = MergeSavedAccountEntries(*dup, entry);
                }
                else
                {
                    parsed.savedAccounts.push_back(std::move(entry));
                }
            }
            SortAndTrimAccountVector(parsed.savedAccounts);
        }

        if (parsed.profile.userId.empty() && !parsed.activeUserId.empty())
        {
            auto it = std::find_if(parsed.savedAccounts.begin(), parsed.savedAccounts.end(),
                [&](const SavedAccountEntry& entry) { return entry.userId == parsed.activeUserId; });
            if (it != parsed.savedAccounts.end())
            {
                parsed.profile = *it;
            }
        }

        if (rootEncAccess.empty() && !parsed.profile.encryptedAccessToken.empty())
        {
            parsed.accessToken = AuthStore::UnprotectSecret(parsed.profile.encryptedAccessToken).value_or(std::string{});
        }
        if (rootEncRefresh.empty() && !parsed.profile.encryptedRefreshToken.empty())
        {
            parsed.refreshToken = AuthStore::UnprotectSecret(parsed.profile.encryptedRefreshToken).value_or(std::string{});
        }

        if (parsed.activeUserId.empty() || parsed.profile.isGuest)
        {
            parsed.rememberPassword          = false;
            parsed.password.clear();
            parsed.profile.rememberPassword  = false;
            parsed.profile.encryptedPassword.clear();
        }
        else
        {
            bool effectiveRemember      = rootRemember || parsed.profile.rememberPassword;
            std::string effectiveEncPwd = !rootEncPwd.empty() ? rootEncPwd : parsed.profile.encryptedPassword;
            if (effectiveEncPwd.empty())
            {
                auto slotIt = std::find_if(parsed.savedAccounts.begin(), parsed.savedAccounts.end(),
                    [&](const SavedAccountEntry& entry) { return entry.userId == parsed.activeUserId; });
                if (slotIt != parsed.savedAccounts.end() && !slotIt->isGuest && slotIt->rememberPassword)
                {
                    effectiveRemember = true;
                    effectiveEncPwd   = slotIt->encryptedPassword;
                }
            }

            if (effectiveRemember && !effectiveEncPwd.empty())
            {
                auto decPwd = AuthStore::UnprotectSecret(effectiveEncPwd);
                if (decPwd.has_value() && !decPwd->empty())
                {
                    parsed.rememberPassword          = true;
                    parsed.password                  = std::move(*decPwd);
                    parsed.profile.rememberPassword  = true;
                    parsed.profile.encryptedPassword = effectiveEncPwd;
                }
                else
                {
                    parsed.rememberPassword          = false;
                    parsed.password.clear();
                    parsed.profile.rememberPassword  = false;
                    parsed.profile.encryptedPassword.clear();
                }
            }
            else
            {
                parsed.rememberPassword          = effectiveRemember;
                parsed.password.clear();
                parsed.profile.rememberPassword  = effectiveRemember;
                parsed.profile.encryptedPassword.clear();
            }
        }

        if (!rootEncAccess.empty() && parsed.accessToken.empty())
        {
            parsed.profile.encryptedAccessToken.clear();
        }
        if (!rootEncRefresh.empty() && parsed.refreshToken.empty())
        {
            parsed.profile.encryptedRefreshToken.clear();
        }

        outSession = std::move(parsed);
        return true;
    }
    catch (const std::exception& e)
    {
        (void)e;
        LOG_WARN("AuthStore: failed to parse {}: {}", filePath.generic_string(), e.what());
        return false;
    }
}

} // namespace

AuthStore& AuthStore::GetInstance()
{
    static AuthStore instance;
    return instance;
}

AuthStore::AuthStore(std::filesystem::path customStorePath)
    : m_customStorePath(std::move(customStorePath))
{
}

void AuthStore::SetCustomStorePath(std::filesystem::path customStorePath)
{
    std::lock_guard lock(m_mutex);
    m_customStorePath = std::move(customStorePath);
}

std::filesystem::path AuthStore::ResolveStorePath() const
{
    std::lock_guard lock(m_mutex);
    return ResolveStorePathUnlocked();
}

std::filesystem::path AuthStore::ResolveStorePathUnlocked() const
{
    if (!m_customStorePath.empty())
    {
        return m_customStorePath;
    }
    return std::filesystem::path(Paths::User("config/auth_session.json"));
}

void AuthStore::SetRoamingSyncEnabled(bool enabled)
{
    std::lock_guard lock(m_mutex);
    m_roamingSyncEnabled = enabled;
}

bool AuthStore::IsRoamingSyncEnabled() const
{
    std::lock_guard lock(m_mutex);
    return m_roamingSyncEnabled;
}

void AuthStore::SetCustomRoamingStorePath(std::filesystem::path customRoamingPath)
{
    std::lock_guard lock(m_mutex);
    m_customRoamingStorePath = std::move(customRoamingPath);
}

std::filesystem::path AuthStore::ResolveRoamingStorePath() const
{
    std::lock_guard lock(m_mutex);
    return ResolveRoamingStorePathUnlocked();
}

std::filesystem::path AuthStore::ResolveRoamingStorePathUnlocked() const
{
    if (!m_customRoamingStorePath.empty())
    {
        return m_customRoamingStorePath;
    }

    const std::string envOverride = TrimEnvValue(ReadEnvVar("SAKURA_ROAMING_AUTH_PATH"));
    if (!envOverride.empty())
    {
        if (IsDisabledRoamingEnvValue(envOverride))
        {
            return {};
        }
        if (m_customStorePath.empty())
        {
            return std::filesystem::path(envOverride);
        }
    }

    if (!m_roamingSyncEnabled || !m_customStorePath.empty())
    {
        return {};
    }

#ifdef _WIN32
    const std::string appdata = TrimEnvValue(ReadEnvVar("APPDATA"));
    if (appdata.empty())
    {
        return {};
    }
    return std::filesystem::path(appdata) / "Sakura" / "Sakura" / "config" / "auth_session.json";
#else
    const std::string xdgConfigHome = TrimEnvValue(ReadEnvVar("XDG_CONFIG_HOME"));
    if (!xdgConfigHome.empty())
    {
        return std::filesystem::path(xdgConfigHome) / "Sakura" / "Sakura" / "config" / "auth_session.json";
    }
    const std::string homeDir = TrimEnvValue(ReadEnvVar("HOME"));
    if (!homeDir.empty())
    {
        return std::filesystem::path(homeDir) / ".config" / "Sakura" / "Sakura" / "config" / "auth_session.json";
    }
    return {};
#endif
}

bool AuthStore::HasActiveSessionUnlocked() const
{
    return HasValidSessionCredentials(m_session);
}

bool AuthStore::HasActiveSession() const
{
    std::lock_guard lock(m_mutex);
    return HasActiveSessionUnlocked();
}

AuthSessionData AuthStore::GetSession() const
{
    std::lock_guard lock(m_mutex);
    return m_session;
}

void AuthStore::SetServerUrl(const std::string& serverUrl)
{
    std::lock_guard lock(m_mutex);
    m_session.serverUrl = NormalizeServerUrl(serverUrl);
    SaveUnlocked();
}

std::string AuthStore::GetServerUrl() const
{
    std::lock_guard lock(m_mutex);
    return m_session.serverUrl.empty() ? std::string(kDefaultServerUrl) : m_session.serverUrl;
}

long long AuthStore::NextMonotonicTimestampUnlocked(long long floorHint)
{
    const long long nowSec = std::chrono::duration_cast<std::chrono::seconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();

    long long maxExisting = m_lastIssuedTimestamp;
    if (m_session.profile.lastUsedAt > maxExisting)
    {
        maxExisting = m_session.profile.lastUsedAt;
    }
    for (const auto& entry : m_session.savedAccounts)
    {
        if (entry.lastUsedAt > maxExisting)
        {
            maxExisting = entry.lastUsedAt;
        }
    }

    long long nextTs = std::max(nowSec, maxExisting + 1LL);
    if (floorHint > nextTs)
    {
        nextTs = floorHint;
    }
    m_lastIssuedTimestamp = nextTs;
    return nextTs;
}

void AuthStore::SortAndTrimSavedAccountsUnlocked()
{
    SortAndTrimAccountVector(m_session.savedAccounts);
}

void AuthStore::UpsertActiveSessionUnlocked(const AuthSessionData& session)
{
    const std::string resolvedUserId = !session.activeUserId.empty()
        ? session.activeUserId
        : session.profile.userId;
    const std::string resolvedUrl = NormalizeServerUrl(
        !session.serverUrl.empty()
            ? session.serverUrl
            : (!session.profile.serverUrl.empty() ? session.profile.serverUrl : m_session.serverUrl));

    std::string plainAccess = session.accessToken;
    if (plainAccess.empty() && !session.profile.encryptedAccessToken.empty())
    {
        plainAccess = UnprotectSecret(session.profile.encryptedAccessToken).value_or(std::string{});
    }

    std::string plainRefresh = session.refreshToken;
    if (plainRefresh.empty() && !session.profile.encryptedRefreshToken.empty())
    {
        plainRefresh = UnprotectSecret(session.profile.encryptedRefreshToken).value_or(std::string{});
    }

    bool existingRemember = false;
    std::string existingPlainPwd;
    std::string existingEncPwd;
    if (!resolvedUserId.empty() && !session.profile.isGuest)
    {
        if (m_session.activeUserId == resolvedUserId && !m_session.profile.isGuest)
        {
            if (m_session.rememberPassword || m_session.profile.rememberPassword)
            {
                existingRemember = true;
            }
            existingPlainPwd = m_session.password;
            existingEncPwd   = m_session.profile.encryptedPassword;
        }
        auto prevSlot = std::find_if(m_session.savedAccounts.begin(), m_session.savedAccounts.end(),
            [&](const SavedAccountEntry& entry) { return entry.userId == resolvedUserId; });
        if (prevSlot != m_session.savedAccounts.end() && !prevSlot->isGuest)
        {
            if (!existingRemember && prevSlot->rememberPassword)
            {
                existingRemember = true;
            }
            if (existingEncPwd.empty() && !prevSlot->encryptedPassword.empty())
            {
                existingEncPwd = prevSlot->encryptedPassword;
            }
        }
        if (existingPlainPwd.empty() && !existingEncPwd.empty())
        {
            existingPlainPwd = UnprotectSecret(existingEncPwd).value_or(std::string{});
            if (existingPlainPwd.empty())
            {
                existingEncPwd.clear();
            }
        }
    }

    bool resolvedRemember = false;
    std::string plainPassword;
    std::string encPassword;
    if (!session.profile.isGuest && !resolvedUserId.empty())
    {
        const bool callerRequestedRemember = session.rememberPassword || session.profile.rememberPassword;
        if (callerRequestedRemember)
        {
            if (!session.password.empty())
            {
                resolvedRemember = true;
                plainPassword    = session.password;
                encPassword      = ProtectSecret(plainPassword);
            }
            else if (!session.profile.encryptedPassword.empty())
            {
                encPassword   = SanitizeProtectedSecretForDisk(session.profile.encryptedPassword);
                plainPassword = UnprotectSecret(encPassword).value_or(std::string{});
                if (!plainPassword.empty())
                {
                    resolvedRemember = true;
                }
                else
                {
                    encPassword.clear();
                }
            }
            else if (existingRemember && !existingEncPwd.empty() && !existingPlainPwd.empty())
            {
                resolvedRemember = true;
                plainPassword    = std::move(existingPlainPwd);
                encPassword      = std::move(existingEncPwd);
            }
            else
            {
                resolvedRemember = true;
            }
        }
        else if (session.password.empty() && session.profile.encryptedPassword.empty()
                 && existingRemember && !existingEncPwd.empty() && !existingPlainPwd.empty())
        {
            // Preserve remembered encrypted password across routine token refresh / profile updates
            resolvedRemember = true;
            plainPassword    = std::move(existingPlainPwd);
            encPassword      = std::move(existingEncPwd);
        }
    }

    const long long resolvedExpiresAt = (session.expiresAt != 0)
        ? session.expiresAt
        : session.profile.expiresAt;

    const std::string encAccess  = ProtectSecret(plainAccess);
    const std::string encRefresh = ProtectSecret(plainRefresh);
    const long long   usedAt     = NextMonotonicTimestampUnlocked(session.profile.lastUsedAt);

    SavedAccountEntry activeEntry     = session.profile;
    activeEntry.userId                = resolvedUserId;
    activeEntry.serverUrl             = resolvedUrl;
    activeEntry.encryptedAccessToken  = encAccess;
    activeEntry.encryptedRefreshToken = encRefresh;
    activeEntry.rememberPassword      = resolvedRemember;
    activeEntry.encryptedPassword     = resolvedRemember ? encPassword : std::string{};
    activeEntry.expiresAt             = resolvedExpiresAt;
    activeEntry.lastUsedAt            = usedAt;

    m_session.serverUrl        = resolvedUrl;
    m_session.activeUserId     = resolvedUserId;
    m_session.accessToken      = std::move(plainAccess);
    m_session.refreshToken     = std::move(plainRefresh);
    m_session.rememberPassword = resolvedRemember;
    m_session.password         = resolvedRemember ? std::move(plainPassword) : std::string{};
    m_session.expiresAt        = resolvedExpiresAt;
    m_session.profile          = activeEntry;

    if (!resolvedUserId.empty())
    {
        auto it = std::find_if(m_session.savedAccounts.begin(), m_session.savedAccounts.end(),
            [&](const SavedAccountEntry& existing)
            {
                return existing.userId == resolvedUserId;
            });
        if (it != m_session.savedAccounts.end())
        {
            *it = activeEntry;
        }
        else
        {
            m_session.savedAccounts.push_back(activeEntry);
        }
        SortAndTrimSavedAccountsUnlocked();
    }
}

void AuthStore::UpsertActiveSession(const AuthSessionData& session)
{
    std::lock_guard lock(m_mutex);
    UpsertActiveSessionUnlocked(session);
    SaveUnlocked();
}

void AuthStore::UpdateProfileMetadata(double totalPP,
                                      double sakuraRating,
                                      const std::string& danBadge,
                                      const std::string& username,
                                      std::optional<bool> isGuest)
{
    std::lock_guard lock(m_mutex);
    m_session.profile.totalPP      = totalPP;
    m_session.profile.sakuraRating = sakuraRating;
    m_session.profile.danBadge     = danBadge;
    if (!username.empty())
    {
        m_session.profile.username = username;
    }
    if (isGuest.has_value())
    {
        m_session.profile.isGuest = *isGuest;
        if (*isGuest)
        {
            m_session.rememberPassword         = false;
            m_session.password.clear();
            m_session.profile.rememberPassword = false;
            m_session.profile.encryptedPassword.clear();
        }
    }

    const std::string targetUserId = !m_session.activeUserId.empty()
        ? m_session.activeUserId
        : m_session.profile.userId;
    if (!targetUserId.empty())
    {
        for (auto& entry : m_session.savedAccounts)
        {
            if (entry.userId == targetUserId)
            {
                entry.totalPP      = totalPP;
                entry.sakuraRating = sakuraRating;
                entry.danBadge     = danBadge;
                if (!username.empty())
                {
                    entry.username = username;
                }
                if (isGuest.has_value())
                {
                    entry.isGuest = *isGuest;
                    if (*isGuest)
                    {
                        entry.rememberPassword = false;
                        entry.encryptedPassword.clear();
                    }
                }
                break;
            }
        }
    }

    SaveUnlocked();
}

void AuthStore::SetRememberPassword(bool remember, std::string_view plaintextPassword)
{
    std::lock_guard lock(m_mutex);
    const std::string targetUserId = !m_session.activeUserId.empty()
        ? m_session.activeUserId
        : m_session.profile.userId;

    if (!remember || m_session.profile.isGuest || targetUserId.empty())
    {
        m_session.rememberPassword         = false;
        m_session.password.clear();
        m_session.profile.rememberPassword = false;
        m_session.profile.encryptedPassword.clear();
        if (!targetUserId.empty())
        {
            for (auto& entry : m_session.savedAccounts)
            {
                if (entry.userId == targetUserId)
                {
                    entry.rememberPassword = false;
                    entry.encryptedPassword.clear();
                    break;
                }
            }
        }
        SaveUnlocked();
        return;
    }

    m_session.rememberPassword         = true;
    m_session.profile.rememberPassword = true;

    if (!plaintextPassword.empty())
    {
        m_session.password                  = std::string(plaintextPassword);
        m_session.profile.encryptedPassword = ProtectSecret(plaintextPassword);
    }
    else if (!m_session.password.empty())
    {
        m_session.profile.encryptedPassword = ProtectSecret(m_session.password);
    }
    else if (!m_session.profile.encryptedPassword.empty())
    {
        m_session.password = UnprotectSecret(m_session.profile.encryptedPassword).value_or(std::string{});
        if (m_session.password.empty())
        {
            m_session.profile.encryptedPassword.clear();
        }
    }
    else
    {
        for (const auto& entry : m_session.savedAccounts)
        {
            if (entry.userId == targetUserId && !entry.isGuest && !entry.encryptedPassword.empty())
            {
                auto dec = UnprotectSecret(entry.encryptedPassword);
                if (dec.has_value() && !dec->empty())
                {
                    m_session.password                  = std::move(*dec);
                    m_session.profile.encryptedPassword = entry.encryptedPassword;
                }
                break;
            }
        }
    }

    for (auto& entry : m_session.savedAccounts)
    {
        if (entry.userId == targetUserId)
        {
            entry.rememberPassword  = true;
            entry.encryptedPassword = m_session.profile.encryptedPassword;
            break;
        }
    }

    SaveUnlocked();
}

bool AuthStore::GetRememberPassword() const
{
    std::lock_guard lock(m_mutex);
    return !m_session.profile.isGuest && m_session.rememberPassword;
}

void AuthStore::ClearActiveTokensKeepIdentity()
{
    std::lock_guard lock(m_mutex);
    m_session.accessToken.clear();
    m_session.refreshToken.clear();
    m_session.expiresAt = 0;
    m_session.profile.encryptedAccessToken.clear();
    m_session.profile.encryptedRefreshToken.clear();
    m_session.profile.expiresAt = 0;

    const std::string targetUserId = !m_session.activeUserId.empty()
        ? m_session.activeUserId
        : m_session.profile.userId;
    if (!targetUserId.empty())
    {
        for (auto& entry : m_session.savedAccounts)
        {
            if (entry.userId == targetUserId)
            {
                entry.encryptedAccessToken.clear();
                entry.encryptedRefreshToken.clear();
                entry.expiresAt = 0;
                break;
            }
        }
    }

    SaveUnlocked();
}

void AuthStore::ClearActiveSession(bool removeFromSavedSlots)
{
    std::lock_guard lock(m_mutex);
    if (removeFromSavedSlots && !m_session.activeUserId.empty())
    {
        const std::string targetId = m_session.activeUserId;
        m_session.savedAccounts.erase(
            std::remove_if(m_session.savedAccounts.begin(), m_session.savedAccounts.end(),
                [&](const SavedAccountEntry& entry) { return entry.userId == targetId; }),
            m_session.savedAccounts.end());
    }

    m_session.activeUserId.clear();
    m_session.accessToken.clear();
    m_session.refreshToken.clear();
    m_session.rememberPassword = false;
    m_session.password.clear();
    m_session.expiresAt = 0;
    m_session.profile   = SavedAccountEntry{};

    SaveUnlocked();
}

std::vector<SavedAccountEntry> AuthStore::GetSavedAccounts() const
{
    std::lock_guard lock(m_mutex);
    return m_session.savedAccounts;
}

bool AuthStore::SwitchToSavedAccount(const std::string& userId, AuthSessionData* outSession)
{
    std::lock_guard lock(m_mutex);
    if (userId.empty())
    {
        return false;
    }

    auto it = std::find_if(m_session.savedAccounts.begin(), m_session.savedAccounts.end(),
        [&](const SavedAccountEntry& entry)
        {
            return entry.userId == userId;
        });
    if (it == m_session.savedAccounts.end())
    {
        return false;
    }

    bool decryptFailed = false;
    std::string plainAccess;
    if (!it->encryptedAccessToken.empty())
    {
        auto dec = UnprotectSecret(it->encryptedAccessToken);
        if (dec.has_value())
        {
            plainAccess = std::move(*dec);
        }
        else
        {
            decryptFailed = true;
        }
    }

    std::string plainRefresh;
    if (!it->encryptedRefreshToken.empty())
    {
        auto dec = UnprotectSecret(it->encryptedRefreshToken);
        if (dec.has_value())
        {
            plainRefresh = std::move(*dec);
        }
        else
        {
            decryptFailed = true;
        }
    }

    bool rememberPwd = !it->isGuest && it->rememberPassword;
    std::string plainPassword;
    if (rememberPwd && !it->encryptedPassword.empty())
    {
        auto dec = UnprotectSecret(it->encryptedPassword);
        if (dec.has_value() && !dec->empty())
        {
            plainPassword = std::move(*dec);
        }
        else
        {
            decryptFailed = true;
            rememberPwd   = false;
        }
    }

    if (decryptFailed && plainAccess.empty() && plainRefresh.empty() && plainPassword.empty())
    {
        m_session.activeUserId     = it->userId;
        m_session.accessToken.clear();
        m_session.refreshToken.clear();
        m_session.rememberPassword = false;
        m_session.password.clear();
        m_session.expiresAt        = 0;
        if (!it->serverUrl.empty())
        {
            m_session.serverUrl = NormalizeServerUrl(it->serverUrl);
        }
        m_session.profile = *it;
        m_session.profile.encryptedAccessToken.clear();
        m_session.profile.encryptedRefreshToken.clear();
        m_session.profile.rememberPassword = false;
        m_session.profile.encryptedPassword.clear();
        m_session.profile.expiresAt = 0;
        if (outSession != nullptr)
        {
            *outSession = m_session;
        }
        return false;
    }

    if (!it->encryptedAccessToken.empty() && plainAccess.empty())
    {
        it->encryptedAccessToken.clear();
        it->expiresAt = 0;
    }
    if (!it->encryptedRefreshToken.empty() && plainRefresh.empty())
    {
        it->encryptedRefreshToken.clear();
    }
    if (it->isGuest || !rememberPwd)
    {
        it->rememberPassword = false;
        it->encryptedPassword.clear();
    }
    else if (!it->encryptedPassword.empty() && plainPassword.empty())
    {
        it->rememberPassword = false;
        it->encryptedPassword.clear();
        rememberPwd          = false;
    }

    it->lastUsedAt = NextMonotonicTimestampUnlocked();
    if (!it->serverUrl.empty())
    {
        it->serverUrl       = NormalizeServerUrl(it->serverUrl);
        m_session.serverUrl = it->serverUrl;
    }

    const SavedAccountEntry activated = *it;
    SortAndTrimSavedAccountsUnlocked();

    m_session.activeUserId     = activated.userId;
    m_session.accessToken      = std::move(plainAccess);
    m_session.refreshToken     = std::move(plainRefresh);
    m_session.rememberPassword = rememberPwd;
    m_session.password         = rememberPwd ? std::move(plainPassword) : std::string{};
    m_session.expiresAt        = activated.expiresAt;
    m_session.profile          = activated;

    SaveUnlocked();

    if (outSession != nullptr)
    {
        *outSession = m_session;
    }
    return true;
}

bool AuthStore::RemoveSavedAccount(const std::string& userId)
{
    std::lock_guard lock(m_mutex);
    if (userId.empty())
    {
        return false;
    }

    const std::size_t before = m_session.savedAccounts.size();
    m_session.savedAccounts.erase(
        std::remove_if(m_session.savedAccounts.begin(), m_session.savedAccounts.end(),
            [&](const SavedAccountEntry& entry) { return entry.userId == userId; }),
        m_session.savedAccounts.end());

    const bool removed = (m_session.savedAccounts.size() < before);
    if (m_session.activeUserId == userId)
    {
        m_session.activeUserId.clear();
        m_session.accessToken.clear();
        m_session.refreshToken.clear();
        m_session.rememberPassword = false;
        m_session.password.clear();
        m_session.expiresAt = 0;
        m_session.profile   = SavedAccountEntry{};
    }

    if (removed)
    {
        SaveUnlocked();
    }
    return removed;
}

bool AuthStore::Load(Config* legacyConfigToMigrate)
{
    std::lock_guard lock(m_mutex);

    m_session = AuthSessionData{};
    const std::string defaultServerUrl = (legacyConfigToMigrate != nullptr)
        ? NormalizeServerUrl(legacyConfigToMigrate->Get<std::string>("online.server_url", std::string(kDefaultServerUrl)))
        : std::string(kDefaultServerUrl);
    m_session.serverUrl = defaultServerUrl;

    const std::filesystem::path storePath = ResolveStorePathUnlocked();
    std::error_code ec;
    const bool fileExists = std::filesystem::exists(storePath, ec) && !ec;
    bool parsedExistingOk = true;

    if (fileExists)
    {
        AuthSessionData primarySession;
        if (ParseSessionFile(storePath, defaultServerUrl, primarySession, false))
        {
            m_session = std::move(primarySession);
        }
        else
        {
            m_session        = AuthSessionData{};
            m_session.serverUrl = defaultServerUrl;
            parsedExistingOk = false;
        }
    }

    const std::filesystem::path roamingPath = ResolveRoamingStorePathUnlocked();
    const bool distinctRoaming = !roamingPath.empty() && !AreSameStorePath(storePath, roamingPath);
    std::error_code roamEc;
    const bool roamingExists = distinctRoaming && std::filesystem::exists(roamingPath, roamEc) && !roamEc;
    bool roamingMerged = false;

    if (roamingExists)
    {
        AuthSessionData roamingSession;
        if (ParseSessionFile(roamingPath, m_session.serverUrl, roamingSession, true))
        {
            roamingMerged = true;

            for (const auto& roamEntry : roamingSession.savedAccounts)
            {
                if (roamEntry.userId.empty())
                {
                    continue;
                }
                auto it = std::find_if(m_session.savedAccounts.begin(), m_session.savedAccounts.end(),
                    [&](const SavedAccountEntry& existing) { return existing.userId == roamEntry.userId; });
                if (it != m_session.savedAccounts.end())
                {
                    *it = MergeSavedAccountEntries(*it, roamEntry);
                }
                else
                {
                    m_session.savedAccounts.push_back(roamEntry);
                }
            }
            SortAndTrimSavedAccountsUnlocked();

            const bool primaryHasActive = HasValidSessionCredentials(m_session);
            const bool roamingHasActive = HasValidSessionCredentials(roamingSession);

            const bool adoptRoamingActive =
                (!primaryHasActive && (roamingHasActive || (m_session.activeUserId.empty() && !roamingSession.activeUserId.empty())))
                || (roamingHasActive && roamingSession.profile.lastUsedAt > m_session.profile.lastUsedAt);

            if (adoptRoamingActive)
            {
                m_session.serverUrl        = roamingSession.serverUrl;
                m_session.activeUserId     = roamingSession.activeUserId;
                m_session.accessToken      = roamingSession.accessToken;
                m_session.refreshToken     = roamingSession.refreshToken;
                m_session.rememberPassword = roamingSession.rememberPassword;
                m_session.password         = roamingSession.password;
                m_session.expiresAt        = roamingSession.expiresAt;
                m_session.profile          = roamingSession.profile;
            }
            else if (!m_session.activeUserId.empty()
                     && m_session.activeUserId == roamingSession.activeUserId
                     && roamingSession.profile.lastUsedAt == m_session.profile.lastUsedAt)
            {
                if (m_session.accessToken.empty() && !roamingSession.accessToken.empty())
                {
                    m_session.accessToken                  = roamingSession.accessToken;
                    m_session.profile.encryptedAccessToken = roamingSession.profile.encryptedAccessToken;
                    if (m_session.expiresAt == 0)
                    {
                        m_session.expiresAt         = roamingSession.expiresAt;
                        m_session.profile.expiresAt = roamingSession.expiresAt;
                    }
                }
                if (m_session.refreshToken.empty() && !roamingSession.refreshToken.empty())
                {
                    m_session.refreshToken                  = roamingSession.refreshToken;
                    m_session.profile.encryptedRefreshToken = roamingSession.profile.encryptedRefreshToken;
                }
                if (!m_session.profile.isGuest && m_session.password.empty()
                    && !roamingSession.profile.isGuest && roamingSession.rememberPassword && !roamingSession.password.empty())
                {
                    m_session.rememberPassword          = true;
                    m_session.password                  = roamingSession.password;
                    m_session.profile.rememberPassword  = true;
                    m_session.profile.encryptedPassword = roamingSession.profile.encryptedPassword;
                }
            }
            else if (!fileExists && !roamingSession.serverUrl.empty())
            {
                m_session.serverUrl = roamingSession.serverUrl;
            }

            if (!m_session.activeUserId.empty())
            {
                auto activeSlot = std::find_if(m_session.savedAccounts.begin(), m_session.savedAccounts.end(),
                    [&](const SavedAccountEntry& entry) { return entry.userId == m_session.activeUserId; });
                if (activeSlot != m_session.savedAccounts.end())
                {
                    m_session.profile = MergeSavedAccountEntries(m_session.profile, *activeSlot);
                    if (m_session.accessToken.empty() && !m_session.profile.encryptedAccessToken.empty())
                    {
                        m_session.accessToken = UnprotectSecret(m_session.profile.encryptedAccessToken).value_or(std::string{});
                        if (m_session.expiresAt == 0)
                        {
                            m_session.expiresAt = m_session.profile.expiresAt;
                        }
                    }
                    if (m_session.refreshToken.empty() && !m_session.profile.encryptedRefreshToken.empty())
                    {
                        m_session.refreshToken = UnprotectSecret(m_session.profile.encryptedRefreshToken).value_or(std::string{});
                    }
                    if (m_session.profile.isGuest || !m_session.profile.rememberPassword)
                    {
                        m_session.rememberPassword          = false;
                        m_session.password.clear();
                        m_session.profile.rememberPassword  = false;
                        m_session.profile.encryptedPassword.clear();
                    }
                    else if (m_session.password.empty() && !m_session.profile.encryptedPassword.empty())
                    {
                        auto decPwd = UnprotectSecret(m_session.profile.encryptedPassword);
                        if (decPwd.has_value() && !decPwd->empty())
                        {
                            m_session.rememberPassword = true;
                            m_session.password         = std::move(*decPwd);
                        }
                        else
                        {
                            m_session.rememberPassword          = false;
                            m_session.profile.rememberPassword  = false;
                            m_session.profile.encryptedPassword.clear();
                        }
                    }
                    else
                    {
                        m_session.rememberPassword = m_session.profile.rememberPassword;
                    }
                    *activeSlot = m_session.profile;
                }
            }
        }
    }

    if (m_session.profile.lastUsedAt > m_lastIssuedTimestamp)
    {
        m_lastIssuedTimestamp = m_session.profile.lastUsedAt;
    }
    for (const auto& entry : m_session.savedAccounts)
    {
        if (entry.lastUsedAt > m_lastIssuedTimestamp)
        {
            m_lastIssuedTimestamp = entry.lastUsedAt;
        }
    }

    const bool eligibleForLegacyMigration =
        (legacyConfigToMigrate != nullptr)
        && ((!fileExists && !roamingMerged) || (!HasActiveSessionUnlocked() && m_session.savedAccounts.empty()));

    if (eligibleForLegacyMigration)
    {
        const std::string legacyToken  = legacyConfigToMigrate->Get<std::string>("online.auth_token", "");
        const std::string legacyUserId = legacyConfigToMigrate->Get<std::string>("online.user_id", "");
        if (!legacyToken.empty() && !legacyUserId.empty())
        {
            AuthSessionData migrated;
            migrated.serverUrl = NormalizeServerUrl(
                legacyConfigToMigrate->Get<std::string>("online.server_url", std::string(kDefaultServerUrl)));
            migrated.activeUserId         = legacyUserId;
            migrated.accessToken          = legacyToken;
            migrated.refreshToken         = {};
            migrated.expiresAt            = 0;
            migrated.profile.userId       = legacyUserId;
            migrated.profile.username     = legacyConfigToMigrate->Get<std::string>("online.username", "");
            migrated.profile.isGuest      = legacyConfigToMigrate->Get<bool>("online.is_guest", true);
            migrated.profile.totalPP      = legacyConfigToMigrate->Get<double>("online.total_pp", 0.0);
            migrated.profile.sakuraRating = legacyConfigToMigrate->Get<double>("online.sakura_rating", 0.0);
            migrated.profile.danBadge     = legacyConfigToMigrate->Get<std::string>("online.dan_badge", "");
            migrated.profile.serverUrl    = migrated.serverUrl;

            UpsertActiveSessionUnlocked(migrated);
            if (SaveUnlocked())
            {
                legacyConfigToMigrate->Remove("online.auth_token");
                legacyConfigToMigrate->Remove("online.user_id");
                legacyConfigToMigrate->Remove("online.username");
                legacyConfigToMigrate->Remove("online.is_guest");
                legacyConfigToMigrate->Remove("online.total_pp");
                legacyConfigToMigrate->Remove("online.sakura_rating");
                legacyConfigToMigrate->Remove("online.dan_badge");
                legacyConfigToMigrate->SaveForce();
                LOG_INFO("AuthStore: migrated legacy online credentials for user '{}' into auth_session.json",
                         legacyUserId);
                return true;
            }
            return false;
        }
    }

    const bool seedMissingRoaming = distinctRoaming && !roamingExists && fileExists && parsedExistingOk
        && (HasActiveSessionUnlocked() || !m_session.savedAccounts.empty());
    if (roamingMerged || seedMissingRoaming)
    {
        SaveUnlocked();
    }

    if (roamingMerged)
    {
        return true;
    }
    return fileExists ? parsedExistingOk : true;
}

bool AuthStore::Save() const
{
    std::lock_guard lock(m_mutex);
    return SaveUnlocked();
}

bool AuthStore::SaveUnlocked() const
{
    try
    {
        const std::filesystem::path storePath = ResolveStorePathUnlocked();
        if (storePath.has_parent_path())
        {
            std::error_code ec;
            std::filesystem::create_directories(storePath.parent_path(), ec);
            if (ec)
            {
                LOG_ERROR("AuthStore: failed to create parent directories for {}: {}",
                          storePath.generic_string(), ec.message());
                return false;
            }
        }

        const std::string encAccess = !m_session.accessToken.empty()
            ? (!m_session.profile.encryptedAccessToken.empty()
                ? SanitizeProtectedSecretForDisk(m_session.profile.encryptedAccessToken)
                : ProtectSecret(m_session.accessToken))
            : std::string{};
        const std::string encRefresh = !m_session.refreshToken.empty()
            ? (!m_session.profile.encryptedRefreshToken.empty()
                ? SanitizeProtectedSecretForDisk(m_session.profile.encryptedRefreshToken)
                : ProtectSecret(m_session.refreshToken))
            : std::string{};

        const bool allowRememberPwd = !m_session.activeUserId.empty()
            && !m_session.profile.isGuest
            && m_session.rememberPassword;
        std::string encPassword;
        if (allowRememberPwd)
        {
            if (!m_session.password.empty())
            {
                encPassword = ProtectSecret(m_session.password);
            }
            else if (!m_session.profile.encryptedPassword.empty())
            {
                encPassword = SanitizeProtectedSecretForDisk(m_session.profile.encryptedPassword);
            }
        }

        SavedAccountEntry profileToDisk     = m_session.profile;
        profileToDisk.encryptedAccessToken  = encAccess;
        profileToDisk.encryptedRefreshToken = encRefresh;
        profileToDisk.rememberPassword      = allowRememberPwd;
        profileToDisk.encryptedPassword     = encPassword;

        nlohmann::json savedArray = nlohmann::json::array();
        for (const auto& entry : m_session.savedAccounts)
        {
            savedArray.push_back(SerializeAccountEntry(entry));
        }

        nlohmann::json root = {
            { "version",                 1 },
            { "server_url",              m_session.serverUrl.empty() ? std::string(kDefaultServerUrl) : m_session.serverUrl },
            { "active_user_id",          m_session.activeUserId },
            { "encrypted_access_token",  encAccess },
            { "encrypted_refresh_token", encRefresh },
            { "expires_at",              m_session.expiresAt },
            { "profile",                 SerializeAccountEntry(profileToDisk) },
            { "saved_accounts",          std::move(savedArray) }
        };
        if (allowRememberPwd && !encPassword.empty())
        {
            root["remember_password"]  = true;
            root["encrypted_password"] = encPassword;
        }

        const std::string serialized = root.dump(4, ' ', false, nlohmann::json::error_handler_t::replace);
        if (!sakura::utils::AtomicWrite(storePath, serialized))
        {
            LOG_ERROR("AuthStore: AtomicWrite failed for {}", storePath.generic_string());
            return false;
        }

        const std::filesystem::path roamingPath = ResolveRoamingStorePathUnlocked();
        if (!roamingPath.empty() && !AreSameStorePath(storePath, roamingPath))
        {
            std::error_code roamEc;
            if (roamingPath.has_parent_path())
            {
                std::filesystem::create_directories(roamingPath.parent_path(), roamEc);
            }
            if (roamEc)
            {
                LOG_WARN("AuthStore: failed to create roaming parent directories for {}: {}",
                         roamingPath.generic_string(), roamEc.message());
            }
            else if (!sakura::utils::AtomicWrite(roamingPath, serialized))
            {
                LOG_WARN("AuthStore: roaming AtomicWrite failed for {}", roamingPath.generic_string());
            }
        }

        return true;
    }
    catch (const std::exception& e)
    {
        (void)e;
        LOG_ERROR("AuthStore: Save failed: {}", e.what());
        return false;
    }
}

std::string AuthStore::ProtectSecret(std::string_view plaintext)
{
    if (plaintext.empty())
    {
        return {};
    }

#ifdef _WIN32
    if (plaintext.size() <= static_cast<std::size_t>(std::numeric_limits<DWORD>::max()))
    {
        DATA_BLOB inputBlob{};
        inputBlob.cbData = static_cast<DWORD>(plaintext.size());
        inputBlob.pbData = reinterpret_cast<BYTE*>(const_cast<char*>(plaintext.data()));

        DATA_BLOB entropyBlob{};
        entropyBlob.cbData = static_cast<DWORD>(kAuthEntropy.size());
        entropyBlob.pbData = reinterpret_cast<BYTE*>(const_cast<char*>(kAuthEntropy.data()));

        DATA_BLOB outputBlob{};
        const BOOL ok = CryptProtectData(
            &inputBlob,
            L"SakuraAuthSession",
            &entropyBlob,
            nullptr,
            nullptr,
            CRYPTPROTECT_UI_FORBIDDEN,
            &outputBlob);
        if (ok != FALSE)
        {
            std::string protectedOut = std::string(kDpapiPrefix) + Base64Encode(
                reinterpret_cast<const std::uint8_t*>(outputBlob.pbData),
                static_cast<std::size_t>(outputBlob.cbData));
            if (outputBlob.pbData != nullptr)
            {
                LocalFree(outputBlob.pbData);
            }
            return protectedOut;
        }
        LOG_WARN("AuthStore: CryptProtectData failed (err={}), using obfuscation fallback",
                 static_cast<unsigned long>(GetLastError()));
    }
    return ObfuscateSecret(plaintext);
#else
    return ObfuscateSecret(plaintext);
#endif
}

std::optional<std::string> AuthStore::UnprotectSecret(std::string_view protectedText)
{
    if (protectedText.empty())
    {
        return std::string{};
    }

    try
    {
        if (protectedText.starts_with(kDpapiPrefix))
        {
#ifdef _WIN32
            const std::string_view b64 = protectedText.substr(kDpapiPrefix.size());
            if (b64.empty())
            {
                LOG_WARN("AuthStore: empty dpapi payload");
                return std::nullopt;
            }
            auto cipherOpt = Base64Decode(b64);
            if (!cipherOpt.has_value() || cipherOpt->empty()
                || cipherOpt->size() > static_cast<std::size_t>(std::numeric_limits<DWORD>::max()))
            {
                LOG_WARN("AuthStore: invalid Base64 in dpapi payload");
                return std::nullopt;
            }

            DATA_BLOB inputBlob{};
            inputBlob.cbData = static_cast<DWORD>(cipherOpt->size());
            inputBlob.pbData = cipherOpt->data();

            DATA_BLOB entropyBlob{};
            entropyBlob.cbData = static_cast<DWORD>(kAuthEntropy.size());
            entropyBlob.pbData = reinterpret_cast<BYTE*>(const_cast<char*>(kAuthEntropy.data()));

            DATA_BLOB outputBlob{};
            const BOOL ok = CryptUnprotectData(
                &inputBlob,
                nullptr,
                &entropyBlob,
                nullptr,
                nullptr,
                CRYPTPROTECT_UI_FORBIDDEN,
                &outputBlob);
            if (ok == FALSE)
            {
                LOG_WARN("AuthStore: CryptUnprotectData failed (err={})",
                         static_cast<unsigned long>(GetLastError()));
                return std::nullopt;
            }

            std::string plaintext(
                reinterpret_cast<const char*>(outputBlob.pbData),
                static_cast<std::size_t>(outputBlob.cbData));
            if (outputBlob.pbData != nullptr)
            {
                SecureZeroMemory(outputBlob.pbData, outputBlob.cbData);
                LocalFree(outputBlob.pbData);
            }
            return plaintext;
#else
            LOG_WARN("AuthStore: dpapi payload is unsupported on non-Windows platforms");
            return std::nullopt;
#endif
        }

        if (protectedText.starts_with(kObfPrefix))
        {
            return DeobfuscateSecret(protectedText.substr(kObfPrefix.size()));
        }

        LOG_WARN("AuthStore: unrecognized secret prefix");
        return std::nullopt;
    }
    catch (...)
    {
        LOG_WARN("AuthStore: unexpected exception during UnprotectSecret");
        return std::nullopt;
    }
}

} // namespace sakura::core
