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


#ifdef _MSC_VER
#pragma comment(lib, "ws2_32.lib")
#pragma comment(lib, "gdi32.lib")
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

constexpr UINT_PTR IDM_PAIR_SETTINGS = 1000;
constexpr UINT_PTR IDM_STATUS = 1001;
constexpr UINT_PTR IDM_COPY_PAIRING = 1002;
constexpr UINT_PTR IDM_TOGGLE_PAUSE = 1003;
constexpr UINT_PTR IDM_OPEN_CONFIG = 1004;
constexpr UINT_PTR IDM_QUIT = 1005;

// Onboarding window view indices
constexpr int VIEW_SHORTCUTS = 0;
constexpr int VIEW_PAIR = 1;
constexpr int VIEW_SUPPORT = 2;

// Top switcher buttons
constexpr int IDC_TAB_SHORTCUTS = 2010;
constexpr int IDC_TAB_PAIR = 2011;
constexpr int IDC_TAB_SUPPORT = 2012;

// View 1: Get Shortcuts
constexpr int IDC_V1_CAPTION = 2101;
constexpr int IDC_V1_NOTE = 2102;
constexpr int IDC_BTN_OPEN_SETUP = 2103;
constexpr int IDC_BTN_NEXT_PAIR = 2104;

// View 2: Pair PC
constexpr int IDC_V2_CAPTION = 2201;
constexpr int IDC_LBL_CONN_STATUS = 2005;
constexpr int IDC_LBL_NETWORK_HINT = 2202;
constexpr int IDC_BTN_COPY_PAIRING = 2001;
constexpr int IDC_BTN_REGEN_TOKEN = 2002;

// View 3: Support & Pro
constexpr int IDC_V3_GRP_EXT = 2301;
constexpr int IDC_V3_EXT_TEXT = 2302;
constexpr int IDC_BTN_COPY_PAIRING_EXT = 2303;
constexpr int IDC_V3_GRP_SUPPORT = 2304;
constexpr int IDC_BTN_OPEN_CONFIG = 2305;
constexpr int IDC_BTN_COPY_DIAG = 2306;
constexpr int IDC_V3_GRP_LICENSE = 2307;
constexpr int IDC_LBL_LICENSE_STATUS = 2006;
constexpr int IDC_EDIT_LICENSE_KEY = 2003;
constexpr int IDC_BTN_ACTIVATE_LICENSE = 2004;
constexpr int IDC_BTN_DEACTIVATE_LICENSE = 2309;
constexpr int IDC_BTN_GET_PRO = 2310;

// Shared feedback label
constexpr int IDC_LBL_FEEDBACK = 2007;
constexpr int IDC_LBL_TIER_SUMMARY = 2308;
constexpr UINT_PTR kFeedbackTimerId = 3001;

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


    // 3-view Onboarding window state (main UI thread only)
    UINT pairing_dpi = 96;
    int active_view = VIEW_PAIR;
    RECT qr_card_rect{};
    RECT tab_rects[3]{};
    std::string pairing_json_cached;
    QrBitmap setup_qr;
    QrBitmap pair_qr;

    HFONT title_font = nullptr;
    HFONT ui_font = nullptr;
    HFONT status_font = nullptr;
    HFONT small_font = nullptr;
    HBRUSH bg_brush = nullptr;
    HBRUSH card_brush = nullptr;
    HBRUSH black_brush = nullptr;
    HBRUSH accent_brush = nullptr;
    HPEN border_pen = nullptr;
    HPEN divider_pen = nullptr;

    std::vector<HWND> view1_ctrls;
    std::vector<HWND> view2_ctrls;
    std::vector<HWND> view3_ctrls;

    HWND btn_tabs[3]{};
    HWND lbl_conn_status = nullptr;
    HWND lbl_network_hint = nullptr;
    HWND lbl_license_status = nullptr;
    HWND lbl_feedback = nullptr;
    HWND edit_license_key = nullptr;
    HWND btn_activate_license = nullptr;
    HWND btn_deactivate_license = nullptr;
    HWND btn_get_pro = nullptr;
    bool feedback_is_error = false;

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

