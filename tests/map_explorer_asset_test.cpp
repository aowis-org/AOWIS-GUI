#include "map/render/map_globe_character.h"
#include "map/render/map_globe_walking_motion.h"
#include <QCoreApplication>
#include <QDir>
#include <algorithm>
#include <cmath>
#include <cstdio>
// The walking player: size, skeleton and clips Render needs, and feet that
// stand still on the ground while he moves over it.
namespace
{
int slot(const MapGlobeVehicleAsset &asset, const QString &name)
{
    for (std::size_t i = 0; i < asset.skin.nodes.size(); ++i)
        if (asset.nodes.at(asset.skin.nodes[i]).name == name)
            return int(i);
    return -1;
}

// Speed of the lowest point of either sole relative to the ground, averaged
// over a loop, and the deepest and highest it gets.
bool gaitFits(const MapGlobeVehicleAsset &asset, double speed, double most_slip)
{
    const std::array<int, 4> bones{slot(asset, QStringLiteral("foot_R")), slot(asset, QStringLiteral("toe_R")),
                                   slot(asset, QStringLiteral("foot_L")), slot(asset, QStringLiteral("toe_L"))};
    if (*std::min_element(bones.begin(), bones.end()) < 0)
        return false;
    // Heel, ball and tip of the soles at rest, in GLB axes.
    const std::array<std::vector<QVector3D>, 4> soles{{{{.102f, 0, -.085f}, {.104f, 0, .09f}}, {{.108f, 0, .12f}, {.11f, .005f, .17f}},
                                                       {{-.102f, 0, -.085f}, {-.104f, 0, .09f}}, {{-.108f, 0, .12f}, {-.11f, .005f, .17f}}}};
    MapGlobeCharacterAnimator animator;
    animator.reset(0.0);
    for (int i = 0; i < 600; ++i)
        animator.advance(0.005, 0.0, 0.005 * speed, false);
    double slip = 0.0, touching = 0.0, lowest = 1.0;
    std::array<std::array<QVector3D, 2>, 4> before;
    for (int i = 0; i < 400; ++i)
    {
        animator.advance(0.0025, 0.0, 0.0025 * speed, false);
        const std::vector<QMatrix4x4> pose = animator.skinMatrices(asset);
        for (std::size_t bone = 0; bone < bones.size(); ++bone)
            for (std::size_t k = 0; k < 2; ++k)
            {
                const QVector3D p = pose[std::size_t(bones[bone])].map(soles[bone][k]);
                lowest = std::min(lowest, double(p.y()));
                if (i > 0 && p.y() < 0.012f)
                {
                    slip += std::abs(double(p.z() - before[bone][k].z()) + 0.0025 * speed);
                    touching += 0.0025;
                }
                before[bone][k] = p;
            }
    }
    const double average = touching > 0.0 ? slip / touching : 99.0;
    std::printf("%.1f m/s: feet slide %.2f m/s, lowest %.3f m, touching %.2f s\n", speed, average, lowest, touching);
    return touching > 0.2 && average < most_slip && lowest > -0.03;
}
}

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    if (argc != 2)
        return 1;
    MapGlobeVehicleAsset asset;
    QString error;
    if (!mapGlobeLoadVehicleAsset(QDir(QString::fromLocal8Bit(argv[1])).filePath(QStringLiteral("explorer.glb")), asset, error))
    {
        std::fprintf(stderr, "Explorer asset: %s\n", qPrintable(error));
        return 1;
    }
    const std::optional<MapGlobeVehicleBounds> bounds = mapGlobeVehicleBounds(asset);
    if (!bounds || asset.skin.nodes.size() != 19 || asset.clips.size() != 4
        || bounds->minimum.y < -0.01 || bounds->maximum.y < 1.80 || bounds->maximum.y > 1.90)
    {
        std::fprintf(stderr, "Explorer asset: size, skeleton or clips changed\n");
        return 1;
    }
    for (const QVector<MapGlobeVehiclePrimitive> &mesh : asset.meshes)
        for (const MapGlobeVehiclePrimitive &primitive : mesh)
            if (primitive.joints.size() != std::size_t(primitive.vertices.size()))
                return 1;
    using namespace MapGlobeWalkingMotion;
    const bool walks = gaitFits(asset, WalkSpeedMps, 0.25);
    const bool runs = gaitFits(asset, RunSpeedMps, 0.9);
    return walks && runs ? 0 : 1;
}
