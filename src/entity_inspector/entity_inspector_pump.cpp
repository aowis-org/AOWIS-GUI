#include "entity_inspector/entity_inspector_text.h"
#include <aowis/model/units/quantity.h>
#include "entity_inspector/entity_inspector_pump.h"
#include "widgets/hydraulic_library_reference_widget.h"
#include "tabs/tab_hydraulic_controls_widget.h"

#include "config/unit_aware_view.h"
#include "config/unit_energy_price_spin_box.h"
#include "config/unit_numeric_spin_box.h"
#include "config/unit_profile_manager.h"

#include <cmath>
#include <optional>

#include <QCheckBox>
#include <QHBoxLayout>

#include <QGridLayout>
#include <QLabel>
#include <QPushButton>
#include <QTimer>
#include <QVBoxLayout>
#include <QSignalBlocker>

namespace
{
constexpr int value_role = Qt::UserRole;
int ruleCountForPump(const NetworkHydraulicDistribution &network, const QUuid &pump_uuid)
{
    int count = 0;
    for (const HydraulicControlRule &rule : network.controls_rules)
    {
        bool targets_pump = false;
        for (const HydraulicControlRuleAction &action : rule.actions_then)
            targets_pump = targets_pump || action.link_uuid == pump_uuid;
        for (const HydraulicControlRuleAction &action : rule.actions_else)
            targets_pump = targets_pump || action.link_uuid == pump_uuid;
        if (targets_pump)
            count++;
    }
    return count;
}
}

EntityInspectorPump::EntityInspectorPump(HydraulicData *hydraulic_data,
                                         const HydraulicLinkPump &pump,
                                         QWidget *parent)
    : EntityInspectorWidget(hydraulic_data, parent),
      hydraulic_data(hydraulic_data),
      pump_uuid(pump.uuid)
{
    addGroupOverviewImage(":/icon/pump.png", pump.id);

    addGroupGeneral(QString());
    bindHydraulicLink(InfrastructureEntity::Pump, this->pump_uuid, "Pump");
    addGroupEndpoints();

    addGroupPumpInput();
    addGroupControls();
    addGroupEnergyCostInput();
    addGroupEnergy();
    addGroupSimulation();
    addGroupWaterQualitySimulation();
    addGroupNoEntitySpecificQualityInputs(QStringLiteral("pump"));
    addGroupAlerts();
    addGroupHistory();
    addStretches();

    bindPump();
}