// ==============================================================================
// NATIVE WIN32 3-VIEW ONBOARDING & SETTINGS WINDOW
// ==============================================================================
HFONT CreateScaledFont(UINT dpi, int height_px, int weight) {
    return CreateFontW(
        -ScaleDpi(height_px, dpi),
        0, 0, 0,
        weight,
        FALSE, FALSE, FALSE,
        DEFAULT_CHARSET,
        OUT_DEFAULT_PRECIS,
        CLIP_DEFAULT_PRECIS,
        CLEARTYPE_QUALITY,
        DEFAULT_PITCH | FF_SWISS,
        L"Segoe UI");
}

void CleanupPairingResources(AppState& state) {
    auto delete_font = [](HFONT& f) {
        if (f) { DeleteObject(f); f = nullptr; }
    };
    delete_font(state.title_font);
    delete_font(state.ui_font);
    delete_font(state.status_font);
    delete_font(state.small_font);
    if (state.bg_brush) { DeleteObject(state.bg_brush); state.bg_brush = nullptr; }
    if (state.card_brush) { DeleteObject(state.card_brush); state.card_brush = nullptr; }
    if (state.black_brush) { DeleteObject(state.black_brush); state.black_brush = nullptr; }
    if (state.accent_brush) { DeleteObject(state.accent_brush); state.accent_brush = nullptr; }
    if (state.border_pen) { DeleteObject(state.border_pen); state.border_pen = nullptr; }
    if (state.divider_pen) { DeleteObject(state.divider_pen); state.divider_pen = nullptr; }
    state.view1_ctrls.clear();
    state.view2_ctrls.clear();
    state.view3_ctrls.clear();
    for (int i = 0; i < 3; ++i) {
        state.btn_tabs[i] = nullptr;
    }
    state.lbl_conn_status = nullptr;
    state.lbl_network_hint = nullptr;
    state.lbl_license_status = nullptr;
    state.lbl_feedback = nullptr;
    state.edit_license_key = nullptr;
    state.btn_activate_license = nullptr;
    state.btn_deactivate_license = nullptr;
    state.btn_get_pro = nullptr;
}

void SetPairingFeedback(AppState& state,
                        const std::wstring& message,
                        bool is_error = false,
                        UINT timeout_ms = 3200) {
    if (!state.pairing_hwnd || !state.lbl_feedback) {
        return;
    }
    state.feedback_is_error = is_error;
    SetWindowTextW(state.lbl_feedback, message.c_str());
    InvalidateRect(state.lbl_feedback, nullptr, TRUE);
    KillTimer(state.pairing_hwnd, kFeedbackTimerId);
    if (timeout_ms > 0) {
        SetTimer(state.pairing_hwnd, kFeedbackTimerId, timeout_ms, nullptr);
    }
}

void RefreshLicenseControls(AppState& state) {
    (void)state;
    return;
}


void RefreshPairingStatusLabels(AppState& state) {
    if (!state.pairing_hwnd) {
        return;
    }
    if (state.lbl_conn_status) {
        std::string conn_utf8;
        if (state.bind_failed.load()) {
            conn_utf8 = "Port " + std::to_string(state.config.port) + " failed to bind";
        } else if (state.paused.load()) {
            conn_utf8 = "Paused";
        } else {
            const std::string ip_display =
                state.lan_ip_cached.empty() ? "unavailable" : state.lan_ip_cached;
            conn_utf8 = "Running on " + state.host_mdns + ":" +
                        std::to_string(state.config.port) + "  |  IP: " + ip_display;
        }
        SetWindowTextW(state.lbl_conn_status, Utf8ToWide(conn_utf8).c_str());
    }
    if (state.lbl_network_hint) {
        std::wstring hint;
        if (state.bind_failed.load()) {
            hint = L"Port " + std::to_wstring(state.config.port) +
                   L" is already in use or blocked. Change 'port' in config.json and restart.";
        } else if (state.lan_ip_cached.empty()) {
            hint = L"No active LAN IPv4 found. Confirm Wi-Fi is connected and set to Private network in Windows Firewall.";
        }
        SetWindowTextW(state.lbl_network_hint, hint.c_str());
        if (state.active_view == VIEW_PAIR) {
            ShowWindow(state.lbl_network_hint, hint.empty() ? SW_HIDE : SW_SHOW);
        } else {
            ShowWindow(state.lbl_network_hint, SW_HIDE);
        }
        InvalidateRect(state.lbl_network_hint, nullptr, TRUE);
    }
    RefreshLicenseControls(state);
}

