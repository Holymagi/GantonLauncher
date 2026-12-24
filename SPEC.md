# GantonLauncher (Ganton Project Hub) — Technical Specification

**Target Platform:** Nintendo Switch (HorizonOS / ARM64 `.nro`)  
**Toolchain:** `devkitPro` (`devkitA64`, `libnx`, `switch-cmake`, `switch-sdl2`, `switch-curl`, `switch-mbedtls`, `switch-zlib`, `switch-libpng`, `switch-freetype`)  
**License:** `GPL-3.0-or-later` — **100% Free, Open-Source, Strictly BYOA (Bring Your Own Assets)**  
**Workspace (Separate Repo):** `C:\Users\Holymagi\Downloads\GantonLauncher` *(NEVER touch or modify `sa_modern` or `CarlNX-Mods`!)*

---

## 1. Purpose & Core Scope
**GantonLauncher** is a lightweight, native Nintendo Switch homebrew launcher hub designed specifically for **Project Ganton** releases (up to 3 flagship slots):
1. **CarlNX** — Native ARM64 port of *GTA: San Andreas* PC v1.0 (`sdmc:/switch/CarlNX/gta_sa.nro` + optional `CarlNX-ASI.nro` for `CarlNX-Mods`).
2. **Super3DX+NX** — *Wangan Midnight Maximum Tune 3DX+* (`sdmc:/switch/Super3DXPlus-NX/`).
3. **Slot #3 (Future / Configurable)** — Reserved for upcoming Project Ganton title (e.g., `reborn3DX+` or next WMMT project).

### Hard Policy Guardrails (Non-Negotiable)
- **Strictly BYOA:** The launcher and its auto-updater MUST NEVER download, bundle, or distribute copyrighted game assets, ROMs, `.nsp` packages, or `prod.keys`.
- **Allowed Update Payloads ONLY:** Official open-source release binaries (`.nro`, `.asi`, `gta_sa.elf.symbols.txt`, and small metadata/manifest JSONs) from official GitHub Releases (`https://github.com/Holymagi/...`).
- **Title Takeover Enforcement:** Check `appletGetAppletType()` on startup. If running in Applet Mode (Album), display a clear red warning pill (`APPLET MODE — HOLD R ON A GAME`) and disable launching high-RAM titles like CarlNX to prevent crashes.

---

## 2. UI / UX Design (PS4 / FiveStation-Inspired 16:9 Console Dashboard)
- **Resolution & Scaling:** Native `1280x720` logical canvas (auto-scales cleanly to `720p` Handheld and `1080p` Docked via SDL2 + OpenGL ES / Hardware Renderer).
- **Input Support:**
  - Full Joy-Con / Pro Controller navigation (D-Pad / Left Stick, `A` Confirm, `B` Back, `X` Check Update, `Y` Toggle Launch Mode, `+` Settings, `L`/`R` quick jump).
  - Native Handheld Touchscreen (`hidGetTouchScreenStates()` / SDL2 touch events) for tapping tiles and buttons.
- **Visual Layout:**
  - **Background:** Deep royal blue to midnight navy animated wave gradient (smooth 60 FPS subtle shader or pre-baked wave layers).
  - **Top Status Bar:**
    - Left: `GANTON LAUNCHER` title + status pill (`FULL RAM` green or `APPLET MODE` red).
    - Right: Wi-Fi status, `sdmc:/` free storage (`statvfs`), battery percentage (`psmGetBatteryChargePercentage`), and local clock.
  - **Active Game Status Pill (below header):**
    - Example: `● GAME SIAP • CarlNX v0.8.1 BETA` (green when required BYOA folders/files exist; amber `ASET BELUM LENGKAP` if missing; red `NRO TIDAK DITEMUKAN` if binary missing).
  - **Main Horizontal Tile Carousel (Center):**
    - **Game Cards (3 Slots):** Selected card scales slightly larger with a glowing white focus border.
    - **Contextual Action Tiles (beside/below game cards):**
      1. **CEK UPDATE:** Checks GitHub Releases / manifest; shows notification badge when newer version is available.
      2. **MODE MOD** *(CarlNX specific)*: Toggles launch target between **Vanilla (`gta_sa.nro`)** and **Modded (`CarlNX-ASI.nro`)**, verifying matching `gta_sa.elf.symbols.txt` before allowing Modded mode.
      3. **PENGATURAN:** Quick editor for basic `settings.ini` values (Control Layout, Deadzone, Gyro, Walkman) + launcher language (`ID` / `EN`).
      4. **DATA & LOG:** BYOA folder health checker (`anim/`, `audio/streams` count, `data/`, `models/`, `text/`) and lightweight viewer for the last lines of `user/carlnx.log`.
      5. **ACHIEVEMENT:** Locked placeholder tile (`COMING SOON — v1.2.1`) ready for Phase 3.
  - **Bottom Control Bar:** Clean Switch button prompts (`(A) MAINKAN`, `(X) CEK UPDATE`, `(Y) VANILLA / ASI`, `(+) PENGATURAN`).

---

## 3. HorizonOS / Switch Technical Requirements & Guardrails
1. **Chainloading `.nro` (`envSetNextLoad`):**
   - Use `libnx`'s `envSetNextLoad(const char* path, const char* argv)` then cleanly exit the main loop (`romfsExit()`, `socketExit()`, SDL teardown, return `0`) so `hbmenu` / `hbl` seamlessly boots the target `.nro`.
   - Pass target `.nro` path as both `path` and quoted `argv` (standard `libnx` convention, e.g., `"sdmc:/switch/CarlNX/gta_sa.nro"`).
