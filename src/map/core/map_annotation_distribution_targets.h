#ifndef MAP_CORE_MAP_ANNOTATION_DISTRIBUTION_TARGETS_H
#define MAP_CORE_MAP_ANNOTATION_DISTRIBUTION_TARGETS_H

#include "map/core/map_annotation_position.h"
#include <aowis/model/hydraulic/network_hydraulic_distribution.h>

// Distribution-only adapter. Other engineering domains provide their own
// typed target lists to the shared position engine, never hydraulic entities.
namespace MapAnnotationPosition
{
inline QList<Target> targets(const NetworkHydraulicDistribution &network,
                             const QSet<QUuid> &only = {})
{
    QList<Target> result;
    for (const HydraulicNodeJunction &node : network.nodes_junctions)
        if (only.isEmpty() || only.contains(node.uuid))
            result.append(Target{node.uuid, QStringLiteral("HydraulicNodeJunction"), node.id,
                       node.coordinate_wgs84});
    for (const HydraulicNodeReservoir &node : network.nodes_reservoirs)
        if (only.isEmpty() || only.contains(node.uuid))
            result.append(Target{node.uuid, QStringLiteral("HydraulicNodeReservoir"), node.id,
                       node.coordinate_wgs84});
    for (const HydraulicNodeTank &node : network.nodes_tanks)
        if (only.isEmpty() || only.contains(node.uuid))
            result.append(Target{node.uuid, QStringLiteral("HydraulicNodeTank"), node.id,
                       node.coordinate_wgs84});
    for (const HydraulicDemandPoint &point : network.demand_points)
        if (only.isEmpty() || only.contains(point.uuid))
            result.append(Target{point.uuid, QStringLiteral("HydraulicDemandPoint"), point.id,
                       point.coordinate_wgs84});
    // Build the endpoint index once, including nodes outside the requested
    // target set. Never substitute arbitrary geometry for ambiguous endpoints.
    QHash<QUuid, CoordinateWGS84> nodes;
    QSet<QUuid> ambiguous;
    const auto indexNode = [&](const auto &node)
    {
        if (nodes.contains(node.uuid))
            ambiguous.insert(node.uuid);
        nodes.insert(node.uuid, node.coordinate_wgs84);
    };
    for (const auto &node : network.nodes_junctions) indexNode(node);
    for (const auto &node : network.nodes_reservoirs) indexNode(node);
    for (const auto &node : network.nodes_tanks) indexNode(node);
    const auto appendLink = [&](const auto &link, const QString &type)
    {
        if (!only.isEmpty() && !only.contains(link.uuid))
            return;
        Target target{link.uuid, type, link.id, {}};
        if (nodes.contains(link.node_uuid_from) && nodes.contains(link.node_uuid_to)
            && !ambiguous.contains(link.node_uuid_from) && !ambiguous.contains(link.node_uuid_to))
        {
            target.polyline.append(nodes.value(link.node_uuid_from));
            for (const auto &vertex : link.vertices)
                target.polyline.append(vertex.coordinate_wgs84);
            target.polyline.append(nodes.value(link.node_uuid_to));
        }
        result.append(std::move(target));
    };
    for (const auto &link : network.links_pipes)
        appendLink(link, QStringLiteral("HydraulicLinkPipe"));
    for (const auto &link : network.links_pumps)
        appendLink(link, QStringLiteral("HydraulicLinkPump"));
    for (const auto &link : network.links_valves)
        appendLink(link, QStringLiteral("HydraulicLinkValve"));
    return result;
}

inline std::optional<CoordinateWGS84> targetPosition(
    const NetworkHydraulicDistribution &network, const MapAnnotationAnchor &anchor)
{
    QSet<QUuid> only;
    only.insert(anchor.entity_uuid);
    return targetPosition(targets(network, only), anchor);
}

inline std::optional<CoordinateWGS84> resolve(
    const NetworkHydraulicDistribution &network, const MapAnnotation &annotation)
{
    if (!annotation.anchor)
        return annotation.position_wgs84;
    return resolve(targets(network, QSet<QUuid>{annotation.anchor->entity_uuid}),
                   annotation);
}

inline bool place(const NetworkHydraulicDistribution &network, MapAnnotation &annotation,
                  const CoordinateWGS84 &position)
{
    if (!annotation.anchor)
        return place(QList<Target>{}, annotation, position);
    return place(targets(network, QSet<QUuid>{annotation.anchor->entity_uuid}),
                 annotation, position);
}

inline bool moveAttachment(const NetworkHydraulicDistribution &network,
                           MapAnnotation &annotation, double fraction)
{
    if (!annotation.anchor)
        return false;
    return moveAttachment(targets(network, QSet<QUuid>{annotation.anchor->entity_uuid}),
                          annotation, fraction);
}

inline std::optional<double> nearestAttachmentFraction(
    const NetworkHydraulicDistribution &network, const MapAnnotationAnchor &anchor,
    const CoordinateWGS84 &pick)
{
    if (!anchor.link_fraction || !aowis::model::mapAnnotationAnchorIsLink(anchor.entity_type))
        return std::nullopt;
    const auto found = targets(network, QSet<QUuid>{anchor.entity_uuid});
    if (found.size() != 1 || found.first().type != anchor.entity_type)
        return std::nullopt;
    return nearestPolylineFraction(found.first().polyline, pick);
}

inline QList<MapAnnotation> drawable(const NetworkHydraulicDistribution &network,
                                      const QList<MapAnnotation> &annotations,
                                      QHash<QUuid, CoordinateWGS84> *attachment_positions = nullptr)
{
    // Index the network once for all annotations, not once per callout.
    QSet<QUuid> needed;
    for (const MapAnnotation &annotation : annotations)
        if (annotation.anchor)
            needed.insert(annotation.anchor->entity_uuid);
    if (needed.isEmpty())
    {
        if (attachment_positions) attachment_positions->clear();
        return annotations;
    }
    return drawable(targets(network, needed), annotations, attachment_positions);
}

// New entity-attached note: initially 10 m north of attachment, so
// the callout has a visible leader on a north-up map; it is freely movable.
inline std::optional<MapAnnotation> newAttachedDraft(
    const NetworkHydraulicDistribution &network, const QUuid &uuid,
    double fraction = 0.5)
{
    const QList<Target> found = targets(network, QSet<QUuid>{uuid});
    if (found.size() != 1)
        return std::nullopt;
    const Target &target = found.first();
    if (fraction == 0.5 && target.polyline.size() > 2
        && (target.type == QStringLiteral("HydraulicLinkPump")
            || target.type == QStringLiteral("HydraulicLinkValve")))
    {
        // Device icons are drawn at their first stored intermediate vertex.
        double total = 0.0;
        for (qsizetype i = 1; i < target.polyline.size(); ++i)
            total += segmentLength(target.polyline.at(i - 1), target.polyline.at(i));
        if (std::isfinite(total) && total > 0.0)
            fraction = segmentLength(target.polyline.at(0), target.polyline.at(1)) / total;
    }
    MapAnnotation draft;
    draft.uuid = QUuid::createUuid();
    draft.anchor = makeAnchor(uuid, found.first().type, fraction);
    const auto attachment = targetPosition(found, *draft.anchor);
    if (!attachment)
        return std::nullopt;
    draft.anchor->offset_north_m = 10.0;
    const auto position = offsetFromTarget(*attachment, *draft.anchor);
    if (!position)
        return std::nullopt;
    draft.position_wgs84 = *position;
    draft.style.show_background = true;
    return draft;
}

} // namespace MapAnnotationPosition

#endif // MAP_CORE_MAP_ANNOTATION_DISTRIBUTION_TARGETS_H
