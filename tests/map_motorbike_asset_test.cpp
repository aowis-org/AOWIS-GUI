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
    if (!near(bounds->maximum.x - bounds->minimum.x, 0.982)
        || !near(bounds->maximum.y - bounds->minimum.y, 1.508)
        || !near(bounds->maximum.z - bounds->minimum.z, 2.342)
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
        if (material.alphaMode == QStringLiteral("BLEND") && near(material.baseColor.w(), 0.30))
            ++glass;
    const auto rig = mapGlobeMotorbikeWheelRig(bike);
    if (!rig || !rig->collisionShape.motorcycle || rig->collisionShape.wheelCount()!=2
        || !near(rig->collisionShape.wheels[0].radius,.363)
        || !near(rig->collisionShape.wheels[1].radius,.347)
        || !near(rig->pivots[0].z(),.805) || !near(rig->pivots[1].z(),-.795))
        return 1;
    // Swingarm, drive hub and shock follow the rear wheel.
    if (rig->suspensionParts.size() != 3)
        return 1;
    for (const MapGlobeSuspensionPart &part : rig->suspensionParts)
        if (part.wheel != 1)
            return 1;
    MapGlobeVehicleAsset rider;
    if (!mapGlobeLoadVehicleAsset(assets.filePath(QStringLiteral("motorbike-rider.glb")), rider,error))
        return 1;
    const auto riderBounds = mapGlobeVehicleBounds(rider);
    if (!riderBounds || riderBounds->maximum.y < 1.7 || riderBounds->maximum.y > 1.85
        || riderBounds->minimum.y > .48 || riderBounds->minimum.y < .35)
        return 1;
    const QSize previewSize(480, 400);
    if (!front || !rear || triangles != 246072 || bike.materials.size() != 27 || glass != 1
        || QImage(assets.filePath(QStringLiteral("sherp-preview.png"))).size() != previewSize
        || QImage(assets.filePath(QStringLiteral("motorbike-preview.png"))).size() != previewSize)
        return 1;
    return 0;
}
