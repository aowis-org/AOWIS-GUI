#ifndef ENTITY_INSPECTOR_DOCK_H
#define ENTITY_INSPECTOR_DOCK_H

#include <QWidget>
#include <QDockWidget>

#include <QVBoxLayout>

#include "entity_inspector/entity_inspector_annotation.h"
#include "entity_inspector/entity_inspector_tank.h"
#include "entity_inspector/entity_inspector_junction.h"
#include "entity_inspector/entity_inspector_pipe.h"
#include "entity_inspector/entity_inspector_pump.h"
#include "entity_inspector/entity_inspector_valve.h"
#include "entity_inspector/entity_inspector_reservoir.h"
#include "entity_inspector/entity_inspector_demand_point.h"

#include "widgets/group_box_collapsible.h"
#include "network/hydraulic_data.h"

#include <aowis/model/hydraulic/network_hydraulic_distribution.h>
#include "common/_enums_structs.h"
#include "common/_sizes.h"
#include "map/core/map_models.h"

class EntityInspectorDock : public QDockWidget
{
    Q_OBJECT
public:
    explicit EntityInspectorDock(HydraulicData *hydraulic_data, QWidget *parent = nullptr);
    
    //void showEntity(MapNetworkStructs &entity);
    
    void clearEntity();
    
signals:
    void mapAnnotationSelected(const QUuid &uuid);
    void mapAnnotationDraftUpdated(const MapAnnotation &annotation);
    void mapAnnotationDraftCleared();
    void mapAnnotationDraftsChanged();

private:
    HydraulicData *hydraulic_data = nullptr;
    void setInspector(EntityInspectorWidget *inspector);
    
    EntityInspectorWidget *widget_current = nullptr;
    EntityInspectorAnnotation *widget_annotation = nullptr;
    QList<MapAnnotation> pending_annotation_drafts;
    void rememberDraft(const MapAnnotation &annotation);
    void discardDraft(const QUuid &uuid);
    void updateInspectorDraftChoices();
    int tab_index_current = 0;
    
    HeadlossFormulas headloss_formulas_current =
        HeadlossFormulas(HeadlossFormula::HazenWilliams);
    
public slots:
    virtual void onHeadlossFormulaChanged(HeadlossFormulas formulas);
    
public slots:
    void beginAttachedMapAnnotation(const QUuid &entity_uuid, double fraction = 0.5);
    void beginMapAnnotation(const CoordinateWGS84 &coordinate);
    void beginMapAnnotation(const MapAnnotation &draft);
    const QList<MapAnnotation> &pendingMapAnnotations() const;
    std::optional<MapAnnotation> pendingMapAnnotation(const QUuid &uuid) const;
    void removePendingMapAnnotation(const QUuid &uuid);
    void selectPendingMapAnnotation(const QUuid &uuid);
    void movePendingMapAnnotation(const QUuid &uuid, const CoordinateWGS84 &position);
    bool movePendingMapAnnotationAttachment(const QUuid &uuid, double fraction);
    bool setPendingMapAnnotationHeight(const QUuid &uuid, double height_m);
    void showMapAnnotation(const QUuid &uuid);
    void showEntityTank(const HydraulicNodeTank &tank);
    void showEntityJunction(const HydraulicNodeJunction &junction);
    void showEntityPipe(HydraulicLinkPipe pipe);
    void showEntityPump(HydraulicLinkPump pump);
    void showEntityValve(HydraulicLinkValve valve);
    void showEntityReservoir(const HydraulicNodeReservoir &reservoir);
    void showEntityDemandPoint(HydraulicDemandPoint demand_point);
    
};

#endif // ENTITY_INSPECTOR_DOCK_H
