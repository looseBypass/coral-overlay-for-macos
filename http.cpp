#include "http.h"
#include <memory>
#include <mutex>
#include "logger.h"

#ifdef _WIN32
#include <windows.h>
#include <winhttp.h>
#include <bcrypt.h>

#pragma comment(lib, "winhttp.lib")
#pragma comment(lib, "bcrypt.lib")

namespace Http {
    namespace {
        struct Handle {
            HINTERNET h = nullptr;
            explicit Handle(HINTERNET handle) : h(handle) {}
            ~Handle() { if (h) WinHttpCloseHandle(h); }
            Handle(const Handle&) = delete;
            Handle& operator=(const Handle&) = delete;
            explicit operator bool() const { return h != nullptr; }
        };

        std::wstring Wide(const std::string& s) {
            if (s.empty()) return {};
            std::wstring out(s.size(), L'\0');
            const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), static_cast<int>(out.size()));
            out.resize(n > 0 ? n : 0);
            return out;
        }

        void EnsureSystemRoot() {
            wchar_t root[MAX_PATH];
            if (GetEnvironmentVariableW(L"SystemRoot", root, MAX_PATH) > 0) return;
            const UINT len = GetSystemWindowsDirectoryW(root, MAX_PATH);
            if (len > 0 && len < MAX_PATH) SetEnvironmentVariableW(L"SystemRoot", root);
        }

        std::string LastErrorText(const char* step) {
            return std::string(step) + " fallito (errore " + std::to_string(GetLastError()) + ")";
        }
    }

    bool Request(const std::string& url, Response& out, size_t maxBytes, const char* header) {
        out = {};
        EnsureSystemRoot();
        const std::wstring wide = Wide(url);
        URL_COMPONENTS parts{};
        parts.dwStructSize = sizeof(parts);
        wchar_t host[256] = {}, path[2048] = {};
        parts.lpszHostName = host;
        parts.dwHostNameLength = static_cast<DWORD>(std::size(host));
        parts.lpszUrlPath = path;
        parts.dwUrlPathLength = static_cast<DWORD>(std::size(path));
        if (!WinHttpCrackUrl(wide.c_str(), 0, 0, &parts) || parts.nScheme != INTERNET_SCHEME_HTTPS) {
            out.error = "URL HTTPS non valido";
            return false;
        }

        Handle session(WinHttpOpen(L"CoralOverlay/1.0", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
            WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0));
        if (!session) {
            session.h = WinHttpOpen(L"CoralOverlay/1.0", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
        }
        if (!session) { out.error = LastErrorText("WinHttpOpen"); return false; }
        WinHttpSetTimeouts(session.h, 10000, 10000, 15000, 30000);

        Handle connection(WinHttpConnect(session.h, host, parts.nPort, 0));
        if (!connection) { out.error = LastErrorText("WinHttpConnect"); return false; }

        Handle request(WinHttpOpenRequest(connection.h, L"GET", path, nullptr, WINHTTP_NO_REFERER,
            WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE));
        if (!request) { out.error = LastErrorText("WinHttpOpenRequest"); return false; }

        const std::wstring wideHeader = header ? Wide(std::string(header) + "\r\n") : std::wstring();
        const LPCWSTR hdrPtr = wideHeader.empty() ? WINHTTP_NO_ADDITIONAL_HEADERS : wideHeader.c_str();
        const DWORD hdrLen = wideHeader.empty() ? 0 : static_cast<DWORD>(-1L);

        if (!WinHttpSendRequest(request.h, hdrPtr, hdrLen, WINHTTP_NO_REQUEST_DATA, 0, 0, 0)) {
            out.error = LastErrorText("WinHttpSendRequest");
            return false;
        }
        if (!WinHttpReceiveResponse(request.h, nullptr)) {
            out.error = LastErrorText("WinHttpReceiveResponse");
            return false;
        }

        DWORD status = 0, size = sizeof(status);
        if (!WinHttpQueryHeaders(request.h, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                WINHTTP_HEADER_NAME_BY_INDEX, &status, &size, WINHTTP_NO_HEADER_INDEX)) {
            out.error = LastErrorText("WinHttpQueryHeaders");
            return false;
        }
        out.status = static_cast<int>(status);

        std::unique_ptr<char[]> chunk(new char[64 * 1024]);
        for (;;) {
            DWORD read = 0;
            if (!WinHttpReadData(request.h, chunk.get(), 64 * 1024, &read)) {
                out.error = LastErrorText("WinHttpReadData");
                return false;
            }
            if (read == 0) return true;
            if (out.body.size() + read > maxBytes) {
                out.error = "risposta troppo grande";
                return false;
            }
            out.body.append(chunk.get(), read);
        }
    }

    bool Get(const std::string& url, std::string& body, size_t maxBytes) {
        body.clear();
        Response resp;
        if (!Request(url, resp, maxBytes) || resp.status != 200) return false;
        body = std::move(resp.body);
        return true;
    }

    std::string Sha1Hex(const std::string& data) {
        unsigned char digest[20] = {};
        if (BCryptHash(BCRYPT_SHA1_ALG_HANDLE, nullptr, 0, reinterpret_cast<PUCHAR>(const_cast<char*>(data.data())),
                static_cast<ULONG>(data.size()), digest, sizeof(digest)) != 0) return {};
        static const char hex[] = "0123456789abcdef";
        std::string out;
        for (unsigned char b : digest) { out += hex[b >> 4]; out += hex[b & 15]; }
        return out;
    }
}
#else
#include <curl/curl.h>
#include <CommonCrypto/CommonDigest.h>

