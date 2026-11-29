#include "net/http_client.h"

#include "utils/archive.h"
#include "utils/file_io.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <fstream>
#include <iomanip>
#include <nlohmann/json.hpp>
#include <sstream>
#include <system_error>
#include <thread>

#ifdef _WIN32
#  ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#  endif
#  ifndef NOMINMAX
#    define NOMINMAX
#  endif
#  include <windows.h>
#  include <winhttp.h>
#endif

namespace sakura::net
{

namespace
{
std::string ToLowerAscii(std::string_view input)
{
    std::string out(input);
    for (char& ch : out)
    {
        if (static_cast<unsigned char>(ch) < 128)
            ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    }
    return out;
}
}

std::optional<ParsedUrl> ParseHttpUrl(std::string_view url)
{
    while (!url.empty() && std::isspace(static_cast<unsigned char>(url.front())))
        url.remove_prefix(1);
    while (!url.empty() && std::isspace(static_cast<unsigned char>(url.back())))
        url.remove_suffix(1);

    ParsedUrl out;
    if (url.starts_with("https://") || url.starts_with("HTTPS://"))
    {
        out.secure = true;
        out.port   = 443;
        url.remove_prefix(8);
    }
    else if (url.starts_with("http://") || url.starts_with("HTTP://"))
    {
        out.secure = false;
        out.port   = 80;
        url.remove_prefix(7);
    }
    else
    {
        return std::nullopt;
    }

    const std::size_t slashPos = url.find('/');
    const std::size_t queryPos = url.find('?');
    std::size_t authorityEnd = std::string_view::npos;
    if (slashPos != std::string_view::npos && queryPos != std::string_view::npos)
        authorityEnd = std::min(slashPos, queryPos);
    else if (slashPos != std::string_view::npos)
        authorityEnd = slashPos;
    else
        authorityEnd = queryPos;

    std::string_view authority = (authorityEnd == std::string_view::npos) ? url : url.substr(0, authorityEnd);
    if (authority.empty())
        return std::nullopt;

    if (authorityEnd == std::string_view::npos)
    {
        out.pathAndQuery = "/";
    }
    else
    {
        std::string_view tail = url.substr(authorityEnd);
        out.pathAndQuery = tail.starts_with("/") ? std::string(tail) : ("/" + std::string(tail));
    }

    if (authority.front() == '[')
    {
        const std::size_t closeBracket = authority.find(']');
        if (closeBracket == std::string_view::npos)
            return std::nullopt;
        out.host = std::string(authority.substr(1, closeBracket - 1));
        if (closeBracket + 1 < authority.size())
        {
            if (authority[closeBracket + 1] != ':')
                return std::nullopt;
            const std::string portStr(authority.substr(closeBracket + 2));
            int portVal = 0;
            try { portVal = std::stoi(portStr); } catch (...) { return std::nullopt; }
            if (portVal <= 0 || portVal > 65535)
                return std::nullopt;
            out.port = static_cast<uint16_t>(portVal);
        }
    }
    else
    {
        const std::size_t colonPos = authority.rfind(':');
        if (colonPos != std::string_view::npos)
        {
            out.host = std::string(authority.substr(0, colonPos));
            const std::string portStr(authority.substr(colonPos + 1));
            int portVal = 0;
            try { portVal = std::stoi(portStr); } catch (...) { return std::nullopt; }
            if (portVal <= 0 || portVal > 65535)
                return std::nullopt;
            out.port = static_cast<uint16_t>(portVal);
        }
        else
        {
            out.host = std::string(authority);
        }
    }

    if (out.host.empty())
        return std::nullopt;
    return out;
}

std::string UrlEncode(std::string_view value)
{
    std::ostringstream escaped;
    escaped.fill('0');
    escaped << std::hex << std::uppercase;
    for (unsigned char c : value)
    {
        if (std::isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~')
        {
            escaped << static_cast<char>(c);
        }
        else
        {
            escaped << '%' << std::setw(2) << static_cast<int>(c);
        }
    }
    return escaped.str();
}

std::string HttpResponse::GetHeader(std::string_view name) const
{
    const std::string needle = ToLowerAscii(name);
    for (const auto& [k, v] : headers)
    {
        if (ToLowerAscii(k) == needle)
            return v;
    }
    return {};
}

MockHttpTransport::MockHttpTransport(Handler handler)
    : m_handler(std::move(handler))
{
}

void MockHttpTransport::SetHandler(Handler handler)
{
    std::lock_guard lock(m_mutex);
    m_handler = std::move(handler);
}

namespace
{
struct MockStreamCancelled
{
};
}

HttpResponse MockHttpTransport::Send(const HttpRequest& request)
{
    if (request.cancelToken && request.cancelToken->IsCancelled())
    {
        HttpResponse res;
        res.cancelled  = true;
        res.statusCode = 0;
        return res;
    }

    Handler fn;
    {
        std::lock_guard lock(m_mutex);
        m_requests.push_back(request);
        fn = m_handler;
    }
    if (!fn)
    {
        HttpResponse res;
        res.statusCode = 0;
        res.error      = "MockHttpTransport has no handler configured.";
        return res;
    }

    bool progressCalledByHandler = false;
    bool headersCalledByHandler  = false;
    bool chunksCalledByHandler   = false;
    bool abortedByCallback       = false;
    int  capturedStatus          = 0;
    std::vector<std::pair<std::string, std::string>> capturedHeaders;

    HttpRequest handlerReq = request;
    if (request.onProgress)
    {
        handlerReq.onProgress = [&request, &progressCalledByHandler](std::size_t downloadedBytes, std::size_t totalBytes) {
            progressCalledByHandler = true;
            if (request.cancelToken && request.cancelToken->IsCancelled())
                throw MockStreamCancelled{};
            request.onProgress(downloadedBytes, totalBytes);
            if (request.cancelToken && request.cancelToken->IsCancelled())
                throw MockStreamCancelled{};
        };
    }
    if (request.onHeaders)
    {
        handlerReq.onHeaders = [&request, &headersCalledByHandler, &abortedByCallback, &capturedStatus, &capturedHeaders](
                                   int statusCode,
                                   const std::vector<std::pair<std::string, std::string>>& hdrs) -> bool {
            headersCalledByHandler = true;
            capturedStatus         = statusCode;
            capturedHeaders        = hdrs;
            if (request.cancelToken && request.cancelToken->IsCancelled())
                throw MockStreamCancelled{};
            if (!request.onHeaders(statusCode, hdrs))
            {
                abortedByCallback = true;
                return false;
            }
            if (request.cancelToken && request.cancelToken->IsCancelled())
                throw MockStreamCancelled{};
            return true;
        };
    }
    if (request.onChunk)
    {
        handlerReq.onChunk = [&request, &chunksCalledByHandler, &abortedByCallback](
                                 const std::uint8_t* data,
                                 std::size_t size) -> bool {
            chunksCalledByHandler = true;
            if (abortedByCallback)
                return false;
            if (request.cancelToken && request.cancelToken->IsCancelled())
                throw MockStreamCancelled{};
            if (!request.onChunk(data, size))
            {
                abortedByCallback = true;
                return false;
            }
            if (request.cancelToken && request.cancelToken->IsCancelled())
                throw MockStreamCancelled{};
            return true;
        };
    }

    HttpResponse res;
    try
    {
        res = fn(handlerReq);
    }
    catch (const MockStreamCancelled&)
    {
        res = HttpResponse{};
        res.cancelled  = true;
        res.statusCode = 0;
        return res;
    }

    if (request.cancelToken && request.cancelToken->IsCancelled())
    {
        res.cancelled  = true;
        res.statusCode = 0;
        if (request.onChunk)
            res.body.clear();
        return res;
    }

    if (abortedByCallback)
    {
        res.cancelled = true;
        if (res.statusCode == 0 && capturedStatus != 0)
            res.statusCode = capturedStatus;
        if (res.headers.empty() && !capturedHeaders.empty())
            res.headers = std::move(capturedHeaders);
        if (request.onChunk && res.statusCode >= 200 && res.statusCode < 300)
            res.body.clear();
        return res;
    }

    if (res.cancelled || res.IsNetworkError())
    {
        if (request.onChunk && res.statusCode >= 200 && res.statusCode < 300)
            res.body.clear();
        return res;
    }

    if (request.onHeaders && !headersCalledByHandler)
    {
        if (!request.onHeaders(res.statusCode, res.headers))
        {
            res.cancelled = true;
            if (request.onChunk && res.statusCode >= 200 && res.statusCode < 300)
                res.body.clear();
            return res;
        }
        if (request.cancelToken && request.cancelToken->IsCancelled())
        {
            res.cancelled  = true;
            res.statusCode = 0;
            if (request.onChunk)
                res.body.clear();
            return res;
        }
    }

    if (request.onChunk)
    {
        const bool isSuccessStatus = (res.statusCode >= 200 && res.statusCode < 300);
        if (!chunksCalledByHandler)
        {
            constexpr std::size_t kMockSliceBytes = 16U * 1024U;
            const std::string payload = isSuccessStatus ? std::move(res.body) : res.body;
            if (isSuccessStatus)
                res.body.clear();

            std::size_t expectedTotal = payload.size();
            {
                const std::string cl = res.GetHeader("Content-Length");
                if (!cl.empty())
                {
                    try
                    {
                        const auto parsedCl = static_cast<std::size_t>(std::stoull(cl));
                        if (parsedCl > 0)
                            expectedTotal = parsedCl;
                    }
                    catch (...)
                    {
                    }
                }
            }

            std::size_t offset = 0;
            while (offset < payload.size())
            {
                if (request.cancelToken && request.cancelToken->IsCancelled())
                {
                    res.cancelled  = true;
                    res.statusCode = 0;
                    return res;
                }

                const std::size_t sliceLen = std::min(kMockSliceBytes, payload.size() - offset);
                const auto* slicePtr = reinterpret_cast<const std::uint8_t*>(payload.data() + offset);
                if (!request.onChunk(slicePtr, sliceLen))
                {
                    res.cancelled = true;
                    return res;
                }
                offset += sliceLen;

                if (request.cancelToken && request.cancelToken->IsCancelled())
                {
                    res.cancelled  = true;
                    res.statusCode = 0;
                    return res;
                }

                if (!progressCalledByHandler && request.onProgress && isSuccessStatus)
                {
                    request.onProgress(offset, std::max(expectedTotal, offset));
                    if (request.cancelToken && request.cancelToken->IsCancelled())
                    {
                        res.cancelled  = true;
                        res.statusCode = 0;
                        return res;
                    }
                }
            }

            if (payload.empty() && !progressCalledByHandler && request.onProgress && isSuccessStatus)
            {
                request.onProgress(0, expectedTotal);
                if (request.cancelToken && request.cancelToken->IsCancelled())
                {
                    res.cancelled  = true;
                    res.statusCode = 0;
                    return res;
                }
            }
        }
        else if (isSuccessStatus)
        {
            res.body.clear();
        }
        return res;
    }

    if (!progressCalledByHandler && request.onProgress && res.IsSuccess())
    {
        request.onProgress(res.body.size(), res.body.size());
        if (request.cancelToken && request.cancelToken->IsCancelled())
        {
            res.cancelled  = true;
            res.statusCode = 0;
            return res;
        }
    }
    return res;
}

std::vector<HttpRequest> MockHttpTransport::GetRecordedRequests() const
{
    std::lock_guard lock(m_mutex);
    return m_requests;
}

void MockHttpTransport::ClearRecordedRequests()
{
    std::lock_guard lock(m_mutex);
    m_requests.clear();
}

#ifdef _WIN32
namespace
{
std::wstring Utf8ToWide(std::string_view str)
{
    if (str.empty()) return {};
    const int needed = MultiByteToWideChar(CP_UTF8, 0, str.data(), static_cast<int>(str.size()), nullptr, 0);
    if (needed <= 0) return {};
    std::wstring out(static_cast<std::size_t>(needed), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, str.data(), static_cast<int>(str.size()), out.data(), needed);
    return out;
}

std::string WideToUtf8(std::wstring_view wstr)
{
    if (wstr.empty()) return {};
    const int needed = WideCharToMultiByte(CP_UTF8, 0, wstr.data(), static_cast<int>(wstr.size()), nullptr, 0, nullptr, nullptr);
    if (needed <= 0) return {};
    std::string out(static_cast<std::size_t>(needed), '\0');
    WideCharToMultiByte(CP_UTF8, 0, wstr.data(), static_cast<int>(wstr.size()), out.data(), needed, nullptr, nullptr);
    return out;
}

struct WinHttpHandleGuard
{
    HINTERNET handle = nullptr;
    explicit WinHttpHandleGuard(HINTERNET h = nullptr) noexcept : handle(h) {}
    ~WinHttpHandleGuard() { Close(); }
    WinHttpHandleGuard(const WinHttpHandleGuard&) = delete;
    WinHttpHandleGuard& operator=(const WinHttpHandleGuard&) = delete;

    void Close() noexcept
    {
        if (handle)
        {
            WinHttpCloseHandle(handle);
            handle = nullptr;
        }
    }

    operator HINTERNET() const noexcept { return handle; }
};

bool IsRequestCancelled(const HttpRequest& request) noexcept
{
    return request.cancelToken && request.cancelToken->IsCancelled();
}

HttpResponse MakeCancelledResponse()
{
    HttpResponse res;
    res.statusCode = 0;
    res.cancelled  = true;
    return res;
}

bool IsStaleKeepAliveError(DWORD err) noexcept
{
    return err == ERROR_WINHTTP_CONNECTION_ERROR
        || err == ERROR_WINHTTP_RESEND_REQUEST
        || err == ERROR_WINHTTP_CANNOT_CONNECT;
}
}

WinHttpTransport::~WinHttpTransport()
{
    std::vector<PoolEntry> pooledEntries;
    HINTERNET autoSession    = nullptr;
    HINTERNET noProxySession = nullptr;
    {
        std::lock_guard lock(m_poolMutex);
        pooledEntries      = std::move(m_pool);
        autoSession        = static_cast<HINTERNET>(m_autoProxySession);
        noProxySession     = static_cast<HINTERNET>(m_noProxySession);
        m_autoProxySession = nullptr;
        m_noProxySession   = nullptr;
    }

    pooledEntries.clear();

    if (autoSession)
        WinHttpCloseHandle(autoSession);
    if (noProxySession)
        WinHttpCloseHandle(noProxySession);
}

void* WinHttpTransport::GetOrCreateSession(bool isLoopback)
{
    std::lock_guard lock(m_poolMutex);
    void*& slot = isLoopback ? m_noProxySession : m_autoProxySession;
    if (!slot)
    {
        const DWORD accessType = isLoopback
            ? WINHTTP_ACCESS_TYPE_NO_PROXY
            : WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY;
        slot = WinHttpOpen(
            L"Sakura-RhythmGame/1.1",
            accessType,
            WINHTTP_NO_PROXY_NAME,
            WINHTTP_NO_PROXY_BYPASS,
            0);
    }
    return slot;
}

WinHttpTransport::AcquiredConnection WinHttpTransport::AcquireConnection(
    const OriginKey& key,
    void* hSession,
    const std::wstring& wideHost,
    bool forceFresh)
{
    if (!forceFresh)
    {
        std::lock_guard lock(m_poolMutex);
        for (auto it = m_pool.begin(); it != m_pool.end(); ++it)
        {
            if (it->key == key)
            {
                PoolEntry entry = std::move(*it);
                m_pool.erase(it);
                std::shared_ptr<void> handle = entry.connectHandle;
                m_pool.push_back(std::move(entry));
                return AcquiredConnection{ std::move(handle), true, 0 };
            }
        }
    }

    HINTERNET rawConnect = WinHttpConnect(
        static_cast<HINTERNET>(hSession),
        wideHost.c_str(),
        key.port,
        0);
    if (!rawConnect)
    {
        return AcquiredConnection{ nullptr, false, static_cast<std::uint32_t>(GetLastError()) };
    }

    std::shared_ptr<void> newHandle(rawConnect, [](void* h) noexcept {
        if (h)
            WinHttpCloseHandle(static_cast<HINTERNET>(h));
    });

    std::vector<std::shared_ptr<void>> evictedHandles;
    {
        std::lock_guard lock(m_poolMutex);
        for (auto it = m_pool.begin(); it != m_pool.end(); )
        {
            if (it->key == key)
            {
                evictedHandles.push_back(std::move(it->connectHandle));
                it = m_pool.erase(it);
            }
            else
            {
                ++it;
            }
        }

        while (m_pool.size() >= MAX_POOLED_ORIGINS)
        {
            evictedHandles.push_back(std::move(m_pool.front().connectHandle));
            m_pool.erase(m_pool.begin());
        }

        m_pool.push_back(PoolEntry{ key, newHandle });
    }

    return AcquiredConnection{ std::move(newHandle), false, 0 };
}

void WinHttpTransport::EvictConnection(const OriginKey& key, const void* expectedHandle)
{
    std::shared_ptr<void> evicted;
    {
        std::lock_guard lock(m_poolMutex);
        for (auto it = m_pool.begin(); it != m_pool.end(); ++it)
        {
            if (it->key == key && (expectedHandle == nullptr || it->connectHandle.get() == expectedHandle))
            {
                evicted = std::move(it->connectHandle);
                m_pool.erase(it);
                break;
            }
        }
    }
}

HttpResponse WinHttpTransport::Send(const HttpRequest& request)
{
    if (IsRequestCancelled(request))
        return MakeCancelledResponse();

    const auto parsed = ParseHttpUrl(request.url);
    if (!parsed)
    {
        HttpResponse response;
        response.error = "Invalid HTTP/HTTPS URL: " + request.url;
        return response;
    }

    const std::string lowerHost = ToLowerAscii(parsed->host);
    const bool isLoopback = (lowerHost == "127.0.0.1" || lowerHost == "localhost" || lowerHost == "::1");

    HINTERNET hSession = static_cast<HINTERNET>(GetOrCreateSession(isLoopback));
    if (!hSession)
    {
        HttpResponse response;
        response.error = "WinHttpOpen failed: " + std::to_string(GetLastError());
        return response;
    }

    const OriginKey originKey{ lowerHost, parsed->port, parsed->secure };
    const std::string connectHost = (parsed->host.find(':') != std::string::npos && parsed->host.front() != '[')
        ? ("[" + parsed->host + "]")
        : parsed->host;
    const std::wstring wideHost   = Utf8ToWide(connectHost);
    const std::wstring wideMethod = Utf8ToWide(request.method.empty() ? "GET" : request.method);
    const std::wstring widePath   = Utf8ToWide(parsed->pathAndQuery);
    const DWORD openFlags         = parsed->secure ? WINHTTP_FLAG_SECURE : 0;
    const int timeout             = std::max(1000, request.timeoutMs);

    std::wstring headerBlock;
    for (const auto& [k, v] : request.headers)
    {
        headerBlock += Utf8ToWide(k);
        headerBlock += L": ";
        headerBlock += Utf8ToWide(v);
        headerBlock += L"\r\n";
    }

    LPCWSTR headersPtr = headerBlock.empty() ? WINHTTP_NO_ADDITIONAL_HEADERS : headerBlock.c_str();
    DWORD headersLen   = headerBlock.empty() ? 0 : static_cast<DWORD>(headerBlock.size());
    LPVOID bodyPtr     = request.body.empty() ? WINHTTP_NO_REQUEST_DATA : const_cast<char*>(request.body.data());
    DWORD bodyLen      = static_cast<DWORD>(request.body.size());

    HttpResponse response;
    for (int attempt = 0; attempt < 2; ++attempt)
    {
        if (IsRequestCancelled(request))
            return MakeCancelledResponse();

        response = HttpResponse{};
        const AcquiredConnection conn = AcquireConnection(originKey, hSession, wideHost, attempt > 0);
        if (!conn.handle)
        {
            response.error = "WinHttpConnect failed: " + std::to_string(conn.errorCode);
            break;
        }

        WinHttpHandleGuard hRequest(WinHttpOpenRequest(
            static_cast<HINTERNET>(conn.handle.get()),
            wideMethod.c_str(),
            widePath.c_str(),
            nullptr,
            WINHTTP_NO_REFERER,
            WINHTTP_DEFAULT_ACCEPT_TYPES,
            openFlags));
        if (!hRequest)
        {
            const DWORD err = GetLastError();
            EvictConnection(originKey, conn.handle.get());
            response.error = "WinHttpOpenRequest failed: " + std::to_string(err);
            break;
        }

        WinHttpSetTimeouts(hRequest, timeout, timeout, timeout, timeout);

#ifdef WINHTTP_OPTION_DECOMPRESSION
        DWORD decompFlags = WINHTTP_DECOMPRESSION_FLAG_ALL;
        WinHttpSetOption(hRequest, WINHTTP_OPTION_DECOMPRESSION, &decompFlags, sizeof(decompFlags));
#endif

        if (IsRequestCancelled(request))
        {
            hRequest.Close();
            return MakeCancelledResponse();
        }

        if (!WinHttpSendRequest(hRequest, headersPtr, headersLen, bodyPtr, bodyLen, bodyLen, 0))
        {
            const DWORD err = GetLastError();
            hRequest.Close();
            if (IsRequestCancelled(request))
                return MakeCancelledResponse();
            if (IsStaleKeepAliveError(err))
            {
                EvictConnection(originKey, conn.handle.get());
                if (conn.fromPool && attempt == 0)
                    continue;
            }
            response.error = "WinHttpSendRequest failed: " + std::to_string(err);
            break;
        }

        if (!WinHttpReceiveResponse(hRequest, nullptr))
        {
            const DWORD err = GetLastError();
            hRequest.Close();
            if (IsRequestCancelled(request))
                return MakeCancelledResponse();
            if (IsStaleKeepAliveError(err))
            {
                EvictConnection(originKey, conn.handle.get());
                if (conn.fromPool && attempt == 0)
                    continue;
            }
            response.error = "WinHttpReceiveResponse failed: " + std::to_string(err);
            break;
        }

        if (IsRequestCancelled(request))
        {
            hRequest.Close();
            return MakeCancelledResponse();
        }

        DWORD statusCode = 0;
        DWORD statusSize = sizeof(statusCode);
        if (WinHttpQueryHeaders(hRequest, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                                WINHTTP_HEADER_NAME_BY_INDEX, &statusCode, &statusSize, WINHTTP_NO_HEADER_INDEX))
        {
            response.statusCode = static_cast<int>(statusCode);
        }

        DWORD rawHeaderBytes = 0;
        WinHttpQueryHeaders(hRequest, WINHTTP_QUERY_RAW_HEADERS_CRLF, WINHTTP_HEADER_NAME_BY_INDEX,
                            nullptr, &rawHeaderBytes, WINHTTP_NO_HEADER_INDEX);
        if (GetLastError() == ERROR_INSUFFICIENT_BUFFER && rawHeaderBytes > sizeof(wchar_t))
        {
            std::wstring rawHeaders(rawHeaderBytes / sizeof(wchar_t), L'\0');
            if (WinHttpQueryHeaders(hRequest, WINHTTP_QUERY_RAW_HEADERS_CRLF, WINHTTP_HEADER_NAME_BY_INDEX,
                                    rawHeaders.data(), &rawHeaderBytes, WINHTTP_NO_HEADER_INDEX))
            {
                const std::string utf8Headers = WideToUtf8(rawHeaders);
                std::istringstream iss(utf8Headers);
                std::string line;
                while (std::getline(iss, line))
                {
                    if (!line.empty() && line.back() == '\r') line.pop_back();
                    const std::size_t colon = line.find(':');
                    if (colon != std::string::npos && colon > 0)
                    {
                        std::string key = line.substr(0, colon);
                        std::string val = line.substr(colon + 1);
                        while (!val.empty() && val.front() == ' ') val.erase(val.begin());
                        response.headers.emplace_back(std::move(key), std::move(val));
                    }
                }
            }
        }

        if (IsRequestCancelled(request))
        {
            hRequest.Close();
            EvictConnection(originKey, conn.handle.get());
            return MakeCancelledResponse();
        }

        if (request.onHeaders)
        {
            if (!request.onHeaders(response.statusCode, response.headers))
            {
                hRequest.Close();
                EvictConnection(originKey, conn.handle.get());
                response.cancelled = true;
                return response;
            }
            if (IsRequestCancelled(request))
            {
                hRequest.Close();
                EvictConnection(originKey, conn.handle.get());
                return MakeCancelledResponse();
            }
        }

        std::size_t expectedTotal = 0;
        {
            const std::string cl = response.GetHeader("Content-Length");
            if (!cl.empty())
            {
                try { expectedTotal = static_cast<std::size_t>(std::stoull(cl)); } catch (...) { expectedTotal = 0; }
            }
        }

        if (request.onChunk)
        {
            constexpr DWORD kStreamChunkBytes = 64U * 1024U;
            std::vector<std::uint8_t> chunkBuf(kStreamChunkBytes);
            std::size_t totalStreamed = 0;
            for (;;)
            {
                if (IsRequestCancelled(request))
                {
                    hRequest.Close();
                    EvictConnection(originKey, conn.handle.get());
                    return MakeCancelledResponse();
                }

                DWORD avail = 0;
                if (!WinHttpQueryDataAvailable(hRequest, &avail))
                {
                    const DWORD err = GetLastError();
                    hRequest.Close();
                    if (IsRequestCancelled(request))
                        return MakeCancelledResponse();
                    EvictConnection(originKey, conn.handle.get());
                    response.statusCode = 0;
                    response.error = "WinHttpQueryDataAvailable failed: " + std::to_string(err);
                    return response;
                }
                if (avail == 0)
                    break;

                while (avail > 0)
                {
                    if (IsRequestCancelled(request))
                    {
                        hRequest.Close();
                        EvictConnection(originKey, conn.handle.get());
                        return MakeCancelledResponse();
                    }

                    const DWORD toRead = std::min<DWORD>(avail, kStreamChunkBytes);
                    DWORD downloaded = 0;
                    if (!WinHttpReadData(hRequest, chunkBuf.data(), toRead, &downloaded))
                    {
                        const DWORD err = GetLastError();
                        hRequest.Close();
                        if (IsRequestCancelled(request))
                            return MakeCancelledResponse();
                        EvictConnection(originKey, conn.handle.get());
                        response.statusCode = 0;
                        response.error = "WinHttpReadData failed: " + std::to_string(err);
                        return response;
                    }
                    if (downloaded == 0)
                    {
                        avail = 0;
                        break;
                    }
                    avail = (downloaded < avail) ? (avail - downloaded) : 0;
                    totalStreamed += static_cast<std::size_t>(downloaded);

                    if (IsRequestCancelled(request))
                    {
                        hRequest.Close();
                        EvictConnection(originKey, conn.handle.get());
                        return MakeCancelledResponse();
                    }

                    if (!request.onChunk(chunkBuf.data(), static_cast<std::size_t>(downloaded)))
                    {
                        hRequest.Close();
                        EvictConnection(originKey, conn.handle.get());
                        response.cancelled = true;
                        return response;
                    }

                    if (IsRequestCancelled(request))
                    {
                        hRequest.Close();
                        EvictConnection(originKey, conn.handle.get());
                        return MakeCancelledResponse();
                    }

                    if (request.onProgress)
                    {
                        const std::size_t reportedTotal = (expectedTotal > 0)
                            ? std::max(expectedTotal, totalStreamed)
                            : 0;
                        request.onProgress(totalStreamed, reportedTotal);
                        if (IsRequestCancelled(request))
                        {
                            hRequest.Close();
                            EvictConnection(originKey, conn.handle.get());
                            return MakeCancelledResponse();
                        }
                    }
                }
            }
            return response;
        }

        std::string outBody;
        if (expectedTotal > 0 && expectedTotal <= 64ULL * 1024ULL * 1024ULL)
            outBody.reserve(expectedTotal);
        for (;;)
        {
            if (IsRequestCancelled(request))
            {
                hRequest.Close();
                EvictConnection(originKey, conn.handle.get());
                return MakeCancelledResponse();
            }

            DWORD avail = 0;
            if (!WinHttpQueryDataAvailable(hRequest, &avail))
            {
                const DWORD err = GetLastError();
                hRequest.Close();
                if (IsRequestCancelled(request))
                    return MakeCancelledResponse();
                EvictConnection(originKey, conn.handle.get());
                response.statusCode = 0;
                response.error = "WinHttpQueryDataAvailable failed: " + std::to_string(err);
                return response;
            }
            if (avail == 0)
                break;

            if (IsRequestCancelled(request))
            {
                hRequest.Close();
                EvictConnection(originKey, conn.handle.get());
                return MakeCancelledResponse();
            }

            const std::size_t offset = outBody.size();
            outBody.resize(offset + avail);
            DWORD downloaded = 0;
            if (!WinHttpReadData(hRequest, outBody.data() + offset, avail, &downloaded))
            {
                const DWORD err = GetLastError();
                hRequest.Close();
                if (IsRequestCancelled(request))
                    return MakeCancelledResponse();
                EvictConnection(originKey, conn.handle.get());
                response.statusCode = 0;
                response.error = "WinHttpReadData failed: " + std::to_string(err);
                return response;
            }
            outBody.resize(offset + downloaded);

            if (IsRequestCancelled(request))
            {
                hRequest.Close();
                EvictConnection(originKey, conn.handle.get());
                return MakeCancelledResponse();
            }

            if (request.onProgress && downloaded > 0)
            {
                const std::size_t reportedTotal = (expectedTotal > 0)
                    ? std::max(expectedTotal, outBody.size())
                    : 0;
                request.onProgress(outBody.size(), reportedTotal);
                if (IsRequestCancelled(request))
                {
                    hRequest.Close();
                    EvictConnection(originKey, conn.handle.get());
                    return MakeCancelledResponse();
                }
            }
        }
        response.body = std::move(outBody);
        return response;
    }

    return response;
}
#endif

std::shared_ptr<IHttpTransport> CreateDefaultHttpTransport()
{
#ifdef _WIN32
    return std::make_shared<WinHttpTransport>();
#else
    return std::make_shared<MockHttpTransport>([](const HttpRequest&) {
        HttpResponse r;
        r.statusCode = 0;
        r.error      = "Native HTTP transport disabled on non-Win32 build.";
        return r;
    });
#endif
}

namespace
{
std::string_view TrimAsciiView(std::string_view sv)
{
    while (!sv.empty() && std::isspace(static_cast<unsigned char>(sv.front())))
        sv.remove_prefix(1);
    while (!sv.empty() && std::isspace(static_cast<unsigned char>(sv.back())))
        sv.remove_suffix(1);
    return sv;
}

std::string FindHeaderCaseInsensitive(
    const std::vector<std::pair<std::string, std::string>>& headers,
    std::string_view name)
{
    const std::string needle = ToLowerAscii(name);
    for (const auto& [k, v] : headers)
    {
        if (ToLowerAscii(k) == needle)
            return std::string(TrimAsciiView(v));
    }
    return {};
}

bool ParseUint64Strict(std::string_view text, std::uint64_t& out)
{
    text = TrimAsciiView(text);
    if (text.empty())
        return false;
    std::uint64_t value = 0;
    for (char ch : text)
    {
        if (!std::isdigit(static_cast<unsigned char>(ch)))
            return false;
        const auto digit = static_cast<std::uint64_t>(ch - '0');
        if (value > (UINT64_MAX - digit) / 10ULL)
            return false;
        value = value * 10ULL + digit;
    }
    out = value;
    return true;
}

bool StrongETagsEqual(std::string_view a, std::string_view b)
{
    a = TrimAsciiView(a);
    b = TrimAsciiView(b);
    if (a.starts_with("W/") || a.starts_with("w/") || b.starts_with("W/") || b.starts_with("w/"))
        return false;
    if (a.size() >= 2 && a.front() == '"' && a.back() == '"')
        a = a.substr(1, a.size() - 2);
    if (b.size() >= 2 && b.front() == '"' && b.back() == '"')
        b = b.substr(1, b.size() - 2);
    return a == b;
}

struct ParsedContentRange
{
    std::uint64_t start     = 0;
    std::uint64_t end       = 0;
    std::uint64_t total     = 0;
    bool          hasTotal  = false;
};

std::optional<ParsedContentRange> ParseContentRangeHeader(std::string_view raw)
{
    raw = TrimAsciiView(raw);
    if (raw.size() < 7)
        return std::nullopt;
    if (ToLowerAscii(raw.substr(0, 6)) != "bytes ")
        return std::nullopt;
    raw.remove_prefix(6);
    raw = TrimAsciiView(raw);

    const std::size_t slashPos = raw.find('/');
    if (slashPos == std::string_view::npos)
        return std::nullopt;

    const std::string_view rangePart = TrimAsciiView(raw.substr(0, slashPos));
    const std::string_view totalPart = TrimAsciiView(raw.substr(slashPos + 1));
    const std::size_t dashPos = rangePart.find('-');
    if (dashPos == std::string_view::npos)
        return std::nullopt;

    ParsedContentRange out;
    if (!ParseUint64Strict(rangePart.substr(0, dashPos), out.start))
        return std::nullopt;
    if (!ParseUint64Strict(rangePart.substr(dashPos + 1), out.end))
        return std::nullopt;
    if (out.end < out.start)
        return std::nullopt;

    if (totalPart == "*")
    {
        out.hasTotal = false;
        out.total    = 0;
    }
    else
    {
        if (!ParseUint64Strict(totalPart, out.total) || out.total <= out.end)
            return std::nullopt;
        out.hasTotal = true;
    }
    return out;
}

class StreamingSha256
{
public:
    void Update(const std::uint8_t* data, std::size_t len) noexcept
    {
        if (!data || len == 0)
            return;
        m_totalBytes += static_cast<std::uint64_t>(len);
        std::size_t offset = 0;
        if (m_bufferLen > 0)
        {
            const std::size_t take = std::min<std::size_t>(64U - m_bufferLen, len);
            std::copy_n(data, take, m_buffer.data() + m_bufferLen);
            m_bufferLen += take;
            offset += take;
            if (m_bufferLen == 64U)
            {
                CompressBlock(m_buffer.data());
                m_bufferLen = 0;
            }
        }
        while (offset + 64U <= len)
        {
            CompressBlock(data + offset);
            offset += 64U;
        }
        if (offset < len)
        {
            const std::size_t rem = len - offset;
            std::copy_n(data + offset, rem, m_buffer.data());
            m_bufferLen = rem;
        }
    }

    std::string FinalizeHex() noexcept
    {
        const std::uint64_t bitLen = m_totalBytes * 8ULL;
        m_buffer[m_bufferLen++] = 0x80U;
        if (m_bufferLen > 56U)
        {
            std::fill(m_buffer.begin() + static_cast<std::ptrdiff_t>(m_bufferLen), m_buffer.end(), 0x00U);
            CompressBlock(m_buffer.data());
            m_bufferLen = 0;
        }
        std::fill(m_buffer.begin() + static_cast<std::ptrdiff_t>(m_bufferLen), m_buffer.begin() + 56, 0x00U);
        for (int i = 0; i < 8; ++i)
        {
            m_buffer[static_cast<std::size_t>(56 + i)] =
                static_cast<std::uint8_t>((bitLen >> ((7 - i) * 8)) & 0xFFU);
        }
        CompressBlock(m_buffer.data());
        m_bufferLen = 0;

        static constexpr char kHex[] = "0123456789abcdef";
        std::string out;
        out.reserve(64);
        for (std::uint32_t word : m_state)
        {
            for (int shift = 28; shift >= 0; shift -= 4)
                out.push_back(kHex[(word >> shift) & 0xFU]);
        }
        return out;
    }

private:
    static std::uint32_t Rotr(std::uint32_t x, std::uint32_t n) noexcept
    {
        return (x >> n) | (x << (32U - n));
    }

    void CompressBlock(const std::uint8_t* block) noexcept
    {
        static constexpr std::array<std::uint32_t, 64> kRoundConstants = {
            0x428a2f98U, 0x71374491U, 0xb5c0fbcfU, 0xe9b5dba5U, 0x3956c25bU, 0x59f111f1U, 0x923f82a4U, 0xab1c5ed5U,
            0xd807aa98U, 0x12835b01U, 0x243185beU, 0x550c7dc3U, 0x72be5d74U, 0x80deb1feU, 0x9bdc06a7U, 0xc19bf174U,
            0xe49b69c1U, 0xefbe4786U, 0x0fc19dc6U, 0x240ca1ccU, 0x2de92c6fU, 0x4a7484aaU, 0x5cb0a9dcU, 0x76f988daU,
            0x983e5152U, 0xa831c66dU, 0xb00327c8U, 0xbf597fc7U, 0xc6e00bf3U, 0xd5a79147U, 0x06ca6351U, 0x14292967U,
            0x27b70a85U, 0x2e1b2138U, 0x4d2c6dfcU, 0x53380d13U, 0x650a7354U, 0x766a0abbU, 0x81c2c92eU, 0x92722c85U,
            0xa2bfe8a1U, 0xa81a664bU, 0xc24b8b70U, 0xc76c51a3U, 0xd192e819U, 0xd6990624U, 0xf40e3585U, 0x106aa070U,
            0x19a4c116U, 0x1e376c08U, 0x2748774cU, 0x34b0bcb5U, 0x391c0cb3U, 0x4ed8aa4aU, 0x5b9cca4fU, 0x682e6ff3U,
            0x748f82eeU, 0x78a5636fU, 0x84c87814U, 0x8cc70208U, 0x90befffaU, 0xa4506cebU, 0xbef9a3f7U, 0xc67178f2U
        };

        std::array<std::uint32_t, 64> w{};
        for (std::size_t i = 0; i < 16; ++i)
        {
            const std::size_t j = i * 4;
            w[i] = (static_cast<std::uint32_t>(block[j]) << 24U)
                 | (static_cast<std::uint32_t>(block[j + 1]) << 16U)
                 | (static_cast<std::uint32_t>(block[j + 2]) << 8U)
                 | static_cast<std::uint32_t>(block[j + 3]);
        }
        for (std::size_t i = 16; i < 64; ++i)
        {
            const std::uint32_t s0 = Rotr(w[i - 15], 7U) ^ Rotr(w[i - 15], 18U) ^ (w[i - 15] >> 3U);
            const std::uint32_t s1 = Rotr(w[i - 2], 17U) ^ Rotr(w[i - 2], 19U) ^ (w[i - 2] >> 10U);
            w[i] = w[i - 16] + s0 + w[i - 7] + s1;
        }

        std::uint32_t a = m_state[0], b = m_state[1], c = m_state[2], d = m_state[3];
        std::uint32_t e = m_state[4], f = m_state[5], g = m_state[6], h = m_state[7];
        for (std::size_t i = 0; i < 64; ++i)
        {
            const std::uint32_t S1 = Rotr(e, 6U) ^ Rotr(e, 11U) ^ Rotr(e, 25U);
            const std::uint32_t ch = (e & f) ^ ((~e) & g);
            const std::uint32_t temp1 = h + S1 + ch + kRoundConstants[i] + w[i];
            const std::uint32_t S0 = Rotr(a, 2U) ^ Rotr(a, 13U) ^ Rotr(a, 22U);
            const std::uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
            const std::uint32_t temp2 = S0 + maj;

            h = g; g = f; f = e;
            e = d + temp1;
            d = c; c = b; b = a;
            a = temp1 + temp2;
        }
        m_state[0] += a; m_state[1] += b; m_state[2] += c; m_state[3] += d;
        m_state[4] += e; m_state[5] += f; m_state[6] += g; m_state[7] += h;
    }

    std::array<std::uint32_t, 8> m_state = {
        0x6a09e667U, 0xbb67ae85U, 0x3c6ef372U, 0xa54ff53aU,
        0x510e527fU, 0x9b05688cU, 0x1f83d9abU, 0x5be0cd19U
    };
    std::array<std::uint8_t, 64> m_buffer{};
    std::size_t                  m_bufferLen  = 0;
    std::uint64_t                m_totalBytes = 0;
};

std::optional<std::string> ComputeFileSha256Hex(const std::filesystem::path& filePath)
{
    std::ifstream in(filePath, std::ios::binary);
    if (!in)
        return std::nullopt;

    StreamingSha256 hasher;
    std::array<char, 64 * 1024> buf{};
    while (in)
    {
        in.read(buf.data(), static_cast<std::streamsize>(buf.size()));
        const std::streamsize got = in.gcount();
        if (got > 0)
        {
            hasher.Update(
                reinterpret_cast<const std::uint8_t*>(buf.data()),
                static_cast<std::size_t>(got));
        }
    }
    if (in.bad())
        return std::nullopt;
    return hasher.FinalizeHex();
}

struct PartSidecarMeta
{
    std::string   url;
    std::string   etag;
    std::uint64_t downloadedBytes = 0;
    std::uint64_t totalBytes      = 0;
    std::string   expectedSha256;
};

bool LoadPartSidecarMeta(const std::filesystem::path& metaPath, PartSidecarMeta& outMeta)
{
    std::ifstream in(metaPath, std::ios::binary);
    if (!in)
        return false;
    std::string raw((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    if (raw.empty())
        return false;
    try
    {
        const auto j = nlohmann::json::parse(raw);
        if (!j.is_object())
            return false;
        outMeta.url             = j.value("url", std::string{});
        outMeta.etag            = j.value("etag", std::string{});
        outMeta.downloadedBytes = j.value("downloaded_bytes", std::uint64_t{ 0 });
        outMeta.totalBytes      = j.value("total_bytes", std::uint64_t{ 0 });
        outMeta.expectedSha256  = j.value("expected_sha256", std::string{});
        return !outMeta.url.empty();
    }
    catch (...)
    {
        return false;
    }
}

bool SavePartSidecarMeta(const std::filesystem::path& metaPath, const PartSidecarMeta& meta)
{
    const nlohmann::json j = {
        { "url", meta.url },
        { "etag", meta.etag },
        { "downloaded_bytes", meta.downloadedBytes },
        { "total_bytes", meta.totalBytes },
        { "expected_sha256", meta.expectedSha256 }
    };
    return sakura::utils::AtomicWrite(metaPath, j.dump(2));
}

void RemoveSidecars(const std::filesystem::path& partPath, const std::filesystem::path& metaPath) noexcept
{
    std::error_code ec;
    std::filesystem::remove(partPath, ec);
    std::filesystem::remove(metaPath, ec);
}

bool AtomicReplaceFile(const std::filesystem::path& srcPath, const std::filesystem::path& dstPath) noexcept
{
    std::error_code ec;
    if (dstPath.has_parent_path())
    {
        std::filesystem::create_directories(dstPath.parent_path(), ec);
        if (ec)
            return false;
    }
#ifdef _WIN32
    return MoveFileExW(srcPath.c_str(), dstPath.c_str(),
                       MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
#else
    std::filesystem::rename(srcPath, dstPath, ec);
    return !ec;
#endif
}

std::filesystem::path Utf8ToPath(std::string_view utf8)
{
    const std::u8string u8(reinterpret_cast<const char8_t*>(utf8.data()), utf8.size());
    return std::filesystem::path(u8);
}

std::string PathFilenameUtf8(const std::filesystem::path& p)
{
    const auto u8 = p.filename().u8string();
    return std::string(reinterpret_cast<const char*>(u8.data()), u8.size());
}

std::string SanitizeCacheFileName(std::string_view key, std::string_view extension)
{
    std::string prefix;
    prefix.reserve(48);
    for (char ch : key)
    {
        if (prefix.size() >= 48)
            break;
        const auto uc = static_cast<unsigned char>(ch);
        if (std::isalnum(uc) || ch == '-' || ch == '_')
            prefix.push_back(ch);
        else if (!prefix.empty() && prefix.back() != '_')
            prefix.push_back('_');
    }
    while (!prefix.empty() && (prefix.front() == '_' || prefix.front() == '-'))
        prefix.erase(prefix.begin());
    while (!prefix.empty() && prefix.back() == '_')
        prefix.pop_back();
    if (prefix.empty())
        prefix = "entry";

    const std::string keyHash = sakura::utils::ComputeSha256Hex(key).substr(0, 16);

    std::string cleanExt;
    cleanExt.reserve(16);
    while (!extension.empty() && extension.front() == '.')
        extension.remove_prefix(1);
    for (char ch : extension)
    {
        if (cleanExt.size() >= 16)
            break;
        const auto uc = static_cast<unsigned char>(ch);
        if (std::isalnum(uc))
            cleanExt.push_back(static_cast<char>(std::tolower(uc)));
    }
    if (cleanExt.empty())
        cleanExt = "bin";

    return prefix + "_" + keyHash + "." + cleanExt;
}
} // namespace

ResumableDownloadResult DownloadFileResumable(
    IHttpTransport& transport,
    const ResumableDownloadOptions& options)
{
    ResumableDownloadResult result;
    if (options.url.empty())
    {
        result.error = "Download URL is empty";
        return result;
    }
    if (options.destPath.empty())
    {
        result.error = "Destination path is empty";
        return result;
    }
    if (options.cancelToken && options.cancelToken->IsCancelled())
    {
        result.cancelled = true;
        result.error     = "Download cancelled";
        return result;
    }

    std::error_code dirEc;
    if (options.destPath.has_parent_path())
    {
        std::filesystem::create_directories(options.destPath.parent_path(), dirEc);
        if (dirEc)
        {
            result.error = "Failed to create destination directory: " + dirEc.message();
            return result;
        }
    }

    std::filesystem::path partPath = options.destPath;
    partPath += ".part";
    std::filesystem::path metaPath = options.destPath;
    metaPath += ".part.meta";

    const std::string normalizedOptSha = ToLowerAscii(TrimAsciiView(options.expectedSha256));
    const int maxRetries = std::max(0, options.maxAutoRetries);
    int  networkAttempt      = 0;
    bool retried416          = false;
    bool retriedETagMismatch = false;

    for (;;)
    {
        if (options.cancelToken && options.cancelToken->IsCancelled())
        {
            result.cancelled = true;
            result.error     = "Download cancelled";
            return result;
        }

        std::uint64_t resumeOffset    = 0;
        std::uint64_t knownTotalBytes = 0;
        std::string   metaEtag;

        {
            std::error_code ec;
            const bool partExists = std::filesystem::is_regular_file(partPath, ec);
            PartSidecarMeta loadedMeta;
            const bool metaOk = partExists && LoadPartSidecarMeta(metaPath, loadedMeta);
            bool matches = metaOk && (loadedMeta.url == options.url);
            if (matches && !normalizedOptSha.empty() && !loadedMeta.expectedSha256.empty())
            {
                matches = (ToLowerAscii(TrimAsciiView(loadedMeta.expectedSha256)) == normalizedOptSha);
            }

            if (matches)
            {
                const auto actualDiskSize = static_cast<std::uint64_t>(std::filesystem::file_size(partPath, ec));
                if (!ec)
                {
                    resumeOffset = std::min<std::uint64_t>(actualDiskSize, loadedMeta.downloadedBytes);
                    if (actualDiskSize > resumeOffset)
                    {
                        std::filesystem::resize_file(partPath, static_cast<std::uintmax_t>(resumeOffset), ec);
                        if (ec)
                        {
                            RemoveSidecars(partPath, metaPath);
                            resumeOffset = 0;
                        }
                    }
                    if (resumeOffset > 0 || !loadedMeta.etag.empty())
                    {
                        metaEtag        = loadedMeta.etag;
                        knownTotalBytes = loadedMeta.totalBytes;
                        if (loadedMeta.downloadedBytes != resumeOffset)
                        {
                            loadedMeta.downloadedBytes = resumeOffset;
                            if (!normalizedOptSha.empty())
                                loadedMeta.expectedSha256 = normalizedOptSha;
                            SavePartSidecarMeta(metaPath, loadedMeta);
                        }
                    }
                }
                else
                {
                    RemoveSidecars(partPath, metaPath);
                }
            }
            else
            {
                RemoveSidecars(partPath, metaPath);
            }
        }

        HttpRequest req;
        req.method      = "GET";
        req.url         = options.url;
        req.timeoutMs   = options.timeoutMs;
        req.cancelToken = options.cancelToken;
        for (const auto& [hk, hv] : options.extraHeaders)
        {
            const std::string lowerK = ToLowerAscii(hk);
            if (lowerK == "range" || lowerK == "if-range")
                continue;
            req.headers.emplace_back(hk, hv);
        }
        if (resumeOffset > 0)
        {
            req.headers.emplace_back("Range", "bytes=" + std::to_string(resumeOffset) + "-");
            if (!metaEtag.empty())
                req.headers.emplace_back("If-Range", metaEtag);
        }

        std::fstream  partStream;
        std::uint64_t currentOffset       = resumeOffset;
        std::uint64_t totalBytes          = knownTotalBytes;
        std::uint64_t lastSavedMetaOffset = resumeOffset;
        std::string   activeEtag          = metaEtag;
        std::string   responseSha256Hdr;
        int           lastHttpStatus      = 0;
        bool          headersInvoked      = false;
        bool          chunksInvoked       = false;
        bool          headersAccepted     = false;
        bool          abortedFor416       = false;
        bool          abortedForETag      = false;
        bool          abortedForRange     = false;
        bool          abortedForHttpError = false;
        bool          diskWriteFailed     = false;

        auto persistMetaNow = [&]() {
            PartSidecarMeta meta;
            meta.url             = options.url;
            meta.etag            = activeEtag;
            meta.downloadedBytes = currentOffset;
            meta.totalBytes      = totalBytes;
            meta.expectedSha256  = normalizedOptSha;
            SavePartSidecarMeta(metaPath, meta);
            lastSavedMetaOffset = currentOffset;
        };

        auto handleHeaders = [&](int statusCode,
                                 const std::vector<std::pair<std::string, std::string>>& hdrs) -> bool {
            headersInvoked    = true;
            lastHttpStatus    = statusCode;
            const std::string respEtag = FindHeaderCaseInsensitive(hdrs, "ETag");
            responseSha256Hdr = FindHeaderCaseInsensitive(hdrs, "X-Sakura-Sha256");

            std::uint64_t contentLength = 0;
            const bool hasContentLength = ParseUint64Strict(
                FindHeaderCaseInsensitive(hdrs, "Content-Length"), contentLength);

            if (statusCode == 416)
            {
                abortedFor416 = true;
                return false;
            }
            if (statusCode < 200 || statusCode >= 300)
            {
                abortedForHttpError = true;
                return false;
            }

            if (statusCode == 206 && resumeOffset > 0)
            {
                if (!metaEtag.empty() && !respEtag.empty() && !StrongETagsEqual(metaEtag, respEtag))
                {
                    abortedForETag = true;
                    return false;
                }
                const auto parsedRange = ParseContentRangeHeader(FindHeaderCaseInsensitive(hdrs, "Content-Range"));
                if (!parsedRange || parsedRange->start != resumeOffset)
                {
                    abortedForRange = true;
                    return false;
                }
                if (parsedRange->hasTotal)
                    totalBytes = parsedRange->total;
                else if (hasContentLength)
                    totalBytes = resumeOffset + contentLength;

                if (!respEtag.empty())
                    activeEtag = respEtag;

                partStream.open(partPath, std::ios::binary | std::ios::in | std::ios::out);
                if (!partStream.is_open())
                    partStream.open(partPath, std::ios::binary | std::ios::out | std::ios::app);
                if (!partStream.is_open())
                {
                    diskWriteFailed = true;
                    return false;
                }
                partStream.seekp(static_cast<std::streamoff>(resumeOffset), std::ios::beg);
                if (!partStream.good())
                {
                    diskWriteFailed = true;
                    return false;
                }

                currentOffset          = resumeOffset;
                result.resumedFromPart = true;
                headersAccepted        = true;
                persistMetaNow();
                return true;
            }

            // statusCode == 200 (or 206 with resumeOffset == 0)
            if (resumeOffset > 0 && statusCode == 200)
            {
                result.restartedOnETagMismatch = true;
                result.resumedFromPart         = false;
            }

            currentOffset = 0;
            activeEtag    = respEtag;
            if (statusCode == 206)
            {
                const auto parsedRange = ParseContentRangeHeader(FindHeaderCaseInsensitive(hdrs, "Content-Range"));
                if (parsedRange && parsedRange->hasTotal)
                    totalBytes = parsedRange->total;
                else
                    totalBytes = hasContentLength ? contentLength : 0;
            }
            else
            {
                totalBytes = hasContentLength ? contentLength : 0;
            }

            partStream.open(partPath, std::ios::binary | std::ios::out | std::ios::trunc);
            if (!partStream.is_open())
            {
                diskWriteFailed = true;
                return false;
            }
            headersAccepted = true;
            persistMetaNow();
            return true;
        };

        auto handleChunk = [&](const std::uint8_t* data, std::size_t size) -> bool {
            chunksInvoked = true;
            if (size == 0)
                return true;
            if (!partStream.is_open())
            {
                diskWriteFailed = true;
                return false;
            }
            partStream.write(reinterpret_cast<const char*>(data), static_cast<std::streamsize>(size));
            if (!partStream.good())
            {
                diskWriteFailed = true;
                return false;
            }
            currentOffset += static_cast<std::uint64_t>(size);
            if (currentOffset - lastSavedMetaOffset >= 256ULL * 1024ULL)
            {
                partStream.flush();
                persistMetaNow();
            }
            if (options.onProgress)
            {
                const std::uint64_t reportedTotal = (totalBytes > 0)
                    ? std::max(totalBytes, currentOffset)
                    : 0;
                options.onProgress(currentOffset, reportedTotal);
            }
            if (options.cancelToken && options.cancelToken->IsCancelled())
                return false;
            return true;
        };

        req.onHeaders = handleHeaders;
        req.onChunk   = handleChunk;

        HttpResponse resp = transport.Send(req);

        // Fallback for custom IHttpTransport implementations that populate resp.body directly
        if (!headersInvoked && !resp.cancelled && !resp.IsNetworkError())
        {
            if (handleHeaders(resp.statusCode, resp.headers) && !chunksInvoked)
            {
                constexpr std::size_t kFallbackSlice = 16U * 1024U;
                std::size_t off = 0;
                while (off < resp.body.size())
                {
                    const std::size_t n = std::min(kFallbackSlice, resp.body.size() - off);
                    if (!handleChunk(reinterpret_cast<const std::uint8_t*>(resp.body.data() + off), n))
                        break;
                    off += n;
                }
            }
        }

        if (partStream.is_open())
        {
            partStream.flush();
            if (!partStream.good())
                diskWriteFailed = true;
            partStream.close();
        }

        if (lastHttpStatus == 0 && resp.statusCode != 0)
            lastHttpStatus = resp.statusCode;

        if (diskWriteFailed)
        {
            result.httpStatus = lastHttpStatus;
            result.error      = "Failed to write partial download file";
            return result;
        }

        if (abortedFor416)
        {
            RemoveSidecars(partPath, metaPath);
            result.resumedFromPart = false;
            if (!retried416)
            {
                retried416 = true;
                continue;
            }
            result.httpStatus = 416;
            result.error      = "HTTP 416 Range Not Satisfiable";
            return result;
        }

        if (abortedForETag || abortedForRange)
        {
            RemoveSidecars(partPath, metaPath);
            if (abortedForETag)
                result.restartedOnETagMismatch = true;
            result.resumedFromPart = false;
            if (!retriedETagMismatch)
            {
                retriedETagMismatch = true;
                continue;
            }
            result.httpStatus = lastHttpStatus;
            result.error      = abortedForETag
                ? "ETag mismatch persisted after restart"
                : "Invalid Content-Range header on 206 response";
            return result;
        }

        if (abortedForHttpError)
        {
            result.httpStatus = lastHttpStatus;
            result.error      = !resp.error.empty()
                ? resp.error
                : ("HTTP " + std::to_string(lastHttpStatus));
            return result;
        }

        const bool userCancelled = (options.cancelToken && options.cancelToken->IsCancelled()) || resp.cancelled;
        if (userCancelled)
        {
            if (headersAccepted)
                persistMetaNow();
            result.cancelled  = true;
            result.httpStatus = lastHttpStatus;
            result.totalBytes = totalBytes;
            result.etag       = activeEtag;
            result.error      = "Download cancelled";
            return result;
        }

        const bool incompleteStream = (totalBytes > 0 && currentOffset < totalBytes);
        if (resp.IsNetworkError() || !headersAccepted || incompleteStream)
        {
            if (headersAccepted)
                persistMetaNow();

            if (networkAttempt < maxRetries)
            {
                ++networkAttempt;
                std::this_thread::sleep_for(std::chrono::milliseconds(50 * networkAttempt));
                continue;
            }

            result.httpStatus = lastHttpStatus;
            result.totalBytes = totalBytes;
            result.etag       = activeEtag;
            result.error      = !resp.error.empty()
                ? resp.error
                : "Download stream ended prematurely";
            return result;
        }

        // Stream completed cleanly (statusCode == 200 or 206)
        if (options.onProgress && currentOffset == 0)
            options.onProgress(0, totalBytes);

        const auto computedShaOpt = ComputeFileSha256Hex(partPath);
        if (!computedShaOpt)
        {
            result.httpStatus = lastHttpStatus;
            result.error      = "Failed to read downloaded file for SHA-256 verification";
            return result;
        }

        result.computedSha256 = *computedShaOpt;
        std::string expectedSha = normalizedOptSha;
        if (expectedSha.empty() && !responseSha256Hdr.empty())
            expectedSha = ToLowerAscii(TrimAsciiView(responseSha256Hdr));

        if (!expectedSha.empty() && result.computedSha256 != expectedSha)
        {
            RemoveSidecars(partPath, metaPath);
            result.ok         = false;
            result.httpStatus = lastHttpStatus;
            result.totalBytes = (totalBytes > 0) ? totalBytes : currentOffset;
            result.etag       = activeEtag;
            result.error      = "SHA-256 mismatch";
            return result;
        }

        if (!AtomicReplaceFile(partPath, options.destPath))
        {
            result.ok         = false;
            result.httpStatus = lastHttpStatus;
            result.error      = "Failed to finalize destination file";
            return result;
        }

        std::error_code rmMetaEc;
        std::filesystem::remove(metaPath, rmMetaEc);

        result.ok         = true;
        result.httpStatus = lastHttpStatus;
        result.totalBytes = (totalBytes > 0) ? totalBytes : currentOffset;
        result.etag       = activeEtag;
        return result;
    }
}

DiskLruCache::DiskLruCache(DiskLruCacheConfig config)
    : m_config(std::move(config))
{
    std::lock_guard lock(m_mutex);
    if (!m_config.cacheDir.empty())
    {
        std::error_code ec;
        std::filesystem::create_directories(m_config.cacheDir, ec);
    }
    EnsureLoadedUnlocked();
    PruneUnlocked();
}

void DiskLruCache::EnsureLoadedUnlocked() const
{
    if (m_loaded)
        return;
    m_loaded = true;
    m_entries.clear();
    m_nextSeq = 0;

    if (m_config.cacheDir.empty())
        return;

    const std::filesystem::path indexPath = m_config.cacheDir / "lru_index.json";
    std::ifstream in(indexPath, std::ios::binary);
    if (!in)
        return;

    std::string raw((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    if (raw.empty())
        return;

    try
    {
        const auto j = nlohmann::json::parse(raw);
        if (!j.is_object())
            return;
        m_nextSeq = j.value("next_seq", std::uint64_t{ 0 });
        if (j.contains("entries") && j["entries"].is_array())
        {
            for (const auto& item : j["entries"])
            {
                if (!item.is_object())
                    continue;
                const std::string key      = item.value("key", std::string{});
                const std::string fileName = item.value("file_name", std::string{});
                if (key.empty() || fileName.empty())
                    continue;

                const std::filesystem::path filePath = m_config.cacheDir / Utf8ToPath(fileName);
                std::error_code ec;
                if (!std::filesystem::is_regular_file(filePath, ec))
                    continue;
                const auto diskSize = static_cast<std::uint64_t>(std::filesystem::file_size(filePath, ec));
                if (ec)
                    continue;

                DiskLruEntryInfo info;
                info.key         = key;
                info.filePath    = filePath;
                info.etag        = item.value("etag", std::string{});
                info.mimeType    = item.value("mime_type", std::string{});
                info.sizeBytes   = diskSize;
                info.lastUsedSeq = item.value("last_used_seq", std::uint64_t{ 0 });
                if (info.lastUsedSeq > m_nextSeq)
                    m_nextSeq = info.lastUsedSeq;
                m_entries.push_back(std::move(info));
            }
        }
    }
    catch (...)
    {
        m_entries.clear();
        m_nextSeq = 0;
    }
}

void DiskLruCache::SaveIndexUnlocked() const
{
    if (m_config.cacheDir.empty())
        return;

    nlohmann::json arr = nlohmann::json::array();
    for (const auto& entry : m_entries)
    {
        arr.push_back({
            { "key", entry.key },
            { "file_name", PathFilenameUtf8(entry.filePath) },
            { "etag", entry.etag },
            { "mime_type", entry.mimeType },
            { "size_bytes", entry.sizeBytes },
            { "last_used_seq", entry.lastUsedSeq }
        });
    }

    const nlohmann::json root = {
        { "next_seq", m_nextSeq },
        { "entries", std::move(arr) }
    };
    sakura::utils::AtomicWrite(m_config.cacheDir / "lru_index.json", root.dump(2));
}

std::uint64_t DiskLruCache::ComputeTotalBytesUnlocked() const noexcept
{
    std::uint64_t total = 0;
    for (const auto& entry : m_entries)
        total += entry.sizeBytes;
    return total;
}

void DiskLruCache::PruneUnlocked()
{
    bool changed = false;
    for (auto it = m_entries.begin(); it != m_entries.end(); )
    {
        std::error_code ec;
        if (!std::filesystem::is_regular_file(it->filePath, ec))
        {
            it      = m_entries.erase(it);
            changed = true;
        }
        else
        {
            ++it;
        }
    }

    while (!m_entries.empty() &&
           (m_entries.size() > m_config.maxEntries || ComputeTotalBytesUnlocked() > m_config.maxTotalBytes))
    {
        auto oldestIt = std::min_element(
            m_entries.begin(),
            m_entries.end(),
            [](const DiskLruEntryInfo& a, const DiskLruEntryInfo& b) {
                return a.lastUsedSeq < b.lastUsedSeq;
            });
        std::error_code ec;
        std::filesystem::remove(oldestIt->filePath, ec);
        m_entries.erase(oldestIt);
        changed = true;
    }

    if (changed)
        SaveIndexUnlocked();
}

std::optional<DiskLruEntryInfo> DiskLruCache::LookupAndTouch(std::string_view key)
{
    std::lock_guard lock(m_mutex);
    EnsureLoadedUnlocked();

    auto it = std::find_if(
        m_entries.begin(),
        m_entries.end(),
        [key](const DiskLruEntryInfo& e) { return e.key == key; });
    if (it == m_entries.end())
        return std::nullopt;

    std::error_code ec;
    if (!std::filesystem::is_regular_file(it->filePath, ec))
    {
        m_entries.erase(it);
        SaveIndexUnlocked();
        return std::nullopt;
    }

    const auto diskSize = static_cast<std::uint64_t>(std::filesystem::file_size(it->filePath, ec));
    if (!ec)
        it->sizeBytes = diskSize;
    it->lastUsedSeq = ++m_nextSeq;
    const DiskLruEntryInfo result = *it;
    SaveIndexUnlocked();
    return result;
}

std::optional<DiskLruEntryInfo> DiskLruCache::PutBytes(
    std::string_view key,
    std::string_view extension,
    const void* data,
    std::size_t size,
    std::string_view etag,
    std::string_view mimeType)
{
    if (key.empty() || (size > 0 && data == nullptr))
        return std::nullopt;

    std::lock_guard lock(m_mutex);
    EnsureLoadedUnlocked();
    if (m_config.cacheDir.empty() || m_config.maxEntries == 0 || static_cast<std::uint64_t>(size) > m_config.maxTotalBytes)
        return std::nullopt;

    std::error_code ec;
    std::filesystem::create_directories(m_config.cacheDir, ec);
    if (ec)
        return std::nullopt;

    const std::string fileName = SanitizeCacheFileName(key, extension);
    const std::filesystem::path filePath = m_config.cacheDir / Utf8ToPath(fileName);
    const std::string_view bytesView(
        size > 0 ? static_cast<const char*>(data) : "",
        size);
    if (!sakura::utils::AtomicWrite(filePath, bytesView))
        return std::nullopt;

    auto existingIt = std::find_if(
        m_entries.begin(),
        m_entries.end(),
        [key](const DiskLruEntryInfo& e) { return e.key == key; });

    DiskLruEntryInfo updated;
    updated.key         = std::string(key);
    updated.filePath    = filePath;
    updated.etag        = std::string(etag);
    updated.mimeType    = std::string(mimeType);
    updated.sizeBytes   = static_cast<std::uint64_t>(size);
    updated.lastUsedSeq = ++m_nextSeq;

    if (existingIt != m_entries.end())
    {
        if (existingIt->filePath != filePath)
        {
            std::error_code rmEc;
            std::filesystem::remove(existingIt->filePath, rmEc);
        }
        *existingIt = updated;
    }
    else
    {
        m_entries.push_back(updated);
    }

    PruneUnlocked();
    SaveIndexUnlocked();
    return updated;
}

void DiskLruCache::Prune()
{
    std::lock_guard lock(m_mutex);
    EnsureLoadedUnlocked();
    PruneUnlocked();
}

std::size_t DiskLruCache::EntryCount() const
{
    std::lock_guard lock(m_mutex);
    EnsureLoadedUnlocked();
    return m_entries.size();
}

std::uint64_t DiskLruCache::TotalBytes() const
{
    std::lock_guard lock(m_mutex);
    EnsureLoadedUnlocked();
    return ComputeTotalBytesUnlocked();
}

} // namespace sakura::net
