#ifndef DESKRELAY_LOGGER_HPP
#define DESKRELAY_LOGGER_HPP

#include <windows.h>

#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <sstream>
#include <string>
#include <vector>

#include "brand_config.hpp"

namespace deskrelay {

struct DiagnosticsInfo {
    std::string host_name;
    std::string host_mdns;
    std::string lan_ip;
    int port = 0;
    bool paused = false;
    std::string license_tier = "Free";
};

// Privacy-safe rolling file logger.
// Logs ONLY operational metadata (lifecycle, route + status, lock retries,
// power wake, migration). Never pass clipboard data, images, URLs, anchor
// text, tokens, or license keys.
class RollingLogger {
public:
    static constexpr LONGLONG kMaxLogBytes = 512LL * 1024LL; // 512 KB
    static constexpr size_t kTailLineCount = 40;

    void Initialize(const std::wstring& data_dir) {
        std::lock_guard<std::mutex> guard(mutex_);
        log_path_ = data_dir + L"\\app.log";
        old_log_path_ = data_dir + L"\\app.log.old";
    }

    void Log(const std::string& level, const std::string& message) {
        std::lock_guard<std::mutex> guard(mutex_);
        if (log_path_.empty()) {
            return;
        }
        RotateIfNeededLocked();

        SYSTEMTIME st{};
        GetLocalTime(&st);
        char ts[32]{};
        std::snprintf(
            ts,
            sizeof(ts),
            "%04u-%02u-%02u %02u:%02u:%02u",
            st.wYear, st.wMonth, st.wDay,
            st.wHour, st.wMinute, st.wSecond);

        const std::string safe_msg = RedactLongHex(SanitizeSingleLine(message));
        const std::string line = std::string("[") + ts + "] [" + level + "] " + safe_msg + "\r\n";

        HANDLE hFile = CreateFileW(
            log_path_.c_str(),
            FILE_APPEND_DATA,
            FILE_SHARE_READ,
            nullptr,
            OPEN_ALWAYS,
            FILE_ATTRIBUTE_NORMAL,
            nullptr);
        if (hFile == INVALID_HANDLE_VALUE) {
            return;
        }
        DWORD written = 0;
        WriteFile(hFile, line.data(), static_cast<DWORD>(line.size()), &written, nullptr);
        CloseHandle(hFile);
    }

    std::string BuildDiagnosticsSummary(const DiagnosticsInfo& info) const {
        std::ostringstream oss;
        oss << brand::APP_NAME_UTF8 << " Diagnostics\r\n"
            << "======================\r\n"
            << "App Version : " << brand::APP_VERSION << "\r\n"
            << "Windows     : " << QueryWindowsBuildInfo() << "\r\n"
            << "Hostname    : " << (info.host_name.empty() ? "unknown" : info.host_name) << "\r\n"
            << "mDNS Host   : " << (info.host_mdns.empty() ? "unknown" : info.host_mdns) << "\r\n"
            << "Active IPv4 : " << (info.lan_ip.empty() ? "unavailable" : info.lan_ip) << "\r\n"
            << "Bound Port  : " << info.port << "\r\n"
            << "Sync State  : " << (info.paused ? "Paused" : "Running") << "\r\n"
            << "License Tier: " << (info.license_tier.empty() ? "Free" : info.license_tier) << "\r\n"
            << "\r\n"
            << "Recent Log (last " << kTailLineCount << " lines, secrets redacted):\r\n"
            << "------------------------------------------------\r\n";

        std::string tail;
        {
            std::lock_guard<std::mutex> guard(mutex_);
            tail = ReadTailLinesLocked(kTailLineCount);
        }
        if (tail.empty()) {
            oss << "(no log entries yet)\r\n";
        } else {
            oss << tail;
            if (tail.back() != '\n') {
                oss << "\r\n";
            }
        }
        return oss.str();
    }

    static std::string RedactLongHex(const std::string& input) {
        std::string out;
        out.reserve(input.size());
        size_t i = 0;
        while (i < input.size()) {
            if (std::isxdigit(static_cast<unsigned char>(input[i]))) {
                size_t j = i;
                while (j < input.size() && std::isxdigit(static_cast<unsigned char>(input[j]))) {
                    ++j;
                }
                if ((j - i) >= 32) {
                    out += "[REDACTED]";
                } else {
                    out.append(input, i, j - i);
                }
                i = j;
            } else {
                out.push_back(input[i]);
                ++i;
            }
        }
        return out;
    }

private:
    static std::string SanitizeSingleLine(const std::string& input) {
        std::string out;
        out.reserve(input.size());
        for (unsigned char ch : input) {
            if (ch == '\r' || ch == '\n' || ch == '\t') {
                out.push_back(' ');
            } else if (ch >= 0x20 && ch != 0x7F) {
                out.push_back(static_cast<char>(ch));
            }
        }
        return out;
    }

