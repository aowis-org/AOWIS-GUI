#ifndef MAP_EDITOR_MAP_ANNOTATION_HEIGHT_INTERACTION_H
#define MAP_EDITOR_MAP_ANNOTATION_HEIGHT_INTERACTION_H

#include <algorithm>
#include <cmath>

// Height is an independent metre-valued property, not a screen offset.
// Prefer the local globe projection scale. Near a top-down singularity,
// use ground resolution for a useful vertical mouse adjustment.
namespace MapAnnotationHeightInteraction
{
inline double metresPerPixel(double projected_pixels_per_metre, double ground_metres_per_pixel)
{
    const double scale = std::isfinite(projected_pixels_per_metre)
        && projected_pixels_per_metre >= 0.02 ? 1.0 / projected_pixels_per_metre
        : std::isfinite(ground_metres_per_pixel) && ground_metres_per_pixel > 0.0
            ? ground_metres_per_pixel : 1.0;
    return std::clamp(scale, 0.01, 100.0);
}

inline double heightAtDelta(double initial_height_m, double upward_pixels,
                            double metres_per_pixel, double maximum_height_m)
{
    if (!std::isfinite(upward_pixels) || !std::isfinite(metres_per_pixel) || upward_pixels == 0.0)
        return initial_height_m;
    const double height = std::clamp(initial_height_m + upward_pixels * metres_per_pixel,
                                     0.0, maximum_height_m);
    return std::round(height * 100.0) / 100.0;
}
}

#endif
