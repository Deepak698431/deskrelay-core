# DeskRelay Core

A high-performance, local-first C++17 Win32 System Tray HTTP server for zero-cloud LAN UTF-8 clipboard sync with QR code pairing, constant-time bearer authentication, and privacy-safe operational logging.

Repository: https://github.com/Deepak698431/deskrelay-core

---

## Architecture

```text
[ Local-Network Client (LAN / Wi-Fi) ]
        |
        |  HTTP on LAN (Default port 47832)
        |  Header: X-Auth-Token: <token>  OR  Authorization: Bearer <token>
        v
+-------------------------------------------------------------------+
|  DeskRelay Core (Win32 x64, wWinMain, Single Instance)            |
|                                                                   |
|  Main Thread (Win32 Message Loop)                                 |
|   +-- Hidden top-level HWND (clipboard owner & tray callbacks)    |
|   +-- 2-View Native UI (Pair PC QR / Support & Diagnostics)       |
|   +-- Shell_NotifyIconW (tray_active.ico / tray_paused.ico)       |
|   +-- Handles TaskbarCreated & WM_POWERBROADCAST                  |
|                                                                   |
|  Server Thread (cpp-httplib / httplib.h)                          |
|   +-- Pre-routing gate: constant-time auth (401) & pause (503)    |
|   +-- GET  /health (unauthenticated connectivity check)           |
|   +-- POST /push   (UTF-8 text -> CF_UNICODETEXT)                 |
|   +-- GET  /pull   (CF_UNICODETEXT / CF_TEXT -> UTF-8)            |
|   +-- Privacy-safe rolling log (%LOCALAPPDATA%\DeskRelay\app.log) |
+-------------------------------------------------------------------+
```

---

## Security & Threat Model

- **Zero cloud servers or telemetry:** All traffic stays strictly on your local network (`0.0.0.0:<port>`).
- **Strong local bearer auth:** Generates a 32-byte cryptographically random hex token via Windows CNG (`BCryptGenRandom`) and validates every sync request in constant time.
- **No wildcard CORS:** Browser origins cannot silently scrape your clipboard.
- **Privacy-safe logging:** `app.log` (512 KB rolling) records only operational metadata (startup/shutdown, wake events, clipboard lock retries, and HTTP `method path -> status`) — never clipboard contents or auth tokens. **Copy Diagnostics** redacts any hex strings >= 32 characters.
- **Trust boundary:** Designed for private home or office Wi-Fi networks (plaintext HTTP over LAN). Use a trusted private network or VPN/TLS tunnel on untrusted networks.

---

## Quick Start

```powershell
git clone https://github.com/Deepak698431/deskrelay-core.git
cd deskrelay-core
```

### Build (MinGW-w64)

```powershell
windres resources.rc -O coff -o resources.o
g++ server.cpp qrcodegen.cpp resources.o -o DeskRelay-Core.exe -std=c++17 -DDESKRELAY_CORE_ONLY -O2 -s -mwindows -municode -Wall -Wextra -Werror -pthread -lws2_32 -lgdiplus -ldwmapi -lgdi32 -lole32 -lshell32 -lbcrypt -luuid
```

### Build (MSVC Developer Command Prompt)

```powershell
rc /fo resources.res resources.rc
cl /std:c++17 /W4 /EHsc /O2 /DUNICODE /D_UNICODE /DDESKRELAY_CORE_ONLY server.cpp qrcodegen.cpp resources.res /Fe:DeskRelay-Core.exe /link /SUBSYSTEM:WINDOWS ws2_32.lib gdiplus.lib dwmapi.lib gdi32.lib ole32.lib shell32.lib bcrypt.lib uuid.lib
```

---

## Benchmarks

Run locally while `DeskRelay-Core.exe` is active:

```powershell
.\bench\benchmark.ps1 -Iterations 100
```

<!-- BENCHMARKS_START -->
| Endpoint | Payload | Min (ms) | p50 (ms) | p95 (ms) | p99 (ms) |
|---|---|---:|---:|---:|---:|
| `GET /health` | 13 B | 1.44 | 12.79 | 32.59 | 42.27 |
| `POST /push` | 1023 B UTF-8 | 12.99 | 14.42 | 47.3 | 64.21 |
| `GET /pull` | 1023 B UTF-8 | 12.82 | 14.11 | 37.37 | 59.19 |

_Measured over localhost HTTP keep-alive (50 iterations after 5-request warmup). Stripped Core binary: **737 KB** (`-DDESKRELAY_CORE_ONLY -O2 -s`)._
<!-- BENCHMARKS_END -->

---

## License

MIT — see [LICENSE](LICENSE).