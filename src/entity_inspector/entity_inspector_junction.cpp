#include "entity_inspector/entity_inspector_junction.h"

EntityInspectorJunction::EntityInspectorJunction(HydraulicData *hydraulic_data, const QUuid &uuid, QWidget *parent)
    : EntityInspectorWidget(hydraulic_data, parent)
{
    addGroupOverviewImage(":/icon/junction.png", QString());
    addGroupGeneral(QString());
    addGroupPosition();
    bindHydraulicNode(InfrastructureEntity::Junction, uuid, "Junction");

    addGroupElevation();

    addGroupDemands();
    addGroupSimulation();
    addGroupWaterQualitySimulation();
    addGroupQuality();
    addGroupAlerts();
    addGroupControls();
    addStretches();
}

void EntityInspectorJunction::addGroupQuality()
{
    addGroupNodeQualityInputs();
}