void EntityInspectorPump::addGroupPumpInput()
{
    GroupBoxCollapsible *group = EntityInspectorText::group(QT_TRANSLATE_NOOP("LiveUiText", "Pump Input"));
    this->group_pump_input = group;
    QGridLayout *grid = new QGridLayout(group);

    QLabel *label_type = LiveUiText::caption<QLabel>(QT_TRANSLATE_NOOP("LiveUiText", "Type"), nullptr);
    this->combo_type = new QComboBox();
    EntityInspectorText::addChoice(this->combo_type, QT_TRANSLATE_NOOP("LiveUiText", "Constant power"), static_cast<int>(HydraulicLinkPumpDefinitionType::ConstantPower));
    EntityInspectorText::addChoice(this->combo_type, QT_TRANSLATE_NOOP("LiveUiText", "1-point curve"), static_cast<int>(HydraulicLinkPumpDefinitionType::OnePointCurve));
    EntityInspectorText::addChoice(this->combo_type, QT_TRANSLATE_NOOP("LiveUiText", "3-point curve"), static_cast<int>(HydraulicLinkPumpDefinitionType::ThreePointCurve));
    EntityInspectorText::addChoice(this->combo_type, QT_TRANSLATE_NOOP("LiveUiText", "From Library"), static_cast<int>(HydraulicLinkPumpDefinitionType::Library));

    EntityInspectorText::addChoice(this->combo_type, QT_TRANSLATE_NOOP("LiveUiText", "Multi-Point Curve"), static_cast<int>(HydraulicLinkPumpDefinitionType::MultiPointCurve));
    this->label_head_curve = LiveUiText::caption<QLabel>(QT_TRANSLATE_NOOP("LiveUiText", "Head Curve"), nullptr);
    HydraulicLibraryReferenceWidget::Binding head_curve_binding;
    head_curve_binding.current = [this]() -> std::optional<QUuid>
    {
        const std::optional<HydraulicLinkPump> pump = this->hydraulic_data->pump(this->pump_uuid);
        if (!pump || pump->definition_type == HydraulicLinkPumpDefinitionType::ConstantPower) return std::nullopt;
        return pump->head_curve_uuid;
    };
    head_curve_binding.assign = [this](const QUuid &uuid)
    {
        return this->hydraulic_data->setPumpHeadCurveUuid(this->pump_uuid, uuid);
    };
    head_curve_binding.createAndAssign = [this](const HydraulicLibraryEditor::Entry &entry) -> QUuid
    {
        const HydraulicCurvePumpHead *item = std::get_if<HydraulicCurvePumpHead>(&entry);
        return item ? this->hydraulic_data->addCurvePumpHeadAndAssign(*item, this->pump_uuid) : QUuid();
    };
    head_curve_binding.selectorObjectName = QStringLiteral("entityInspectorPumpHeadCurve");
    head_curve_binding.unsetText = [] { return LiveUiText::translate(QT_TRANSLATE_NOOP("LiveUiText", "Select curve...")); };
    head_curve_binding.missingText = [](const QUuid &uuid) { return LiveUiText::translate(
        QT_TRANSLATE_NOOP("LiveUiText", "[Missing Curve] %1")).arg(uuid.toString(QUuid::WithoutBraces)); };
    this->head_curve_reference = new HydraulicLibraryReferenceWidget(this->hydraulic_data, 3, head_curve_binding, group);

    this->label_constant_power = LiveUiText::caption<QLabel>(QT_TRANSLATE_NOOP("LiveUiText", "Power"), nullptr);
    this->spin_constant_power = new UnitNumericSpinBox(
        [this]() -> std::optional<double> {
            if (!this->hydraulic_data) return std::nullopt;
            const std::optional<HydraulicLinkPump> pump = this->hydraulic_data->pump(this->pump_uuid);
            if (!pump || pump->definition_type != HydraulicLinkPumpDefinitionType::ConstantPower)
                return std::nullopt;
            return pump->constant_power_kw;
        },
        [this](double kilowatts) {
            if (!this->hydraulic_data) return false;
            const std::optional<HydraulicLinkPump> pump = this->hydraulic_data->pump(this->pump_uuid);
            if (!pump || pump->definition_type != HydraulicLinkPumpDefinitionType::ConstantPower)
                return false;
            return this->hydraulic_data->setPumpConstantPowerKw(this->pump_uuid, kilowatts);
        }, AOWIS_QUANTITY("power"), "kW", 0.0, 1000000.0, 1.0, 3, group);
    LiveUiText::bind(this->spin_constant_power, [this] {
        // A LanguageChange must not replace a partially typed numeric draft.
        if (!this->spin_constant_power->hasFocus())
            this->spin_constant_power->setSpecialValueText(
                LiveUiText::translate(QT_TRANSLATE_NOOP("LiveUiText", "Not configured")));
    });
    connect(this->spin_constant_power, &QAbstractSpinBox::editingFinished, this, [this] {
        this->spin_constant_power->setSpecialValueText(
            LiveUiText::translate(QT_TRANSLATE_NOOP("LiveUiText", "Not configured")));
    });

    QLabel *label_speed_initial = LiveUiText::caption<QLabel>(QT_TRANSLATE_NOOP("LiveUiText", "Initial Speed"), nullptr);
    this->spin_speed_initial = new UnitNumericSpinBox(
        [this]() -> std::optional<double> {
            if (!this->hydraulic_data) return std::nullopt;
            const std::optional<HydraulicLinkPump> pump = this->hydraulic_data->pump(this->pump_uuid);
            return pump ? std::optional<double>(pump->initial_speed_ratio) : std::nullopt;
        },
        [this](double speed_ratio) {
            if (!this->hydraulic_data || !this->hydraulic_data->pump(this->pump_uuid))
                return false;
            return this->hydraulic_data->setPumpInitialSpeed(this->pump_uuid, speed_ratio);
        }, AOWIS_QUANTITY("pump_speed_ratio"), "1", 0.0, 10.0, 0.05, 2, group,
        [](const QString &) { return QStringLiteral(" ×"); });
    LiveUiText::bind(this->spin_speed_initial, [this] {
        if (!this->spin_speed_initial->hasFocus())
            this->spin_speed_initial->setSpecialValueText(
                LiveUiText::translate(QT_TRANSLATE_NOOP("LiveUiText", "0.00 × (off)")));
    });
    connect(this->spin_speed_initial, &QAbstractSpinBox::editingFinished, this, [this] {
        this->spin_speed_initial->setSpecialValueText(
            LiveUiText::translate(QT_TRANSLATE_NOOP("LiveUiText", "0.00 × (off)")));
    });

    QLabel *label_status_initial = LiveUiText::caption<QLabel>(QT_TRANSLATE_NOOP("LiveUiText", "Initial Status"), nullptr);
    this->combo_status_initial = new QComboBox();
    EntityInspectorText::addChoice(this->combo_status_initial, QT_TRANSLATE_NOOP("LiveUiText", "On"), static_cast<int>(HydraulicLinkPumpInitialStatus::On));
    EntityInspectorText::addChoice(this->combo_status_initial, QT_TRANSLATE_NOOP("LiveUiText", "Off"), static_cast<int>(HydraulicLinkPumpInitialStatus::Off));

    QLabel *label_speed_pattern = LiveUiText::caption<QLabel>(QT_TRANSLATE_NOOP("LiveUiText", "Speed Pattern"), nullptr);
    HydraulicLibraryReferenceWidget::Binding speed_pattern_binding;
    speed_pattern_binding.current = [this]() -> std::optional<QUuid>
    {
        const std::optional<HydraulicLinkPump> pump = this->hydraulic_data->pump(this->pump_uuid);
        if (!pump) return std::nullopt;
        return pump->speed_pattern_uuid;
    };
    speed_pattern_binding.assign = [this](const QUuid &uuid)
    {
        return this->hydraulic_data->setPumpSpeedPatternUuid(this->pump_uuid, uuid);
    };
    speed_pattern_binding.createAndAssign = [this](const HydraulicLibraryEditor::Entry &entry) -> QUuid
    {
        const HydraulicPatternTime *item = std::get_if<HydraulicPatternTime>(&entry);
        return item ? this->hydraulic_data->addPumpSpeedPatternAndAssign(*item, this->pump_uuid) : QUuid();
    };
    speed_pattern_binding.selectorObjectName = QStringLiteral("entityInspectorPumpSpeedPattern");
    speed_pattern_binding.unsetText = [] { return LiveUiText::translate(QT_TRANSLATE_NOOP("LiveUiText", "Fixed speed")); };
    speed_pattern_binding.missingText = [](const QUuid &uuid) { return LiveUiText::translate(
        QT_TRANSLATE_NOOP("LiveUiText", "[Missing Pattern] %1")).arg(uuid.toString(QUuid::WithoutBraces)); };
    this->speed_pattern_reference = new HydraulicLibraryReferenceWidget(this->hydraulic_data, 1, speed_pattern_binding, group);

    grid->addWidget(label_type, 0, 0);
    grid->addWidget(this->combo_type, 0, 1);
    grid->addWidget(this->label_constant_power, 1, 0);
    grid->addWidget(this->spin_constant_power, 1, 1);
    grid->addWidget(this->label_head_curve, 2, 0);
    grid->addWidget(this->head_curve_reference, 2, 1);
    grid->addWidget(label_speed_initial, 3, 0);
    grid->addWidget(this->spin_speed_initial, 3, 1);
    grid->addWidget(label_status_initial, 4, 0);
    grid->addWidget(this->combo_status_initial, 4, 1);
    grid->addWidget(label_speed_pattern, 5, 0);
    grid->addWidget(this->speed_pattern_reference, 5, 1);
    connect(group, &GroupBoxCollapsible::signalExpanded, this, [this](GroupBoxCollapsible *) { refreshPump(); });

    layoutConfiguration()->addWidget(group);
    // Subscribe once for this small editor region. The view generation updates
    // its controls only while the pump input is visible.
    new UnitAwareView(this->spin_speed_initial, UnitProfileManager::instance().presentation(),
        [this] { refreshPumpMeasurements(); });
}

