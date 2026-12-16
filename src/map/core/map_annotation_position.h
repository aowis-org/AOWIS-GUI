#ifndef MAP_CORE_MAP_ANNOTATION_POSITION_H
#define MAP_CORE_MAP_ANNOTATION_POSITION_H

#include <aowis/model/map/map_annotation.h>

#include <GeographicLib/Geodesic.hpp>

#include <QHash>
#include <QList>
#include <QSet>
#include <QString>
#include <QUuid>

#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>
#include <utility>

// Domain-independent WGS84 annotation placement. MODEL owns canonical
// coordinates/anchors but deliberately does not implement geodesy. The
// caller supplies ONLY targets from the annotation's own domain; this core
// never needs to include a Distribution or Drainage engineering network.
namespace MapAnnotationPosition
{
struct Target
{
    QUuid uuid;
    QString type;
    QString id;
    CoordinateWGS84 coordinate;
    QList<CoordinateWGS84> polyline; // Empty for point entities.
};

// Geographic distance, not measured hydraulic length. A zero-length segment
// contributes no length; an entirely coincident link resolves to its endpoint.
inline double segmentLength(const CoordinateWGS84 &a, const CoordinateWGS84 &b)
{
    double distance = 0.0;
    GeographicLib::Geodesic::WGS84().Inverse(a.latitude_deg, a.longitude_deg,
        b.latitude_deg, b.longitude_deg, distance);
    return distance;
}

inline std::optional<CoordinateWGS84> positionOnPolyline(
    const QList<CoordinateWGS84> &polyline, double fraction)
{
    if (polyline.size() < 2 || !std::isfinite(fraction) || fraction < 0.0 || fraction > 1.0)
        return std::nullopt;
    QList<double> lengths;
    double total = 0.0;
    for (qsizetype i = 1; i < polyline.size(); ++i)
    {
        const double length = segmentLength(polyline.at(i - 1), polyline.at(i));
        if (!std::isfinite(length))
            return std::nullopt;
        lengths.append(length);
        total += length;
    }
    if (fraction == 0.0 || total == 0.0)
        return polyline.first();
    if (fraction == 1.0)
        return polyline.last();
    double remaining = fraction * total;
    for (qsizetype i = 0; i < lengths.size(); ++i)
    {
        const double length = lengths.at(i);
        if (length <= 0.0)
            continue;
        if (remaining <= length)
        {
            const CoordinateWGS84 &a = polyline.at(i);
            const CoordinateWGS84 &b = polyline.at(i + 1);
            double distance = 0.0, azimuth = 0.0, reverse = 0.0;
            GeographicLib::Geodesic::WGS84().Inverse(a.latitude_deg, a.longitude_deg,
                b.latitude_deg, b.longitude_deg, distance, azimuth, reverse);
            CoordinateWGS84 position;
            GeographicLib::Geodesic::WGS84().Direct(a.latitude_deg, a.longitude_deg,
                azimuth, remaining, position.latitude_deg, position.longitude_deg);
            return position;
        }
        remaining -= length;
    }
    return polyline.last();
}

// Snap a map pick to the nearest segment of a geographic polyline. Project
// vertices into a local metric plane centred on the pick (using geodesic
// distances/bearings, so longitude wrap is harmless). Measure the result
// by cumulative geodesic length, as in positionOnPolyline().
inline std::optional<double> nearestPolylineFraction(
    const QList<CoordinateWGS84> &polyline, const CoordinateWGS84 &pick)
{
    if (polyline.size() < 2)
        return std::nullopt;
    struct Point { double x, y; };
    const auto project = [&pick](const CoordinateWGS84 &coordinate) {
        double distance = 0.0, azimuth = 0.0, reverse = 0.0;
        GeographicLib::Geodesic::WGS84().Inverse(pick.latitude_deg, pick.longitude_deg,
            coordinate.latitude_deg, coordinate.longitude_deg, distance, azimuth, reverse);
        const double radians = azimuth * (3.14159265358979323846 / 180.0);
        return Point{distance * std::sin(radians), distance * std::cos(radians)};
    };
    Point a = project(polyline.first());
    double total = 0.0, best_along = 0.0;
    double best_distance = std::numeric_limits<double>::infinity();
    for (qsizetype i = 1; i < polyline.size(); ++i)
    {
        const Point b = project(polyline.at(i));
        const double length = segmentLength(polyline.at(i - 1), polyline.at(i));
        if (!std::isfinite(length) || !std::isfinite(a.x) || !std::isfinite(a.y)
            || !std::isfinite(b.x) || !std::isfinite(b.y))
            return std::nullopt;
        if (length > 0.0)
        {
            const double dx = b.x - a.x, dy = b.y - a.y;
            const double squared = dx * dx + dy * dy;
            const double t = squared > 0.0
                ? std::clamp(-(a.x * dx + a.y * dy) / squared, 0.0, 1.0) : 0.0;
            const double distance = std::hypot(a.x + t * dx, a.y + t * dy);
            if (distance < best_distance)
            {
                best_distance = distance;
                best_along = total + t * length;
            }
        }
        total += length;
        a = b;
    }
    if (!std::isfinite(total) || total <= 0.0 || !std::isfinite(best_distance))
        return std::nullopt;
    return std::clamp(best_along / total, 0.0, 1.0);
}

inline std::optional<CoordinateWGS84> positionForTarget(
    const Target &target, const MapAnnotationAnchor &anchor)
{
    if (target.type != anchor.entity_type)
        return std::nullopt;
    if (aowis::model::mapAnnotationAnchorIsLink(target.type))
        return anchor.link_fraction ? positionOnPolyline(target.polyline, *anchor.link_fraction)
                                    : std::nullopt;
    if (anchor.link_fraction)
        return std::nullopt;
    return target.coordinate;
}

inline MapAnnotationAnchor makeAnchor(const QUuid &uuid, const QString &type,
                                      double fraction = 0.5)
{
    MapAnnotationAnchor anchor{uuid, type};
    if (aowis::model::mapAnnotationAnchorIsLink(type))
        anchor.link_fraction = std::clamp(fraction, 0.0, 1.0);
    return anchor;
}

// Resolve a domain-owned collection of point and polyline targets.
inline std::optional<CoordinateWGS84> targetPosition(
    const QList<Target> &available_targets, const MapAnnotationAnchor &anchor)
{
    std::optional<CoordinateWGS84> position;
    int matches = 0;
    for (const Target &target : available_targets)
    {
        if (target.uuid != anchor.entity_uuid)
            continue;
        ++matches;
        if (target.type == anchor.entity_type)
            position = positionForTarget(target, anchor);
    }
    // An ambiguous UUID must not select an arbitrary entity, even if only
    // one of the records has the requested type.
    if (matches != 1)
        return std::nullopt;
    return position;
}

inline std::optional<CoordinateWGS84> offsetFromTarget(
    const CoordinateWGS84 &target, const MapAnnotationAnchor &anchor)
{
    const double east = anchor.offset_east_m;
    const double north = anchor.offset_north_m;
    if (!std::isfinite(east) || !std::isfinite(north))
        return std::nullopt;
    CoordinateWGS84 position = target;
    if (east != 0.0 || north != 0.0)
    {
        const double azimuth = std::atan2(east, north) * (180.0 / 3.14159265358979323846);
        GeographicLib::Geodesic::WGS84().Direct(target.latitude_deg,
            target.longitude_deg, azimuth, std::hypot(east, north),
            position.latitude_deg, position.longitude_deg);
    }
    if (!std::isfinite(position.latitude_deg) || !std::isfinite(position.longitude_deg))
        return std::nullopt;
    return position;
}

inline std::optional<CoordinateWGS84> resolve(
    const QList<Target> &available_targets, const MapAnnotation &annotation)
{
    if (!annotation.anchor)
        return annotation.position_wgs84;
    const std::optional<CoordinateWGS84> target = targetPosition(
        available_targets, *annotation.anchor);
    return target ? offsetFromTarget(*target, *annotation.anchor) : std::nullopt;
}

// Compute east/north offsets geodesically when an annotation is attached or
// dragged. A free-standing annotation stores its picked coordinate directly.
inline bool place(const QList<Target> &available_targets, MapAnnotation &annotation,
                  const CoordinateWGS84 &position)
{
    if (!std::isfinite(position.latitude_deg) || !std::isfinite(position.longitude_deg) ||
        position.latitude_deg < -90.0 || position.latitude_deg > 90.0 ||
        position.longitude_deg < -180.0 || position.longitude_deg > 180.0)
        return false;
    if (annotation.anchor)
    {
        const std::optional<CoordinateWGS84> target = targetPosition(
            available_targets, *annotation.anchor);
        if (!target)
            return false;
        double distance = 0.0;
        double azimuth = 0.0;
        double return_azimuth = 0.0;
        GeographicLib::Geodesic::WGS84().Inverse(target->latitude_deg,
            target->longitude_deg, position.latitude_deg, position.longitude_deg,
            distance, azimuth, return_azimuth);
        if (!std::isfinite(distance) || !std::isfinite(azimuth))
            return false;
        const double radians = azimuth * (3.14159265358979323846 / 180.0);
        annotation.anchor->offset_east_m = distance * std::sin(radians);
        annotation.anchor->offset_north_m = distance * std::cos(radians);
    }
    // Last explicitly placed location is retained for a future detach.
    annotation.position_wgs84 = position;
    return true;
}

// Move only the leader's attachment, preserving the note's actual map
// position. Recompute the relative offsets, then publish the whole record.
inline bool moveAttachment(const QList<Target> &available_targets,
                           MapAnnotation &annotation, double fraction)
{
    if (!annotation.anchor || !annotation.anchor->link_fraction
        || !aowis::model::mapAnnotationAnchorIsLink(annotation.anchor->entity_type)
        || !std::isfinite(fraction) || fraction < 0.0 || fraction > 1.0)
        return false;
    const auto position = resolve(available_targets, annotation);
    if (!position)
        return false;
    if (*annotation.anchor->link_fraction == fraction)
        return true;
    MapAnnotation moved = annotation;
    moved.anchor->link_fraction = fraction;
    if (!place(available_targets, moved, *position))
        return false;
    annotation = std::move(moved);
    return true;
}

// Rendering gets a resolved copy, never a mutated canonical record. Anchors
// missing from the supplied domain's target collection are omitted fail-closed.
inline QList<MapAnnotation> drawable(const QList<Target> &available_targets,
                                      const QList<MapAnnotation> &annotations,
                                      QHash<QUuid, CoordinateWGS84> *attachment_positions = nullptr)
{
    if (attachment_positions)
        attachment_positions->clear();
    if (annotations.isEmpty())
        return {};
    bool anchored = false;
    for (const MapAnnotation &annotation : annotations)
        if (annotation.anchor)
        {
            anchored = true;
            break;
        }
    if (!anchored)
        return annotations;

    // One index per frame rather than scanning every point for every label.
    // Duplicate UUIDs are ambiguous and cannot resolve an attachment.
    QHash<QUuid, Target> by_id;
    QSet<QUuid> ambiguous;
    for (const Target &target : available_targets)
    {
        if (ambiguous.contains(target.uuid))
            continue;
        if (by_id.contains(target.uuid))
        {
            by_id.remove(target.uuid);
            ambiguous.insert(target.uuid);
        }
        else
            by_id.insert(target.uuid, target);
    }
    QList<MapAnnotation> result;
    result.reserve(annotations.size());
    for (const MapAnnotation &annotation : annotations)
    {
        std::optional<CoordinateWGS84> position = annotation.position_wgs84;
        if (annotation.anchor)
        {
            const QHash<QUuid, Target>::const_iterator target =
                by_id.constFind(annotation.anchor->entity_uuid);
            if (target == by_id.cend() || target->type != annotation.anchor->entity_type)
                continue;
            const auto attachment = positionForTarget(*target, *annotation.anchor);
            if (!attachment)
                continue;
            position = offsetFromTarget(*attachment, *annotation.anchor);
            if (position && attachment_positions)
                attachment_positions->insert(annotation.uuid, *attachment);
        }
        if (!position)
            continue;
        MapAnnotation displayed = annotation;
        displayed.position_wgs84 = *position;
        displayed.anchor.reset();
        result.append(std::move(displayed));
    }
    return result;
}

inline bool references(const QList<MapAnnotation> &annotations, const QUuid &uuid)
{
    for (const MapAnnotation &annotation : annotations)
        if (annotation.anchor && annotation.anchor->entity_uuid == uuid)
            return true;
    return false;
}
} // namespace MapAnnotationPosition

#endif // MAP_CORE_MAP_ANNOTATION_POSITION_H
