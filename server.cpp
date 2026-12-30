#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif

#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <objbase.h>
#include <shlobj.h>
#include <knownfolders.h>
#include <shellapi.h>
#include <bcrypt.h>

#include <atomic>
#include <cctype>
#include <cstdint>
#include <cstring>
#include <limits>
#include <memory>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "brand_config.hpp"
#include "httplib.h"
#include "logger.hpp"
#include "qrcodegen.hpp"
#include "resource.h"
#include "ui_theme.hpp"


#ifdef _MSC_VER
#pragma comment(lib, "ws2_32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "gdiplus.lib")
#pragma comment(lib, "dwmapi.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "bcrypt.lib")
#pragma comment(lib, "uuid.lib")
#endif

namespace {

// ==============================================================================
// APPLICATION CONSTANTS
// ==============================================================================
constexpr wchar_t kWindowClassName[] = L"DeskRelayHiddenWnd";
constexpr wchar_t kPairingWindowClassName[] = L"DeskRelayOnboardingWnd";
constexpr wchar_t kConfigFileName[] = L"config.json";

constexpr int kDefaultPort = 47832;
constexpr size_t kTokenByteLength = 32;
constexpr size_t kMaxPayloadBytes = 25u * 1024u * 1024u;
constexpr int kHttpTimeoutSeconds = 10;
constexpr int kClipboardMaxAttempts = 6;
constexpr DWORD kClipboardBackoffMs = 20;

constexpr UINT kTrayIconId = 1;
constexpr UINT WM_APP_TRAY = WM_APP + 1;
constexpr UINT WM_APP_LISTEN_FAILED = WM_APP + 2;
constexpr UINT WM_APP_STATS_UPDATED = WM_APP + 4;
constexpr UINT WM_APP_SHOW_WINDOW = WM_APP + 5;

constexpr UINT_PTR IDM_PAIR_SETTINGS = 1000;
constexpr UINT_PTR IDM_STATUS = 1001;
constexpr UINT_PTR IDM_COPY_PAIRING = 1002;
constexpr UINT_PTR IDM_TOGGLE_PAUSE = 1003;
constexpr UINT_PTR IDM_OPEN_CONFIG = 1004;
constexpr UINT_PTR IDM_QUIT = 1005;

// Dashboard view indices
constexpr int VIEW_PAIR = 0;
constexpr int VIEW_SHORTCUTS = 1;
constexpr int VIEW_SUPPORT = 2;
constexpr int VIEW_LICENSE = 3;

// Retained UI button IDs
constexpr int IDC_TAB_PAIR = 2011;
constexpr int IDC_TAB_SHORTCUTS = 2010;
constexpr int IDC_TAB_SUPPORT = 2012;
constexpr int IDC_TAB_LICENSE = 2013;

constexpr int IDC_BTN_COPY_PAIRING = 2001;
constexpr int IDC_BTN_REGEN_TOKEN = 2002;
constexpr int IDC_EDIT_LICENSE_KEY = 2003;
constexpr int IDC_BTN_ACTIVATE_LICENSE = 2004;
constexpr int IDC_BTN_OPEN_SETUP = 2103;
constexpr int IDC_BTN_NEXT_PAIR = 2104;
constexpr int IDC_BTN_COPY_PAIRING_EXT = 2303;
constexpr int IDC_BTN_OPEN_CONFIG = 2305;
constexpr int IDC_BTN_COPY_DIAG = 2306;
constexpr int IDC_BTN_DEACTIVATE_LICENSE = 2309;
constexpr int IDC_BTN_GET_PRO = 2310;
constexpr int IDC_BTN_TOGGLE_PAUSE = 2311;
constexpr int IDC_BTN_NEXT_EXT = 2312;
constexpr int IDC_BTN_DL_EXT = 2313;
constexpr int IDC_BTN_COPY_BRAVE_URL = 2314;
constexpr int IDC_BTN_OPEN_EXT_GUIDE = 2315;
constexpr int IDC_BTN_EXT_ACTIVATE_PRO = 2316;

constexpr UINT_PTR kToastTimerId = 3002;

// ==============================================================================
// STRING & ENCODING HELPERS
// ==============================================================================
std::wstring Utf8ToWide(const std::string& utf8) {
    if (utf8.empty()) {
        return {};
    }
    if (utf8.size() > static_cast<size_t>((std::numeric_limits<int>::max)())) {
        return {};
    }
    const int src_len = static_cast<int>(utf8.size());
    const int needed = MultiByteToWideChar(CP_UTF8, 0, utf8.data(), src_len, nullptr, 0);
    if (needed <= 0) {
        return {};
    }
    std::wstring wide(static_cast<size_t>(needed), L'\0');
    const int written = MultiByteToWideChar(CP_UTF8, 0, utf8.data(), src_len, &wide[0], needed);
    if (written <= 0) {
        return {};
    }
    wide.resize(static_cast<size_t>(written));
    return wide;
}

std::string WideToUtf8(const wchar_t* data, size_t len) {
    if (!data || len == 0) {
        return {};
    }
    if (len > static_cast<size_t>((std::numeric_limits<int>::max)())) {
        return {};
    }
    const int src_len = static_cast<int>(len);
    const int needed = WideCharToMultiByte(CP_UTF8, 0, data, src_len, nullptr, 0, nullptr, nullptr);
    if (needed <= 0) {
        return {};
    }
    std::string utf8(static_cast<size_t>(needed), '\0');
    const int written = WideCharToMultiByte(CP_UTF8, 0, data, src_len, &utf8[0], needed, nullptr, nullptr);
    if (written <= 0) {
        return {};
    }
    utf8.resize(static_cast<size_t>(written));
    return utf8;
}

std::string WideToUtf8(const std::wstring& wide) {
    return WideToUtf8(wide.data(), wide.size());
}

std::string AnsiToUtf8(const char* data, size_t len) {
    if (!data || len == 0) {
        return {};
    }
    if (len > static_cast<size_t>((std::numeric_limits<int>::max)())) {
        return {};
    }
    const int src_len = static_cast<int>(len);
    const int needed = MultiByteToWideChar(CP_ACP, 0, data, src_len, nullptr, 0);
    if (needed <= 0) {
        return {};
    }
    std::wstring wide(static_cast<size_t>(needed), L'\0');
    const int written = MultiByteToWideChar(CP_ACP, 0, data, src_len, &wide[0], needed);
    if (written <= 0) {
        return {};
    }
    wide.resize(static_cast<size_t>(written));
    return WideToUtf8(wide);
}

std::string BytesToLowerHex(const unsigned char* data, size_t len) {
    static constexpr char kHex[] = "0123456789abcdef";
    std::string out;
    out.reserve(len * 2);
    for (size_t i = 0; i < len; ++i) {
        out.push_back(kHex[(data[i] >> 4) & 0x0F]);
        out.push_back(kHex[data[i] & 0x0F]);
    }
    return out;
}

bool ConstantTimeEquals(const std::string& a, const std::string& b) {
    const size_t max_len = (a.size() > b.size()) ? a.size() : b.size();
    volatile size_t diff = a.size() ^ b.size();
    for (size_t i = 0; i < max_len; ++i) {
        const unsigned char ca = (i < a.size()) ? static_cast<unsigned char>(a[i]) : 0;
        const unsigned char cb = (i < b.size()) ? static_cast<unsigned char>(b[i]) : 0;
        diff = diff | static_cast<size_t>(ca ^ cb);
    }
    return diff == 0;
}

bool StartsWithCaseInsensitive(const std::string& value, const char* prefix) {
    const size_t prefix_len = std::strlen(prefix);
    if (value.size() < prefix_len) {
        return false;
    }
    for (size_t i = 0; i < prefix_len; ++i) {
        const unsigned char a = static_cast<unsigned char>(value[i]);
        const unsigned char b = static_cast<unsigned char>(prefix[i]);
        if (std::tolower(a) != std::tolower(b)) {
            return false;
        }
    }
    return true;
}

std::string GetSingleLabelHostnameUtf8() {
    DWORD size = 0;
    GetComputerNameExW(ComputerNameDnsHostname, nullptr, &size);
    if (size == 0) {
        return "localhost";
    }
    std::wstring buf(size, L'\0');
    if (!GetComputerNameExW(ComputerNameDnsHostname, &buf[0], &size) || size == 0) {
        return "localhost";
    }
    buf.resize(size);
    const std::string host = WideToUtf8(buf);
    return host.empty() ? "localhost" : host;
}

std::string GetActiveLanIpv4Utf8() {
    WSADATA wsa_data{};
    const bool wsa_ok = (WSAStartup(MAKEWORD(2, 2), &wsa_data) == 0);
    if (!wsa_ok) {
        return {};
    }

    std::string result;

    // Ask the Windows routing table which local IPv4 interface handles outbound LAN traffic.
    // A UDP connect() does not send any network packets.
    SOCKET sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (sock != INVALID_SOCKET) {
        sockaddr_in remote{};
        remote.sin_family = AF_INET;
        remote.sin_port = htons(53);
        if (inet_pton(AF_INET, "8.8.8.8", &remote.sin_addr) == 1 &&
            connect(sock, reinterpret_cast<const sockaddr*>(&remote), sizeof(remote)) == 0) {
            sockaddr_in local{};
            int local_len = sizeof(local);
            if (getsockname(sock, reinterpret_cast<sockaddr*>(&local), &local_len) == 0) {
                char ip_buf[INET_ADDRSTRLEN]{};
                if (inet_ntop(AF_INET, &local.sin_addr, ip_buf, sizeof(ip_buf)) != nullptr) {
                    const std::string candidate(ip_buf);
                    if (candidate != "0.0.0.0" && candidate != "127.0.0.1") {
                        result = candidate;
                    }
                }
            }
        }
        closesocket(sock);
    }

    // Offline LAN fallback: inspect local hostname IPv4 records and pick a non-loopback address.
    if (result.empty()) {
        const std::string host = GetSingleLabelHostnameUtf8();
        addrinfo hints{};
        hints.ai_family = AF_INET;
        addrinfo* addrs = nullptr;
        if (getaddrinfo(host.c_str(), nullptr, &hints, &addrs) == 0 && addrs) {
            for (addrinfo* cur = addrs; cur != nullptr; cur = cur->ai_next) {
                const auto* sin = reinterpret_cast<const sockaddr_in*>(cur->ai_addr);
                char ip_buf[INET_ADDRSTRLEN]{};
                if (inet_ntop(AF_INET, &sin->sin_addr, ip_buf, sizeof(ip_buf)) == nullptr) {
                    continue;
                }
                const std::string candidate(ip_buf);
                if (candidate.rfind("127.", 0) == 0 || candidate.rfind("169.254.", 0) == 0) {
                    continue;
                }
                if (result.empty() || candidate.rfind("192.168.1.", 0) == 0) {
                    result = candidate;
                }
            }
            freeaddrinfo(addrs);
        }
    }

    WSACleanup();
    return result;
}

std::string GenerateHexToken(size_t num_bytes, bool& ok) {
    ok = false;
    std::vector<unsigned char> buf(num_bytes);
    const NTSTATUS status = BCryptGenRandom(
        nullptr,
        buf.data(),
        static_cast<ULONG>(buf.size()),
        BCRYPT_USE_SYSTEM_PREFERRED_RNG);
    if (status < 0) {
        return {};
    }
    ok = true;
    return BytesToLowerHex(buf.data(), buf.size());
}

// ==============================================================================
// STRICT MINIMAL JSON PARSER & SERIALIZER (ZERO EXTERNAL DEPENDENCIES)
// ==============================================================================
std::string JsonEscape(const std::string& value) {
    static constexpr char kHex[] = "0123456789abcdef";
    std::string out;
    out.reserve(value.size() + 2);
    for (unsigned char ch : value) {
        switch (ch) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (ch < 0x20) {
                    out += "\\u00";
                    out.push_back(kHex[(ch >> 4) & 0x0F]);
                    out.push_back(kHex[ch & 0x0F]);
                } else {
                    out.push_back(static_cast<char>(ch));
                }
                break;
        }
    }
    return out;
}

