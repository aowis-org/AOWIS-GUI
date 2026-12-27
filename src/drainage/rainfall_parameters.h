#pragma once

#include <cmath>

namespace Rainfall
{
// UI defaults are illustrative, not a local design storm or calibrated loss model.
// The terrain and scenario APIs use resolution_m, depth_mm, duration_seconds
// and effective_runoff_fraction. Time-dependent routing is a separate operation.
struct Parameters
{
    double intensity_mm_per_hour = 20.0;
    double rainfall_duration_seconds = 3600.0;
    double simulation_duration_seconds = 7200.0;
    double resolution_m = 30.0;
    double effective_runoff_fraction = 1.0;

    double depthMm() const
    {
        return intensity_mm_per_hour * (rainfall_duration_seconds / 3600.0);
    }
};

// Current Hydrology API scalar bounds, not a cell-count or workload estimate.
// Server admission remains authoritative.
inline constexpr double maximum_depth_mm = 100000.0;
inline constexpr double maximum_event_seconds = 31557600.0;
inline constexpr double minimum_resolution_m = 30.0;
inline constexpr double maximum_resolution_m = 5000.0;

enum class ParameterError
{
    None, InvalidIntensity, InvalidRainfallDuration, InvalidSimulationDuration,
    InvalidResolution, InvalidRunoffFraction, InvalidDepth
};

inline ParameterError validate(const Parameters &p)
{
    if (!std::isfinite(p.intensity_mm_per_hour) || p.intensity_mm_per_hour < 0.0)
        return ParameterError::InvalidIntensity;
    if (!std::isfinite(p.rainfall_duration_seconds) || p.rainfall_duration_seconds <= 0.0 ||
        p.rainfall_duration_seconds > maximum_event_seconds)
        return ParameterError::InvalidRainfallDuration;
    if (!std::isfinite(p.simulation_duration_seconds) ||
        p.simulation_duration_seconds < p.rainfall_duration_seconds)
        return ParameterError::InvalidSimulationDuration;
    if (!std::isfinite(p.resolution_m) || p.resolution_m < minimum_resolution_m ||
        p.resolution_m > maximum_resolution_m)
        return ParameterError::InvalidResolution;
    if (!std::isfinite(p.effective_runoff_fraction) || p.effective_runoff_fraction < 0.0 ||
        p.effective_runoff_fraction > 1.0)
        return ParameterError::InvalidRunoffFraction;
    if (!std::isfinite(p.depthMm()) || p.depthMm() > maximum_depth_mm)
        return ParameterError::InvalidDepth;
    return ParameterError::None;
}
} // namespace Rainfall
