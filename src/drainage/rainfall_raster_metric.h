#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>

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

// The color of a value among 256, the same as rounding 255 times its
// normalizedRasterValue(). For drawing tens of thousands of cells: compares
// with precalculated limits, because a logarithm per cell takes most of the
// time of a frame.
class RampIndex
{
public:
    static constexpr std::size_t Count = 256;

    RampIndex(RasterMetric metric, double maximum)
    {
        for (std::size_t i = 0; i < this->limits.size(); ++i)
        {
            const double fraction = (double(i) + 0.5) / double(Count - 1);
            this->limits[i] = !(maximum > 0) ? HUGE_VAL : isLogarithmic(metric)
                ? std::expm1(fraction * std::log1p(maximum)) : fraction * maximum;
        }
    }

    std::size_t operator()(double value) const
    {
        // Halving 255 limits always takes eight steps, without a branch that
        // the processor could guess wrong.
        std::size_t index = 0;
        for (std::size_t half = Count / 2; half > 0; half /= 2)
            index += value >= this->limits[index + half - 1] ? half : 0;
        return index;
    }

private:
    // The smallest value of every color but the first.
    std::array<double, Count - 1> limits;
};
} // namespace Rainfall