void RefreshPairingQr(AppState& state) {
    state.pairing_json_cached = state.BuildCurrentPairingJson();
    state.pair_qr.Encode(state.pairing_json_cached);
    RefreshPairingStatusLabels(state);
    if (state.pairing_hwnd && state.active_view == VIEW_PAIR) {
        InvalidateRect(state.pairing_hwnd, &state.qr_card_rect, FALSE);
    }
}

void SwitchOnboardingView(AppState& state, int view_index) {
    if (view_index == VIEW_SHORTCUTS) {
        view_index = VIEW_PAIR;
    }
    if (view_index < VIEW_PAIR || view_index > VIEW_SUPPORT) {
        return;
    }
    state.active_view = view_index;
    auto toggle_group = [](const std::vector<HWND>& ctrls, bool show) {
        for (HWND h : ctrls) {
            if (h) {
                ShowWindow(h, show ? SW_SHOW : SW_HIDE);
            }
        }
    };
    toggle_group(state.view1_ctrls, view_index == VIEW_SHORTCUTS);
    toggle_group(state.view2_ctrls, view_index == VIEW_PAIR);
    toggle_group(state.view3_ctrls, view_index == VIEW_SUPPORT);

    for (int i = 0; i < 3; ++i) {
        if (state.btn_tabs[i]) {
            SendMessageW(
                state.btn_tabs[i],
                WM_SETFONT,
                reinterpret_cast<WPARAM>((i == view_index) ? state.status_font : state.ui_font),
                TRUE);
        }
    }

    if (view_index == VIEW_PAIR) {
        RefreshPairingQr(state);
    } else {
        RefreshPairingStatusLabels(state);
    }
    if (state.pairing_hwnd) {
        InvalidateRect(state.pairing_hwnd, nullptr, TRUE);
    }
}


