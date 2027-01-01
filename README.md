# GantonLauncher (Ganton Project Hub) — v0.5.0

Open-source (`GPL-3.0-or-later`, strictly **BYOA — Bring Your Own Assets**) native Nintendo Switch (`.nro`) homebrew launcher hub for **Project Ganton** titles.

> **Strictly BYOA:** GantonLauncher never bundles, distributes, or downloads copyrighted game assets, ROMs, `.nsp` packages, or encryption keys.

## Supported Slots
1. **CarlNX** — *GTA: San Andreas (PC v1.0)* (`sdmc:/switch/CarlNX/gta_sa.nro` + optional ASI Loader in `sdmc:/switch/CarlNX-ASI/CarlNX-ASI.nro` with paired `gta_sa.elf.symbols.txt`)
2. **GTA: Vice City** — *reVC*, installed manually (`sdmc:/switch/reVC/reVC.nro`)
3. **LibertyNX** — *GTA III* (`sdmc:/switch/LibertyNX/LibertyNX.nro`). Needs your own `anim`, `audio`, `data`, `models`, `text` and `txd` folders from GTA III for PC in the same folder. An older `gta3-nx` or `re3` folder is no longer detected and is never changed: copy the game files from it, then get `LibertyNX.nro` in the launcher or from its [releases](https://github.com/Holymagi/LibertyNX/releases).
4. **Super3DX+NX** — *WMMT 3DX+* (`sdmc:/switch/Super3DXPlus-NX/Super3DXPlus-NX.nro`)
5. **reborn3DX+** — Upcoming Project Ganton slot (`sdmc:/switch/reborn3DXPlus/reborn3DXPlus.nro`)
6. **+ Game Custom** — User-added homebrew `.nro` entries in `sdmc:/switch/GantonLauncher/custom/`

## Key Features (v0.5.0)
- **SteamOS + Nintendo Switch Native 16:9 Glassmorphic UI:** Cached obsidian + ambient emerald glow renderer (`60 FPS` on handheld Switch), unified `TopBar` (`L/R` Home tabs & sub-screen breadcrumbs + hardware status pill) and `FooterBar` (color-coded Switch prompts).
- **Beranda & Game Detail (`Beranda > CarlNX`):** Dynamic panoramic hero banners, horizontal game carousel, per-game OTA verification pill, non-blocking firmware/environment warning banner, and `Aktivitas / Galeri / Pembaruan / Info Game` sub-tabs with `Sesi Terakhir` log parsing.
- **Music Player & Custom Background Music (`Beranda > Musik`):** Put your own `.mp3`, `.ogg`, `.wav`, `.flac` or `.opus` files in `sdmc:/switch/GantonLauncher/music/` (album subfolders are fine) and they replace the built-in menu track; the last song is remembered. A second tab plays the CarlNX `User Tracks` folder (`user_tracks_dir` in `launcher.ini`). Unreadable files are skipped, and the built-in track returns when the folder is empty.
- **Album Art:** Covers come from the song's own tags, then from `<song>.jpg/.png` or `cover.*` / `folder.*` next to it, then (optional, can be switched off in Settings > Audio & Music) from MusicBrainz and the Cover Art Archive. The online step sends only the artist, title and album name, needs no API key, and stores its results in `cache/album_art/`.
- **Fullscreen Photo Gallery (`Beranda > Galeri`):** Collapsible left sidebar (`Y Sidebar`: `Semua Foto`, `Favorit`, `Terbaru`, `Kamera CJ`, `Screenshot`, and `Los Santos / San Fierro / Las Venturas` albums), 4-column responsive grid, read-only 16-slot LRU thumbnail cache, local favorites overlay, and 720p VRAM-safe lightbox.
- **Fullscreen 2-Column Device Diagnostics (`Beranda > Cek Perangkat`):** 1x Switch Capture bug-report dashboard (`INFO PERANGKAT`, `VERIFIKASI INSTALASI CARLNX`, and `LAPORAN FPS & SESI TERAKHIR CARLNX`) with strict live clock (`clkrst`) emulator detection (`EMULATOR / CLOCK N/A`) and privacy-safe log export.
- **Fullscreen Split-Screen Settings (8 Submenus):** `Umum`, `Tampilan & Tema` (`Grove Emerald`, `Vice Neon`, `Obsidian Murni`), `Audio & Musik`, `Penyimpanan & BYOA` (microSD bar, BYOA/Save/Cache sizes, save backup), `Pembaruan Otomatis` (SHA-256 verified GitHub Releases updater), `Data & Log` (integrated BYOA health & log exporter), `Mode Mod (ASI)` (`CarlNX-ASI/` `.asi` script manager), and `Tentang & Lisensi` (GPL-3.0 credits, Discord & Tako QR, anti-scam notice).

## Custom Artwork (SD card only)
Without artwork the launcher draws its own procedural covers and banners. To use your own images, copy them to the SD card; nothing is bundled in this repository or in release builds:

- `sdmc:/switch/GantonLauncher/covers/<id>.png|.jpg` — square 1:1 tile (512x512 recommended)
- `sdmc:/switch/GantonLauncher/heroes/<id>.png|.jpg` — wide banner (1280x413 recommended, same shape as 1920x620)

### Artwork picker
Open a game and choose **Artwork** to pick a cover or hero from:

- **SD Card** — any `.png`, `.jpg` or `.webp` (up to 4096 px per side) in `sdmc:/switch/GantonLauncher/artwork/`
- **SteamGridDB** (optional) — needs your own free API key from steamgriddb.com. Enter it in the picker, or save it as the only line of `sdmc:/switch/GantonLauncher/steamgriddb.key`. The key is stored unencrypted in that file and is sent only to the SteamGridDB API, never to image servers.

If something goes wrong, `sdmc:/switch/GantonLauncher/launcher.log` lists each step of the last picture changes. It never contains the API key or image addresses.

The picked image is saved as `<id>.picked.jpg` next to your own files and takes priority over them; your files are never overwritten. **Restore** in the picker removes it again. Previews are kept in `cache/`, which *Clear Cache* empties without touching `covers/` or `heroes/`.

Slot ids: `carlnx`, `revc`, `gta3`, `super3dxplus_nx`, `reborn3dxplus`, and `custom_<file name without .nro>`.

## Building (devkitPro / MSYS2)
Required portlibs: `switch-sdl2`, `switch-sdl2_mixer`, `switch-flac`, `switch-mpg123`, `switch-libvorbisidec`, `switch-opusfile`, `switch-libmodplug`, `switch-sdl2_ttf`, `switch-sdl2_image`, `switch-libjpeg-turbo`, `switch-curl`, `switch-mbedtls`, `switch-jansson`, `switch-zlib`, `switch-cmake`, `switch-tools`, `switch-pkg-config`.

```bash
export PKG_CONFIG_LIBDIR=/opt/devkitpro/portlibs/switch/lib/pkgconfig
cmake -G "Unix Makefiles" -DCMAKE_TOOLCHAIN_FILE=/opt/devkitpro/cmake/Switch.cmake \
      -DCMAKE_BUILD_TYPE=Release -S . -B build
make -C build -j8
```

Output: `build/GantonLauncher.nro` (copy to `sdmc:/switch/GantonLauncher/GantonLauncher.nro`).

For a personal build with your own icon, put a 256x256 baseline JPEG at `sdcard_art/icon_local_256.jpg` (git-ignored) and configure with `-DGL_LOCAL_ICON=ON -B build-local`. Do not publish that `.nro`.

## License
Licensed under the GNU General Public License v3.0 or later (`GPL-3.0-or-later`). See [LICENSE](LICENSE) for full terms.
