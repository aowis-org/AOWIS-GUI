#include "drainage/rainfall_parameters.h"
#include <cstdio>
#include <limits>

using Rainfall::Parameters;
using Rainfall::ParameterError;
using Rainfall::validate;

static bool check(bool good, const char *description)
{
    if (!good) std::fprintf(stderr, "FAILED: %s\n", description);
    return good;
}

int main()
{
    Parameters p;
    if (!check(validate(p) == ParameterError::None && p.depthMm() == 20.0,
               "default event")) return 1;
    p.intensity_mm_per_hour = 50;
    p.rainfall_duration_seconds = 1800;
    p.simulation_duration_seconds = 5400;
    p.effective_runoff_fraction = 0.65;
    if (!check(validate(p) == ParameterError::None && p.depthMm() == 25,
               "half-hour event converts to gross depth, independent of runoff fraction and simulation duration")) return 1;
    p.simulation_duration_seconds = 1800;
    if (!check(validate(p) == ParameterError::None, "no post-rain period required")) return 1;
    p.simulation_duration_seconds = 1799;
    if (!check(validate(p) == ParameterError::InvalidSimulationDuration, "duration shorter than rain")) return 1;
    p.simulation_duration_seconds = 5400;
    p.intensity_mm_per_hour = 0;
    p.effective_runoff_fraction = 0;
    if (!check(validate(p) == ParameterError::None && p.depthMm() == 0, "dry control event")) return 1;
    p.intensity_mm_per_hour = -1;
    if (!check(validate(p) == ParameterError::InvalidIntensity, "negative rain")) return 1;
    p.intensity_mm_per_hour = 200001;
    if (!check(validate(p) == ParameterError::InvalidDepth, "excessive total depth")) return 1;
    p.intensity_mm_per_hour = 200000;
    if (!check(validate(p) == ParameterError::None, "maximum total depth inclusive")) return 1;
    p.intensity_mm_per_hour = 50;
    p.resolution_m = 29;
    if (!check(validate(p) == ParameterError::InvalidResolution, "unsupported DEM resolution")) return 1;
    p.resolution_m = 5000;
    if (!check(validate(p) == ParameterError::None, "coarse solver grid allowed")) return 1;
    p.effective_runoff_fraction = 1.01;
    if (!check(validate(p) == ParameterError::InvalidRunoffFraction, "runoff fraction bounds")) return 1;
    p.effective_runoff_fraction = 1;
    p.rainfall_duration_seconds = 0;
    if (!check(validate(p) == ParameterError::InvalidRainfallDuration, "zero duration")) return 1;
    p.rainfall_duration_seconds = Rainfall::maximum_event_seconds + 1;
    if (!check(validate(p) == ParameterError::InvalidRainfallDuration, "server event duration bound")) return 1;
    p.rainfall_duration_seconds = 3600;
    p.intensity_mm_per_hour = std::numeric_limits<double>::quiet_NaN();
    if (!check(validate(p) == ParameterError::InvalidIntensity, "nonfinite intensity")) return 1;
    p.intensity_mm_per_hour = 20;
    p.simulation_duration_seconds = std::numeric_limits<double>::infinity();
    if (!check(validate(p) == ParameterError::InvalidSimulationDuration, "nonfinite duration")) return 1;
    std::puts("Rainfall parameters passed.");
}