2. **Safe Atomic File Replacement (`fsdev` `EEXIST` Guard):**
   - On Nintendo Switch `sdmc:/`, `rename(src, dst)` **fails with `EEXIST`** if `dst` already exists.
   - Updater MUST:
     1. Download to `<target>.tmp`.
     2. Compute and verify SHA-256 (using `mbedtls_sha256` from `switch-mbedtls`) against expected checksum.
     3. Backup or `remove(target)` **only after** SHA-256 passes.
     4. `rename(tmp, target)`. If anything fails, delete `.tmp` and leave the existing `.nro` untouched.
3. **Network & Threading:**
   - Initialize `socketInitializeDefault()` on demand or at boot, tear down cleanly via `socketExit()`.
   - Run HTTP requests (`libcurl` with `CURLOPT_FOLLOWLOCATION`, timeouts, and user-agent `GantonLauncher/0.1`) on a worker thread or non-blocking multi handle so the 60 FPS UI and cancel button (`B`) never freeze.
   - Remember HorizonOS cooperative scheduling: avoid spin-waits; never hold UI mutexes across blocking network or SD I/O.
4. **No Window Resize After Init:**
   - Never call `consoleInit()`, `SDL_SetWindowSize()`, or `SDL_SetWindowFullscreen()` after SDL window creation (avoids `NWindow 0xF59` crash).
5. **Language Standard:**
   - Standalone repo — modern **C++17** (`-std=gnu++17`) is allowed and recommended here (unlike `sa_modern`'s C++98).

---

## 4. Recommended Project Directory Structure
```text
GantonLauncher/
├── CMakeLists.txt                # devkitA64 CMake build producing GantonLauncher.nro
├── romfs/
│   ├── fonts/                    # Clean open-source sans-serif TTF (e.g. Inter / Roboto)
│   ├── icons/                    # Minimalist action icons + Kenney CC0 Switch prompts
│   └── covers/                   # Fallback stylized cover art (100% original / BYOA-safe)
├── src/
│   ├── main.cpp                  # Entry, libnx init/exit, envSetNextLoad handoff
│   ├── app.hpp / app.cpp         # Main 60 FPS loop, input + touch dispatch, state machine
│   ├── config/
│   │   ├── games.hpp / games.cpp # 3-game registry, BYOA asset validator, version detection
│   │   └── settings.hpp / .cpp   # Launcher config + safe CarlNX settings.ini reader/writer
│   ├── net/
│   │   ├── updater.hpp / .cpp    # libcurl GitHub Releases / manifest client + progress
│   │   └── sha256.hpp / .cpp     # mbedtls SHA-256 verification + atomic remove/rename
│   ├── platform/
│   │   └── switch_sys.hpp / .cpp # Applet/Full RAM check, battery, SD free space, clock
│   └── ui/
│       ├── renderer.hpp / .cpp   # SDL2 + font/texture cache + animated blue wave bg
│       ├── dashboard.hpp / .cpp  # Top bar, status pill, horizontal carousel, bottom bar
│       └── modals.hpp / .cpp     # Update progress, BYOA check, Log viewer, Settings modal
├── assets/
│   └── icon.jpg                  # 256x256 NACP icon
├── manifest.example.json         # Example remote update manifest schema
├── SPEC.md                       # This specification
└── README.md                     # Build & usage docs (GPL-3.0, Strictly BYOA)
```

---

## 5. Phased Delivery Plan

### Phase 1 — MVP Dashboard & Chainload (START HERE)
- [ ] CMake + `devkitA64` skeleton compiling cleanly to `GantonLauncher.nro` via MSYS2 (`-G "Unix Makefiles"`).
- [ ] Animated blue wave 16:9 UI (SDL2 + SDL2_ttf + SDL2_image), top status bar (Full RAM check, SD free space, battery, clock), horizontal tile carousel (3 game slots + contextual action tiles), bottom Switch button prompts.
- [ ] Joy-Con / Pro Controller + Handheld Touchscreen navigation.
- [ ] BYOA folder/file validator (`GAME SIAP` / `ASET BELUM LENGKAP` / `NRO TIDAK DITEMUKAN`) for CarlNX & Super3DX+NX.
- [ ] CarlNX launch mode toggle (**Vanilla `gta_sa.nro`** vs **Modded `CarlNX-ASI.nro`** with `.symbols.txt` existence check).
- [ ] Working `envSetNextLoad()` launch + clean exit.
- [ ] Basic `carlnx.log` tail viewer modal + locked `ACHIEVEMENT (Coming Soon — v1.2.1)` tile.

### Phase 2 — Auto-Updater (GitHub Releases / Manifest)
- [ ] `libcurl` + `mbedtls` integration checking `manifest.json` (or GitHub Releases API fallback).
- [ ] Version comparator (SemVer e.g. `0.8.0` < `0.8.1`) & badge indicator on `CEK UPDATE` tile.
- [ ] Non-blocking download with live progress bar (speed, MB downloaded, cancelable with `B`).
- [ ] Mandatory SHA-256 verification + safe Switch atomic replace (`.tmp` → verify → `remove()` → `rename()`).
- [ ] Support updating both `gta_sa.nro` + matching `gta_sa.elf.symbols.txt` as a paired unit (never leave mismatched symbols!).
- [ ] Self-update support for `GantonLauncher.nro` itself.

### Phase 3 — Local Achievement System (Deferred to `v1.2.1`)
- [ ] Local JSON store (`sdmc:/switch/GantonLauncher/achievements.json`) — zero online server required.
- [ ] Optional read-only stat reader for CarlNX `GTASAsf1..8.b` save slots to unlock milestone badges automatically.
- [ ] Trophy / badge showcase UI screen with completion percentage.
