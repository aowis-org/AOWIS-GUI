#include "map/render/map_globe_vehicle_asset.h"
#include <QCoreApplication>
#include <QDir>
#include <cmath>
#include <cstdio>
// The model's surface may change; the size, wheels and hinges that physics and
// boarding rely on must not.
int main(int argc, char **argv)
{
    QCoreApplication app(argc,argv);
    if (argc != 2) return 1;
    const QDir assets(QString::fromLocal8Bit(argv[1]));
    MapGlobeVehicleAsset sherp;
    QString error;
    if (!mapGlobeLoadVehicleAsset(assets.filePath(QStringLiteral("sherp.glb")),sherp,error))
    {
        std::fprintf(stderr,"SHERP asset: %s\n",qPrintable(error));
        return 1;
    }
    const std::optional<MapGlobeVehicleBounds> bounds = mapGlobeVehicleBounds(sherp);
    const std::optional<MapGlobeVehicleWheelRig> rig = mapGlobeVehicleWheelRig(sherp);
    const std::optional<MapGlobeVehicleEntranceRig> entrance = mapGlobeVehicleEntranceRig(sherp);
    if (!bounds || !rig || !entrance || !entrance->rearAvailable)
    {
        std::fprintf(stderr,"SHERP asset: wheels or entrances missing\n");
        return 1;
    }
    const auto near = [](double actual,double expected) {return std::abs(actual-expected)<.01;};
    const aowis::physics::VehicleCollisionShape &shape = rig->collisionShape;
    std::printf("%.4f %.4f  %.4f %.4f  %.4f %.4f  r %.4f w %.4f  pivot %.3f %.3f %.3f\n",
        bounds->minimum.x,bounds->maximum.x,bounds->minimum.y,bounds->maximum.y,
        bounds->minimum.z,bounds->maximum.z,shape.wheels[0].radius,shape.wheels[0].halfWidth,
        rig->pivots[0].x(),rig->pivots[0].y(),rig->pivots[0].z());
    if (shape.buggy || shape.motorcycle || shape.wheelCount()!=4
        || !near(bounds->minimum.x,-1.26) || !near(bounds->maximum.x,1.26)
        || !near(bounds->minimum.y,0) || !near(bounds->maximum.y,2.516)
        || !near(bounds->minimum.z,-1.770) || !near(bounds->maximum.z,1.7225)
        || !near(shape.wheels[0].radius,.80) || !near(shape.wheels[0].halfWidth,.31)
        || !near(rig->pivots[0].x(),-.95) || !near(rig->pivots[0].y(),.80) || !near(rig->pivots[0].z(),.90)
        || QImage(assets.filePath(QStringLiteral("sherp-preview.png"))).size()!=QSize(480,400))
    {
        std::fprintf(stderr,"SHERP asset: size or wheels changed\n");
        return 1;
    }
    return 0;
}