void EntityInspectorPump::addGroupControls()
{
    GroupBoxCollapsible *group = EntityInspectorText::group(QT_TRANSLATE_NOOP("LiveUiText", "Controls"));
    QVBoxLayout *layout = new QVBoxLayout(group);

    this->simple_controls = new HydraulicSimpleControlsWidget(this->hydraulic_data, group, this->pump_uuid);
    layout->addWidget(this->simple_controls);

    this->label_rule_controls = new QLabel(group);
    this->label_rule_controls->setWordWrap(true);
    this->label_rule_controls->setVisible(false);
    layout->addWidget(this->label_rule_controls);
    LiveUiText::bind(this->label_rule_controls, [this] { refreshPumpRuleSummary(); });

    layoutConfiguration()->addWidget(group);

}

void EntityInspectorPump::addGroupEnergyCostInput()
{
    GroupBoxCollapsible *group = EntityInspectorText::group(QT_TRANSLATE_NOOP("LiveUiText", "Energy Cost Input"));
    QGridLayout *grid = new QGridLayout(group);

    QLabel *label_efficiency_curve = LiveUiText::caption<QLabel>(QT_TRANSLATE_NOOP("LiveUiText", "Efficiency Curve"), nullptr);
    HydraulicLibraryReferenceWidget::Binding efficiency_curve_binding;
    efficiency_curve_binding.current = [this]() -> std::optional<QUuid>
    {
        const std::optional<HydraulicLinkPump> pump = this->hydraulic_data->pump(this->pump_uuid);
        if (!pump) return std::nullopt;
        return pump->efficiency_input_type == HydraulicLinkPumpEfficiencyInputType::Curve ? pump->efficiency_curve_uuid : QUuid();
    };
    efficiency_curve_binding.assign = [this](const QUuid &uuid)
    {
        return this->hydraulic_data->setPumpEfficiencyInput(this->pump_uuid, HydraulicLinkPumpEfficiencyInputType::Curve, uuid);
    };
    efficiency_curve_binding.createAndAssign = [this](const HydraulicLibraryEditor::Entry &entry) -> QUuid
    {
        const HydraulicCurvePumpEfficiency *item = std::get_if<HydraulicCurvePumpEfficiency>(&entry);
        return item ? this->hydraulic_data->addCurvePumpEfficiencyAndAssign(*item, this->pump_uuid) : QUuid();
    };
    efficiency_curve_binding.selectorObjectName = QStringLiteral("entityInspectorPumpEfficiencyCurve");
    efficiency_curve_binding.unsetText = [] { return LiveUiText::translate(QT_TRANSLATE_NOOP("LiveUiText", "Select curve...")); };
    efficiency_curve_binding.missingText = [](const QUuid &uuid) { return LiveUiText::translate(
        QT_TRANSLATE_NOOP("LiveUiText", "[Missing Curve] %1")).arg(uuid.toString(QUuid::WithoutBraces)); };
    efficiency_curve_binding.alternatives = [this]() -> QList<HydraulicLibraryReferenceWidget::Alternative>
    {
        const std::optional<HydraulicLinkPump> pump = this->hydraulic_data->pump(this->pump_uuid);
        return { {static_cast<int>(HydraulicLinkPumpEfficiencyInputType::Global), LiveUiText::translate(QT_TRANSLATE_NOOP("LiveUiText", "Global"))},
                 {static_cast<int>(HydraulicLinkPumpEfficiencyInputType::Constant), LiveUiText::translate(QT_TRANSLATE_NOOP("LiveUiText", "Constant (%1%)")).arg(QString::number(pump ? pump->constant_efficiency_percent : 0.0, 'f', 1))} };
    };
    efficiency_curve_binding.currentAlternative = [this]() -> std::optional<int>
    {
        const std::optional<HydraulicLinkPump> pump = this->hydraulic_data->pump(this->pump_uuid);
        if (!pump || pump->efficiency_input_type == HydraulicLinkPumpEfficiencyInputType::Curve) return std::nullopt;
        return static_cast<int>(pump->efficiency_input_type);
    };
    efficiency_curve_binding.assignAlternative = [this](int key)
    {
        return this->hydraulic_data->setPumpEfficiencyInput(this->pump_uuid, static_cast<HydraulicLinkPumpEfficiencyInputType>(key), QUuid());
    };
    this->efficiency_curve_reference = new HydraulicLibraryReferenceWidget(this->hydraulic_data, 4, efficiency_curve_binding, group);

    QLabel *label_energy_price = LiveUiText::caption<QLabel>(QT_TRANSLATE_NOOP("LiveUiText", "Energy Price"), nullptr);
    this->spin_energy_price = new UnitEnergyPriceSpinBox(
        [this]() -> std::optional<double> {
            if (!this->hydraulic_data) return std::nullopt;
            const std::optional<HydraulicLinkPump> pump = this->hydraulic_data->pump(this->pump_uuid);
            return pump ? std::optional<double>(pump->energy_price_per_kw_h) : std::nullopt;
        },
        [this](double price_per_kwh) {
            if (!this->hydraulic_data) return false;
            const std::optional<HydraulicLinkPump> pump = this->hydraulic_data->pump(this->pump_uuid);
            if (!pump || pump->energy_price_input_type != HydraulicLinkPumpEnergyPriceInputType::Constant)
                return false;
            return this->hydraulic_data->setPumpEnergyPricePerKwh(this->pump_uuid, price_per_kwh);
        }, group);

    QLabel *label_price_pattern = LiveUiText::caption<QLabel>(QT_TRANSLATE_NOOP("LiveUiText", "Price Pattern"), nullptr);
    HydraulicLibraryReferenceWidget::Binding price_pattern_binding;
    price_pattern_binding.current = [this]() -> std::optional<QUuid>
    {
        const std::optional<HydraulicLinkPump> pump = this->hydraulic_data->pump(this->pump_uuid);
        if (!pump) return std::nullopt;
        return pump->energy_price_input_type == HydraulicLinkPumpEnergyPriceInputType::Pattern ? pump->price_pattern_uuid : QUuid();
    };
    price_pattern_binding.assign = [this](const QUuid &uuid)
    {
        return this->hydraulic_data->setPumpEnergyPriceInput(this->pump_uuid, HydraulicLinkPumpEnergyPriceInputType::Pattern, uuid);
    };
    price_pattern_binding.createAndAssign = [this](const HydraulicLibraryEditor::Entry &entry) -> QUuid
    {
        const HydraulicPatternTime *item = std::get_if<HydraulicPatternTime>(&entry);
        return item ? this->hydraulic_data->addPumpPricePatternAndAssign(*item, this->pump_uuid) : QUuid();
    };
    price_pattern_binding.selectorObjectName = QStringLiteral("entityInspectorPumpPricePattern");
    price_pattern_binding.unsetText = [] { return LiveUiText::translate(QT_TRANSLATE_NOOP("LiveUiText", "[Not set]")); };
    price_pattern_binding.missingText = [](const QUuid &uuid) { return LiveUiText::translate(
        QT_TRANSLATE_NOOP("LiveUiText", "[Missing Pattern] %1")).arg(uuid.toString(QUuid::WithoutBraces)); };
    price_pattern_binding.alternatives = []() -> QList<HydraulicLibraryReferenceWidget::Alternative>
    {
        return { {static_cast<int>(HydraulicLinkPumpEnergyPriceInputType::Global), LiveUiText::translate(QT_TRANSLATE_NOOP("LiveUiText", "Global"))},
                 {static_cast<int>(HydraulicLinkPumpEnergyPriceInputType::Constant), LiveUiText::translate(QT_TRANSLATE_NOOP("LiveUiText", "Constant"))} };
    };
    price_pattern_binding.currentAlternative = [this]() -> std::optional<int>
    {
        const std::optional<HydraulicLinkPump> pump = this->hydraulic_data->pump(this->pump_uuid);
        if (!pump || pump->energy_price_input_type == HydraulicLinkPumpEnergyPriceInputType::Pattern) return std::nullopt;
        return static_cast<int>(pump->energy_price_input_type);
    };
    price_pattern_binding.assignAlternative = [this](int key)
    {
        return this->hydraulic_data->setPumpEnergyPriceInput(this->pump_uuid, static_cast<HydraulicLinkPumpEnergyPriceInputType>(key), QUuid());
    };
    this->price_pattern_reference = new HydraulicLibraryReferenceWidget(this->hydraulic_data, 1, price_pattern_binding, group);

    grid->addWidget(label_efficiency_curve, 0, 0);
    grid->addWidget(this->efficiency_curve_reference, 0, 1);
    grid->addWidget(label_energy_price, 1, 0);
    grid->addWidget(this->spin_energy_price, 1, 1);
    grid->addWidget(label_price_pattern, 2, 0);
    grid->addWidget(this->price_pattern_reference, 2, 1);

    layoutConfiguration()->addWidget(group);
    new UnitAwareView(this->spin_energy_price, UnitProfileManager::instance().presentation(),
        [this] { refreshPumpEnergyPrice(); });
}

