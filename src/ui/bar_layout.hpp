// SPDX-License-Identifier: GPL-3.0-or-later
// Placement rules for the header, free of SDL so they can be checked at compile time.
#pragma once

namespace ui {

// Start of something `width` wide: centred on `center` when it fits there, otherwise moved just far
// enough to stay between `left` and `right`.
constexpr float placeBetween(float width, float center, float left, float right) {
    float x = center - width * 0.5f;
    if (x + width > right) x = right - width;
    return x < left ? left : x;
}

} // namespace ui
