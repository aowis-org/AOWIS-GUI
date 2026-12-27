#pragma once
#include <cmath>

namespace Rainfall
{
// These are distinct server products. None is a velocity or discharge field.
enum class RasterMetric { StandingDepth, GeneratedRunoff, ContributingArea, Downstream,
                          OriginalElevation, ConditionedElevation };

inline constexpr bool isElevationMetric(RasterMetric metric)
{
    return metric == RasterMetric::OriginalElevation || metric == RasterMetric::ConditionedElevation;
}

inline constexpr int sampleBytes(RasterMetric metric)
{
    return metric == RasterMetric::StandingDepth || isElevationMetric(metric) ? 4 : 8;
}

// Contributing area spans many orders of magnitude. Use log(1 + A/m²)
// so small tributaries remain visible; the actual legend values remain m².
inline double normalizedRasterValue(RasterMetric metric, double value, double maximum)
{
    if (!(value > 0) || !(maximum > 0)) return 0;
    return metric == RasterMetric::ContributingArea
        ? std::log1p(value) / std::log1p(maximum) : value / maximum;
}

inline double rasterMidpoint(RasterMetric metric, double maximum)
{
    return metric == RasterMetric::ContributingArea
        ? std::expm1(0.5 * std::log1p(maximum)) : 0.5 * maximum;
}
} // namespace Rainfall
