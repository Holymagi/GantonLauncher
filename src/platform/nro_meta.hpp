// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <string>

namespace nro {

// Reads the NACP embedded in an .nro's ASET section and returns its
// display_version (e.g. "0.8.1"), or an empty string if unavailable.
std::string readDisplayVersion(const std::string& nroPath);

} // namespace nro