void EntityInspectorPump::addGroupEnergy()
{
    GroupBoxCollapsible *group = EntityInspectorText::group(QT_TRANSLATE_NOOP("LiveUiText", "Energy"));
    new QGridLayout(group);
    layoutConfiguration()->addWidget(group);
}

void EntityInspectorPump::bindPump()
{
    connect(this->combo_type, &QComboBox::currentIndexChanged, this, [this](int)
    {
        const HydraulicLinkPumpDefinitionType definition_type =
            static_cast<HydraulicLinkPumpDefinitionType>(
                this->combo_type->currentData(value_role).toInt());
        this->hydraulic_data->setPumpDefinitionType(this->pump_uuid, definition_type);
    });
    connect(this->combo_status_initial, &QComboBox::currentIndexChanged, this, [this](int)
    {
        const HydraulicLinkPumpInitialStatus initial_status =
            static_cast<HydraulicLinkPumpInitialStatus>(
                this->combo_status_initial->currentData(value_role).toInt());
        this->hydraulic_data->setPumpInitialStatus(this->pump_uuid, initial_status);
    });
    connect(this->hydraulic_data, &HydraulicData::signalLinkChanged, this,
            [this](InfrastructureEntity entity_type, const QUuid &uuid)
    {
        if (entity_type == InfrastructureEntity::Pump && uuid == this->pump_uuid)
            QTimer::singleShot(0, this, &EntityInspectorPump::refreshPump);
    });
    connect(this->hydraulic_data, &HydraulicData::signalNetworkLoaded,
            this, &EntityInspectorPump::refreshPump);

    connect(this->hydraulic_data, &HydraulicData::signalLogicalEditRecorded, this, [this] { refreshPumpRuleSummary(); }, Qt::QueuedConnection);
    refreshPump();
}

