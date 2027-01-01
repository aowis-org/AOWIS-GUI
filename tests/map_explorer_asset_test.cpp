#include "map/render/map_globe_character.h"
#include "map/render/map_globe_character_breath.h"
#include "map/render/map_globe_character_face.h"
#include "map/render/map_globe_character_seat.h"
#include "map/render/map_globe_walking_motion.h"
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <functional>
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
// over a loop, and the deepest it gets.
bool gaitFits(const MapGlobeVehicleAsset &asset, double speed, double most_slip)
{
    const std::array<int, 4> bones{slot(asset, QStringLiteral("foot_R")), slot(asset, QStringLiteral("toe_R")),
                                   slot(asset, QStringLiteral("foot_L")), slot(asset, QStringLiteral("toe_L"))};
    if (*std::min_element(bones.begin(), bones.end()) < 0)
        return false;
    // Where the soles touch the ground at rest, in GLB axes.
    std::array<std::vector<QVector3D>, 4> soles;
    for (const QVector<MapGlobeVehiclePrimitive> &mesh : asset.meshes)
        for (const MapGlobeVehiclePrimitive &primitive : mesh)
            for (std::size_t i = 0; i < primitive.joints.size(); ++i)
                for (std::size_t bone = 0; bone < bones.size(); ++bone)
                    if (primitive.vertices[qsizetype(i)].position.y() < 0.012f
                        && primitive.joints[i][0] == bones[bone] && primitive.weights[i][0] > 0.8f)
                        soles[bone].push_back(primitive.vertices[qsizetype(i)].position);
    MapGlobeCharacterAnimator animator;
    animator.reset(0.0);
    for (int i = 0; i < 600; ++i)
        animator.advance(0.005, 0.0, 0.005 * speed, false);
    double slip = 0.0, touching = 0.0, lowest = 1.0;
    std::array<std::vector<QVector3D>, 4> before;
    for (std::size_t bone = 0; bone < bones.size(); ++bone)
        before[bone].resize(soles[bone].size());
    for (int i = 0; i < 400; ++i)
    {
        animator.advance(0.0025, 0.0, 0.0025 * speed, false);
        const std::vector<QMatrix4x4> pose = animator.skinMatrices(asset);
        for (std::size_t bone = 0; bone < bones.size(); ++bone)
            for (std::size_t k = 0; k < soles[bone].size(); ++k)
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
    if (!bounds || asset.skin.nodes.size() != 67 || asset.clips.size() != 9
        || bounds->minimum.y < -0.01 || bounds->maximum.y < 1.80 || bounds->maximum.y > 1.90)
    {
        std::fprintf(stderr, "Explorer asset: size, skeleton or clips changed\n");
        return 1;
    }
    for (const QVector<MapGlobeVehiclePrimitive> &mesh : asset.meshes)
        for (const MapGlobeVehiclePrimitive &primitive : mesh)
            if (primitive.joints.size() != std::size_t(primitive.vertices.size()))
                return 1;
    // Photographed skin and cloth with relief and roughness.
    // After them come the eyes.
    for (const MapGlobeVehicleMaterial &material : asset.materials.first(std::min<qsizetype>(2, asset.materials.size())))
        if (material.baseColorImage < 0 || asset.images.at(material.baseColorImage).width() != 2048
            || material.normalImage < 0 || material.roughnessImage < 0 || !material.skinInRoughnessAlpha)
        {
            std::fprintf(stderr, "Explorer asset: textures changed\n");
            return 1;
        }
    if (!QFile::exists(QDir(QString::fromLocal8Bit(argv[1])).filePath(QStringLiteral("ROCKETBOX-LICENSE.txt"))))
    {
        std::fprintf(stderr, "The figure may only be passed on with its licence\n");
        return 1;
    }
    MapGlobeCharacterFace face;
    face.bind(asset, 1);
    const qsizetype eyeballs = std::count_if(asset.materials.begin(), asset.materials.end(),
                                             [](const MapGlobeVehicleMaterial &material) { return material.eye > 0.0f; });
    if (!face.alive() || eyeballs != 1)
    {
        std::fprintf(stderr, "Explorer asset: the face cannot move\n");
        return 1;
    }
    // Also the driver of every vehicle, holding what there is to hold.
    for (const MapGlobeVehicleKind kind : {MapGlobeVehicleKind::Sherp, MapGlobeVehicleKind::Motorbike,
                                           MapGlobeVehicleKind::Buggy, MapGlobeVehicleKind::DesertBuggy})
    {
        const MapGlobeSeat seat = mapGlobeSeat(kind);
        const std::vector<QMatrix4x4> pose = mapGlobeSeatedPose(asset, seat, float(bounds->maximum.y));
        for (std::size_t side = 0; side < 2; ++side)
        {
            const int palm = slot(asset, side == 0 ? QStringLiteral("finger2_L") : QStringLiteral("finger2_R"));
            const float away = pose.empty() || palm < 0 ? 1.0f
                : (pose[std::size_t(palm)].map(asset.nodes.at(asset.skin.nodes[std::size_t(palm)]).transform.map(QVector3D())) - seat.hands[side].grip).length();
            if (away > 0.065f)
            {
                std::fprintf(stderr, "Explorer asset: in vehicle %d hand %d is %.3f m off\n", int(kind), int(side), double(away));
                return 1;
            }
        }
    }
    using namespace MapGlobeWalkingMotion;
    const bool walks = gaitFits(asset, WalkSpeedMps, 0.25);
    const bool runs = gaitFits(asset, RunSpeedMps, 0.9);
    // On the ground: long and low, never far below it, and the loops close.
    bool crawls = true;
    for (const MapGlobeStance stance : {MapGlobeStance::AllFours, MapGlobeStance::Prone})
    {
        MapGlobePosture posture;
        posture.settle(stance);
        MapGlobeCharacterAnimator animator;
        animator.useStridesOf(asset);
        animator.reset(0.0);
        animator.setPosture(posture);
        float lowest = 9.0f, highest = -9.0f;
        for (int i = 0; i < 120; ++i)
        {
            animator.advance(1.0 / 60, 0.0, ProneSpeedMps / 60, false);
            const std::vector<QMatrix4x4> pose = animator.skinMatrices(asset);
            for (std::size_t joint = 0; joint < pose.size(); ++joint)
            {
                const float y = pose[joint].map(asset.nodes.at(asset.skin.nodes[joint]).transform.map(QVector3D())).y();
                lowest = std::min(lowest, y);
                highest = std::max(highest, y);
            }
        }
        const float most = stance == MapGlobeStance::Prone ? 0.50f : 0.85f;
        std::printf("%s: joints from %.3f to %.3f m\n", stance == MapGlobeStance::Prone ? "prone" : "all fours", lowest, highest);
        crawls = crawls && lowest > -0.03f && highest < most;
    }
    // Jumping on the spot and out of a run: feet on the ground until he takes off and
    // where he lands, legs apart only in the leap, and nothing flicks from frame to frame.
    bool jumps = true;
    for (double speed : {0.0, RunSpeedMps})
    {
        constexpr double Step = 1.0 / 60;
        MapGlobeCharacterAnimator animator;
        animator.useStridesOf(asset);
        animator.reset(0.0);
        for (int i = 0; i < 60; ++i)
            animator.advance(Step, 0.0, Step * speed, false);
        const int left = slot(asset, QStringLiteral("toe_L")), right = slot(asset, QStringLiteral("toe_R"));
        std::vector<QVector3D> before;
        double up = 4.5, height = 0.0, apart = 0.0, lowest = 9.0, highest = -9.0, fastest = 0.0;
        for (int i = speed > 0.0 ? 0 : -7; i < 110; ++i)
        {
            const bool airborne = i >= 0 && (up > 0.0 || height > 0.0);
            animator.prepareJump(i < 0 ? 1.0 + i * Step / 0.12 : 0.0);
            animator.advance(Step, 0.0, Step * speed, airborne, airborne ? up : 0.0);
            if (airborne)
            {
                height += Step * up;
                up -= Step * 9.81;
            }
            const std::vector<QMatrix4x4> pose = animator.skinMatrices(asset);
            std::vector<QVector3D> joints;
            for (std::size_t joint = 0; joint < pose.size(); ++joint)
                joints.push_back(pose[joint].map(asset.nodes.at(asset.skin.nodes[joint]).transform.map(QVector3D())));
            for (std::size_t joint = 0; joint < before.size(); ++joint)
                fastest = std::max(fastest, double((joints[joint] - before[joint]).length()) / Step);
            before = joints;
            const double toe = double(std::min(joints[std::size_t(left)].y(), joints[std::size_t(right)].y()));
            if (airborne)
                apart = std::max(apart, double(std::abs(joints[std::size_t(left)].z() - joints[std::size_t(right)].z())));
            else if (speed == 0.0)
            {
                lowest = std::min(lowest, toe);
                highest = std::max(highest, toe);
            }
        }
        std::printf("jump at %.1f m/s: legs %.2f m apart, toes %.3f to %.3f m, at most %.1f m/s\n", speed, apart, lowest, highest, fastest);
        jumps = jumps && fastest < 18.0 && (speed > 0.0 ? apart > 0.9 : apart < 0.3 && lowest > -0.02 && highest < 0.08);
    }
    // Out of breath: hands on the knees, later on the hips, the feet where they were.
    MapGlobeExertion exertion;
    for (int i = 0; i < 60 * 60; ++i)
        exertion.advance(1.0 / 60, {RunSpeedMps, 0.0, 0.0, false, true});
    MapGlobeCharacterAnimator resting;
    resting.useStridesOf(asset);
    resting.reset(0.0);
    const std::function<QVector3D(const std::vector<QMatrix4x4> &, const char *)> place = [&asset](const std::vector<QMatrix4x4> &pose, const char *name)
    {
        const int at = slot(asset, QString::fromLatin1(name));
        return pose[std::size_t(at)].map(asset.nodes.at(asset.skin.nodes[std::size_t(at)]).transform.map(QVector3D()));
    };
    const std::vector<QMatrix4x4> upright = resting.skinMatrices(asset);
    float knee = 9.0f, hip = 9.0f, slid = 0.0f, chest_least = 9.0f, chest_most = -9.0f;
    for (int i = 0; i < 40 * 60; ++i)
    {
        exertion.advance(1.0 / 60, {0.0, 0.0, 0.0, false, true});
        resting.setExertion(exertion);
        std::vector<QMatrix4x4> pose = resting.skinMatrices(asset);
        mapGlobeBreathe(asset, pose, exertion, 0.0);
        const QVector3D hand = place(pose, "finger2_R");
        if (exertion.onKnees() > 0.99)
            knee = std::min(knee, (hand - place(pose, "calf_R")).length());
        if (exertion.onHips() > 0.99)
            hip = std::min(hip, (hand - place(pose, "pelvis")).length());
        slid = std::max({slid, (place(pose, "foot_R") - place(upright, "foot_R")).length(), (place(pose, "foot_L") - place(upright, "foot_L")).length()});
        if (i < 4 * 60 && exertion.onKnees() > 0.99)
        {
            const float chest = pose[std::size_t(slot(asset, QStringLiteral("spine2")))].mapVector(QVector3D(0, 0, 1)).length();
            chest_least = std::min(chest_least, chest);
            chest_most = std::max(chest_most, chest);
        }
    }
    std::printf("out of breath: knuckles %.2f m from the knee, %.2f m from the hips, feet move %.3f m, chest widens by %.1f %%\n",
                knee, hip, slid, 100.0f * (chest_most - chest_least));
    const bool breathes = knee < 0.20f && hip < 0.30f && slid < 0.02f && chest_most - chest_least > 0.04f && chest_most - chest_least < 0.12f;
    return walks && runs && crawls && jumps && breathes ? 0 : 1;
}
