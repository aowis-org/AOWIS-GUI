#ifndef ENTITY_INSPECTOR_VALVE_H
#define ENTITY_INSPECTOR_VALVE_H

#include <QObject>
#include <QWidget>
#include <QVBoxLayout>
#include <QGridLayout>

#include <QPixmap>
#include <QPushButton>
#include <QLabel>
#include <QLineEdit>
#include <QSpinBox>
#include <QDoubleSpinBox>
#include <QCheckBox>
#include <QComboBox>
#include <QStackedWidget>
#include <optional>
#include <QUuid>

#include "entity_inspector/entity_inspector_widget.h"

#include "widgets/group_box_collapsible.h"

#include <aowis/model/hydraulic/network_hydraulic_distribution.h>
#include "common/_enums_structs.h"
#include "common/_sizes.h"
#include "map/core/map_models.h"

class HydraulicLibraryReferenceWidget;
class UnitNumericSpinBox;

class EntityInspectorValve : public EntityInspectorWidget
{
    Q_OBJECT
public:
    explicit EntityInspectorValve(HydraulicData *hydraulic_data, const HydraulicLinkValve &valve, QWidget *parent = nullptr);

private:
    void addGroupValveConfiguration();
    void bindValve();
    void refreshValve();
    void refreshValveMeasurements();
    void onValveTypeChanged(HydraulicLinkValveType type);
    void refreshValveSettingTooltips();

    HydraulicData *hydraulic_data = nullptr;
    QUuid valve_uuid;

    QComboBox *combo_valve_type = nullptr;
    QLabel *label_setting = nullptr;
    QStackedWidget *stack_setting = nullptr;
    UnitNumericSpinBox *spin_setting_pressure = nullptr;
    UnitNumericSpinBox *spin_setting_flow = nullptr;
    UnitNumericSpinBox *spin_setting_loss = nullptr;
    UnitNumericSpinBox *spin_setting_position = nullptr;
    std::optional<HydraulicLinkValveType> displayed_setting_type_;
    QLabel *label_setting_curve = nullptr;
    GroupBoxCollapsible *group_configuration = nullptr;
    QStackedWidget *stack_setting_curve = nullptr;
    HydraulicLibraryReferenceWidget *headloss_reference = nullptr;
    HydraulicLibraryReferenceWidget *characteristic_reference = nullptr;
    
    QComboBox *combo_status_initial = nullptr;
    QDoubleSpinBox *spin_diameter = nullptr;
    QDoubleSpinBox *spin_loss_coeff = nullptr;
};

#endif // ENTITY_INSPECTOR_VALVE_H
