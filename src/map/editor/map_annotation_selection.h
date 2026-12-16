#ifndef MAP_EDITOR_MAP_ANNOTATION_SELECTION_H
#define MAP_EDITOR_MAP_ANNOTATION_SELECTION_H

#include <aowis/model/map/map_annotation.h>

#include <GeographicLib/Geodesic.hpp>

#include <QHash>
#include <QList>
#include <QPointF>
#include <QRectF>
#include <QSet>
#include <QUuid>

#include <functional>
#include <cmath>
#include <utility>

// The monitor flag is ignored in the Editor. Master map visibility is
// respected by both, while the Inspector can still open hidden records.
namespace MapAnnotationSelection
{
inline QList<MapAnnotation> editorVisible(const QList<MapAnnotation> &annotations)
{
    QList<MapAnnotation> result;
    result.reserve(annotations.size());
    for (MapAnnotation annotation : annotations)
    {
        if (!annotation.style.show_on_map)
            continue;
        annotation.style.visible = true;
        result.append(std::move(annotation));
    }
    return result;
}

// Match hydraulic marker rectangle selection: an annotation is selected only
// if its central geographic position dot lies inside the screen rectangle.
// Direct clicks/context menus still use the full rendered callout footprint.
inline QSet<QUuid> inRectangle(
    const QList<MapAnnotation> &annotations, const QRectF &rectangle,
    int scale_percent,
    const std::function<bool(const MapAnnotation &, QPointF *)> &project)
{
    QSet<QUuid> result;
    if (scale_percent <= 0 || rectangle.isEmpty() || !project)
        return result;
    for (const MapAnnotation &annotation : annotations)
    {
        if (annotation.uuid.isNull() || !annotation.style.visible || !annotation.style.show_on_map)
            continue;
        QPointF position;
        if (!project(annotation, &position))
            continue;
        if (rectangle.contains(position))
            result.insert(annotation.uuid);
    }
    return result;
}

// Translate selected annotations by the same WGS84 geodesic displacement as
// the dragged callout. Input positions are resolved (anchor offsets applied),
// but the caller writes changes through MapAnnotationPosition::place() so
// canonical anchor offsets remain correct.
inline QHash<QUuid, CoordinateWGS84> translatedPositions(
    const QList<MapAnnotation> &resolved, const QSet<QUuid> &selected,
    const QUuid &dragged_uuid, const CoordinateWGS84 &new_dragged_position)
{
    QHash<QUuid, CoordinateWGS84> positions;
    if (selected.isEmpty() || !selected.contains(dragged_uuid))
        return positions;
    const MapAnnotation *dragged = nullptr;
    for (const MapAnnotation &annotation : resolved)
        if (annotation.uuid == dragged_uuid)
        {
            dragged = &annotation;
            break;
        }
    if (!dragged)
        return positions;
    double distance = 0.0;
    double azimuth = 0.0;
    double reverse_azimuth = 0.0;
    GeographicLib::Geodesic::WGS84().Inverse(
        dragged->position_wgs84.latitude_deg,
        dragged->position_wgs84.longitude_deg,
        new_dragged_position.latitude_deg, new_dragged_position.longitude_deg,
        distance, azimuth, reverse_azimuth);
    if (!std::isfinite(distance) || !std::isfinite(azimuth))
        return {};
    for (const MapAnnotation &annotation : resolved)
    {
        if (!selected.contains(annotation.uuid))
            continue;
        CoordinateWGS84 position = annotation.position_wgs84;
        GeographicLib::Geodesic::WGS84().Direct(
            annotation.position_wgs84.latitude_deg,
            annotation.position_wgs84.longitude_deg, azimuth, distance,
            position.latitude_deg, position.longitude_deg);
        positions.insert(annotation.uuid, position);
    }
    return positions;
}
}

#endif // MAP_EDITOR_MAP_ANNOTATION_SELECTION_H