void PaintQrPanel(AppState& state, HDC hdc, const QrBitmap& qr) {
    const RECT& card = state.qr_card_rect;
    FillRect(hdc, &card, state.card_brush);

    HPEN old_pen = static_cast<HPEN>(SelectObject(hdc, state.border_pen));
    HBRUSH old_brush = static_cast<HBRUSH>(SelectObject(hdc, GetStockObject(NULL_BRUSH)));
    Rectangle(hdc, card.left, card.top, card.right, card.bottom);
    SelectObject(hdc, old_brush);
    SelectObject(hdc, old_pen);

    if (!qr.valid || qr.size <= 0) {
        SetBkMode(hdc, TRANSPARENT);
        HFONT old_font = static_cast<HFONT>(SelectObject(hdc, state.ui_font));
        RECT txt = card;
        DrawTextW(hdc, L"QR unavailable", -1, &txt, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        SelectObject(hdc, old_font);
        return;
    }

    constexpr int kQuietZone = 4;
    const int total_modules = qr.size + 2 * kQuietZone;
    const int avail_w = (card.right - card.left) - 4;
    const int avail_h = (card.bottom - card.top) - 4;
    const int avail = (avail_w < avail_h) ? avail_w : avail_h;
    const int module_px = avail / total_modules;
    if (module_px <= 0) {
        return;
    }

    const int draw_size = total_modules * module_px;
    const int origin_x = card.left + ((card.right - card.left) - draw_size) / 2 + kQuietZone * module_px;
    const int origin_y = card.top + ((card.bottom - card.top) - draw_size) / 2 + kQuietZone * module_px;

    for (int y = 0; y < qr.size; ++y) {
        for (int x = 0; x < qr.size; ++x) {
            if (qr.modules[static_cast<size_t>(y * qr.size + x)] != 0) {
                RECT mod{
                    origin_x + x * module_px,
                    origin_y + y * module_px,
                    origin_x + (x + 1) * module_px,
                    origin_y + (y + 1) * module_px
                };
                FillRect(hdc, &mod, state.black_brush);
            }
        }
    }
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
            auto S = [dpi](int v) { return ScaleDpi(v, dpi); };

            state->title_font = CreateScaledFont(dpi, 16, FW_SEMIBOLD);
            state->ui_font = CreateScaledFont(dpi, 13, FW_NORMAL);
            state->status_font = CreateScaledFont(dpi, 13, FW_SEMIBOLD);
            state->small_font = CreateScaledFont(dpi, 12, FW_NORMAL);
            state->bg_brush = CreateSolidBrush(RGB(245, 246, 248));
            state->card_brush = CreateSolidBrush(RGB(255, 255, 255));
            state->black_brush = CreateSolidBrush(RGB(15, 23, 42));
            state->accent_brush = CreateSolidBrush(RGB(14, 165, 233));
            state->border_pen = CreatePen(PS_SOLID, 1, RGB(215, 219, 224));
            state->divider_pen = CreatePen(PS_SOLID, 1, RGB(222, 226, 232));

            auto set_font = [](HWND ctrl, HFONT font) {
                if (ctrl && font) {
                    SendMessageW(ctrl, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
                }
            };

            auto add_ctrl = [&](std::vector<HWND>* group,
                                DWORD ex_style,
                                const wchar_t* cls,
                                const wchar_t* text,
                                DWORD style,
                                int x, int y, int w, int h,
                                int id,
                                HFONT font) -> HWND {
                HWND ctrl = CreateWindowExW(
                    ex_style, cls, text, style,
                    S(x), S(y), S(w), S(h),
                    hwnd,
                    (id != 0) ? reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)) : nullptr,
                    state->hInstance, nullptr);
                set_font(ctrl, font);
                if (group && ctrl) {
                    group->push_back(ctrl);
                }
                return ctrl;
            };

            // Core open-source build: clean 2-view switcher (Pair PC / Support)
            state->tab_rects[VIEW_PAIR] = RECT{ S(24), S(12), S(224), S(44) };
            state->btn_tabs[VIEW_PAIR] = add_ctrl(
                nullptr, 0, L"BUTTON", L"1. Pair PC",
                WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                24, 12, 200, 32, IDC_TAB_PAIR, state->ui_font);
            state->tab_rects[VIEW_SUPPORT] = RECT{ S(236), S(12), S(436), S(44) };
            state->btn_tabs[VIEW_SUPPORT] = add_ctrl(
                nullptr, 0, L"BUTTON", L"2. Support",
                WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                236, 12, 200, 32, IDC_TAB_SUPPORT, state->ui_font);

            state->qr_card_rect = RECT{ S(95), S(68), S(365), S(338) };

            // ---------------- VIEW 2: Pair PC ----------------
            add_ctrl(
                &state->view2_ctrls, 0, L"STATIC",
                L"Open the 'Pair PC' Shortcut on iPhone and scan this QR code.",
                WS_CHILD | SS_CENTER,
                28, 352, 404, 24, IDC_V2_CAPTION, state->status_font);
            state->lbl_conn_status = add_ctrl(
                &state->view2_ctrls, 0, L"STATIC", L"",
                WS_CHILD | SS_CENTER,
                16, 384, 428, 22, IDC_LBL_CONN_STATUS, state->ui_font);
            state->lbl_network_hint = add_ctrl(
                &state->view2_ctrls, 0, L"STATIC", L"",
                WS_CHILD | SS_CENTER,
                24, 412, 412, 48, IDC_LBL_NETWORK_HINT, state->small_font);
            add_ctrl(
                &state->view2_ctrls, 0, L"BUTTON", L"Copy Pairing JSON",
                WS_CHILD | WS_TABSTOP | BS_PUSHBUTTON,
                24, 474, 200, 36, IDC_BTN_COPY_PAIRING, state->ui_font);
            add_ctrl(
                &state->view2_ctrls, 0, L"BUTTON", L"Regenerate Token",
                WS_CHILD | WS_TABSTOP | BS_PUSHBUTTON,
                236, 474, 200, 36, IDC_BTN_REGEN_TOKEN, state->ui_font);

            // ---------------- VIEW 2 (Core): Support ----------------
            add_ctrl(
                &state->view3_ctrls, 0, L"BUTTON", L"Support & Privacy",
                WS_CHILD | BS_GROUPBOX,
                20, 76, 420, 148, IDC_V3_GRP_SUPPORT, state->status_font);
            add_ctrl(
                &state->view3_ctrls, 0, L"STATIC",
                L"Open-source Core Edition: zero-cloud LAN UTF-8 text clipboard sync with constant-time bearer auth and privacy-safe operational logging.",
                WS_CHILD | SS_LEFT,
                36, 108, 388, 52, IDC_V3_EXT_TEXT, state->ui_font);
            add_ctrl(
                &state->view3_ctrls, 0, L"BUTTON", L"Open Config Folder",
                WS_CHILD | WS_TABSTOP | BS_PUSHBUTTON,
                36, 168, 186, 36, IDC_BTN_OPEN_CONFIG, state->ui_font);
            add_ctrl(
                &state->view3_ctrls, 0, L"BUTTON", L"Copy Diagnostics",
                WS_CHILD | WS_TABSTOP | BS_PUSHBUTTON,
                238, 168, 186, 36, IDC_BTN_COPY_DIAG, state->ui_font);

            // Shared bottom feedback label
            state->lbl_feedback = add_ctrl(
                nullptr, 0, L"STATIC", L"",
                WS_CHILD | WS_VISIBLE | SS_CENTER,
                24, 534, 412, 36, IDC_LBL_FEEDBACK, state->small_font);

            RefreshPairingQr(*state);
            SwitchOnboardingView(*state, state->active_view);
            return 0;
        }

        case WM_ERASEBKGND: {
            RECT rc{};
            GetClientRect(hwnd, &rc);
            FillRect(reinterpret_cast<HDC>(wParam), &rc, state->bg_brush);
            return 1;
        }

        case WM_CTLCOLORSTATIC: {
            HDC hdc = reinterpret_cast<HDC>(wParam);
            HWND ctrl = reinterpret_cast<HWND>(lParam);
            SetBkMode(hdc, TRANSPARENT);
            if (ctrl == state->lbl_network_hint) {
                SetTextColor(
                    hdc,
                    state->bind_failed.load() ? RGB(185, 28, 28) : RGB(180, 83, 9));
            } else if (ctrl == state->lbl_feedback) {
                SetTextColor(
                    hdc,
                    state->feedback_is_error ? RGB(185, 28, 28) : RGB(15, 118, 110));
            } else {
                SetTextColor(hdc, RGB(28, 30, 33));
            }
            return reinterpret_cast<LRESULT>(state->bg_brush);
        }

        case WM_PAINT: {
            PAINTSTRUCT ps{};
            HDC hdc = BeginPaint(hwnd, &ps);
            const UINT dpi = state->pairing_dpi;

            RECT client{};
            GetClientRect(hwnd, &client);

            // Subtle header divider line
            const int div_y = ScaleDpi(52, dpi);
            HPEN old_pen = static_cast<HPEN>(SelectObject(hdc, state->divider_pen));
            MoveToEx(hdc, 0, div_y, nullptr);
            LineTo(hdc, client.right, div_y);
            SelectObject(hdc, old_pen);

            // Active switcher underline bar
            if (state->active_view >= 0 && state->active_view < 3) {
                const RECT& tr = state->tab_rects[state->active_view];
                RECT bar{ tr.left, tr.bottom + ScaleDpi(2, dpi), tr.right, tr.bottom + ScaleDpi(6, dpi) };
                FillRect(hdc, &bar, state->accent_brush);
            }

            // Render QR panel only on Views 1 & 2
            if (state->active_view == VIEW_SHORTCUTS) {
                PaintQrPanel(*state, hdc, state->setup_qr);
            } else if (state->active_view == VIEW_PAIR) {
                PaintQrPanel(*state, hdc, state->pair_qr);
            }

            EndPaint(hwnd, &ps);
            return 0;
        }

        case WM_TIMER:
            if (wParam == kFeedbackTimerId) {
                KillTimer(hwnd, kFeedbackTimerId);
                if (state->lbl_feedback) {
                    SetWindowTextW(state->lbl_feedback, L"");
                }
            }
            return 0;

        case WM_COMMAND:
            switch (LOWORD(wParam)) {
                case IDC_TAB_SHORTCUTS:
                    SwitchOnboardingView(*state, VIEW_PAIR);
                    return 0;
                case IDC_TAB_PAIR:
                case IDC_BTN_NEXT_PAIR:
                    SwitchOnboardingView(*state, VIEW_PAIR);
                    return 0;
                case IDC_TAB_SUPPORT:
                    SwitchOnboardingView(*state, VIEW_SUPPORT);
                    return 0;
                case IDC_BTN_COPY_PAIRING:
                case IDC_BTN_COPY_PAIRING_EXT: {
                    const std::string json = state->BuildCurrentPairingJson();
                    state->pairing_json_cached = json;
                    if (WriteUnicodeTextToClipboard(state->hwnd, json, &state->logger)) {
                        SetPairingFeedback(*state, L"Pairing JSON copied to clipboard.");
                    } else {
                        MessageBoxW(
                            hwnd,
                            L"Unable to access the clipboard right now. Please try again.",
                            brand::APP_DISPLAY_NAME,
                            MB_OK | MB_ICONWARNING);
                    }
                    return 0;
                }
                case IDC_BTN_REGEN_TOKEN: {
                    std::wstring err_msg;
                    if (state->RegenerateToken(err_msg)) {
                        RefreshPairingQr(*state);
                        SetPairingFeedback(*state, L"New token generated and QR updated.");
                    } else {
                        MessageBoxW(hwnd, err_msg.c_str(), brand::APP_DISPLAY_NAME, MB_OK | MB_ICONERROR);
                    }
                    return 0;
                }
                case IDC_BTN_OPEN_CONFIG:
                    ShellExecuteW(
                        state->hwnd,
                        L"open",
                        state->config_dir.c_str(),
                        nullptr,
                        nullptr,
                        SW_SHOWNORMAL);
                    return 0;
                case IDC_BTN_COPY_DIAG: {
                    const std::string diag = state->BuildDiagnostics();
                    if (WriteUnicodeTextToClipboard(state->hwnd, diag, &state->logger)) {
                        SetPairingFeedback(*state, L"Diagnostics copied to clipboard (tokens redacted).");
                    } else {
                        MessageBoxW(
                            hwnd,
                            L"Unable to access the clipboard right now. Please try again.",
                            brand::APP_DISPLAY_NAME,
                            MB_OK | MB_ICONWARNING);
                    }
                    return 0;
                }
                default:
                    break;
            }
            break;

        case WM_CLOSE:
            ShowWindow(hwnd, SW_HIDE);
            return 0;

        case WM_DESTROY:
            KillTimer(hwnd, kFeedbackTimerId);
            CleanupPairingResources(*state);
            state->pairing_hwnd = nullptr;
            return 0;

        default:
            break;
    }

    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

void ShowPairingWindow(AppState& state, int preferred_view) {
    if (preferred_view >= VIEW_SHORTCUTS && preferred_view <= VIEW_SUPPORT) {
        state.active_view = preferred_view;
    }

    if (!state.pairing_hwnd) {
        constexpr DWORD kStyle = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
        const UINT sys_dpi = QueryWindowDpi(nullptr);
        RECT rc{ 0, 0, ScaleDpi(460, sys_dpi), ScaleDpi(600, sys_dpi) };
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
                L"Use 'Support & Pro' to open the config folder or copy diagnostics.";
            MessageBoxW(state->pairing_hwnd, werr.c_str(), brand::APP_DISPLAY_NAME, MB_OK | MB_ICONERROR);
            return 0;
        }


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

    if (is_first_run) {
        ShowPairingWindow(state, VIEW_PAIR);
    }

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
