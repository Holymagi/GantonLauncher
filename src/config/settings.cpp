// SPDX-License-Identifier: GPL-3.0-or-later
#include "config/settings.hpp"

#include "util/fs.hpp"

static std::string trim(const std::string& s) {
    size_t a = s.find_first_not_of(" \t\r\n");
    if (a == std::string::npos) return {};
    size_t b = s.find_last_not_of(" \t\r\n");
    return s.substr(a, b - a + 1);
}

void Settings::load() {
    std::string text;
    if (!fsx::readAll(kPath, text)) return;

    size_t pos = 0;
    while (pos < text.size()) {
        size_t nl = text.find('\n', pos);
        if (nl == std::string::npos) nl = text.size();
        std::string line = trim(text.substr(pos, nl - pos));
        pos = nl + 1;
        if (line.empty() || line[0] == '#' || line[0] == ';' || line[0] == '[') continue;

        size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        std::string key = trim(line.substr(0, eq));
        std::string val = trim(line.substr(eq + 1));

        if (key == "lang") lang = (val == "en") ? i18n::Lang::EN : i18n::Lang::ID;
        else if (key == "carlnx_mode") carlnxModded = (val == "asi");
        else if (key == "manifest_url" && !val.empty()) manifestUrl = val;
    }
}

bool Settings::save() const {
    if (!fsx::mkdirs(kDir)) return false;
    std::string out;
    out += "# GantonLauncher settings (auto-generated)\n";
    out += "[launcher]\n";
    out += std::string("lang=") + (lang == i18n::Lang::EN ? "en" : "id") + "\n";
    out += std::string("carlnx_mode=") + (carlnxModded ? "asi" : "vanilla") + "\n";
    out += std::string("manifest_url=") +
           (manifestUrl.empty() ? kDefaultManifestUrl : manifestUrl) + "\n";
    return fsx::atomicWrite(kPath, out);
}
