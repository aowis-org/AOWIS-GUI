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
    if (!mapGlobeLoadVehicleAsset(assets.filePath(QStringLiteral("buggy.glb")),buggy,error)
        || !mapGlobeLoadVehicleAsset(assets.filePath(QStringLiteral("buggy-driver.glb")),driver,error))
    {
        std::fprintf(stderr,"Buggy asset: %s\n",qPrintable(error));
        return 1;
    }
    const auto bounds = mapGlobeVehicleBounds(buggy);
    const auto rig = mapGlobeBuggyWheelRig(buggy);
    const auto driverBounds = mapGlobeVehicleBounds(driver);
    const auto near = [](double actual,double expected) {return std::abs(actual-expected)<.025;};
    if (!bounds || !rig || !driverBounds || !rig->collisionShape.buggy || rig->collisionShape.motorcycle
        || rig->collisionShape.wheelCount()!=4 || mapGlobeVehicleEntranceRig(buggy)
        || !near(bounds->maximum.x-bounds->minimum.x,2.298)
        || !near(bounds->maximum.y-bounds->minimum.y,2.143)
        || !near(bounds->maximum.z-bounds->minimum.z,4.001)
        || !near(rig->collisionShape.wheels[0].radius,.438) || !near(rig->collisionShape.wheels[2].radius,.458)
        || !near(rig->pivots[0].x(),-.915) || !near(rig->pivots[2].z(),-1.30)
        || driverBounds->maximum.y<1.61 || driverBounds->maximum.y>1.68
        || driverBounds->minimum.x>-.50 || driverBounds->maximum.x>-.06
        || QImage(assets.filePath(QStringLiteral("buggy-preview.png"))).size()!=QSize(480,400))
        return 1;
    // Arms, shafts, springs and rear mudguards follow their wheels.
    if (rig->suspensionParts.size() != 22)
    {
        std::fprintf(stderr,"Buggy: %d suspension parts\n",int(rig->suspensionParts.size()));
        return 1;
    }
    return 0;
}
