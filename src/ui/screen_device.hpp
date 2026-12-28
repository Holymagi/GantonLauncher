// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "diag/device_report.hpp"
#include "ui/components.hpp"
#include "ui/dashboard.hpp"

#include <cstdint>
#include <string>
#include <vector>

enum class DeviceCmd {
    None = 0,
    Back,
    Refresh,
    ExportLog,
};

class DeviceCheckScreen {
public:
    void open(const GameRegistry& games, const sys::Status& sysStatus, bool fullRam);
    void refresh(const GameRegistry& games, const sys::Status& sysStatus, bool fullRam);

    // Exports a privacy-safe diagnostic summary + carlnx.log tail to sdmc:/switch/GantonLauncher/downloads/
    bool exportReport(std::string& outSavedPath) const;

    DeviceCmd handleButtons(uint64_t down);
    DeviceCmd handleTap(float x, float y);

    void draw(Renderer& r, const DashCtx& ctx);

private:
    DeviceReport report_;
    ui::TopBarModel topBar_;
    std::vector<ui::FooterItem> footerItems_;
};