void EntityInspectorPump::refreshPump()
{
    if (this->hydraulic_data == nullptr || this->pump_uuid.isNull())
        return;

    const std::optional<HydraulicLinkPump> pump = this->hydraulic_data->pump(this->pump_uuid);
    if (!pump.has_value())
        return;

    const QSignalBlocker type_blocker(this->combo_type);
    const QSignalBlocker status_blocker(this->combo_status_initial);

    const int type_index = this->combo_type->findData(
        static_cast<int>(pump->definition_type), value_role);
    this->combo_type->setCurrentIndex(type_index >= 0 ? type_index : 0);
    const bool constant_power = pump->definition_type == HydraulicLinkPumpDefinitionType::ConstantPower;
    // A pending constant-power edit must not survive switching to a curve or
    // library-defined pump. Display refreshes never write the rounded values.
    if (!constant_power) this->spin_constant_power->cancelEdit();
    const bool expanded = this->group_pump_input->isChecked();
    this->label_constant_power->setVisible(expanded && constant_power);
    this->spin_constant_power->setVisible(expanded && constant_power);
    this->label_head_curve->setVisible(expanded && !constant_power);
    this->head_curve_reference->setVisible(expanded && !constant_power);
    this->head_curve_reference->refresh();
    refreshPumpMeasurements();

    const int status_index = this->combo_status_initial->findData(
        static_cast<int>(pump->initial_status), value_role);
    this->combo_status_initial->setCurrentIndex(status_index >= 0 ? status_index : 0);

    this->speed_pattern_reference->refresh();

    this->efficiency_curve_reference->refresh();
    if (pump->energy_price_input_type != HydraulicLinkPumpEnergyPriceInputType::Constant)
        this->spin_energy_price->cancelEdit();
    refreshPumpEnergyPrice();
    this->price_pattern_reference->refresh();
    refreshPumpRuleSummary();
}

