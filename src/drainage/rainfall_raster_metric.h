#pragma once
#include <cmath>

namespace Rainfall
{
// These are distinct server products. FlowSpeed is only a rough estimate; what
// can be expected of each one is in rainfall_reliability.h.
enum class RasterMetric { StandingDepth, GeneratedRunoff, ContributingArea, Downstream,
                          OriginalElevation, ConditionedElevation, StormVolume, FlowSpeed };

inline constexpr bool isElevationMetric(RasterMetric metric)
{
    return metric == RasterMetric::OriginalElevation || metric == RasterMetric::ConditionedElevation;
}

// The server calculates these on request; see StormFlowPreparation.
inline constexpr bool isFlowMetric(RasterMetric metric)
{
    return metric == RasterMetric::StormVolume || metric == RasterMetric::FlowSpeed;
}

// Has its largest values in the lines of streams, one cell wide.
inline constexpr bool isStreamMetric(RasterMetric metric)
{
    return metric == RasterMetric::ContributingArea || isFlowMetric(metric);
}

inline constexpr int sampleBytes(RasterMetric metric)
{
    return metric == RasterMetric::StandingDepth || isElevationMetric(metric) || isFlowMetric(metric) ? 4 : 8;
}

// Contributing area and the water it sends span many orders of magnitude. Use
// log(1 + value) so small tributaries remain visible; the legend keeps m² and m³.
inline constexpr bool isLogarithmic(RasterMetric metric)
{
    return metric == RasterMetric::ContributingArea || metric == RasterMetric::StormVolume;
}

inline double normalizedRasterValue(RasterMetric metric, double value, double maximum)
{
    if (!(value > 0) || !(maximum > 0)) return 0;
    return isLogarithmic(metric)
        ? std::log1p(value) / std::log1p(maximum) : value / maximum;
}

inline double rasterMidpoint(RasterMetric metric, double maximum)
{
    return isLogarithmic(metric)
        ? std::expm1(0.5 * std::log1p(maximum)) : 0.5 * maximum;
}
} // namespace Rainfall
