// SPDX-License-Identifier: GPL-3.0-or-later
#include "app.hpp"

#include "net/updater.hpp"
#include "platform/switch_sys.hpp"
#include "ui/renderer.hpp"
#include "util/fs.hpp"
#include "util/log.hpp"

#include <string>
#include <switch.h>

int main(int argc, char* argv[]) {
    const std::string selfNro =
        updater_util::normalizeSelfNroPath((argc > 0 && argv) ? argv[0] : nullptr);

    bool romfsOk = R_SUCCEEDED(romfsInit());
    sys::init();
    applog::start();

    // Font resolution:
    // 1. Optional user override on SD card or RomFS (keep fontBuf alive until renderer shuts down).
    // 2. Switch built-in shared font (PlSharedFontType_Standard).
    const void* fontData = nullptr;
    size_t fontSize = 0;
    std::string fontBuf;
    if (fsx::readAll("sdmc:/switch/GantonLauncher/font.ttf", fontBuf, 16 * 1024 * 1024) ||
        fsx::readAll("romfs:/fonts/default.ttf", fontBuf, 16 * 1024 * 1024)) {
        fontData = fontBuf.data();
        fontSize = fontBuf.size();
    } else {
        sys::sharedFont(PlSharedFontType_Standard, &fontData, &fontSize);
    }

    // Button glyphs (falls back cleanly to [A]/[X]/[Y]/[+] if unavailable in an emulator).
    const void* extData = nullptr;
    size_t extSize = 0;
    sys::sharedFont(PlSharedFontType_NintendoExt, &extData, &extSize);

    std::string nextNro;
    if (fontData && fontSize > 0) {
        Renderer renderer;
        std::string err;
        if (renderer.init(fontData, fontSize, extData, extSize, err)) {
            App app;
            if (app.init(renderer, selfNro)) {
                nextNro = app.run(renderer);
            }
            app.shutdown();
        }
        renderer.shutdown();
        applog::line(nextNro.empty() ? "closed normally" : "closed normally, starting a game");
    }

    sys::exit();
    if (romfsOk) romfsExit();

    if (!nextNro.empty() && envHasNextLoad()) {
        std::string quoted = "\"" + nextNro + "\"";
        envSetNextLoad(nextNro.c_str(), quoted.c_str());
    }
    return 0;
}
