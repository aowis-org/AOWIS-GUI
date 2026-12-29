#include "map/render/map_globe_vehicle_asset.h"
#include <QCoreApplication>
#include <QDir>
#include <cmath>
#include <cstdio>
int main(int argc, char **argv)
{
    QCoreApplication app(argc,argv);
    if (argc != 2) return 1;
    const QDir assets(QString::fromLocal8Bit(argv[1]));
    MapGlobeVehicleAsset buggy,driver;
    QString error;
    if (!mapGlobeLoadVehicleAsset(assets.filePath(QStringLiteral("desert-buggy.glb")),buggy,error)
        || !mapGlobeLoadVehicleAsset(assets.filePath(QStringLiteral("desert-buggy-driver.glb")),driver,error))
    {
        std::fprintf(stderr,"Desert buggy asset: %s\n",qPrintable(error));
        return 1;
    }
    const std::optional<MapGlobeVehicleBounds> bounds = mapGlobeVehicleBounds(buggy);
    const std::optional<MapGlobeVehicleWheelRig> rig = mapGlobeBuggyWheelRig(buggy);
    const std::optional<MapGlobeVehicleBounds> driverBounds = mapGlobeVehicleBounds(driver);
    const auto near = [](double actual,double expected) {return std::abs(actual-expected)<.025;};
    if (!bounds || !rig || !driverBounds || !rig->collisionShape.buggy || rig->collisionShape.motorcycle
        || rig->collisionShape.wheelCount()!=4 || mapGlobeVehicleEntranceRig(buggy)
        || !near(bounds->maximum.x-bounds->minimum.x,2.118)
        || !near(bounds->maximum.y-bounds->minimum.y,1.846)
        || !near(bounds->maximum.z-bounds->minimum.z,4.054)
        || !near(rig->collisionShape.wheels[0].radius,.385) || !near(rig->collisionShape.wheels[2].radius,.425)
        || !near(rig->pivots[0].x(),-.90) || !near(rig->pivots[2].z(),-1.42)
        || driverBounds->maximum.y<1.36 || driverBounds->maximum.y>1.46
        || driverBounds->minimum.x>-.50 || driverBounds->maximum.x>.03
        || QImage(assets.filePath(QStringLiteral("desert-buggy-preview.png"))).size()!=QSize(480,400))
        return 1;
    return 0;
}