    static std::string QueryWindowsBuildInfo() {
        struct LocalOsVersionInfoW {
            ULONG dwOSVersionInfoSize;
            ULONG dwMajorVersion;
            ULONG dwMinorVersion;
            ULONG dwBuildNumber;
            ULONG dwPlatformId;
            WCHAR szCSDVersion[128];
        };
        using RtlGetVersionFn = LONG(WINAPI*)(LocalOsVersionInfoW*);

        HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
        if (!ntdll) {
            return "unknown";
        }
        const FARPROC proc = GetProcAddress(ntdll, "RtlGetVersion");
        RtlGetVersionFn fn = nullptr;
        static_assert(sizeof(fn) == sizeof(proc), "Function pointer size mismatch");
        std::memcpy(&fn, &proc, sizeof(fn));
        if (!fn) {
            return "unknown";
        }
        LocalOsVersionInfoW ver{};
        ver.dwOSVersionInfoSize = sizeof(ver);
        if (fn(&ver) != 0) {
            return "unknown";
        }
        std::ostringstream oss;
        oss << ver.dwMajorVersion << "." << ver.dwMinorVersion
            << " (Build " << ver.dwBuildNumber << ")";
        return oss.str();
    }

    void RotateIfNeededLocked() {
        HANDLE hFile = CreateFileW(
            log_path_.c_str(),
            GENERIC_READ,
            FILE_SHARE_READ | FILE_SHARE_WRITE,
            nullptr,
            OPEN_EXISTING,
            FILE_ATTRIBUTE_NORMAL,
            nullptr);
        if (hFile == INVALID_HANDLE_VALUE) {
            return;
        }
        LARGE_INTEGER size{};
        const bool ok = GetFileSizeEx(hFile, &size) != FALSE;
        CloseHandle(hFile);
        if (ok && size.QuadPart >= kMaxLogBytes) {
            MoveFileExW(
                log_path_.c_str(),
                old_log_path_.c_str(),
                MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
        }
    }

    std::string ReadTailLinesLocked(size_t max_lines) const {
        if (log_path_.empty()) {
            return {};
        }
        HANDLE hFile = CreateFileW(
            log_path_.c_str(),
            GENERIC_READ,
            FILE_SHARE_READ | FILE_SHARE_WRITE,
            nullptr,
            OPEN_EXISTING,
            FILE_ATTRIBUTE_NORMAL,
            nullptr);
        if (hFile == INVALID_HANDLE_VALUE) {
            return {};
        }
        LARGE_INTEGER size{};
        if (!GetFileSizeEx(hFile, &size) || size.QuadPart <= 0) {
            CloseHandle(hFile);
            return {};
        }
        constexpr LONGLONG kMaxReadBytes = 64LL * 1024LL;
        LONGLONG offset = (size.QuadPart > kMaxReadBytes) ? (size.QuadPart - kMaxReadBytes) : 0;
        DWORD to_read = static_cast<DWORD>(size.QuadPart - offset);
        if (offset > 0) {
            LARGE_INTEGER li{};
            li.QuadPart = offset;
            SetFilePointerEx(hFile, li, nullptr, FILE_BEGIN);
        }
        std::string buf(to_read, '\0');
        DWORD read_bytes = 0;
        const bool ok = ReadFile(hFile, &buf[0], to_read, &read_bytes, nullptr) != FALSE;
        CloseHandle(hFile);
        if (!ok || read_bytes == 0) {
            return {};
        }
        buf.resize(read_bytes);

        std::vector<std::string> lines;
        std::istringstream iss(buf);
        std::string line;
        while (std::getline(iss, line)) {
            if (!line.empty() && line.back() == '\r') {
                line.pop_back();
            }
            if (!line.empty()) {
                lines.push_back(RedactLongHex(line));
            }
        }
        size_t start = (lines.size() > max_lines) ? (lines.size() - max_lines) : 0;
        std::ostringstream out;
        for (size_t i = start; i < lines.size(); ++i) {
            out << lines[i] << "\r\n";
        }
        return out.str();
    }

    mutable std::mutex mutex_;
    std::wstring log_path_;
    std::wstring old_log_path_;
};

} // namespace deskrelay

#endif // DESKRELAY_LOGGER_HPP
