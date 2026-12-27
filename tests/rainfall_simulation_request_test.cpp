#include "drainage/rainfall_simulation_request.h"
#include <cstdio>

int main()
{
    const Rainfall::Parameters p;
    const auto ring = RainfallArea::rectangle({8, 50}, {9, 51});
    const auto domain = Rainfall::terrainBounds(ring, p);
    if (std::abs(domain.west - 7.9) > 1e-10 ||
        std::abs(domain.south - 49.9) > 1e-10 ||
        std::abs(domain.east - 9.1) > 1e-10 ||
        std::abs(domain.north - 51.1) > 1e-10) return 1;
    const auto tiny = RainfallArea::rectangle({8, 50}, {8.000001, 50.000001});
    const auto padded = Rainfall::terrainBounds(tiny, p);
    if (padded.east - padded.west < 0.001 || padded.north - padded.south < 0.001) return 2;
    const auto edge = RainfallArea::rectangle({179.9999, 84.9999}, {180, 85});
    const auto limited = Rainfall::terrainBounds(edge, p);
    if (limited.east != 180 || limited.north != 85 ||
        limited.west >= 179.9999 || limited.south >= 84.9999) return 3;
    std::puts("Rainfall terrain envelope passed.");
}
