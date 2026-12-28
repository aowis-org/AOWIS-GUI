#pragma once

#include <QtGlobal>

// What the user can adjust about the drawing of streams and drainage basins,
// in percent. 0 hides them.
namespace DrainageStyle
{
inline constexpr int MinimumWaterwayWidth = 25;
inline constexpr int MaximumWaterwayWidth = 500;
inline constexpr int DefaultWaterwayWidth = 100;

inline constexpr int MinimumBasinStrength = 1;
inline constexpr int MaximumBasinStrength = 100;
inline constexpr int DefaultBasinStrength = 35;
// 0xRRGGBB
inline constexpr quint32 BasinColor = 0xff5fd2;

// In pixels, without its dark edge.
inline double basinBorderWidth(int strength)
{
    return 1.5 + 0.03 * strength;
}

// 0xAARRGGBB. At most 60 percent opaque, so that the map stays readable.
inline quint32 basinFillColor(int strength)
{
    return quint32(strength * 153 / 100) << 24 | BasinColor;
}
}