struct JsonValue {
    enum class Type { Null, Bool, Int, String };
    Type type = Type::Null;
    bool bool_val = false;
    int64_t int_val = 0;
    std::string str_val;
};

using JsonObject = std::vector<std::pair<std::string, JsonValue>>;

const JsonValue* JsonFind(const JsonObject& obj, const char* key) {
    for (const auto& entry : obj) {
        if (entry.first == key) {
            return &entry.second;
        }
    }
    return nullptr;
}

class JsonParser {
public:
    explicit JsonParser(const std::string& input) : input_(input) {}

    bool ParseObject(JsonObject& out) {
        out.clear();
        SkipWhitespace();
        if (!Consume('{')) {
            return false;
        }
        SkipWhitespace();
        if (Peek() == '}') {
            ++pos_;
            SkipWhitespace();
            return pos_ == input_.size();
        }
        while (true) {
            SkipWhitespace();
            std::string key;
            if (!ParseString(key)) {
                return false;
            }
            SkipWhitespace();
            if (!Consume(':')) {
                return false;
            }
            SkipWhitespace();
            JsonValue val;
            if (!ParseValue(val)) {
                return false;
            }
            bool replaced = false;
            for (auto& kv : out) {
                if (kv.first == key) {
                    kv.second = std::move(val);
                    replaced = true;
                    break;
                }
            }
            if (!replaced) {
                out.emplace_back(std::move(key), std::move(val));
            }
            SkipWhitespace();
            if (Consume(',')) {
                continue;
            }
            if (Consume('}')) {
                break;
            }
            return false;
        }
        SkipWhitespace();
        return pos_ == input_.size();
    }

private:
    char Peek() const {
        return (pos_ < input_.size()) ? input_[pos_] : '\0';
    }

    bool Consume(char expected) {
        if (pos_ < input_.size() && input_[pos_] == expected) {
            ++pos_;
            return true;
        }
        return false;
    }

    void SkipWhitespace() {
        while (pos_ < input_.size()) {
            const char ch = input_[pos_];
            if (ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n') {
                ++pos_;
            } else {
                break;
            }
        }
    }

    static bool ParseHex4(const std::string& s, size_t offset, uint32_t& out) {
        if (offset + 4 > s.size()) {
            return false;
        }
        uint32_t val = 0;
        for (size_t i = 0; i < 4; ++i) {
            const char ch = s[offset + i];
            val <<= 4;
            if (ch >= '0' && ch <= '9') {
                val |= static_cast<uint32_t>(ch - '0');
            } else if (ch >= 'a' && ch <= 'f') {
                val |= static_cast<uint32_t>(10 + (ch - 'a'));
            } else if (ch >= 'A' && ch <= 'F') {
                val |= static_cast<uint32_t>(10 + (ch - 'A'));
            } else {
                return false;
            }
        }
        out = val;
        return true;
    }

