#pragma once

#include "drainage/rainfall_depth_raster.h"
#include <QJsonObject>
#include <optional>

namespace Rainfall
{
inline int manifestDimension(const QJsonObject &object, const QString &name)
{
    const double n = object.value(name).toDouble(-1);
    return std::isfinite(n) && n >= 1 && n <= std::numeric_limits<int>::max() &&
        std::floor(n) == n ? int(n) : 0;
}

// Hydrology publishes outer control-volume edges. Native sample-centred
// jobs place the original DEM vertices at those control-volume centres.
// A native job may have no geometry yet while it is queued/fetching terrain.
inline std::optional<DepthGeometry> nativeResultGeometry(const QJsonObject &terrain)
{
    if (terrain.value(QStringLiteral("grid_mode")).toString() != QStringLiteral("native") ||
        !terrain.value(QStringLiteral("grid_ready")).toBool() ||
        terrain.value(QStringLiteral("horizontal_crs")).toString() != QStringLiteral("EPSG:4326"))
        return {};
    const auto number = [&](const char *key) {
        return terrain.value(QLatin1String(key)).toDouble(std::numeric_limits<double>::quiet_NaN());
    };
    const auto topology=terrain.value(QStringLiteral("grid_topology")).toString();
    if (!topology.isEmpty() && topology!=QStringLiteral("dem-sample-centres")
        && topology!=QStringLiteral("dem-vertex-quads")) return {};
    const bool samples=topology!=QStringLiteral("dem-vertex-quads");
    const DepthGeometry g{manifestDimension(terrain, QStringLiteral("columns")),
        manifestDimension(terrain, QStringLiteral("rows")), number("west"), number("north"),
        number("step_lon_deg"), number("step_lat_deg"), samples};
    return g.valid() ? std::optional<DepthGeometry>(g) : std::nullopt;
}
}