namespace Http {
    namespace {
        struct WriteContext {
            std::string* body = nullptr;
            size_t maxBytes = 0;
            bool tooLarge = false;
        };

        size_t OnWrite(char* ptr, size_t size, size_t nmemb, void* userdata) {
            auto* ctx = static_cast<WriteContext*>(userdata);
            const size_t bytes = size * nmemb;
            if (ctx->body->size() + bytes > ctx->maxBytes) {
                ctx->tooLarge = true;
                return 0;
            }
            ctx->body->append(ptr, bytes);
            return bytes;
        }

        void EnsureCurlInit() {
            static std::once_flag once;
            std::call_once(once, [] { curl_global_init(CURL_GLOBAL_DEFAULT); });
        }
    }

    bool Request(const std::string& url, Response& out, size_t maxBytes, const char* header) {
        out = {};
        if (url.rfind("https://", 0) != 0) {
            out.error = "URL HTTPS non valido";
            return false;
        }
        EnsureCurlInit();

        CURL* curl = curl_easy_init();
        if (!curl) {
            out.error = "curl_easy_init fallito";
            return false;
        }

        WriteContext ctx{ &out.body, maxBytes, false };
        curl_slist* headers = nullptr;
        if (header && *header) headers = curl_slist_append(headers, header);

        curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
        curl_easy_setopt(curl, CURLOPT_USERAGENT, "CoralOverlay/1.0");
        curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
        curl_easy_setopt(curl, CURLOPT_MAXREDIRS, 5L);
        curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 10L);
        curl_easy_setopt(curl, CURLOPT_TIMEOUT, 30L);
        curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
#if defined(CURL_AT_LEAST_VERSION) && CURL_AT_LEAST_VERSION(7, 85, 0)
        curl_easy_setopt(curl, CURLOPT_PROTOCOLS_STR, "https");
        curl_easy_setopt(curl, CURLOPT_REDIR_PROTOCOLS_STR, "https");
#else
        curl_easy_setopt(curl, CURLOPT_PROTOCOLS, CURLPROTO_HTTPS);
        curl_easy_setopt(curl, CURLOPT_REDIR_PROTOCOLS, CURLPROTO_HTTPS);
#endif
        curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, &OnWrite);
        curl_easy_setopt(curl, CURLOPT_WRITEDATA, &ctx);
        if (headers) curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);

        const CURLcode res = curl_easy_perform(curl);
        long status = 0;
        if (res == CURLE_OK) curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status);

        if (headers) curl_slist_free_all(headers);
        curl_easy_cleanup(curl);

        if (ctx.tooLarge) {
            out.body.clear();
            out.error = "risposta troppo grande";
            return false;
        }
        if (res != CURLE_OK) {
            out.body.clear();
            out.error = std::string("curl: ") + curl_easy_strerror(res);
            return false;
        }
        out.status = static_cast<int>(status);
        return true;
    }

    bool Get(const std::string& url, std::string& body, size_t maxBytes) {
        body.clear();
        Response resp;
        if (!Request(url, resp, maxBytes) || resp.status != 200) return false;
        body = std::move(resp.body);
        return true;
    }

    std::string Sha1Hex(const std::string& data) {
        unsigned char digest[CC_SHA1_DIGEST_LENGTH] = {};
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
        CC_SHA1(data.data(), static_cast<CC_LONG>(data.size()), digest);
#pragma clang diagnostic pop
        static const char hex[] = "0123456789abcdef";
        std::string out;
        out.reserve(CC_SHA1_DIGEST_LENGTH * 2);
        for (unsigned char b : digest) { out += hex[b >> 4]; out += hex[b & 15]; }
        return out;
    }
}
#endif
