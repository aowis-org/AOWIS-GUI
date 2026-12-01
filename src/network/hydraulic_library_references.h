#pragma once

#include <aowis/model/hydraulic/network_hydraulic_distribution.h>

// One dependency inventory for shared-edit warnings and deletion guards.
// Count each referencing asset/record once, even if several of its fields
// use the entry. Network root options and multi-species sources also count.
namespace hydraulic_library_references
{
inline int count(const NetworkHydraulicDistribution &network,
                                           int collection, const QUuid &uuid)
{
    if (uuid.isNull()) return 0;
    int count = 0;
    switch (collection)
    {
    case 0:
        for (const HydraulicLinkPipe &pipe : network.links_pipes)
            if (pipe.material_uuid == uuid) ++count;
        break;
    case 1:
        if (network.options_hydraulic.default_demand_pattern_uuid == uuid ||
            network.options_energy.global_energy_price_pattern_uuid == uuid) ++count;
        for (const HydraulicNodeJunction &node : network.nodes_junctions)
        {
            bool referenced = node.quality_source.pattern_uuid == uuid;
            for (const HydraulicDemand &demand : node.demands)
                referenced = referenced || demand.pattern_uuid == uuid;
            if (referenced) ++count;
        }
        for (const HydraulicNodeReservoir &node : network.nodes_reservoirs)
            if (node.head_pattern_uuid == uuid || node.quality_source.pattern_uuid == uuid) ++count;
        for (const HydraulicNodeTank &node : network.nodes_tanks)
            if (node.quality_source.pattern_uuid == uuid) ++count;
        for (const HydraulicDemandPoint &point : network.demand_points)
        {
            bool referenced = false;
            for (const HydraulicDemand &demand : point.demands)
                referenced = referenced || demand.pattern_uuid == uuid;
            if (referenced) ++count;
        }
        for (const HydraulicLinkPump &pump : network.links_pumps)
            if (pump.speed_pattern_uuid == uuid || pump.price_pattern_uuid == uuid) ++count;
        for (const MultiSpeciesNodeSource &source : network.multi_species.sources)
            if (source.pattern_uuid == uuid) ++count;
        break;
    case 2:
        for (const HydraulicNodeTank &tank : network.nodes_tanks)
            if (tank.volume_curve_uuid == uuid) ++count;
        break;
    case 3:
        for (const HydraulicLinkPump &pump : network.links_pumps)
            if (pump.head_curve_uuid == uuid) ++count;
        break;
    case 4:
        for (const HydraulicLinkPump &pump : network.links_pumps)
            if (pump.efficiency_curve_uuid == uuid) ++count;
        break;
    case 5:
        for (const HydraulicLinkValve &valve : network.links_valves)
            if (valve.head_loss_curve_uuid == uuid) ++count;
        break;
    case 6:
        for (const HydraulicLinkValve &valve : network.links_valves)
            if (valve.characteristic_curve_uuid == uuid) ++count;
        break;
    default: break;
    }
    return count;
}
}