    static void AppendUtf8CodePoint(std::string& out, uint32_t cp) {
        if (cp <= 0x7F) {
            out.push_back(static_cast<char>(cp));
        } else if (cp <= 0x7FF) {
            out.push_back(static_cast<char>(0xC0 | ((cp >> 6) & 0x1F)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        } else if (cp <= 0xFFFF) {
            out.push_back(static_cast<char>(0xE0 | ((cp >> 12) & 0x0F)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        } else if (cp <= 0x10FFFF) {
            out.push_back(static_cast<char>(0xF0 | ((cp >> 18) & 0x07)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        }
    }

    bool ParseString(std::string& out) {
        out.clear();
        if (!Consume('"')) {
            return false;
        }
        while (pos_ < input_.size()) {
            const unsigned char ch = static_cast<unsigned char>(input_[pos_++]);
            if (ch == '"') {
                return true;
            }
            if (ch < 0x20) {
                return false; // Unescaped control character
            }
            if (ch != '\\') {
                out.push_back(static_cast<char>(ch));
                continue;
            }
            if (pos_ >= input_.size()) {
                return false;
            }
            const char esc = input_[pos_++];
            switch (esc) {
                case '"': out.push_back('"'); break;
                case '\\': out.push_back('\\'); break;
                case '/': out.push_back('/'); break;
                case 'b': out.push_back('\b'); break;
                case 'f': out.push_back('\f'); break;
                case 'n': out.push_back('\n'); break;
                case 'r': out.push_back('\r'); break;
                case 't': out.push_back('\t'); break;
                case 'u': {
                    uint32_t code = 0;
                    if (!ParseHex4(input_, pos_, code)) {
                        return false;
                    }
                    pos_ += 4;
                    if (code >= 0xD800 && code <= 0xDBFF) {
                        if (pos_ + 6 > input_.size() || input_[pos_] != '\\' || input_[pos_ + 1] != 'u') {
                            return false;
                        }
                        uint32_t low = 0;
                        if (!ParseHex4(input_, pos_ + 2, low) || low < 0xDC00 || low > 0xDFFF) {
                            return false;
                        }
                        pos_ += 6;
                        code = 0x10000 + (((code - 0xD800) << 10) | (low - 0xDC00));
                    } else if (code >= 0xDC00 && code <= 0xDFFF) {
                        return false;
                    }
                    AppendUtf8CodePoint(out, code);
                    break;
                }
                default:
                    return false;
            }
        }
        return false;
    }

    bool ParseInt(int64_t& out) {
        const size_t start = pos_;
        bool negative = false;
        if (Consume('-')) {
            negative = true;
        }
        if (pos_ >= input_.size() || !std::isdigit(static_cast<unsigned char>(input_[pos_]))) {
            return false;
        }
        if (input_[pos_] == '0' && pos_ + 1 < input_.size() &&
            std::isdigit(static_cast<unsigned char>(input_[pos_ + 1]))) {
            return false; // Leading zeros disallowed in RFC 8259
        }
        uint64_t acc = 0;
        const uint64_t limit = negative
            ? static_cast<uint64_t>((std::numeric_limits<int64_t>::max)()) + 1u
            : static_cast<uint64_t>((std::numeric_limits<int64_t>::max)());
        while (pos_ < input_.size() && std::isdigit(static_cast<unsigned char>(input_[pos_]))) {
            const uint64_t digit = static_cast<uint64_t>(input_[pos_++] - '0');
            if (acc > (limit - digit) / 10u) {
                return false;
            }
            acc = acc * 10u + digit;
        }
        if (pos_ == start) {
            return false;
        }
        // Reject fractional/exponent forms where integers are expected.
        if (pos_ < input_.size() && (input_[pos_] == '.' || input_[pos_] == 'e' || input_[pos_] == 'E')) {
            return false;
        }
        if (negative) {
            if (acc == static_cast<uint64_t>((std::numeric_limits<int64_t>::max)()) + 1u) {
                out = (std::numeric_limits<int64_t>::min)();
            } else {
                out = -static_cast<int64_t>(acc);
            }
        } else {
            out = static_cast<int64_t>(acc);
        }
        return true;
    }

    bool ParseValue(JsonValue& out) {
        const char ch = Peek();
        if (ch == '"') {
            out.type = JsonValue::Type::String;
            return ParseString(out.str_val);
        }
        if (ch == 't' && input_.compare(pos_, 4, "true") == 0) {
            pos_ += 4;
            out.type = JsonValue::Type::Bool;
            out.bool_val = true;
            return true;
        }
        if (ch == 'f' && input_.compare(pos_, 5, "false") == 0) {
            pos_ += 5;
            out.type = JsonValue::Type::Bool;
            out.bool_val = false;
            return true;
        }
        if (ch == 'n' && input_.compare(pos_, 4, "null") == 0) {
            pos_ += 4;
            out.type = JsonValue::Type::Null;
            return true;
        }
        if (ch == '-' || std::isdigit(static_cast<unsigned char>(ch))) {
            out.type = JsonValue::Type::Int;
            return ParseInt(out.int_val);
        }
        return false;
    }

    const std::string& input_;
    size_t pos_ = 0;
};

std::string SerializePairingJson(const std::string& host_mdns,
                                 const std::string& fallback_ip,
                                 int port,
                                 const std::string& token) {
    return "{\"host\":\"" + JsonEscape(host_mdns) +
           "\",\"fallback_ip\":\"" + JsonEscape(fallback_ip) +
           "\",\"port\":" + std::to_string(port) +
           ",\"token\":\"" + JsonEscape(token) + "\"}";
}

// ==============================================================================
// RAII GUARDS (HANDLE, GLOBAL MEMORY, CLIPBOARD)
// ==============================================================================
class HandleGuard {
public:
    explicit HandleGuard(HANDLE h = nullptr) : handle_(h) {}
    ~HandleGuard() {
        if (handle_ && handle_ != INVALID_HANDLE_VALUE) {
            CloseHandle(handle_);
        }
    }
    HandleGuard(const HandleGuard&) = delete;
    HandleGuard& operator=(const HandleGuard&) = delete;
    HANDLE get() const { return handle_; }
    explicit operator bool() const { return handle_ && handle_ != INVALID_HANDLE_VALUE; }

private:
    HANDLE handle_ = nullptr;
};

class GlobalMemGuard {
public:
    explicit GlobalMemGuard(HGLOBAL h = nullptr) : mem_(h) {}
    ~GlobalMemGuard() {
        if (mem_) {
            GlobalFree(mem_);
        }
    }
    GlobalMemGuard(const GlobalMemGuard&) = delete;
    GlobalMemGuard& operator=(const GlobalMemGuard&) = delete;
    GlobalMemGuard(GlobalMemGuard&& other) noexcept : mem_(other.mem_) {
        other.mem_ = nullptr;
    }
    GlobalMemGuard& operator=(GlobalMemGuard&& other) noexcept {
        if (this != &other) {
            if (mem_) {
                GlobalFree(mem_);
            }
            mem_ = other.mem_;
            other.mem_ = nullptr;
        }
        return *this;
    }
    HGLOBAL get() const { return mem_; }
    HGLOBAL release() {
        HGLOBAL temp = mem_;
        mem_ = nullptr;
        return temp;
    }
    explicit operator bool() const { return mem_ != nullptr; }

private:
    HGLOBAL mem_ = nullptr;
};

class HGlobalLockGuard {
public:
    explicit HGlobalLockGuard(HGLOBAL h) : mem_(h), ptr_(h ? GlobalLock(h) : nullptr) {}
    ~HGlobalLockGuard() {
        if (mem_ && ptr_) {
            GlobalUnlock(mem_);
        }
    }
    HGlobalLockGuard(const HGlobalLockGuard&) = delete;
    HGlobalLockGuard& operator=(const HGlobalLockGuard&) = delete;
    void* get() const { return ptr_; }
    explicit operator bool() const { return ptr_ != nullptr; }

private:
    HGLOBAL mem_ = nullptr;
    void* ptr_ = nullptr;
};

class ClipboardLock {
public:
    explicit ClipboardLock(HWND owner, deskrelay::RollingLogger* logger = nullptr) {
        for (int attempt = 0; attempt < kClipboardMaxAttempts; ++attempt) {
            if (OpenClipboard(owner)) {
                open_ = true;
                if (attempt > 0 && logger) {
                    logger->Log(
                        "INFO",
                        "Clipboard lock acquired after " + std::to_string(attempt) + " retry(s)");
                }
                return;
            }
            if (attempt + 1 < kClipboardMaxAttempts) {
                Sleep(kClipboardBackoffMs);
            }
        }
        if (logger) {
            logger->Log(
                "WARN",
                "Clipboard lock failed after " + std::to_string(kClipboardMaxAttempts) + " attempts");
        }
    }
    ~ClipboardLock() {
        if (open_) {
            CloseClipboard();
        }
    }
    ClipboardLock(const ClipboardLock&) = delete;
    ClipboardLock& operator=(const ClipboardLock&) = delete;
    bool is_open() const { return open_; }

private:
    bool open_ = false;
};

bool SetClipboardGlobalData(UINT format, GlobalMemGuard& mem) {
    if (!mem) {
        return false;
    }
    if (SetClipboardData(format, mem.get()) != nullptr) {
        mem.release();
        return true;
    }
    return false;
}

bool WriteUnicodeTextToClipboard(HWND owner,
                                 const std::string& utf8_text,
                                 deskrelay::RollingLogger* logger = nullptr) {
    const std::wstring wide = Utf8ToWide(utf8_text);
    if (!utf8_text.empty() && wide.empty()) {
        return false;
    }
    const size_t mem_bytes = (wide.size() + 1) * sizeof(wchar_t);
    GlobalMemGuard mem(GlobalAlloc(GMEM_MOVEABLE, mem_bytes));
    if (!mem) {
        return false;
    }
    {
        HGlobalLockGuard lock_mem(mem.get());
        if (!lock_mem) {
            return false;
        }
        std::memcpy(lock_mem.get(), wide.c_str(), mem_bytes);
    }

    ClipboardLock clip(owner, logger);
    if (!clip.is_open()) {
        return false;
    }
    if (!EmptyClipboard()) {
        return false;
    }
    return SetClipboardGlobalData(CF_UNICODETEXT, mem);
}

// ==============================================================================
// CONFIGURATION, PERSISTENCE & DPI HELPERS
// ==============================================================================
struct AppConfig {
    int port = kDefaultPort;
    std::string token;
};

void EnablePerMonitorDpiAwareness() {
    HMODULE user32 = GetModuleHandleW(L"user32.dll");
    if (!user32) {
        return;
    }
    using SetDpiContextFn = BOOL(WINAPI*)(HANDLE);
    const FARPROC proc = GetProcAddress(user32, "SetProcessDpiAwarenessContext");
    SetDpiContextFn fn = nullptr;
    static_assert(sizeof(fn) == sizeof(proc), "Function pointer size mismatch");
    std::memcpy(&fn, &proc, sizeof(fn));
    if (fn) {
        // DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2 == (HANDLE)-4
        fn(reinterpret_cast<HANDLE>(static_cast<intptr_t>(-4)));
    }
}

UINT QueryWindowDpi(HWND hwnd) {
    HMODULE user32 = GetModuleHandleW(L"user32.dll");
    if (user32 && hwnd) {
        using GetDpiForWindowFn = UINT(WINAPI*)(HWND);
        const FARPROC proc = GetProcAddress(user32, "GetDpiForWindow");
        GetDpiForWindowFn fn = nullptr;
        static_assert(sizeof(fn) == sizeof(proc), "Function pointer size mismatch");
        std::memcpy(&fn, &proc, sizeof(fn));
        if (fn) {
            const UINT dpi = fn(hwnd);
            if (dpi > 0) {
                return dpi;
            }
        }
    }
    HDC hdc = GetDC(hwnd);
    if (hdc) {
        const int dpi = GetDeviceCaps(hdc, LOGPIXELSX);
        ReleaseDC(hwnd, hdc);
        if (dpi > 0) {
            return static_cast<UINT>(dpi);
        }
    }
    return 96;
}

int ScaleDpi(int px, UINT dpi) {
    return MulDiv(px, static_cast<int>(dpi), 96);
}

std::wstring GetLocalAppDataSubDir(const wchar_t* sub_dir) {
    PWSTR local_app_data = nullptr;
    if (FAILED(SHGetKnownFolderPath(FOLDERID_LocalAppData, KF_FLAG_CREATE, nullptr, &local_app_data))) {
        return {};
    }
    std::wstring dir(local_app_data);
    CoTaskMemFree(local_app_data);
    if (!dir.empty() && dir.back() != L'\\') {
        dir.push_back(L'\\');
    }
    dir += sub_dir;
    return dir;
}

std::wstring GetConfigDirectory() {
    return GetLocalAppDataSubDir(brand::APP_DATA_DIR_NAME);
}


bool FileExists(const std::wstring& path) {
    const DWORD attrs = GetFileAttributesW(path.c_str());
    return (attrs != INVALID_FILE_ATTRIBUTES) && ((attrs & FILE_ATTRIBUTE_DIRECTORY) == 0);
}

bool EnsureDirectoryExists(const std::wstring& dir) {
    if (dir.empty()) {
        return false;
    }
    if (CreateDirectoryW(dir.c_str(), nullptr)) {
        return true;
    }
    return GetLastError() == ERROR_ALREADY_EXISTS;
}

bool ReadFileUtf8(const std::wstring& path, std::string& out) {
    out.clear();
    HandleGuard file(CreateFileW(
        path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
        OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr));
    if (!file) {
        return false;
    }
    LARGE_INTEGER size{};
    if (!GetFileSizeEx(file.get(), &size) || size.QuadPart < 0 || size.QuadPart > (1024 * 1024)) {
        return false;
    }
    const DWORD byte_count = static_cast<DWORD>(size.QuadPart);
    out.resize(byte_count);
    DWORD total_read = 0;
    while (total_read < byte_count) {
        DWORD chunk = 0;
        if (!ReadFile(file.get(), &out[total_read], byte_count - total_read, &chunk, nullptr) || chunk == 0) {
            out.clear();
            return false;
        }
        total_read += chunk;
    }
    return true;
}

bool WriteFileAtomicUtf8(const std::wstring& path, const std::string& content) {
    const std::wstring temp_path = path + L".tmp";
    {
        HandleGuard file(CreateFileW(
            temp_path.c_str(), GENERIC_WRITE, 0, nullptr,
            CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr));
        if (!file) {
            return false;
        }
        DWORD total_written = 0;
        const DWORD total_bytes = static_cast<DWORD>(content.size());
        while (total_written < total_bytes) {
            DWORD chunk = 0;
            if (!WriteFile(file.get(), content.data() + total_written, total_bytes - total_written, &chunk, nullptr) ||
                chunk == 0) {
                DeleteFileW(temp_path.c_str());
                return false;
            }
            total_written += chunk;
        }
        FlushFileBuffers(file.get());
    }
    if (!MoveFileExW(temp_path.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        DeleteFileW(temp_path.c_str());
        return false;
    }
    return true;
}

std::string SerializeConfigJson(const AppConfig& cfg) {
    std::ostringstream oss;
    oss << "{\n"
        << "  \"port\": " << cfg.port << ",\n"
        << "  \"token\": \"" << JsonEscape(cfg.token) << "\"\n"
        << "}\n";
    return oss.str();
}

bool LoadOrCreateConfig(AppConfig& out,
                        std::wstring& config_dir,
                        deskrelay::RollingLogger& logger,
                        bool& is_first_run,
                        std::wstring& err_msg) {
    is_first_run = false;
    config_dir = GetConfigDirectory();
    if (!EnsureDirectoryExists(config_dir)) {
        err_msg = std::wstring(L"Failed to resolve or create %LOCALAPPDATA%\\") +
                  brand::APP_DATA_DIR_NAME + L".";
        return false;
    }

    // Initialize privacy-safe rolling logger as soon as the app data directory exists.
    logger.Initialize(config_dir);

    const std::wstring config_path = config_dir + L"\\" + kConfigFileName;

    // Safe dev migration: copy legacy config.json so existing paired phones keep working.
    if (!FileExists(config_path)) {
        const std::wstring legacy_dir = GetLocalAppDataSubDir(brand::APP_LEGACY_DATA_DIR_NAME);
        if (!legacy_dir.empty()) {
            const std::wstring legacy_path = legacy_dir + L"\\" + kConfigFileName;
            if (FileExists(legacy_path)) {
                if (CopyFileW(legacy_path.c_str(), config_path.c_str(), TRUE)) {
                    logger.Log("INFO", "Migrated config.json from legacy LocalClipboardBridge directory");
                } else {
                    logger.Log(
                        "ERROR",
                        "Failed to migrate legacy config.json (error " +
                            std::to_string(GetLastError()) + ")");
                }
            }
        }
    }

    std::string raw;
    bool needs_save = false;
    if (ReadFileUtf8(config_path, raw)) {
        JsonParser parser(raw);
        JsonObject obj;
        if (!parser.ParseObject(obj)) {
            err_msg = L"Existing config.json is invalid JSON. Delete or repair it and restart.";
            return false;
        }
        if (const JsonValue* port_val = JsonFind(obj, "port")) {
            if (port_val->type != JsonValue::Type::Int || port_val->int_val < 1 || port_val->int_val > 65535) {
                err_msg = L"config.json 'port' must be an integer between 1 and 65535.";
                return false;
            }
            out.port = static_cast<int>(port_val->int_val);
        } else {
            out.port = kDefaultPort;
            needs_save = true;
        }
        if (const JsonValue* token_val = JsonFind(obj, "token")) {
            if (token_val->type != JsonValue::Type::String) {
                err_msg = L"config.json 'token' must be a string.";
                return false;
            }
            out.token = token_val->str_val;
        }
        // Prune any unknown/legacy keys outside 'port' and 'token' on save.
        for (const auto& entry : obj) {
            if (entry.first != "port" && entry.first != "token") {
                needs_save = true;
                break;
            }
        }
    } else {
        const DWORD gle = GetLastError();
        if (gle != ERROR_FILE_NOT_FOUND && gle != ERROR_PATH_NOT_FOUND) {
            err_msg = L"Failed to read existing config.json.";
            return false;
        }
        is_first_run = true;
        needs_save = true;
    }

    if (out.token.empty()) {
        bool rng_ok = false;
        out.token = GenerateHexToken(kTokenByteLength, rng_ok);
        if (!rng_ok) {
            err_msg = L"Failed to generate cryptographically secure auth token via BCryptGenRandom.";
            return false;
        }
        needs_save = true;
    }

    if (needs_save) {
        if (!WriteFileAtomicUtf8(config_path, SerializeConfigJson(out))) {
            err_msg = std::wstring(L"Failed to persist config.json in %LOCALAPPDATA%\\") +
                      brand::APP_DATA_DIR_NAME + L".";
            return false;
        }
    }
    return true;
}

// ==============================================================================
// APPLICATION STATE
// ==============================================================================
struct QrBitmap {
    std::vector<uint8_t> modules;
    int size = 0;
    bool valid = false;

    void Encode(const std::string& text) {
        modules.clear();
        size = 0;
        valid = false;
        try {
            const qrcodegen::QrCode qr = qrcodegen::QrCode::encodeText(
                text.c_str(), qrcodegen::QrCode::Ecc::MEDIUM);
            const int sz = qr.getSize();
            modules.resize(static_cast<size_t>(sz * sz), 0);
            for (int y = 0; y < sz; ++y) {
                for (int x = 0; x < sz; ++x) {
                    modules[static_cast<size_t>(y * sz + x)] =
                        qr.getModule(x, y) ? 1u : 0u;
                }
            }
            size = sz;
            valid = true;
        } catch (...) {
            valid = false;
        }
    }
};

struct AppState {
    HINSTANCE hInstance = nullptr;
    AppConfig config;
    std::mutex config_mutex;
    std::wstring config_dir;
    std::string host_name;
    std::string host_mdns;
    std::string lan_ip_cached;
    deskrelay::RollingLogger logger;
    httplib::Server server;


    HWND hwnd = nullptr;
    HWND pairing_hwnd = nullptr;
    UINT taskbar_created_msg = 0;
    NOTIFYICONDATAW nid{};
    bool tray_added = false;

    HICON icon_app_big = nullptr;
    HICON icon_app_small = nullptr;
    HICON icon_tray_active = nullptr;
    HICON icon_tray_paused = nullptr;
    bool owns_app_big = false;
    bool owns_app_small = false;
    bool owns_tray_active = false;
    bool owns_tray_paused = false;

    std::atomic<bool> paused{false};
    std::atomic<bool> bind_failed{false};
    std::shared_ptr<std::atomic<bool>> shutting_down = std::make_shared<std::atomic<bool>>(false);


    // In-memory session sync counters (never logged or tied to content)
    std::atomic<uint64_t> text_syncs{0};
    std::atomic<uint64_t> image_syncs{0};
    std::atomic<uint64_t> viewport_syncs{0};
    std::atomic<uint64_t> text_pushes{0};
    std::atomic<uint64_t> text_pulls{0};

    // Fluent GDI+ Dashboard state (main UI thread only)
    UINT pairing_dpi = 96;
    int active_view = VIEW_PAIR;
    std::string pairing_json_cached;
    QrBitmap setup_qr;
    QrBitmap pair_qr;

    std::wstring ui_font_name = L"Segoe UI";
    std::wstring mono_font_name = L"Consolas";
    std::vector<deskrelay_ui::UiButton> ui_buttons;
    int hovered_btn_id = 0;
    int pressed_btn_id = 0;
    bool tracking_mouse = false;

    HWND edit_license_key = nullptr;
    HFONT edit_font = nullptr;
    HBRUSH edit_bg_brush = nullptr;
    bool edit_focused = false;
    std::wstring license_feedback_text;
    bool license_feedback_is_error = false;

    std::wstring toast_text;
    int toast_tone = 0;
    bool toast_visible = false;

    std::string GetActiveToken() {
        std::lock_guard<std::mutex> guard(config_mutex);
        return config.token;
    }

    std::string BuildCurrentPairingJson() {
        const std::string fallback_ip = GetActiveLanIpv4Utf8();
        lan_ip_cached = fallback_ip;
        int port = kDefaultPort;
        std::string token;
        {
            std::lock_guard<std::mutex> guard(config_mutex);
            port = config.port;
            token = config.token;
        }
        return SerializePairingJson(host_mdns, fallback_ip, port, token);
    }

    std::string BuildDiagnostics() {
        deskrelay::DiagnosticsInfo info;
        info.host_name = host_name;
        info.host_mdns = host_mdns;
        info.lan_ip = GetActiveLanIpv4Utf8();
        lan_ip_cached = info.lan_ip;
        {
            std::lock_guard<std::mutex> guard(config_mutex);
            info.port = config.port;
        }
        info.paused = paused.load();
        info.license_tier = "Free (Core)";
        return logger.BuildDiagnosticsSummary(info);
    }

    bool RegenerateToken(std::wstring& err_msg) {
        bool rng_ok = false;
        const std::string new_token = GenerateHexToken(kTokenByteLength, rng_ok);
        if (!rng_ok) {
            err_msg = L"Failed to generate a new token via BCryptGenRandom.";
            return false;
        }
        AppConfig next_cfg;
        {
            std::lock_guard<std::mutex> guard(config_mutex);
            next_cfg = config;
            next_cfg.token = new_token;
        }
        const std::wstring config_path = config_dir + L"\\" + kConfigFileName;
        if (!WriteFileAtomicUtf8(config_path, SerializeConfigJson(next_cfg))) {
            err_msg = L"Failed to save the new token to config.json.";
            return false;
        }
        {
            std::lock_guard<std::mutex> guard(config_mutex);
            config.token = new_token;
        }
        logger.Log("INFO", "Auth token regenerated");
        return true;
    }


    void DestroyLoadedIcons() {
        if (owns_tray_paused && icon_tray_paused) { DestroyIcon(icon_tray_paused); }
        if (owns_tray_active && icon_tray_active) { DestroyIcon(icon_tray_active); }
        if (owns_app_small && icon_app_small) { DestroyIcon(icon_app_small); }
        if (owns_app_big && icon_app_big) { DestroyIcon(icon_app_big); }
        icon_tray_paused = nullptr;
        icon_tray_active = nullptr;
        icon_app_small = nullptr;
        icon_app_big = nullptr;
        owns_tray_paused = false;
        owns_tray_active = false;
        owns_app_small = false;
        owns_app_big = false;
    }
};

// ==============================================================================
// HTTP SERVER ROUTE REGISTRATION
// ==============================================================================
bool IsSyncEndpoint(const std::string& path) {
    if (path == "/pull" || path == "/push") {
        return true;
    }
    return false;
}

bool ExtractAuthToken(const httplib::Request& req, std::string& out_token) {
    if (req.has_header("X-Auth-Token")) {
        out_token = req.get_header_value("X-Auth-Token");
        return !out_token.empty();
    }
    if (req.has_header("Authorization")) {
        const std::string auth = req.get_header_value("Authorization");
        if (StartsWithCaseInsensitive(auth, "Bearer ")) {
            out_token = auth.substr(7);
            return !out_token.empty();
        }
    }
    return false;
}

void ConfigureRoutes(AppState& state) {
    httplib::Server& svr = state.server;

    svr.set_payload_max_length(kMaxPayloadBytes);
    svr.set_read_timeout(kHttpTimeoutSeconds, 0);
    svr.set_write_timeout(kHttpTimeoutSeconds, 0);

    // Privacy-safe HTTP operational logging (method + route + status only).
    svr.set_logger([&state](const httplib::Request& req, const httplib::Response& res) {
        state.logger.Log(
            "HTTP",
            req.method + " " + req.path + " -> " + std::to_string(res.status));
        if (res.status >= 200 && res.status < 300) {
            bool changed = false;
            if (req.method == "POST" && req.path == "/push") {
                state.text_pushes.fetch_add(1, std::memory_order_relaxed);
                state.text_syncs.fetch_add(1, std::memory_order_relaxed);
                changed = true;
            } else if (req.method == "GET" && req.path == "/pull") {
                const std::string ctype = res.get_header_value("Content-Type");
                if (ctype.rfind("image/", 0) == 0) {
                    state.image_syncs.fetch_add(1, std::memory_order_relaxed);
                } else {
                    state.text_pulls.fetch_add(1, std::memory_order_relaxed);
                    state.text_syncs.fetch_add(1, std::memory_order_relaxed);
                }
                changed = true;
            } else if (req.method == "POST" && req.path == "/push_image") {
                state.image_syncs.fetch_add(1, std::memory_order_relaxed);
                changed = true;
            } else if (req.path == "/push_viewport" || req.path == "/store_viewport" || req.path == "/pull_viewport") {
                state.viewport_syncs.fetch_add(1, std::memory_order_relaxed);
                changed = true;
            }
            if (changed && state.pairing_hwnd && !state.shutting_down->load()) {
                PostMessageW(state.hwnd, WM_APP_STATS_UPDATED, 0, 0);
            }
        }
    });

    // Centralized auth and pause gatekeeper
    svr.set_pre_routing_handler([&state](const httplib::Request& req, httplib::Response& res) {
        // Lightweight unauthenticated health probe for LAN / mDNS verification in Safari.
        if (req.method == "GET" && req.path == "/health") {
            return httplib::Server::HandlerResponse::Unhandled;
        }
        std::string provided_token;
        if (!ExtractAuthToken(req, provided_token) ||
            !ConstantTimeEquals(provided_token, state.GetActiveToken())) {
            res.status = 401;
            res.set_content(
                "401 Access Denied - Invalid or missing auth token\n",
                "text/plain; charset=utf-8");
            return httplib::Server::HandlerResponse::Handled;
        }
        if (IsSyncEndpoint(req.path) && state.paused.load()) {
            res.status = 503;
            res.set_content("Sync Paused\n", "text/plain; charset=utf-8");
            return httplib::Server::HandlerResponse::Handled;
        }
        return httplib::Server::HandlerResponse::Unhandled;
    });

    // ENDPOINT 0: GET /health (Unauthenticated connectivity check; no sensitive data)
    svr.Get("/health", [](const httplib::Request&, httplib::Response& res) {
        res.set_content(std::string(brand::APP_NAME_UTF8) + " OK\n", "text/plain; charset=utf-8");
    });

    // ENDPOINT 1: GET /pull (Core: text only; Pro: image + text)
    svr.Get("/pull", [&state](const httplib::Request&, httplib::Response& res) {
        ClipboardLock clip(state.hwnd, &state.logger);
        if (!clip.is_open()) {
            res.status = 503;
            res.set_content("Clipboard temporarily unavailable", "text/plain; charset=utf-8");
            return;
        }


        if (IsClipboardFormatAvailable(CF_UNICODETEXT)) {
            HANDLE hData = GetClipboardData(CF_UNICODETEXT);
            if (hData) {
                const SIZE_T byte_size = GlobalSize(hData);
                HGlobalLockGuard lock_mem(hData);
                if (lock_mem) {
                    const auto* wtext = static_cast<const wchar_t*>(lock_mem.get());
                    const size_t max_chars = static_cast<size_t>(byte_size) / sizeof(wchar_t);
                    const size_t char_len = wcsnlen(wtext, max_chars);
                    const std::string utf8 = WideToUtf8(wtext, char_len);
                    res.set_content(utf8, "text/plain; charset=utf-8");
                    return;
                }
            }
        }

        if (IsClipboardFormatAvailable(CF_TEXT)) {
            HANDLE hData = GetClipboardData(CF_TEXT);
            if (hData) {
                const SIZE_T byte_size = GlobalSize(hData);
                HGlobalLockGuard lock_mem(hData);
                if (lock_mem) {
                    const auto* atext = static_cast<const char*>(lock_mem.get());
                    const size_t len = strnlen(atext, static_cast<size_t>(byte_size));
                    const std::string utf8 = AnsiToUtf8(atext, len);
                    res.set_content(utf8, "text/plain; charset=utf-8");
                    return;
                }
            }
        }

        res.status = 404;
        res.set_content("No valid clipboard data", "text/plain; charset=utf-8");
    });

    // ENDPOINT 2: POST /push (Free / Core)
    svr.Post("/push", [&state](const httplib::Request& req, httplib::Response& res) {
        if (!WriteUnicodeTextToClipboard(state.hwnd, req.body, &state.logger)) {
            res.status = 503;
            res.set_content("Clipboard temporarily unavailable", "text/plain; charset=utf-8");
            return;
        }
        res.set_content("Success", "text/plain; charset=utf-8");
    });

}

void ShowPairingWindow(AppState& state, int preferred_view = -1);
void SwitchOnboardingView(AppState& state, int view_index);
void RefreshPairingStatusLabels(AppState& state);
void RefreshPairingQr(AppState& state);
void ShowToast(AppState& state, const std::wstring& message, int tone = 0);

// ==============================================================================
// MODERN DARK FLUENT DASHBOARD (DOUBLE-BUFFERED GDI+ + WINDOWS 11 DWM)
// ==============================================================================
constexpr float kLogicalWinW = 880.0f;
constexpr float kLogicalWinH = 580.0f;
constexpr float kSidebarW = 230.0f;

// Toast tones: 0 = emerald/ok, 1 = cyan/info, 2 = amber/warn, 3 = rose/error
void ShowToast(AppState& state, const std::wstring& message, int tone) {
    state.toast_text = message;
    state.toast_tone = tone;
    state.toast_visible = true;
    if (state.pairing_hwnd) {
        SetTimer(state.pairing_hwnd, kToastTimerId, 2500, nullptr);
        InvalidateRect(state.pairing_hwnd, nullptr, FALSE);
    }
}

void RefreshPairingStatusLabels(AppState& state) {
    if (state.pairing_hwnd) {
        InvalidateRect(state.pairing_hwnd, nullptr, FALSE);
    }
}

void RefreshPairingQr(AppState& state) {
    state.pairing_json_cached = state.BuildCurrentPairingJson();
    state.pair_qr.Encode(state.pairing_json_cached);
    if (state.pairing_hwnd) {
        InvalidateRect(state.pairing_hwnd, nullptr, FALSE);
    }
}

void SyncLicenseEditControl(AppState& state) {
    (void)state;
}

void SwitchOnboardingView(AppState& state, int view_index) {
    if (view_index != VIEW_PAIR && view_index != VIEW_SUPPORT) {
        view_index = VIEW_PAIR;
    }
    state.active_view = view_index;
    state.hovered_btn_id = 0;
    state.pressed_btn_id = 0;
    if (view_index == VIEW_PAIR) {
        RefreshPairingQr(state);
    }
    SyncLicenseEditControl(state);
    if (state.pairing_hwnd) {
        InvalidateRect(state.pairing_hwnd, nullptr, FALSE);
    }
}


void BuildDashboardLayout(AppState& state, float s) {
    using deskrelay_ui::ButtonStyle;
    using deskrelay_ui::IconType;
    using deskrelay_ui::UiButton;

    state.ui_buttons.clear();
    auto push_btn = [&](int id, float x, float y, float w, float h,
                        const wchar_t* label, ButtonStyle style, IconType icon,
                        bool enabled = true, bool active = false,
                        const wchar_t* badge = L"") {
        UiButton b;
        b.id = id;
        b.rect = Gdiplus::RectF(x * s, y * s, w * s, h * s);
        b.label = label;
        b.badge = badge ? badge : L"";
        b.style = style;
        b.icon = icon;
        b.enabled = enabled;
        b.visible = true;
        b.active = active;
        state.ui_buttons.push_back(std::move(b));
    };

    // Sidebar Navigation Pills (numbered linear onboarding flow in Pro/Test/Release)
    push_btn(IDC_TAB_PAIR, 12, 112, 206, 38, L"Pair with PC",
             ButtonStyle::NavPill, IconType::Qr, true, state.active_view == VIEW_PAIR);
    push_btn(IDC_TAB_SUPPORT, 12, 156, 206, 38, L"Support & Privacy",
             ButtonStyle::NavPill, IconType::Shield, true, state.active_view == VIEW_SUPPORT);

    // Compact sidebar utility buttons (above Server Control card)
    push_btn(IDC_BTN_COPY_DIAG, 14, 408, 97, 30, L"Copy Logs",
             ButtonStyle::Secondary, IconType::None);
    push_btn(IDC_BTN_OPEN_CONFIG, 119, 408, 97, 30, L"Open Folder",
             ButtonStyle::Secondary, IconType::None);

    // Sidebar bottom Server Control toggle button
    const bool is_paused = state.paused.load();
    push_btn(IDC_BTN_TOGGLE_PAUSE, 26, 512, 178, 34,
             is_paused ? L"Resume Sync" : L"Pause Sync",
             ButtonStyle::Secondary,
             is_paused ? IconType::Play : IconType::Pause,
             !state.bind_failed.load(), false);

    // Active View action buttons
    if (state.active_view == VIEW_PAIR) {
        push_btn(IDC_BTN_COPY_PAIRING, 502, 356, 178, 42, L"Copy Pairing String",
                 ButtonStyle::Primary, IconType::Copy);
        push_btn(IDC_BTN_REGEN_TOKEN, 690, 356, 166, 42, L"New Security Key",
                 ButtonStyle::Secondary, IconType::Refresh);
    }
    else if (state.active_view == VIEW_SUPPORT) {
        // Core keeps Copy Logs & Open Folder in the sidebar footer cleanly
    }
}

void DrawQrTile(Gdiplus::Graphics& g, const Gdiplus::RectF& tile_rect, const QrBitmap& qr, float s) {
    // Soft elevated white rounded tile for reliable iPhone Camera scanning
    deskrelay_ui::FillRoundedRect(g, tile_rect, 10.0f * s, Gdiplus::Color(255, 255, 255, 255));
    deskrelay_ui::StrokeRoundedRect(g, tile_rect, 10.0f * s, Gdiplus::Color(40, 255, 255, 255), 1.0f);

    if (!qr.valid || qr.size <= 0) {
        Gdiplus::FontFamily ff(L"Segoe UI");
        Gdiplus::Font f(&ff, 12.0f * s, Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
        Gdiplus::SolidBrush b(deskrelay_ui::TextMuted());
        Gdiplus::StringFormat fmt;
        fmt.SetAlignment(Gdiplus::StringAlignmentCenter);
        fmt.SetLineAlignment(Gdiplus::StringAlignmentCenter);
        g.DrawString(L"QR unavailable", -1, &f, tile_rect, &fmt, &b);
        return;
    }

    constexpr int kQuietZone = 4;
    const int total_modules = qr.size + 2 * kQuietZone;
    const float avail = (std::min)(tile_rect.Width, tile_rect.Height) - 8.0f * s;
    const float mod_px = static_cast<float>(static_cast<int>(avail / total_modules));
    if (mod_px < 1.0f) {
        return;
    }
    const float draw_sz = total_modules * mod_px;
    const float ox = tile_rect.X + (tile_rect.Width - draw_sz) * 0.5f + kQuietZone * mod_px;
    const float oy = tile_rect.Y + (tile_rect.Height - draw_sz) * 0.5f + kQuietZone * mod_px;

    const auto prev_smooth = g.GetSmoothingMode();
    g.SetSmoothingMode(Gdiplus::SmoothingModeNone);
    Gdiplus::SolidBrush dark(Gdiplus::Color(255, 0x09, 0x0D, 0x16));
    for (int y = 0; y < qr.size; ++y) {
        for (int x = 0; x < qr.size; ++x) {
            if (qr.modules[static_cast<size_t>(y * qr.size + x)] != 0) {
                g.FillRectangle(&dark, ox + x * mod_px, oy + y * mod_px, mod_px, mod_px);
            }
        }
    }
    g.SetSmoothingMode(prev_smooth);
}

void DrawDashboard(AppState& state, HDC hdc, int client_w, int client_h) {
    const float s = static_cast<float>(state.pairing_dpi) / 96.0f;
    BuildDashboardLayout(state, s);

    Gdiplus::Graphics g(hdc);
    g.SetSmoothingMode(Gdiplus::SmoothingModeHighQuality);
    g.SetTextRenderingHint(Gdiplus::TextRenderingHintClearTypeGridFit);
    g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);

    // Font hierarchy
    Gdiplus::FontFamily ui_ff(state.ui_font_name.c_str());
    Gdiplus::FontFamily mono_ff(state.mono_font_name.c_str());
    Gdiplus::Font f_brand(&ui_ff, 17.0f * s, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
    Gdiplus::Font f_title(&ui_ff, 21.0f * s, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
    Gdiplus::Font f_h2(&ui_ff, 14.0f * s, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
    Gdiplus::Font f_body(&ui_ff, 13.0f * s, Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
    Gdiplus::Font f_body_b(&ui_ff, 13.0f * s, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
    Gdiplus::Font f_small(&ui_ff, 11.5f * s, Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
    Gdiplus::Font f_label(&ui_ff, 10.0f * s, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
    Gdiplus::Font f_badge(&ui_ff, 9.5f * s, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
    Gdiplus::Font f_stat(&ui_ff, 22.0f * s, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
    Gdiplus::Font f_mono(&mono_ff, 12.0f * s, Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
    Gdiplus::Font f_mono_sm(&mono_ff, 10.5f * s, Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);

    Gdiplus::StringFormat fmt_left;
    fmt_left.SetAlignment(Gdiplus::StringAlignmentNear);
    fmt_left.SetLineAlignment(Gdiplus::StringAlignmentNear);
    Gdiplus::StringFormat fmt_center;
    fmt_center.SetAlignment(Gdiplus::StringAlignmentCenter);
    fmt_center.SetLineAlignment(Gdiplus::StringAlignmentNear);
    Gdiplus::StringFormat fmt_right;
    fmt_right.SetAlignment(Gdiplus::StringAlignmentFar);
    fmt_right.SetLineAlignment(Gdiplus::StringAlignmentNear);

    Gdiplus::SolidBrush br_primary(deskrelay_ui::TextPrimary());
    Gdiplus::SolidBrush br_sec(deskrelay_ui::TextSecondary());
    Gdiplus::SolidBrush br_muted(deskrelay_ui::TextMuted());
    Gdiplus::SolidBrush br_accent(deskrelay_ui::AccentPrimary());
    Gdiplus::SolidBrush br_emerald(deskrelay_ui::StatusEmerald());
    Gdiplus::SolidBrush br_amber(deskrelay_ui::StatusAmber());
    Gdiplus::SolidBrush br_rose(deskrelay_ui::StatusRose());

    // 1. Canvas & Sidebar backgrounds
    Gdiplus::SolidBrush bg_canvas(deskrelay_ui::BgCanvas());
    Gdiplus::SolidBrush bg_sidebar(deskrelay_ui::BgSidebar());
    g.FillRectangle(&bg_canvas, 0.0f, 0.0f, static_cast<float>(client_w), static_cast<float>(client_h));
    g.FillRectangle(&bg_sidebar, 0.0f, 0.0f, kSidebarW * s, static_cast<float>(client_h));

    Gdiplus::Pen border_pen(deskrelay_ui::BorderSubtle(), 1.0f);
    g.DrawLine(&border_pen, kSidebarW * s, 0.0f, kSidebarW * s, static_cast<float>(client_h));

    // 2. Sidebar Brand Block
    if (state.icon_app_big) {
        DrawIconEx(
            hdc,
            static_cast<int>(18.0f * s),
            static_cast<int>(20.0f * s),
            state.icon_app_big,
            static_cast<int>(32.0f * s),
            static_cast<int>(32.0f * s),
            0, nullptr, DI_NORMAL);
    }
    g.DrawString(L"DeskRelay", -1, &f_brand, Gdiplus::PointF(60.0f * s, 17.0f * s), &br_primary);
    const std::wstring ver_line = L"v" + Utf8ToWide(brand::APP_VERSION) + L" \u2022 Local Wi-Fi";
    g.DrawString(ver_line.c_str(), -1, &f_small, Gdiplus::PointF(60.0f * s, 39.0f * s), &br_muted);

    // Tier pill badge in sidebar
    deskrelay_ui::DrawPillBadge(
        g, 18.0f * s, 66.0f * s, 21.0f * s, L"CORE", f_badge,
        Gdiplus::Color(38, 0x06, 0xB6, 0xD4), Gdiplus::Color(110, 0x06, 0xB6, 0xD4),
        Gdiplus::Color(255, 0x22, 0xD3, 0xEE), 10.0f * s);

    // 3. Sidebar Bottom Server Control Card
    const bool is_paused = state.paused.load();
    const bool is_bind_err = state.bind_failed.load();
    deskrelay_ui::DrawCard(
        g, Gdiplus::RectF(14.0f * s, 450.0f * s, 202.0f * s, 112.0f * s),
        12.0f * s, deskrelay_ui::BgCard(), deskrelay_ui::BorderSubtle(), 1.0f);

    Gdiplus::Color dot_col = is_bind_err
        ? deskrelay_ui::StatusRose()
        : (is_paused ? deskrelay_ui::StatusAmber() : deskrelay_ui::StatusEmerald());
    Gdiplus::SolidBrush dot_br(dot_col);
    g.FillEllipse(&dot_br, 28.0f * s, 470.0f * s, 8.0f * s, 8.0f * s);

    const wchar_t* srv_label = is_bind_err
        ? L"Bind Failed"
        : (is_paused ? L"Sync Paused" : L"Server Running");
    g.DrawString(srv_label, -1, &f_body_b, Gdiplus::PointF(43.0f * s, 463.0f * s), &br_primary);
    const std::wstring port_line = L":" + std::to_wstring(state.config.port);
    g.DrawString(port_line.c_str(), -1, &f_mono_sm, Gdiplus::PointF(43.0f * s, 483.0f * s), &br_muted);

    // 4. Right Main Content Header
    const wchar_t* view_title = L"Step 2: Pair iPhone & Live Status";
    const wchar_t* view_sub = L"Run the 'Pair PC' Shortcut on your iPhone and scan this QR code once.";
    view_title = L"Pair with PC";
    view_sub = L"Scan the QR code once from your iPhone and monitor live LAN text sync.";
    if (state.active_view == VIEW_SUPPORT) {
        view_title = L"Support & Privacy";
        view_sub = L"Zero-cloud LAN UTF-8 clipboard bridge with privacy-safe diagnostics.";
    }
    g.DrawString(view_title, -1, &f_title, Gdiplus::PointF(254.0f * s, 18.0f * s), &br_primary);
    g.DrawString(view_sub, -1, &f_small, Gdiplus::PointF(254.0f * s, 48.0f * s), &br_sec);

    // Top-right live LAN chip
    const bool lan_ok = (!is_bind_err && !state.lan_ip_cached.empty());
    const std::wstring lan_text = lan_ok ? Utf8ToWide(state.host_mdns) : L"Offline";
    const float chip_tw = deskrelay_ui::MeasureTextWidth(g, lan_text, f_mono_sm);
    const float chip_w = chip_tw + 38.0f * s;
    const Gdiplus::RectF chip_rc((856.0f * s) - chip_w, 24.0f * s, chip_w, 26.0f * s);
    deskrelay_ui::DrawCard(
        g, chip_rc, 13.0f * s, deskrelay_ui::BgCard(), deskrelay_ui::BorderSubtle(), 1.0f);
    Gdiplus::Color chip_dot = is_bind_err
        ? deskrelay_ui::StatusRose()
        : (is_paused ? deskrelay_ui::StatusAmber() : (lan_ok ? deskrelay_ui::StatusEmerald() : deskrelay_ui::StatusRose()));
    Gdiplus::SolidBrush chip_dot_br(chip_dot);
    g.FillEllipse(&chip_dot_br, chip_rc.X + 11.0f * s, chip_rc.Y + 9.5f * s, 7.0f * s, 7.0f * s);
    Gdiplus::RectF chip_tr(chip_rc.X + 24.0f * s, chip_rc.Y, chip_w - 28.0f * s, chip_rc.Height);
    Gdiplus::StringFormat fmt_vcenter(Gdiplus::StringFormat::GenericTypographic());
    fmt_vcenter.SetAlignment(Gdiplus::StringAlignmentNear);
    fmt_vcenter.SetLineAlignment(Gdiplus::StringAlignmentCenter);
    fmt_vcenter.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);
    g.DrawString(lan_text.c_str(), -1, &f_mono_sm, chip_tr, &fmt_vcenter, &br_primary);

    g.DrawLine(&border_pen, 254.0f * s, 78.0f * s, 856.0f * s, 78.0f * s);

    // 5. Render Active View
    if (state.active_view == VIEW_PAIR) {
        // Left QR Card
        deskrelay_ui::DrawCard(
            g, Gdiplus::RectF(254.0f * s, 96.0f * s, 232.0f * s, 326.0f * s),
            12.0f * s, deskrelay_ui::BgCard(), deskrelay_ui::BorderSubtle(), 1.0f);
        DrawQrTile(g, Gdiplus::RectF(276.0f * s, 118.0f * s, 188.0f * s, 188.0f * s), state.pair_qr, s);
        g.DrawString(
            L"Open Shortcuts app", -1, &f_body_b,
            Gdiplus::RectF(262.0f * s, 319.0f * s, 216.0f * s, 20.0f * s), &fmt_center, &br_primary);
        g.DrawString(
            L"tap 'Pair PC' \u2192 scan this code", -1, &f_small,
            Gdiplus::RectF(262.0f * s, 340.0f * s, 216.0f * s, 18.0f * s), &fmt_center, &br_sec);
        deskrelay_ui::DrawPillBadge(
            g, 324.0f * s, 372.0f * s, 20.0f * s, L"PAIRING QR #2", f_badge,
            Gdiplus::Color(255, 0x0B, 0x0F, 0x19), deskrelay_ui::BorderSubtle(),
            deskrelay_ui::TextSecondary(), 9.0f * s);

        // Right Column: Combined Connection & Live Activity Card
        const Gdiplus::Color net_border = is_bind_err
            ? deskrelay_ui::StatusRose()
            : (state.lan_ip_cached.empty() ? deskrelay_ui::StatusAmber() : deskrelay_ui::BorderSubtle());
        deskrelay_ui::DrawCard(
            g, Gdiplus::RectF(502.0f * s, 96.0f * s, 354.0f * s, 244.0f * s),
            12.0f * s, deskrelay_ui::BgCard(), net_border, 1.0f);
        g.DrawString(L"CONNECTION", -1, &f_label, Gdiplus::PointF(522.0f * s, 114.0f * s), &br_muted);

        auto draw_kv = [&](float row_y, const wchar_t* k, const std::wstring& v, const Gdiplus::Color& vcol) {
            g.DrawString(k, -1, &f_small, Gdiplus::PointF(522.0f * s, row_y * s), &br_sec);
            Gdiplus::SolidBrush vb(vcol);
            g.DrawString(v.c_str(), -1, &f_mono,
                         Gdiplus::RectF(592.0f * s, row_y * s, 244.0f * s, 20.0f * s), &fmt_right, &vb);
        };
        draw_kv(138.0f, L"Wi-Fi Host", Utf8ToWide(state.host_mdns), deskrelay_ui::TextPrimary());
        const std::wstring ip_port = state.lan_ip_cached.empty()
            ? L"Unavailable"
            : (Utf8ToWide(state.lan_ip_cached) + L":" + std::to_wstring(state.config.port));
        draw_kv(164.0f, L"IP & Port", ip_port,
                state.lan_ip_cached.empty() ? deskrelay_ui::StatusAmber() : deskrelay_ui::AccentHover());
        if (is_bind_err) {
            g.DrawString(L"Port already in use \u2014 change 'port' in config.json", -1, &f_small,
                         Gdiplus::PointF(522.0f * s, 186.0f * s), &br_rose);
        }

        g.DrawLine(&border_pen, 522.0f * s, 208.0f * s, 836.0f * s, 208.0f * s);
        g.DrawString(L"LIVE SESSION ACTIVITY", -1, &f_label, Gdiplus::PointF(522.0f * s, 224.0f * s), &br_muted);

        auto draw_stat2 = [&](float cx, uint64_t val, const wchar_t* label, const Gdiplus::Color& col) {
            Gdiplus::SolidBrush vb(col);
            const std::wstring vstr = std::to_wstring(val);
            g.DrawString(vstr.c_str(), -1, &f_stat,
                         Gdiplus::RectF(cx * s, 254.0f * s, 150.0f * s, 32.0f * s), &fmt_center, &vb);
            g.DrawString(label, -1, &f_small,
                         Gdiplus::RectF(cx * s, 290.0f * s, 150.0f * s, 18.0f * s), &fmt_center, &br_sec);
        };
        draw_stat2(520.0f, state.text_pushes.load(), L"Text Pushes", deskrelay_ui::TextPrimary());
        draw_stat2(686.0f, state.text_pulls.load(), L"Text Pulls", deskrelay_ui::AccentHover());

        // Privacy footnote beneath right quick actions
        g.DrawString(
            L"Auth tokens stay strictly on this PC and are never logged.",
            -1, &f_small, Gdiplus::PointF(502.0f * s, 408.0f * s), &br_muted);

    }
    else if (state.active_view == VIEW_SUPPORT) {
        // Core-only Support & Privacy Card
        deskrelay_ui::DrawCard(
            g, Gdiplus::RectF(254.0f * s, 96.0f * s, 602.0f * s, 172.0f * s),
            12.0f * s, deskrelay_ui::BgCard(), deskrelay_ui::BorderSubtle(), 1.0f);

        deskrelay_ui::DrawPillBadge(
            g, 274.0f * s, 114.0f * s, 24.0f * s,
            L"100% Local LAN \u2022 Zero Cloud Telemetry", f_badge,
            Gdiplus::Color(30, 0x10, 0xB9, 0x81), Gdiplus::Color(110, 0x10, 0xB9, 0x81),
            deskrelay_ui::StatusEmerald(), 11.0f * s);

        g.DrawString(L"Log: %LOCALAPPDATA%\\DeskRelay\\app.log (512 KB rolling)", -1, &f_mono_sm,
                     Gdiplus::PointF(274.0f * s, 152.0f * s), &br_primary);
        g.DrawString(
            L"Diagnostics redact hex strings \u2265 32 chars and never contain clipboard text or auth tokens. Use 'Copy Logs' or 'Open Folder' in the sidebar.",
            -1, &f_small,
            Gdiplus::RectF(274.0f * s, 178.0f * s, 560.0f * s, 44.0f * s), &fmt_left, &br_muted);
    }

    // 6. Render all retained hit-test buttons
    for (const auto& btn : state.ui_buttons) {
        const bool hov = (btn.id == state.hovered_btn_id);
        const bool prs = (btn.id == state.pressed_btn_id);
        const bool compact_btn = (btn.style == deskrelay_ui::ButtonStyle::TextLink ||
                                  btn.id == IDC_BTN_COPY_DIAG ||
                                  btn.id == IDC_BTN_OPEN_CONFIG);
        deskrelay_ui::DrawCustomButton(g, btn, compact_btn ? f_small : f_body_b, s, hov, prs);
    }

    // 7. Floating Toast Notification (bottom-right)
    if (state.toast_visible && !state.toast_text.empty()) {
        const float tw = deskrelay_ui::MeasureTextWidth(g, state.toast_text, f_small);
        const float toast_w = (std::min)(tw + 44.0f * s, 580.0f * s);
        const float toast_h = 32.0f * s;
        const Gdiplus::RectF trc(
            (856.0f * s) - toast_w,
            (532.0f * s),
            toast_w,
            toast_h);
        Gdiplus::Color accent = deskrelay_ui::StatusEmerald();
        if (state.toast_tone == 1) accent = deskrelay_ui::AccentPrimary();
        else if (state.toast_tone == 2) accent = deskrelay_ui::StatusAmber();
        else if (state.toast_tone == 3) accent = deskrelay_ui::StatusRose();

        deskrelay_ui::DrawCard(
            g, trc, 10.0f * s, deskrelay_ui::BgCardHover(),
            Gdiplus::Color(150, accent.GetR(), accent.GetG(), accent.GetB()), 1.0f);
        Gdiplus::SolidBrush tdot(accent);
        g.FillEllipse(&tdot, trc.X + 12.0f * s, trc.Y + 12.0f * s, 8.0f * s, 8.0f * s);
        Gdiplus::RectF ttext(trc.X + 26.0f * s, trc.Y, toast_w - 36.0f * s, toast_h);
        g.DrawString(state.toast_text.c_str(), -1, &f_small, ttext, &fmt_vcenter, &br_primary);
    }
}

int HitTestUiButton(const AppState& state, int x, int y) {
    const float fx = static_cast<float>(x);
    const float fy = static_cast<float>(y);
    for (auto it = state.ui_buttons.rbegin(); it != state.ui_buttons.rend(); ++it) {
        if (it->visible && it->enabled && it->rect.Contains(fx, fy)) {
            return it->id;
        }
    }
    return 0;
}

void UpdateTrayIconAndTip(AppState& state);

void HandleDashboardAction(AppState& state, HWND hwnd, int id) {
    switch (id) {
        case IDC_TAB_PAIR:
            SwitchOnboardingView(state, VIEW_PAIR);
            break;
        case IDC_TAB_SUPPORT:
            SwitchOnboardingView(state, VIEW_SUPPORT);
            break;
        case IDC_BTN_TOGGLE_PAUSE: {
            const bool next_paused = !state.paused.load();
            state.paused.store(next_paused);
            state.logger.Log("INFO", next_paused ? "Sync paused by user" : "Sync resumed by user");
            UpdateTrayIconAndTip(state);
            ShowToast(state, next_paused ? L"Sync paused" : L"Sync resumed", next_paused ? 2 : 0);
            break;
        }
        case IDC_BTN_COPY_PAIRING: {
            const std::string json = state.BuildCurrentPairingJson();
            state.pairing_json_cached = json;
            if (WriteUnicodeTextToClipboard(state.hwnd, json, &state.logger)) {
                ShowToast(state, L"Pairing string copied!", 0);
            } else {
                ShowToast(state, L"Clipboard busy \u2014 try again", 3);
            }
            break;
        }
        case IDC_BTN_COPY_PAIRING_EXT: {
            const std::string json = state.BuildCurrentPairingJson();
            state.pairing_json_cached = json;
            if (WriteUnicodeTextToClipboard(state.hwnd, json, &state.logger)) {
                ShowToast(state, L"Pairing string copied! Paste inside the extension", 0);
            } else {
                ShowToast(state, L"Clipboard busy \u2014 try again", 3);
            }
            break;
        }
        case IDC_BTN_REGEN_TOKEN: {
            std::wstring err_msg;
            if (state.RegenerateToken(err_msg)) {
                RefreshPairingQr(state);
                ShowToast(state, L"New security key generated & QR updated", 0);
            } else {
                MessageBoxW(hwnd, err_msg.c_str(), brand::APP_DISPLAY_NAME, MB_OK | MB_ICONERROR);
            }
            break;
        }
        case IDC_BTN_COPY_DIAG: {
            const std::string diag = state.BuildDiagnostics();
            if (WriteUnicodeTextToClipboard(state.hwnd, diag, &state.logger)) {
                ShowToast(state, L"Diagnostics copied (tokens redacted)", 0);
            } else {
                ShowToast(state, L"Clipboard busy — try again", 3);
            }
            break;
        }
        case IDC_BTN_OPEN_CONFIG:
            ShellExecuteW(state.hwnd, L"open", state.config_dir.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
            ShowToast(state, L"Opened config folder", 1);
            break;
        default:
            break;
    }
}

void CleanupPairingResources(AppState& state) {
    if (state.edit_font) { DeleteObject(state.edit_font); state.edit_font = nullptr; }
    if (state.edit_bg_brush) { DeleteObject(state.edit_bg_brush); state.edit_bg_brush = nullptr; }
    state.edit_license_key = nullptr;
    state.ui_buttons.clear();
}

LRESULT CALLBACK PairingWindowProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (msg == WM_NCCREATE) {
        const auto* cs = reinterpret_cast<const CREATESTRUCTW*>(lParam);
        auto* state = static_cast<AppState*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(state));
        if (state) {
            state->pairing_hwnd = hwnd;
        }
        return DefWindowProcW(hwnd, msg, wParam, lParam);
    }

    auto* state = reinterpret_cast<AppState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (!state) {
        return DefWindowProcW(hwnd, msg, wParam, lParam);
    }

    switch (msg) {
        case WM_CREATE: {
            const UINT dpi = QueryWindowDpi(hwnd);
            state->pairing_dpi = dpi;

            deskrelay_ui::ApplyDarkDwmChrome(hwnd);

            state->ui_font_name = deskrelay_ui::ResolveFontFamilyName(
                L"Segoe UI Variable Text", L"Segoe UI Variable Display", L"Segoe UI");
            state->mono_font_name = deskrelay_ui::ResolveFontFamilyName(
                L"Cascadia Mono", L"Consolas", L"Courier New");

            RefreshPairingQr(*state);
            SyncLicenseEditControl(*state);
            return 0;
        }

        case WM_ERASEBKGND:
            return 1;

        case WM_CTLCOLOREDIT:
        case WM_CTLCOLORSTATIC: {
            return DefWindowProcW(hwnd, msg, wParam, lParam);
        }

        case WM_COMMAND:
            return 0;

        case WM_PAINT: {
            PAINTSTRUCT ps{};
            HDC hdc = BeginPaint(hwnd, &ps);
            RECT rc{};
            GetClientRect(hwnd, &rc);
            const int w = rc.right - rc.left;
            const int h = rc.bottom - rc.top;
            if (w > 0 && h > 0) {
                HDC mem_dc = CreateCompatibleDC(hdc);
                HBITMAP mem_bmp = CreateCompatibleBitmap(hdc, w, h);
                HBITMAP old_bmp = static_cast<HBITMAP>(SelectObject(mem_dc, mem_bmp));

                DrawDashboard(*state, mem_dc, w, h);
                BitBlt(hdc, 0, 0, w, h, mem_dc, 0, 0, SRCCOPY);

                SelectObject(mem_dc, old_bmp);
                DeleteObject(mem_bmp);
                DeleteDC(mem_dc);
            }
            EndPaint(hwnd, &ps);
            return 0;
        }

        case WM_MOUSEMOVE: {
            if (!state->tracking_mouse) {
                TRACKMOUSEEVENT tme{};
                tme.cbSize = sizeof(tme);
                tme.dwFlags = TME_LEAVE;
                tme.hwndTrack = hwnd;
                TrackMouseEvent(&tme);
                state->tracking_mouse = true;
            }
            const int mx = static_cast<int>(static_cast<short>(LOWORD(lParam)));
            const int my = static_cast<int>(static_cast<short>(HIWORD(lParam)));
            const int hit = HitTestUiButton(*state, mx, my);
            if (hit != state->hovered_btn_id) {
                state->hovered_btn_id = hit;
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        }

        case WM_MOUSELEAVE:
            state->tracking_mouse = false;
            if (state->hovered_btn_id != 0 || state->pressed_btn_id != 0) {
                state->hovered_btn_id = 0;
                state->pressed_btn_id = 0;
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;

        case WM_SETCURSOR:
            if (LOWORD(lParam) == HTCLIENT && state->hovered_btn_id != 0) {
                SetCursor(LoadCursorW(nullptr, IDC_HAND));
                return TRUE;
            }
            break;

        case WM_LBUTTONDOWN: {
            SetFocus(hwnd);
            const int mx = static_cast<int>(static_cast<short>(LOWORD(lParam)));
            const int my = static_cast<int>(static_cast<short>(HIWORD(lParam)));
            const int hit = HitTestUiButton(*state, mx, my);
            if (hit != 0) {
                SetCapture(hwnd);
                state->pressed_btn_id = hit;
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        }

        case WM_LBUTTONUP: {
            const int pressed = state->pressed_btn_id;
            state->pressed_btn_id = 0;
            if (GetCapture() == hwnd) {
                ReleaseCapture();
            }
            const int mx = static_cast<int>(static_cast<short>(LOWORD(lParam)));
            const int my = static_cast<int>(static_cast<short>(HIWORD(lParam)));
            const int hit = HitTestUiButton(*state, mx, my);
            InvalidateRect(hwnd, nullptr, FALSE);
            if (pressed != 0 && hit == pressed) {
                HandleDashboardAction(*state, hwnd, pressed);
            }
            return 0;
        }

        case WM_TIMER:
            if (wParam == kToastTimerId) {
                KillTimer(hwnd, kToastTimerId);
                state->toast_visible = false;
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;

        case WM_CLOSE:
            ShowWindow(hwnd, SW_HIDE);
            return 0;

        case WM_DESTROY:
            KillTimer(hwnd, kToastTimerId);
            CleanupPairingResources(*state);
            state->pairing_hwnd = nullptr;
            return 0;

        default:
            break;
    }

    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

void ShowPairingWindow(AppState& state, int preferred_view) {
    if (preferred_view >= 0) {
        state.active_view = (preferred_view == VIEW_SUPPORT) ? VIEW_SUPPORT : VIEW_PAIR;
    }

    if (!state.pairing_hwnd) {
        constexpr DWORD kStyle = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
        const UINT sys_dpi = QueryWindowDpi(nullptr);
        RECT rc{
            0, 0,
            ScaleDpi(static_cast<int>(kLogicalWinW), sys_dpi),
            ScaleDpi(static_cast<int>(kLogicalWinH), sys_dpi)
        };
        AdjustWindowRectEx(&rc, kStyle, FALSE, 0);
        const int win_w = rc.right - rc.left;
        const int win_h = rc.bottom - rc.top;

        RECT work{};
        SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
        const int pos_x = work.left + ((work.right - work.left) - win_w) / 2;
        const int pos_y = work.top + ((work.bottom - work.top) - win_h) / 2;

        CreateWindowExW(
            0,
            kPairingWindowClassName,
            brand::APP_DISPLAY_NAME,
            kStyle,
            pos_x, pos_y, win_w, win_h,
            nullptr,
            nullptr,
            state.hInstance,
            &state);
        if (!state.pairing_hwnd) {
            return;
        }
    } else {
        SwitchOnboardingView(state, state.active_view);
    }

    if (IsIconic(state.pairing_hwnd)) {
        ShowWindow(state.pairing_hwnd, SW_RESTORE);
    } else {
        ShowWindow(state.pairing_hwnd, SW_SHOW);
    }
    SetForegroundWindow(state.pairing_hwnd);
}

// ==============================================================================
// SYSTEM TRAY ICON & HIDDEN TOP-LEVEL WINDOW
// ==============================================================================
std::wstring BuildTrayTooltip(const AppState& state) {
    std::wstring tip(brand::APP_DISPLAY_NAME);
    if (state.paused.load()) {
        tip += L" \u2014 Paused";
    } else {
        tip += L" \u2014 Running (:" + std::to_wstring(state.config.port) + L")";
    }
    if (tip.size() >= 128) {
        tip.resize(127);
    }
    return tip;
}

HICON CurrentTrayIcon(const AppState& state) {
    return state.paused.load() ? state.icon_tray_paused : state.icon_tray_active;
}

void AddTrayIcon(AppState& state) {
    NOTIFYICONDATAW nid{};
    nid.cbSize = sizeof(nid);
    nid.hWnd = state.hwnd;
    nid.uID = kTrayIconId;
    nid.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
    nid.uCallbackMessage = WM_APP_TRAY;
    nid.hIcon = CurrentTrayIcon(state);
    const std::wstring tip = BuildTrayTooltip(state);
    std::memcpy(nid.szTip, tip.c_str(), (tip.size() + 1) * sizeof(wchar_t));
    state.nid = nid;
    state.tray_added = (Shell_NotifyIconW(NIM_ADD, &state.nid) == TRUE);
}

void UpdateTrayIconAndTip(AppState& state) {
    if (!state.tray_added) {
        AddTrayIcon(state);
        return;
    }
    const std::wstring tip = BuildTrayTooltip(state);
    std::memset(state.nid.szTip, 0, sizeof(state.nid.szTip));
    std::memcpy(state.nid.szTip, tip.c_str(), (tip.size() + 1) * sizeof(wchar_t));
    state.nid.hIcon = CurrentTrayIcon(state);
    state.nid.uFlags = NIF_ICON | NIF_TIP;
    if (!Shell_NotifyIconW(NIM_MODIFY, &state.nid)) {
        AddTrayIcon(state);
    }
}

void RemoveTrayIcon(AppState& state) {
    if (state.tray_added) {
        Shell_NotifyIconW(NIM_DELETE, &state.nid);
        state.tray_added = false;
    }
}

void ShowTrayContextMenu(AppState& state) {
    HMENU menu = CreatePopupMenu();
    if (!menu) {
        return;
    }

    const std::string status_utf8 =
        state.host_mdns + ":" + std::to_string(state.config.port) +
        (state.paused.load() ? " (Paused)" : "");
    const std::wstring status_text = Utf8ToWide(status_utf8);

    AppendMenuW(menu, MF_STRING, IDM_PAIR_SETTINGS, L"Pair iPhone / Settings...");
    SetMenuDefaultItem(menu, IDM_PAIR_SETTINGS, FALSE);
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING | MF_GRAYED | MF_DISABLED, IDM_STATUS, status_text.c_str());
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, IDM_COPY_PAIRING, L"Copy Pairing JSON");
    AppendMenuW(
        menu,
        MF_STRING,
        IDM_TOGGLE_PAUSE,
        state.paused.load() ? L"Resume Sync" : L"Pause Sync");
    AppendMenuW(menu, MF_STRING, IDM_OPEN_CONFIG, L"Open Config Folder");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, IDM_QUIT, L"Quit");

    POINT pt{};
    GetCursorPos(&pt);
    SetForegroundWindow(state.hwnd);
    TrackPopupMenu(menu, TPM_RIGHTBUTTON | TPM_BOTTOMALIGN | TPM_LEFTALIGN, pt.x, pt.y, 0, state.hwnd, nullptr);
    PostMessageW(state.hwnd, WM_NULL, 0, 0);
    DestroyMenu(menu);
}

LRESULT CALLBACK HiddenWindowProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (msg == WM_NCCREATE) {
        const auto* cs = reinterpret_cast<const CREATESTRUCTW*>(lParam);
        auto* state = static_cast<AppState*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(state));
        if (state) {
            state->hwnd = hwnd;
        }
        return DefWindowProcW(hwnd, msg, wParam, lParam);
    }

    auto* state = reinterpret_cast<AppState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (!state) {
        return DefWindowProcW(hwnd, msg, wParam, lParam);
    }

    if (state->taskbar_created_msg != 0 && msg == state->taskbar_created_msg) {
        AddTrayIcon(*state);
        return 0;
    }

    switch (msg) {
        case WM_POWERBROADCAST:
            if (wParam == PBT_APMRESUMEAUTOMATIC) {
                state->logger.Log("INFO", "System wake event (PBT_APMRESUMEAUTOMATIC)");
                UpdateTrayIconAndTip(*state);
            }
            return TRUE;

        case WM_APP_TRAY:
            if (LOWORD(lParam) == WM_LBUTTONUP) {
                ShowPairingWindow(*state);
            } else if (LOWORD(lParam) == WM_RBUTTONUP || LOWORD(lParam) == WM_CONTEXTMENU) {
                ShowTrayContextMenu(*state);
            }
            return 0;

        case WM_APP_LISTEN_FAILED: {
            state->bind_failed.store(true);
            state->logger.Log(
                "ERROR",
                "Failed to bind HTTP server on port " + std::to_string(state->config.port));
            ShowPairingWindow(*state, VIEW_PAIR);
            RefreshPairingStatusLabels(*state);
            const std::wstring werr =
                L"Failed to bind HTTP server on port " +
                std::to_wstring(state->config.port) +
                L". Another application may be using this port.\n\n"
                L"Use 'Copy Logs' or 'Open Folder' in the sidebar for diagnostics.";
            MessageBoxW(state->pairing_hwnd, werr.c_str(), brand::APP_DISPLAY_NAME, MB_OK | MB_ICONERROR);
            return 0;
        }

        case WM_APP_STATS_UPDATED:
            if (state->pairing_hwnd) {
                InvalidateRect(state->pairing_hwnd, nullptr, FALSE);
            }
            return 0;

        case WM_APP_SHOW_WINDOW:
            ShowPairingWindow(*state);
            return 0;


        case WM_COMMAND:
            switch (LOWORD(wParam)) {
                case IDM_PAIR_SETTINGS:
                    ShowPairingWindow(*state);
                    return 0;
                case IDM_COPY_PAIRING: {
                    const std::string json = state->BuildCurrentPairingJson();
                    if (!WriteUnicodeTextToClipboard(state->hwnd, json, &state->logger)) {
                        MessageBoxW(
                            nullptr,
                            L"Unable to access the clipboard right now. Please try again.",
                            brand::APP_DISPLAY_NAME,
                            MB_OK | MB_ICONWARNING);
                    }
                    return 0;
                }
                case IDM_TOGGLE_PAUSE: {
                    const bool next_paused = !state->paused.load();
                    state->paused.store(next_paused);
                    state->logger.Log("INFO", next_paused ? "Sync paused by user" : "Sync resumed by user");
                    UpdateTrayIconAndTip(*state);
                    RefreshPairingStatusLabels(*state);
                    return 0;
                }
                case IDM_OPEN_CONFIG:
                    ShellExecuteW(
                        state->hwnd,
                        L"open",
                        state->config_dir.c_str(),
                        nullptr,
                        nullptr,
                        SW_SHOWNORMAL);
                    return 0;
                case IDM_QUIT:
                    DestroyWindow(hwnd);
                    return 0;
                default:
                    break;
            }
            break;

        case WM_DESTROY:
            state->shutting_down->store(true);
            if (state->pairing_hwnd) {
                DestroyWindow(state->pairing_hwnd);
            }
            RemoveTrayIcon(*state);
            PostQuitMessage(0);
            return 0;

        default:
            break;
    }

    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

HICON LoadBundledIcon(HINSTANCE hInstance, int resource_id, int cx, int cy, bool& out_owned) {
    out_owned = false;
    HANDLE h = LoadImageW(
        hInstance,
        MAKEINTRESOURCEW(resource_id),
        IMAGE_ICON,
        cx,
        cy,
        LR_DEFAULTCOLOR);
    if (h) {
        out_owned = true;
        return reinterpret_cast<HICON>(h);
    }
    return nullptr;
}

} // namespace

// ==============================================================================
// WIN32 ENTRY POINT (NO CONSOLE FLASH)
// ==============================================================================
int WINAPI wWinMain(HINSTANCE hInstance, HINSTANCE, PWSTR, int) {
    EnablePerMonitorDpiAwareness();

    HandleGuard instance_mutex(CreateMutexW(nullptr, TRUE, brand::APP_MUTEX_NAME));
    if (!instance_mutex || GetLastError() == ERROR_ALREADY_EXISTS) {
        HWND existing_hidden = FindWindowW(kWindowClassName, nullptr);
        if (existing_hidden) {
            PostMessageW(existing_hidden, WM_APP_SHOW_WINDOW, 0, 0);
        } else {
            HWND existing_ui = FindWindowW(kPairingWindowClassName, nullptr);
            if (existing_ui) {
                ShowWindow(existing_ui, SW_RESTORE);
                SetForegroundWindow(existing_ui);
            }
        }
        return 0;
    }

    AppState state;
    state.hInstance = hInstance;
    bool is_first_run = false;
    std::wstring config_err;
    if (!LoadOrCreateConfig(state.config, state.config_dir, state.logger, is_first_run, config_err)) {
        MessageBoxW(nullptr, config_err.c_str(), brand::APP_DISPLAY_NAME, MB_OK | MB_ICONERROR);
        return 1;
    }

    state.host_name = GetSingleLabelHostnameUtf8();
    state.host_mdns = state.host_name + ".local";
    state.lan_ip_cached = GetActiveLanIpv4Utf8();
    state.active_view = VIEW_PAIR;

    state.logger.Log(
        "INFO",
        std::string(brand::APP_NAME_UTF8) + " v" + brand::APP_VERSION +
            " starting (port=" + std::to_string(state.config.port) +
            ", lan_ip=" + (state.lan_ip_cached.empty() ? "unavailable" : state.lan_ip_cached) +
            ", first_run=" + (is_first_run ? "true" : "false") + ")");

    // Load bundled .ico assets for window classes and active/paused tray states.
    const int big_cx = GetSystemMetrics(SM_CXICON);
    const int big_cy = GetSystemMetrics(SM_CYICON);
    const int sm_cx = GetSystemMetrics(SM_CXSMICON);
    const int sm_cy = GetSystemMetrics(SM_CYSMICON);

    state.icon_app_big = LoadBundledIcon(hInstance, IDI_APP_ICON, big_cx, big_cy, state.owns_app_big);
    if (!state.icon_app_big) {
        state.icon_app_big = LoadIconW(nullptr, IDI_APPLICATION);
    }
    state.icon_app_small = LoadBundledIcon(hInstance, IDI_APP_ICON, sm_cx, sm_cy, state.owns_app_small);
    if (!state.icon_app_small) {
        state.icon_app_small = state.icon_app_big;
    }
    state.icon_tray_active = LoadBundledIcon(hInstance, IDI_TRAY_ACTIVE, sm_cx, sm_cy, state.owns_tray_active);
    if (!state.icon_tray_active) {
        state.icon_tray_active = state.icon_app_small;
    }
    state.icon_tray_paused = LoadBundledIcon(hInstance, IDI_TRAY_PAUSED, sm_cx, sm_cy, state.owns_tray_paused);
    if (!state.icon_tray_paused) {
        state.icon_tray_paused = state.icon_app_small;
    }

    deskrelay_ui::UiGdiplusGuard gdiplus;
    if (!gdiplus.ok()) {
        state.logger.Log("ERROR", "Failed to initialize GDI+");
        MessageBoxW(nullptr, L"Failed to initialize GDI+.", brand::APP_DISPLAY_NAME, MB_OK | MB_ICONERROR);
        state.DestroyLoadedIcons();
        return 1;
    }

    state.taskbar_created_msg = RegisterWindowMessageW(L"TaskbarCreated");

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = HiddenWindowProc;
    wc.hInstance = hInstance;
    wc.hIcon = state.icon_app_big;
    wc.hIconSm = state.icon_app_small;
    wc.lpszClassName = kWindowClassName;
    if (!RegisterClassExW(&wc)) {
        state.logger.Log("ERROR", "Failed to register hidden window class");
        MessageBoxW(nullptr, L"Failed to register window class.", brand::APP_DISPLAY_NAME, MB_OK | MB_ICONERROR);
        state.DestroyLoadedIcons();
        return 1;
    }

    WNDCLASSEXW pwc{};
    pwc.cbSize = sizeof(pwc);
    pwc.lpfnWndProc = PairingWindowProc;
    pwc.hInstance = hInstance;
    pwc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    pwc.hIcon = state.icon_app_big;
    pwc.hIconSm = state.icon_app_small;
    pwc.lpszClassName = kPairingWindowClassName;
    if (!RegisterClassExW(&pwc)) {
        state.logger.Log("ERROR", "Failed to register onboarding window class");
        MessageBoxW(nullptr, L"Failed to register onboarding window class.", brand::APP_DISPLAY_NAME, MB_OK | MB_ICONERROR);
        state.DestroyLoadedIcons();
        return 1;
    }

    // Hidden top-level window (NOT HWND_MESSAGE) so it receives
    // WM_POWERBROADCAST and TaskbarCreated broadcasts.
    HWND hwnd = CreateWindowExW(
        0,
        kWindowClassName,
        brand::APP_DISPLAY_NAME,
        WS_OVERLAPPED,
        0, 0, 0, 0,
        nullptr,
        nullptr,
        hInstance,
        &state);
    if (!hwnd) {
        state.logger.Log("ERROR", "Failed to create hidden message window");
        MessageBoxW(nullptr, L"Failed to create hidden message window.", brand::APP_DISPLAY_NAME, MB_OK | MB_ICONERROR);
        state.DestroyLoadedIcons();
        return 1;
    }

    AddTrayIcon(state);
    ConfigureRoutes(state);

    std::thread server_thread([&state]() {
        const bool ok = state.server.listen("0.0.0.0", state.config.port);
        if (!ok && !state.shutting_down->load() && state.hwnd) {
            PostMessageW(state.hwnd, WM_APP_LISTEN_FAILED, 0, 0);
        }
    });

    // Always open the dashboard on launch starting at Pair with PC.
    ShowPairingWindow(state, VIEW_PAIR);

    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (state.pairing_hwnd &&
            IsWindowVisible(state.pairing_hwnd) &&
            IsDialogMessageW(state.pairing_hwnd, &msg)) {
            continue;
        }
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    state.shutting_down->store(true);
    state.server.stop();
    if (server_thread.joinable()) {
        server_thread.join();
    }
    RemoveTrayIcon(state);
    state.DestroyLoadedIcons();
    state.logger.Log("INFO", std::string(brand::APP_NAME_UTF8) + " shut down cleanly");
    return static_cast<int>(msg.wParam);
}