void EntityInspectorPump::refreshPumpEnergyPrice()
{
    if (!this->hydraulic_data)
        return;
    const UnitPresentationContext &context = UnitProfileManager::instance().presentation();
    const QString currency = this->hydraulic_data->networkHydraulicDistribution().options_energy.currency_iso4217;
    const bool refreshed = this->spin_energy_price->refreshUnits(context, currency);
    const std::optional<HydraulicLinkPump> pump = this->hydraulic_data->pump(this->pump_uuid);
    this->spin_energy_price->setEnabled(refreshed && pump &&
        pump->energy_price_input_type == HydraulicLinkPumpEnergyPriceInputType::Constant);
}

void EntityInspectorPump::refreshPumpMeasurements()
{
    const UnitPresentationContext &context = UnitProfileManager::instance().presentation();
    this->spin_constant_power->refreshUnits(context);
    this->spin_speed_initial->refreshUnits(context);
}

void EntityInspectorPump::refreshPumpRuleSummary()
{
    if (!this->hydraulic_data || !this->label_rule_controls)
        return;
    const int count = ruleCountForPump(this->hydraulic_data->networkHydraulicDistribution(), this->pump_uuid);
    this->label_rule_controls->setVisible(count > 0);
    if (count > 0)
        this->label_rule_controls->setText(QCoreApplication::translate(
            "EntityInspectorPump",
            "%n rule-based control also targets this pump. The controls above are the pump's simple EPANET controls.",
            nullptr, count));
}
