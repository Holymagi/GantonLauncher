# Prompt Siap Pakai untuk AGY (Opus 5.5)

Salin dan tempel teks di bawah ini ke sesi baru AGY Opus 5.5 (letakkan file `SPEC.md`, `manifest.example.json`, dan gambar konsep UI di folder kerja baru `C:\Users\Holymagi\Downloads\GantonLauncher`):

---

```text
You are helping me build **GantonLauncher** (Ganton Project Hub), a brand-new standalone open-source (`GPL-3.0-or-later`, strictly BYOA) native Nintendo Switch (`.nro`) homebrew launcher for my 3 Project Ganton games (CarlNX / GTA:SA PC v1.0, Super3DX+NX / WMMT 3DX+, and a 3rd slot for reborn3DX+).

### Workspace & Hard Rules
1. Work ONLY inside the new standalone folder: `C:\Users\Holymagi\Downloads\GantonLauncher`. NEVER scan other drives or touch `sa_modern`, `CarlNX-Mods`, or `gtasa-nx`.
2. Read `SPEC.md` and `manifest.example.json` first, and use the attached concept image as the visual reference for the 16:9 dashboard layout.
3. Build exclusively for Nintendo Switch using `devkitPro` / `devkitA64` inside MSYS2 Bash (`C:\devkitPro\msys2\usr\bin\bash.exe -lc "..."`) with `export PKG_CONFIG_LIBDIR=/opt/devkitpro/portlibs/switch/lib/pkgconfig` and `cmake -G "Unix Makefiles" -DCMAKE_TOOLCHAIN_FILE=/opt/devkitpro/cmake/devkitA64.cmake ...`.
4. Run all CMake/Make builds strictly in the **foreground** (no background builds).
5. **HorizonOS Guardrails:**
   - Check `appletGetAppletType()` for Full RAM vs Applet Mode.
   - Use `envSetNextLoad()` + clean SDL/libnx teardown for launching `.nro` targets.
   - Always `remove()` before `rename()` on `sdmc:/` (avoid `EEXIST`).
   - Never call `consoleInit()`, `SDL_SetWindowSize()`, or `SDL_SetWindowFullscreen()` after window creation.
   - Strictly BYOA: never bundle or download copyrighted game assets.

### Task for This Session — PHASE 1 ONLY (MVP UI & Chainload)
Before writing any code:
1. Check which devkitPro Switch portlibs are currently installed (`switch-sdl2`, `switch-sdl2_ttf`, `switch-sdl2_image`, `switch-curl`, `switch-mbedtls`, `switch-jansson`, etc.) via MSYS2 `pacman -Q`.
2. Propose a concise Phase 1 implementation plan (exact file list, UI rendering approach, and fallback if any font/asset is needed) and wait for my approval.
3. Do NOT start Phase 2 (Auto-Updater) or Phase 3 (Achievements) until Phase 1 compiles cleanly to `GantonLauncher.nro` and is verified on real Switch hardware / Eden.
```
