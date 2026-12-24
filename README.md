# GantonLauncher (Ganton Project Hub)

Open-source (`GPL-3.0-or-later`, strictly **BYOA — Bring Your Own Assets**) native Nintendo Switch (`.nro`) homebrew launcher hub for **Project Ganton** titles.

> **Strictly BYOA:** GantonLauncher never bundles, distributes, or downloads copyrighted game assets, ROMs, `.nsp` packages, or keys.

## Supported Slots
1. **CarlNX** — *GTA: San Andreas (PC v1.0)* (`sdmc:/switch/CarlNX/gta_sa.nro` + optional `CarlNX-ASI.nro` with paired `gta_sa.elf.symbols.txt`)
2. **Super3DX+NX** — *WMMT 3DX+* (`sdmc:/switch/Super3DXPlus-NX/Super3DXPlus-NX.nro`)
3. **reborn3DX+** — Reserved future slot (`sdmc:/switch/reborn3DXPlus/reborn3DXPlus.nro`)

## Controls
- **D-Pad / Left Stick:** Navigate carousel & modals
- **L / R:** Jump between game cards and action tiles (or cycle games inside Data & Log)
- **A:** Launch selected game / open tile / install verified update / toggle setting
- **X:** Open Auto-Updater (or refresh `manifest.json` / rescan folders inside Data & Log)
- **Y:** Toggle CarlNX launch mode (`Vanilla` ↔ `ASI`, requires both `CarlNX-ASI.nro` and `gta_sa.elf.symbols.txt`)
- **+:** Open Settings & About modal
- **B:** Cancel active download (cleans `.tmp`) / Close modal
- **−:** Exit to hbmenu
- **Touchscreen:** Tap to focus or activate tiles, bottom prompts, and modal rows

## Custom Covers, Fonts & Manifest URL (Optional)
- Covers: `sdmc:/switch/GantonLauncher/covers/<id>.png` (or `.jpg`) where `<id>` is `carlnx`, `super3dxplus_nx`, or `reborn3dxplus`.
- Font override: `sdmc:/switch/GantonLauncher/font.ttf` (otherwise uses the Switch built-in shared font).
- Manifest URL (`sdmc:/switch/GantonLauncher/launcher.ini`): `manifest_url=https://raw.githubusercontent.com/Holymagi/GantonLauncher/main/manifest.json` (restricted to official `Holymagi` GitHub HTTPS URLs; every binary is SHA-256 verified before atomic `.tmp` swap).

## Building (devkitPro / MSYS2)
Required portlibs: `switch-sdl2`, `switch-sdl2_ttf`, `switch-sdl2_image`, `switch-curl`, `switch-mbedtls`, `switch-jansson`, `switch-zlib`, `switch-cmake`, `switch-tools`, `switch-pkg-config`.

```bash
export PKG_CONFIG_LIBDIR=/opt/devkitpro/portlibs/switch/lib/pkgconfig
cmake -G "Unix Makefiles" -DCMAKE_TOOLCHAIN_FILE=/opt/devkitpro/cmake/Switch.cmake \
      -DCMAKE_BUILD_TYPE=Release -S . -B build
make -C build -j8
```

Output: `build/GantonLauncher.nro` (copy to `sdmc:/switch/GantonLauncher/GantonLauncher.nro`).

## License
Licensed under the GNU General Public License v3.0 or later (`GPL-3.0-or-later`). See [LICENSE](LICENSE) for full terms.
