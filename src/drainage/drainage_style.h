#pragma once

#include <QtGlobal>

#include <cmath>

// What the user can adjust about the drawing of streams and drainage basins,
// in percent. 0 hides them.
namespace DrainageStyle
{
inline constexpr int MinimumWaterwayWidth = 25;
inline constexpr int MaximumWaterwayWidth = 500;
inline constexpr int DefaultWaterwayWidth = 100;

// How many streams are shown at a scale, in steps to either side of the usual
// number. Two steps to the right take streams with half the upstream land too.
inline constexpr int MinimumWaterwayDetail = -8;
inline constexpr int MaximumWaterwayDetail = 8;
inline constexpr int DefaultWaterwayDetail = 0;

inline constexpr int MinimumBasinStrength = 1;
inline constexpr int MaximumBasinStrength = 100;
inline constexpr int DefaultBasinStrength = 35;
// 0xRRGGBB
inline constexpr quint32 BasinColor = 0xff5fd2;

// How many times as much upstream land a stream needs to be shown.
inline double waterwayAreaFactor(int detail)
{
    return std::exp2(-0.5 * detail);
}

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
