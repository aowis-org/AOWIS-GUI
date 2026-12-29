#include "map/render/map_globe_vehicle_asset.h"

#include <QCoreApplication>
#include <QDir>
#include <QImage>

#include <cmath>
#include <cstdio>

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    if (argc != 2)
        return 1;
    const QDir assets(QString::fromLocal8Bit(argv[1]));
    MapGlobeVehicleAsset bike;
    QString error;
    if (!mapGlobeLoadVehicleAsset(assets.filePath(QStringLiteral("motorbike.glb")), bike, error))
    {
        std::fprintf(stderr, "Motorbike model failed to load: %s\n", qPrintable(error));
        return 1;
    }
    const auto bounds = mapGlobeVehicleBounds(bike);
    if (!bounds)
        return 1;
    const auto near = [](double actual, double expected) {
        return std::abs(actual - expected) < 0.02;
    };
    if (!near(bounds->maximum.x - bounds->minimum.x, 0.974)
        || !near(bounds->maximum.y - bounds->minimum.y, 1.507)
        || !near(bounds->maximum.z - bounds->minimum.z, 2.310)
        || mapGlobeVehicleWheelRig(bike) || mapGlobeVehicleEntranceRig(bike))
        return 1;

    bool front = false, rear = false;
    qsizetype triangles = 0;
    for (const MapGlobeVehicleNode &node : bike.nodes)
    {
        const QVector3D pivot = node.transform.map(QVector3D());
        if (node.name == QStringLiteral("12 FRONT_WHEEL | local Y axle"))
            front = near(pivot.x(), 0.0) && near(pivot.y(), 0.365) && near(pivot.z(), 0.805);
        if (node.name == QStringLiteral("21 REAR_WHEEL | local Y axle"))
            rear = near(pivot.x(), 0.0) && near(pivot.y(), 0.349) && near(pivot.z(), -0.795);
        if (node.mesh >= 0)
            for (const MapGlobeVehiclePrimitive &primitive : bike.meshes.at(node.mesh))
                triangles += primitive.indices.size() / 3;
    }
    int glass = 0;
    for (const MapGlobeVehicleMaterial &material : bike.materials)
        if (material.alphaMode == QStringLiteral("BLEND") && near(material.baseColor.w(), 0.32))
            ++glass;
    const QSize previewSize(480, 400);
    if (!front || !rear || triangles != 207976 || bike.materials.size() != 23 || glass != 1
        || QImage(assets.filePath(QStringLiteral("sherp-preview.png"))).size() != previewSize
        || QImage(assets.filePath(QStringLiteral("motorbike-preview.png"))).size() != previewSize)
        return 1;
    return 0;
}
