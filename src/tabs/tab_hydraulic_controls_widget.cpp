#include "config/live_ui_text.h"
#include "tabs/tab_hydraulic_controls_widget.h"
#include "network/hydraulic_data.h"
#include "network/hydraulic_rule_dependencies.h"
#include "config/unit_numeric_spin_box.h"
#include "config/unit_profile_manager.h"
#include "config/unit_aware_view.h"
#include <aowis/model/serialization/model_codec.h>
#include <aowis/model/units/quantity.h>
#include <QMenu>
#include <QPalette>
#include <QTime>
#include <QAction>
#include <QTimeEdit>
#include <QTimer>
#include <QStringList>
#include <QPointer>

#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QCoreApplication>
#include <QEvent>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPushButton>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QShowEvent>
#include <QSizePolicy>
#include <QVBoxLayout>

#include <cmath>
#include <functional>
#include <optional>
#include <cstddef>

namespace
{
// This entire screen is GUI-owned.  Fixed translation contexts survive the
// renderer extraction and do not depend on the locations of C++ source files.
QString controlText(const char *source)
{
    return QCoreApplication::translate("HydraulicControlsWidget", source);
}

void localizeRow(QFormLayout *form, QWidget *field, const char *source, QWidget *parent)
{
    QLabel *label = new QLabel(parent);
    LiveUiText::bind(label, [label, source]() { label->setText(controlText(source)); });
    form->addRow(label, field);
}

void localizePlaceholder(QLineEdit *field)
{
    LiveUiText::bind(field, [field]() {
        field->setPlaceholderText(controlText(QT_TRANSLATE_NOOP("HydraulicControlsWidget", "Unset")));
    });
}

// Qt retranslates standard QDialogButtonBox buttons itself.  Restore our
// catalogue after that event so the labels also change on already-open modals.
class ControlDialogButtons final : public QDialogButtonBox
{
public:
    explicit ControlDialogButtons(QWidget *parent)
        : QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, parent)
    {
        retranslate();
    }

protected:
    bool event(QEvent *event) override
    {
        const bool handled = QDialogButtonBox::event(event);
        if (event->type() == QEvent::LanguageChange)
            retranslate();
        return handled;
    }

private:
    void retranslate()
    {
        QPushButton *save = button(QDialogButtonBox::Save);
        QPushButton *cancel = button(QDialogButtonBox::Cancel);
        if (save != nullptr)
            save->setText(controlText(QT_TRANSLATE_NOOP("HydraulicControlsWidget", "Save")));
        if (cancel != nullptr)
            cancel->setText(controlText(QT_TRANSLATE_NOOP("HydraulicControlsWidget", "Cancel")));
    }
};

void localizeTitle(QDialog *dialog, const char *source)
{
    LiveUiText::bind(dialog, [dialog, source]() { dialog->setWindowTitle(controlText(source)); });
}

const char *const logic_names[] = {
    QT_TRANSLATE_NOOP("HydraulicControlsWidget", "IF"),
    QT_TRANSLATE_NOOP("HydraulicControlsWidget", "AND"),
    QT_TRANSLATE_NOOP("HydraulicControlsWidget", "OR")
};
const char *const object_names[] = {
    QT_TRANSLATE_NOOP("HydraulicControlsWidget", "Node"),
    QT_TRANSLATE_NOOP("HydraulicControlsWidget", "Link"),
    QT_TRANSLATE_NOOP("HydraulicControlsWidget", "System")
};
const char *const variable_names[] = {
    QT_TRANSLATE_NOOP("HydraulicControlsWidget", "Demand"),
    QT_TRANSLATE_NOOP("HydraulicControlsWidget", "Head"),
    QT_TRANSLATE_NOOP("HydraulicControlsWidget", "Grade"),
    QT_TRANSLATE_NOOP("HydraulicControlsWidget", "Level"),
    QT_TRANSLATE_NOOP("HydraulicControlsWidget", "Pressure"),
    QT_TRANSLATE_NOOP("HydraulicControlsWidget", "Flow"),
    QT_TRANSLATE_NOOP("HydraulicControlsWidget", "Status"),
    QT_TRANSLATE_NOOP("HydraulicControlsWidget", "Setting"),
    QT_TRANSLATE_NOOP("HydraulicControlsWidget", "Power"),
    QT_TRANSLATE_NOOP("HydraulicControlsWidget", "Time"),
    QT_TRANSLATE_NOOP("HydraulicControlsWidget", "Clock Time"),
    QT_TRANSLATE_NOOP("HydraulicControlsWidget", "Fill Time"),
    QT_TRANSLATE_NOOP("HydraulicControlsWidget", "Drain Time")
};
const char *const comparison_names[] = {
    QT_TRANSLATE_NOOP("HydraulicControlsWidget", "="),
    QT_TRANSLATE_NOOP("HydraulicControlsWidget", "!="),
    QT_TRANSLATE_NOOP("HydraulicControlsWidget", "<="),
    QT_TRANSLATE_NOOP("HydraulicControlsWidget", ">="),
    QT_TRANSLATE_NOOP("HydraulicControlsWidget", "<"),
    QT_TRANSLATE_NOOP("HydraulicControlsWidget", ">"),
    QT_TRANSLATE_NOOP("HydraulicControlsWidget", "IS"),
    QT_TRANSLATE_NOOP("HydraulicControlsWidget", "IS NOT"),
    QT_TRANSLATE_NOOP("HydraulicControlsWidget", "BELOW"),
    QT_TRANSLATE_NOOP("HydraulicControlsWidget", "ABOVE")
};
const char *const status_names[] = {
    QT_TRANSLATE_NOOP("HydraulicControlsWidget", "(unset)"),
    QT_TRANSLATE_NOOP("HydraulicControlsWidget", "Open"),
    QT_TRANSLATE_NOOP("HydraulicControlsWidget", "Closed"),
    QT_TRANSLATE_NOOP("HydraulicControlsWidget", "Active")
};
const char *const setting_names[] = {
    QT_TRANSLATE_NOOP("HydraulicControlsWidget", "Pump speed ratio"),
    QT_TRANSLATE_NOOP("HydraulicControlsWidget", "Valve pressure head (m)"),
    QT_TRANSLATE_NOOP("HydraulicControlsWidget", "Valve flow (m³/h)"),
    QT_TRANSLATE_NOOP("HydraulicControlsWidget", "Valve loss coefficient"),
    QT_TRANSLATE_NOOP("HydraulicControlsWidget", "Valve position (%)")
};
const char *const numeric_names[] = {
    QT_TRANSLATE_NOOP("HydraulicControlsWidget", "Demand (m³/h)"),
    QT_TRANSLATE_NOOP("HydraulicControlsWidget", "Hydraulic head (m)"),
    QT_TRANSLATE_NOOP("HydraulicControlsWidget", "Water level (m)"),
    QT_TRANSLATE_NOOP("HydraulicControlsWidget", "Pressure head (m)"),
    QT_TRANSLATE_NOOP("HydraulicControlsWidget", "Flow (m³/h)"),
    QT_TRANSLATE_NOOP("HydraulicControlsWidget", "Power (kW)")
};
const char *const time_names[] = {
    QT_TRANSLATE_NOOP("HydraulicControlsWidget", "Elapsed time (s)"),
    QT_TRANSLATE_NOOP("HydraulicControlsWidget", "Time of day (s)"),
    QT_TRANSLATE_NOOP("HydraulicControlsWidget", "Fill time (s)"),
    QT_TRANSLATE_NOOP("HydraulicControlsWidget", "Drain time (s)")
};

template<std::size_t N>
QString enumText(const char *const (&names)[N], int index)
{
    if (index < 0 || index >= int(N))
        return QString();
    return controlText(names[index]);
}

template<typename Entity>
const Entity *lookup(const QList<Entity> &items, const QUuid &uuid)
{
    for (const Entity &item : items)
        if (item.uuid == uuid) return &item;
    return nullptr;
}

template<std::size_t N>
QComboBox *enumeration(QWidget *parent, const char *const (&labels)[N], int selected)
{
    QComboBox *combo = new QComboBox(parent);
    for (const char *source : labels)
        combo->addItem(controlText(source));
    combo->setCurrentIndex(selected);
    // Preserve enum ordinal/currentIndex and never emit value-change signals.
    const char *const *sources = labels;
    LiveUiText::bind(combo, [combo, sources]() {
        const QSignalBlocker blocker(combo);
        for (int index = 0; index < int(N); ++index)
            combo->setItemText(index, controlText(sources[index]));
    });
    return combo;
}

QLineEdit *numberField(QWidget *parent, const std::optional<double> &value)
{
    return new QLineEdit(value ? QString::number(*value, 'g', 17) : QString(), parent);
}

QLineEdit *timeField(QWidget *parent, const std::optional<quint64> &value)
{
    return new QLineEdit(value ? QString::number(*value) : QString(), parent);
}

bool readNumber(QLineEdit *field, std::optional<double> *out)
{
    const QString text = field->text().trimmed();
    if (text.isEmpty()) { out->reset(); return true; }
    bool ok = false;
    const double value = text.toDouble(&ok);
    if (!ok || !std::isfinite(value)) return false;
    *out = value;
    return true;
}

bool readTime(QLineEdit *field, std::optional<quint64> *out)
{
    const QString text = field->text().trimmed();
    if (text.isEmpty()) { out->reset(); return true; }
    bool ok = false;
    const quint64 value = text.toULongLong(&ok);
    if (!ok) return false;
    *out = value;
    return true;
}

void addSettingFields(QFormLayout *form, QWidget *parent,
                      const HydraulicControlLinkSetting &setting,
                      QList<QLineEdit *> *fields)
{
    const std::optional<double> values[] = {
        setting.pump_speed_ratio, setting.valve_pressure_head_m,
        setting.valve_flow_m3_per_h, setting.valve_loss_coefficient,
        setting.valve_position_percent
    };
    for (int index = 0; index < 5; ++index)
    {
        QLineEdit *field = numberField(parent, values[index]);
        localizePlaceholder(field);
        localizeRow(form, field, setting_names[index], parent);
        fields->append(field);
    }
}

bool readSettingFields(const QList<QLineEdit *> &fields, HydraulicControlLinkSetting *setting)
{
    return fields.size() == 5
        && readNumber(fields.at(0), &setting->pump_speed_ratio)
        && readNumber(fields.at(1), &setting->valve_pressure_head_m)
        && readNumber(fields.at(2), &setting->valve_flow_m3_per_h)
        && readNumber(fields.at(3), &setting->valve_loss_coefficient)
        && readNumber(fields.at(4), &setting->valve_position_percent);
}

void addReference(QComboBox *combo, const char *kind, const QString &id, const QUuid &uuid)
{
    combo->addItem(QString(), uuid);
    const int index = combo->count() - 1;
    combo->setItemData(index, QString::fromUtf8(kind), Qt::UserRole + 1);
    combo->setItemData(index, id, Qt::UserRole + 2);
}

void localizeReferences(QComboBox *combo)
{
    const QSignalBlocker blocker(combo);
    for (int index = 0; index < combo->count(); ++index)
    {
        const QByteArray source = combo->itemData(index, Qt::UserRole + 1).toString().toUtf8();
        const QString caption = controlText(source.constData());
        combo->setItemText(index, index == 0 ? caption
            : caption.arg(combo->itemData(index, Qt::UserRole + 2).toString()));
    }
}

QComboBox *referenceSelector(QWidget *parent, const NetworkHydraulicDistribution &network,
                             bool links, const QUuid &selected)
{
    QComboBox *combo = new QComboBox(parent);
    addReference(combo, QT_TRANSLATE_NOOP("HydraulicControlsWidget", "(none)"), QString(), QUuid());
    if (links)
    {
        for (const HydraulicLinkPipe &item : network.links_pipes)
            addReference(combo, QT_TRANSLATE_NOOP("HydraulicControlsWidget", "Pipe: %1"), item.id, item.uuid);
        for (const HydraulicLinkPump &item : network.links_pumps)
            addReference(combo, QT_TRANSLATE_NOOP("HydraulicControlsWidget", "Pump: %1"), item.id, item.uuid);
        for (const HydraulicLinkValve &item : network.links_valves)
            addReference(combo, QT_TRANSLATE_NOOP("HydraulicControlsWidget", "Valve: %1"), item.id, item.uuid);
    }
    else
    {
        for (const HydraulicNodeJunction &item : network.nodes_junctions)
            addReference(combo, QT_TRANSLATE_NOOP("HydraulicControlsWidget", "Junction: %1"), item.id, item.uuid);
        for (const HydraulicNodeReservoir &item : network.nodes_reservoirs)
            addReference(combo, QT_TRANSLATE_NOOP("HydraulicControlsWidget", "Reservoir: %1"), item.id, item.uuid);
        for (const HydraulicNodeTank &item : network.nodes_tanks)
            addReference(combo, QT_TRANSLATE_NOOP("HydraulicControlsWidget", "Tank: %1"), item.id, item.uuid);
    }
    if (!selected.isNull() && combo->findData(selected) < 0)
        addReference(combo, QT_TRANSLATE_NOOP("HydraulicControlsWidget", "Missing reference: %1"),
                     selected.toString(QUuid::WithoutBraces), selected);
    for (int index = 0; index < combo->count(); ++index)
    {
        if (combo->itemData(index).toUuid() == selected)
        {
            combo->setCurrentIndex(index);
            break;
        }
    }
    LiveUiText::bind(combo, [combo]() { localizeReferences(combo); });
    return combo;
}

QFormLayout *scrollingForm(QDialog *dialog, QVBoxLayout *layout)
{
    QScrollArea *scroll = new QScrollArea(dialog);
    scroll->setWidgetResizable(true);
    QWidget *body = new QWidget(scroll);
    QFormLayout *form = new QFormLayout(body);
    scroll->setWidget(body);
    layout->addWidget(scroll, 1);
    return form;
}

void addDialogButtons(QDialog *dialog, QVBoxLayout *layout)
{
    QDialogButtonBox *buttons = new ControlDialogButtons(dialog);
    layout->addWidget(buttons);
    QObject::connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
}

bool editPremise(QWidget *parent, const NetworkHydraulicDistribution &network,
                 HydraulicControlRulePremise *premise)
{
    QDialog dialog(parent);
    localizeTitle(&dialog, QT_TRANSLATE_NOOP("HydraulicControlsWidget", "Rule premise"));
    dialog.resize(545, 670);
    QVBoxLayout *layout = new QVBoxLayout(&dialog);
    QFormLayout *form = scrollingForm(&dialog, layout);
    QComboBox *logical = enumeration(&dialog, logic_names, int(premise->logical_operator));
    QComboBox *object = enumeration(&dialog, object_names, int(premise->object));
    object->setObjectName(QStringLiteral("premiseObject"));
    QComboBox *reference = new QComboBox(&dialog);
    const QUuid old_uuid = premise->object_uuid;
    const std::function<void()> refresh_references = [object, reference, &dialog, &network, old_uuid]()
    {
        const bool system = object->currentIndex() == int(HydraulicControlRuleObject::System);
        QComboBox *choices = referenceSelector(&dialog, network,
            object->currentIndex() == int(HydraulicControlRuleObject::Link), old_uuid);
        reference->clear();
        for (int index = 0; index < choices->count(); ++index)
        {
            reference->addItem(choices->itemText(index), choices->itemData(index));
            reference->setItemData(index, choices->itemData(index, Qt::UserRole + 1), Qt::UserRole + 1);
            reference->setItemData(index, choices->itemData(index, Qt::UserRole + 2), Qt::UserRole + 2);
        }
        reference->setCurrentIndex(choices->currentIndex());
        reference->setEnabled(!system);
        delete choices;
    };
    refresh_references();
    LiveUiText::bind(reference, [reference]() { localizeReferences(reference); });
    QObject::connect(object, QOverload<int>::of(&QComboBox::currentIndexChanged),
                     &dialog, [refresh_references](int) { refresh_references(); });
    QComboBox *variable = enumeration(&dialog, variable_names, int(premise->variable));
    variable->setObjectName(QStringLiteral("premiseVariable"));
    QComboBox *comparison = enumeration(&dialog, comparison_names, int(premise->comparison));
    QComboBox *status = enumeration(&dialog, status_names,
        premise->status ? int(*premise->status) + 1 : 0);
    localizeRow(form, logical, QT_TRANSLATE_NOOP("HydraulicControlsWidget", "Logic"), &dialog);
    localizeRow(form, object, QT_TRANSLATE_NOOP("HydraulicControlsWidget", "Object type"), &dialog);
    localizeRow(form, reference, QT_TRANSLATE_NOOP("HydraulicControlsWidget", "Object"), &dialog);
    localizeRow(form, variable, QT_TRANSLATE_NOOP("HydraulicControlsWidget", "Variable"), &dialog);
    localizeRow(form, comparison, QT_TRANSLATE_NOOP("HydraulicControlsWidget", "Comparison"), &dialog);
    localizeRow(form, status, QT_TRANSLATE_NOOP("HydraulicControlsWidget", "Status"), &dialog);
    const std::optional<double> numeric_values[] = {premise->demand_m3_per_h,
        premise->hydraulic_head_m, premise->water_level_m, premise->pressure_head_m,
        premise->flow_m3_per_h, premise->power_kw};
    QList<QLineEdit *> values;
    for (int index = 0; index < 6; ++index)
    {
        QLineEdit *field = numberField(&dialog, numeric_values[index]);
        localizePlaceholder(field);
        localizeRow(form, field, numeric_names[index], &dialog);
        values.append(field);
    }
    QList<QLineEdit *> setting_fields;
    addSettingFields(form, &dialog, premise->link_setting, &setting_fields);
    const std::optional<quint64> time_values[] = {premise->elapsed_time_s,
        premise->time_of_day_s, premise->fill_time_s, premise->drain_time_s};
    QList<QLineEdit *> times;
    for (int index = 0; index < 4; ++index)
    {
        QLineEdit *field = timeField(&dialog, time_values[index]);
        if (index == 0) field->setObjectName(QStringLiteral("premiseElapsedTime"));
        localizePlaceholder(field);
        localizeRow(form, field, time_names[index], &dialog);
        times.append(field);
    }
    addDialogButtons(&dialog, layout);
    QDialogButtonBox *buttons = dialog.findChild<QDialogButtonBox *>();
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, [&]()
    {
        HydraulicControlRulePremise edited = *premise;
        edited.logical_operator = HydraulicControlRuleLogicalOperator(logical->currentIndex());
        edited.object = HydraulicControlRuleObject(object->currentIndex());
        edited.object_uuid = edited.object == HydraulicControlRuleObject::System
            ? QUuid() : reference->currentData().toUuid();
        edited.variable = HydraulicControlRuleVariable(variable->currentIndex());
        edited.comparison = HydraulicControlRuleOperator(comparison->currentIndex());
        edited.status = status->currentIndex() == 0 ? std::optional<HydraulicControlRuleStatus>()
            : std::optional<HydraulicControlRuleStatus>(HydraulicControlRuleStatus(status->currentIndex() - 1));
        if (!readNumber(values.at(0), &edited.demand_m3_per_h)
            || !readNumber(values.at(1), &edited.hydraulic_head_m)
            || !readNumber(values.at(2), &edited.water_level_m)
            || !readNumber(values.at(3), &edited.pressure_head_m)
            || !readNumber(values.at(4), &edited.flow_m3_per_h)
            || !readNumber(values.at(5), &edited.power_kw)
            || !readSettingFields(setting_fields, &edited.link_setting)
            || !readTime(times.at(0), &edited.elapsed_time_s)
            || !readTime(times.at(1), &edited.time_of_day_s)
            || !readTime(times.at(2), &edited.fill_time_s)
            || !readTime(times.at(3), &edited.drain_time_s))
        {
            QMessageBox::warning(&dialog, controlText(QT_TRANSLATE_NOOP("HydraulicControlsWidget", "Invalid premise")),
                controlText(QT_TRANSLATE_NOOP("HydraulicControlsWidget", "Numerical fields must contain finite numbers, and times must be non-negative integers.")));
            return;
        }
        if (edited.object != HydraulicControlRuleObject::System && edited.object_uuid.isNull())
        {
            QMessageBox::warning(&dialog, controlText(QT_TRANSLATE_NOOP("HydraulicControlsWidget", "Invalid premise")),
                controlText(QT_TRANSLATE_NOOP("HydraulicControlsWidget", "Select an existing node or link.")));
            return;
        }
        *premise = edited;
        dialog.accept();
    });
    return dialog.exec() == QDialog::Accepted;
}

bool editAction(QWidget *parent, const NetworkHydraulicDistribution &network, HydraulicControlRuleAction *action)
{
    QDialog dialog(parent);
    localizeTitle(&dialog, QT_TRANSLATE_NOOP("HydraulicControlsWidget", "Rule action"));
    dialog.resize(490, 470);
    QVBoxLayout *layout = new QVBoxLayout(&dialog);
    QFormLayout *form = scrollingForm(&dialog, layout);
    QComboBox *reference = referenceSelector(&dialog, network, true, action->link_uuid);
    reference->setObjectName(QStringLiteral("actionLink"));
    QComboBox *status = enumeration(&dialog, status_names,
        action->status ? int(*action->status) + 1 : 0);
    status->setObjectName(QStringLiteral("actionStatus"));
    localizeRow(form, reference, QT_TRANSLATE_NOOP("HydraulicControlsWidget", "Target link"), &dialog);
    localizeRow(form, status, QT_TRANSLATE_NOOP("HydraulicControlsWidget", "Status"), &dialog);
    QList<QLineEdit *> setting_fields;
    addSettingFields(form, &dialog, action->setting, &setting_fields);
    addDialogButtons(&dialog, layout);
    QDialogButtonBox *buttons = dialog.findChild<QDialogButtonBox *>();
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, [&]()
    {
        HydraulicControlRuleAction edited = *action;
        edited.link_uuid = reference->currentData().toUuid();
        edited.status = status->currentIndex() == 0 ? std::optional<HydraulicControlRuleStatus>()
            : std::optional<HydraulicControlRuleStatus>(HydraulicControlRuleStatus(status->currentIndex() - 1));
        if (edited.link_uuid.isNull() || !readSettingFields(setting_fields, &edited.setting))
        {
            QMessageBox::warning(&dialog, controlText(QT_TRANSLATE_NOOP("HydraulicControlsWidget", "Invalid action")),
                controlText(QT_TRANSLATE_NOOP("HydraulicControlsWidget", "Select a valid link and enter finite setting values.")));
            return;
        }
        *action = edited;
        dialog.accept();
    });
    return dialog.exec() == QDialog::Accepted;
}

QString assetName(const NetworkHydraulicDistribution &network, const QUuid &uuid);

QString premiseSummary(const NetworkHydraulicDistribution &network, const HydraulicControlRulePremise &premise)
{
    const QString object = premise.object == HydraulicControlRuleObject::System
        ? enumText(object_names, int(premise.object)) : assetName(network, premise.object_uuid);
    QString text = QStringLiteral("%1 %2 | %3 %4")
        .arg(enumText(logic_names, int(premise.logical_operator)), object,
             enumText(variable_names, int(premise.variable)), enumText(comparison_names, int(premise.comparison)));
    if (premise.status) text += QStringLiteral(" ") + enumText(status_names, int(*premise.status) + 1);
    const std::optional<double> numeric[] = {premise.demand_m3_per_h, premise.hydraulic_head_m, premise.hydraulic_head_m,
        premise.water_level_m, premise.pressure_head_m, premise.flow_m3_per_h, std::nullopt, std::nullopt, premise.power_kw};
    const int variable = int(premise.variable);
    if (variable >= 0 && variable < 9 && numeric[variable])
        text += QStringLiteral(" ") + QString::number(*numeric[variable], 'g', 8);
    const std::optional<quint64> times[] = {premise.elapsed_time_s, premise.time_of_day_s, premise.fill_time_s, premise.drain_time_s};
    if (variable >= 9 && variable < 13 && times[variable - 9])
        text += QStringLiteral(" %1 s").arg(*times[variable - 9]);
    return text;
}

QString actionSummary(const NetworkHydraulicDistribution &network, const HydraulicControlRuleAction &action)
{
    return QStringLiteral("%1 | %2").arg(assetName(network, action.link_uuid),
        action.status ? enumText(status_names, int(*action.status) + 1)
                      : controlText(QT_TRANSLATE_NOOP("HydraulicControlsWidget", "Setting")));
}

void clauseEditor(QDialog *dialog, QVBoxLayout *layout, const char *label,
                  const NetworkHydraulicDistribution &network, QList<HydraulicControlRulePremise> *premises,
                  const QUuid &entity_filter, bool node_filter)
{
    QLabel *heading = new QLabel(dialog);
    LiveUiText::bind(heading, [heading, label]() { heading->setText(controlText(label)); });
    layout->addWidget(heading);
    QListWidget *list = new QListWidget(dialog);
    list->setObjectName(QString::fromUtf8(label));
    layout->addWidget(list);
    QHBoxLayout *buttons = new QHBoxLayout();
    QPushButton *add = LiveUiText::caption<QPushButton>(QT_TRANSLATE_NOOP("LiveUiText", "+ Premise"), dialog);
    QPushButton *edit = LiveUiText::caption<QPushButton>(QT_TRANSLATE_NOOP("LiveUiText", "Edit Premise"), dialog);
    QPushButton *remove = LiveUiText::caption<QPushButton>(QT_TRANSLATE_NOOP("LiveUiText", "Remove Premise"), dialog);
    buttons->addWidget(add); buttons->addWidget(edit); buttons->addWidget(remove);
    layout->addLayout(buttons);
    const std::function<void(int)> redraw = [list, premises, &network](int selected)
    {
        list->clear();
        for (const HydraulicControlRulePremise &item : *premises)
            list->addItem(premiseSummary(network, item));
        if (selected >= 0 && selected < list->count()) list->setCurrentRow(selected);
    };
    redraw(-1);
    LiveUiText::bind(list, [list, premises, &network]() {
        const QSignalBlocker blocker(list);
        for (int index = 0; index < list->count() && index < premises->size(); ++index)
            list->item(index)->setText(premiseSummary(network, premises->at(index)));
    });
    QObject::connect(add, &QPushButton::clicked, dialog, [dialog, &network, premises, redraw, entity_filter, node_filter]()
    {
        HydraulicControlRulePremise item;
        if (!entity_filter.isNull())
        {
            item.object = node_filter ? HydraulicControlRuleObject::Node : HydraulicControlRuleObject::Link;
            item.object_uuid = entity_filter;
            item.variable = node_filter ? HydraulicControlRuleVariable::Head : HydraulicControlRuleVariable::Flow;
        }
        if (!editPremise(dialog, network, &item)) return;
        premises->append(item);
        redraw(premises->size() - 1);
    });
    QObject::connect(edit, &QPushButton::clicked, dialog, [dialog, &network, premises, list, redraw]()
    {
        const int index = list->currentRow();
        if (index < 0 || index >= premises->size()) return;
        HydraulicControlRulePremise item = premises->at(index);
        if (editPremise(dialog, network, &item)) { (*premises)[index] = item; redraw(index); }
    });
    QObject::connect(remove, &QPushButton::clicked, dialog, [premises, list, redraw]()
    {
        const int index = list->currentRow();
        if (index < 0 || index >= premises->size()) return;
        premises->removeAt(index);
        redraw(-1);
    });
    QObject::connect(list, &QListWidget::itemDoubleClicked, dialog,
                     [edit](QListWidgetItem *) { edit->click(); });
}

void clauseEditor(QDialog *dialog, QVBoxLayout *layout, const char *label,
                  const NetworkHydraulicDistribution &network, QList<HydraulicControlRuleAction> *actions,
                  const QUuid &link_filter)
{
    QLabel *heading = new QLabel(dialog);
    LiveUiText::bind(heading, [heading, label]() { heading->setText(controlText(label)); });
    layout->addWidget(heading);
    QListWidget *list = new QListWidget(dialog);
    list->setObjectName(QString::fromUtf8(label));
    layout->addWidget(list);
    QHBoxLayout *buttons = new QHBoxLayout();
    QPushButton *add = LiveUiText::caption<QPushButton>(QT_TRANSLATE_NOOP("LiveUiText", "+ Action"), dialog);
    QPushButton *edit = LiveUiText::caption<QPushButton>(QT_TRANSLATE_NOOP("LiveUiText", "Edit Action"), dialog);
    QPushButton *remove = LiveUiText::caption<QPushButton>(QT_TRANSLATE_NOOP("LiveUiText", "Remove Action"), dialog);
    buttons->addWidget(add); buttons->addWidget(edit); buttons->addWidget(remove);
    layout->addLayout(buttons);
    const std::function<void(int)> redraw = [list, actions, &network](int selected)
    {
        list->clear();
        for (const HydraulicControlRuleAction &item : *actions)
            list->addItem(actionSummary(network, item));
        if (selected >= 0 && selected < list->count()) list->setCurrentRow(selected);
    };
    redraw(-1);
    LiveUiText::bind(list, [list, actions, &network]() {
        const QSignalBlocker blocker(list);
        for (int index = 0; index < list->count() && index < actions->size(); ++index)
            list->item(index)->setText(actionSummary(network, actions->at(index)));
    });
    QObject::connect(add, &QPushButton::clicked, dialog, [dialog, &network, actions, redraw, link_filter]()
    {
        HydraulicControlRuleAction item;
        item.link_uuid = link_filter;
        if (!editAction(dialog, network, &item)) return;
        actions->append(item);
        redraw(actions->size() - 1);
    });
    QObject::connect(edit, &QPushButton::clicked, dialog, [dialog, &network, actions, list, redraw]()
    {
        const int index = list->currentRow();
        if (index < 0 || index >= actions->size()) return;
        HydraulicControlRuleAction item = actions->at(index);
        if (editAction(dialog, network, &item)) { (*actions)[index] = item; redraw(index); }
    });
    QObject::connect(remove, &QPushButton::clicked, dialog, [actions, list, redraw]()
    {
        const int index = list->currentRow();
        if (index < 0 || index >= actions->size()) return;
        actions->removeAt(index);
        redraw(-1);
    });
    QObject::connect(list, &QListWidget::itemDoubleClicked, dialog,
                     [edit](QListWidgetItem *) { edit->click(); });
}

void rejectOnSessionChange(HydraulicData *data, QDialog *dialog);

bool editRule(QWidget *parent, HydraulicData *data, const NetworkHydraulicDistribution &network, HydraulicControlRule *rule,
              const QUuid &entity_filter, bool node_filter)
{
    HydraulicControlRule edited = *rule;
    QDialog dialog(parent->window());
    QObject::connect(parent, &QObject::destroyed, &dialog, &QDialog::reject);
    rejectOnSessionChange(data, &dialog);
    localizeTitle(&dialog, QT_TRANSLATE_NOOP("HydraulicControlsWidget", "Hydraulic rule control"));
    dialog.resize(690, 720);
    QVBoxLayout *layout = new QVBoxLayout(&dialog);
    QFormLayout *form = new QFormLayout();
    QLineEdit *id = new QLineEdit(rule->id, &dialog);
    id->setObjectName(QStringLiteral("ruleId"));
    QLineEdit *priority = new QLineEdit(QString::number(rule->priority, 'g', 17), &dialog);
    priority->setObjectName(QStringLiteral("rulePriority"));
    QCheckBox *enabled = new QCheckBox(&dialog);
    enabled->setChecked(rule->enabled);
    localizeRow(form, id, QT_TRANSLATE_NOOP("HydraulicControlsWidget", "ID"), &dialog);
    localizeRow(form, priority, QT_TRANSLATE_NOOP("HydraulicControlsWidget", "Priority"), &dialog);
    localizeRow(form, enabled, QT_TRANSLATE_NOOP("HydraulicControlsWidget", "Enabled"), &dialog);
    layout->addLayout(form);
    clauseEditor(&dialog, layout, QT_TRANSLATE_NOOP("HydraulicControlsWidget", "Premises (IF / AND / OR)"), network, &edited.premises, entity_filter, node_filter);
    clauseEditor(&dialog, layout, QT_TRANSLATE_NOOP("HydraulicControlsWidget", "THEN actions"), network, &edited.actions_then, node_filter ? QUuid() : entity_filter);
    clauseEditor(&dialog, layout, QT_TRANSLATE_NOOP("HydraulicControlsWidget", "ELSE actions"), network, &edited.actions_else, node_filter ? QUuid() : entity_filter);
    addDialogButtons(&dialog, layout);
    QDialogButtonBox *buttons = dialog.findChild<QDialogButtonBox *>();
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, [&]()
    {
        if (edited.premises.isEmpty() || edited.actions_then.isEmpty())
        {
            QMessageBox::warning(&dialog, controlText(QT_TRANSLATE_NOOP("HydraulicControlsWidget", "Incomplete rule")),
                controlText(QT_TRANSLATE_NOOP("HydraulicControlsWidget", "A rule needs at least one premise and one THEN action.")));
            return;
        }
        bool priority_ok = false;
        const double priority_value = priority->text().trimmed().toDouble(&priority_ok);
        if (!priority_ok || !std::isfinite(priority_value))
        {
            QMessageBox::warning(&dialog, controlText(QT_TRANSLATE_NOOP("HydraulicControlsWidget", "Invalid priority")),
                controlText(QT_TRANSLATE_NOOP("HydraulicControlsWidget", "Priority must be a finite number.")));
            return;
        }
        edited.id = id->text().trimmed();
        edited.priority = priority_value;
        edited.enabled = enabled->isChecked();
        *rule = edited;
        dialog.accept();
    });
    return dialog.exec() == QDialog::Accepted;
}


bool levelControl(HydraulicControlSimpleType type)
{
    return type == HydraulicControlSimpleType::LowLevel || type == HydraulicControlSimpleType::HighLevel;
}

QString simpleTriggerText(HydraulicControlSimpleType type)
{
    switch (type)
    {
    case HydraulicControlSimpleType::LowLevel: return LiveUiText::translate(QT_TRANSLATE_NOOP("LiveUiText", "Below level / pressure"));
    case HydraulicControlSimpleType::HighLevel: return LiveUiText::translate(QT_TRANSLATE_NOOP("LiveUiText", "Above level / pressure"));
    case HydraulicControlSimpleType::Timer: return LiveUiText::translate(QT_TRANSLATE_NOOP("LiveUiText", "Elapsed time"));
    case HydraulicControlSimpleType::TimeOfDay: return LiveUiText::translate(QT_TRANSLATE_NOOP("LiveUiText", "Time of day"));
    }
    return {};
}

QString simpleActionText(HydraulicControlActionType action)
{
    switch (action)
    {
    case HydraulicControlActionType::Open: return controlText(QT_TRANSLATE_NOOP("HydraulicControlsWidget", "Open"));
    case HydraulicControlActionType::Close: return controlText(QT_TRANSLATE_NOOP("HydraulicControlsWidget", "Closed"));
    case HydraulicControlActionType::Setting: return controlText(QT_TRANSLATE_NOOP("HydraulicControlsWidget", "Setting"));
    }
    return {};
}

QString assetName(const NetworkHydraulicDistribution &network, const QUuid &uuid)
{
    if (const HydraulicLinkPipe *item = lookup(network.links_pipes, uuid))
        return controlText(QT_TRANSLATE_NOOP("HydraulicControlsWidget", "Pipe: %1")).arg(item->id);
    if (const HydraulicLinkPump *item = lookup(network.links_pumps, uuid))
        return controlText(QT_TRANSLATE_NOOP("HydraulicControlsWidget", "Pump: %1")).arg(item->id);
    if (const HydraulicLinkValve *item = lookup(network.links_valves, uuid))
        return controlText(QT_TRANSLATE_NOOP("HydraulicControlsWidget", "Valve: %1")).arg(item->id);
    if (const HydraulicNodeTank *item = lookup(network.nodes_tanks, uuid))
        return controlText(QT_TRANSLATE_NOOP("HydraulicControlsWidget", "Tank: %1")).arg(item->id);
    if (const HydraulicNodeJunction *item = lookup(network.nodes_junctions, uuid))
        return controlText(QT_TRANSLATE_NOOP("HydraulicControlsWidget", "Junction: %1")).arg(item->id);
    if (const HydraulicNodeReservoir *item = lookup(network.nodes_reservoirs, uuid))
        return controlText(QT_TRANSLATE_NOOP("HydraulicControlsWidget", "Reservoir: %1")).arg(item->id);
    return controlText(QT_TRANSLATE_NOOP("HydraulicControlsWidget", "Missing reference: %1")).arg(uuid.toString(QUuid::WithoutBraces));
}

// The index corresponds to the five distinct setting fields in the MODEL.
int simpleSettingKind(const NetworkHydraulicDistribution &network, const QUuid &link)
{
    if (lookup(network.links_pumps, link)) return 0;
    const HydraulicLinkValve *valve = lookup(network.links_valves, link);
    if (!valve) return -1;
    switch (valve->type)
    {
    case HydraulicLinkValveType::PRV:
    case HydraulicLinkValveType::PSV:
    case HydraulicLinkValveType::PBV: return 1;
    case HydraulicLinkValveType::FCV: return 2;
    case HydraulicLinkValveType::TCV: return 3;
    case HydraulicLinkValveType::PCV: return 4;
    case HydraulicLinkValveType::GPV: return -1;
    }
    return -1;
}

QString controlMeasurement(double value, const std::string &quantity, const std::string &storage)
{
    const UnitPresentationContext &context = UnitProfileManager::instance().presentation();
    const QString key = QString::fromStdString(quantity);
    const QString unit = context.unit(key);
    const std::optional<double> converted = aowis::units::convert(quantity, value, storage, unit.toStdString(), context.specificGravity());
    return NumericText::measurement(converted, unit, context.locale(), context.formatPolicy(key)).value_or(QString());
}

QString simpleCondition(const NetworkHydraulicDistribution &network, const HydraulicControlSimple &control)
{
    QString text = simpleTriggerText(control.type);
    if (levelControl(control.type))
    {
        const bool junction = lookup(network.nodes_junctions, control.trigger_node_uuid) != nullptr;
        text += QStringLiteral(" — %1 — %2").arg(assetName(network, control.trigger_node_uuid),
            junction ? controlMeasurement(control.trigger_pressure_head_m, AOWIS_QUANTITY("pressure_head"), "m")
                     : controlMeasurement(control.trigger_water_level_m, AOWIS_QUANTITY("water_level"), "m"));
    }
    else if (control.type == HydraulicControlSimpleType::Timer)
        text += QStringLiteral(" — ") + controlMeasurement(static_cast<double>(control.trigger_elapsed_time_s), AOWIS_QUANTITY("elapsed_time"), "s");
    else if (control.type == HydraulicControlSimpleType::TimeOfDay)
        text += QStringLiteral(" — ") + QTime(0, 0).addSecs(static_cast<int>(control.trigger_time_of_day_s % 86400)).toString(QStringLiteral("HH:mm:ss"));
    return text;
}

QString simpleAction(const NetworkHydraulicDistribution &network, const HydraulicControlSimple &control)
{
    QString text = simpleActionText(control.action);
    if (control.action != HydraulicControlActionType::Setting) return text;
    const HydraulicControlLinkSetting &setting = control.setting;
    QString value;
    switch (simpleSettingKind(network, control.link_uuid))
    {
    case 0: if (setting.pump_speed_ratio) value = controlMeasurement(*setting.pump_speed_ratio, AOWIS_QUANTITY("pump_speed_ratio"), "1"); break;
    case 1: if (setting.valve_pressure_head_m) value = controlMeasurement(*setting.valve_pressure_head_m, AOWIS_QUANTITY("pressure_head"), "m"); break;
    case 2: if (setting.valve_flow_m3_per_h) value = controlMeasurement(*setting.valve_flow_m3_per_h, AOWIS_QUANTITY("volumetric_flow_rate"), "m3/h"); break;
    case 3: if (setting.valve_loss_coefficient) value = controlMeasurement(*setting.valve_loss_coefficient, AOWIS_QUANTITY("minor_loss_coefficient"), "1"); break;
    case 4: if (setting.valve_position_percent) value = controlMeasurement(*setting.valve_position_percent, AOWIS_QUANTITY("valve_position"), "%"); break;
    }
    return text + QStringLiteral(" — ") + (value.isEmpty() ? QStringLiteral("—") : value);
}

void rejectOnSessionChange(HydraulicData *data, QDialog *dialog)
{
    QObject::connect(data, &HydraulicData::signalNetworkLoaded, dialog, &QDialog::reject);
    QObject::connect(data, &HydraulicData::signalLogicalEditCaptureChanged, dialog,
                     [dialog](bool enabled) { if (!enabled) dialog->reject(); });
}

void showAssetMenu(QWidget *parent, HydraulicData *data, const QList<QUuid> &references)
{
    QMenu menu(parent->window());
    QObject::connect(parent, &QObject::destroyed, &menu, &QMenu::close);
    QObject::connect(data, &HydraulicData::signalNetworkLoaded, &menu, &QMenu::close);
    QList<QUuid> seen;
    for (const QUuid &uuid : references)
    {
        if (uuid.isNull() || seen.contains(uuid)) continue;
        seen.append(uuid);
        QAction *action = menu.addAction(assetName(data->networkHydraulicDistribution(), uuid));
        action->setEnabled(data->linkEntityType(uuid).has_value() || data->nodeEntityType(uuid).has_value());
        action->setData(uuid);
    }
    if (menu.isEmpty()) return;
    const QUuid network_uuid = data->networkHydraulicDistribution().uuid;
    QAction *chosen = menu.exec(parent->mapToGlobal(QPoint(0, parent->height())));
    if (!chosen) return;
    const QUuid uuid = chosen->data().toUuid();
    QTimer::singleShot(0, data, [data, uuid, network_uuid] {
        if (data->networkHydraulicDistribution().uuid == network_uuid) data->requestControlAsset(uuid);
    });
}

bool editSimple(QWidget *parent, HydraulicData *data, const NetworkHydraulicDistribution &network,
                QUuid link_filter, HydraulicControlSimple *control)
{
    // Draft values outlive the dialog and all of its numeric bindings.
    HydraulicControlSimple draft = *control;
    double pressure = draft.trigger_pressure_head_m;
    double level = draft.trigger_water_level_m;
    double elapsed = static_cast<double>(draft.trigger_elapsed_time_s);
    double settings[] = {draft.setting.pump_speed_ratio.value_or(1.0),
        draft.setting.valve_pressure_head_m.value_or(0.0), draft.setting.valve_flow_m3_per_h.value_or(0.0),
        draft.setting.valve_loss_coefficient.value_or(0.0), draft.setting.valve_position_percent.value_or(0.0)};
    QList<UnitNumericSpinBox *> numeric;
    QDialog dialog(parent->window());
    QObject::connect(parent, &QObject::destroyed, &dialog, &QDialog::reject);
    rejectOnSessionChange(data, &dialog);
    localizeTitle(&dialog, QT_TRANSLATE_NOOP("HydraulicControlsWidget", "Hydraulic simple control"));
    dialog.resize(540, 540);
    QVBoxLayout *layout = new QVBoxLayout(&dialog);
    QFormLayout *form = scrollingForm(&dialog, layout);
    QLineEdit *id = new QLineEdit(draft.id, &dialog);
    id->setObjectName(QStringLiteral("simpleControlId"));
    QCheckBox *enabled = new QCheckBox(&dialog);
    enabled->setChecked(draft.enabled);
    QComboBox *link = referenceSelector(&dialog, network, true, draft.link_uuid);
    link->setObjectName(QStringLiteral("simpleControlLink"));
    link->setEnabled(link_filter.isNull());
    QComboBox *trigger = new QComboBox(&dialog);
    trigger->setObjectName(QStringLiteral("simpleControlTrigger"));
    for (HydraulicControlSimpleType type : {HydraulicControlSimpleType::LowLevel, HydraulicControlSimpleType::HighLevel,
             HydraulicControlSimpleType::Timer, HydraulicControlSimpleType::TimeOfDay})
        trigger->addItem(simpleTriggerText(type), static_cast<int>(type));
    trigger->setCurrentIndex(trigger->findData(static_cast<int>(draft.type)));
    LiveUiText::bind(trigger, [trigger] {
        const QSignalBlocker blocker(trigger);
        for (int row = 0; row < trigger->count(); ++row)
            trigger->setItemText(row, simpleTriggerText(static_cast<HydraulicControlSimpleType>(trigger->itemData(row).toInt())));
    });
    QComboBox *node = referenceSelector(&dialog, network, false, draft.trigger_node_uuid);
    node->setObjectName(QStringLiteral("simpleControlNode"));
    QComboBox *action = new QComboBox(&dialog);
    action->setObjectName(QStringLiteral("simpleControlAction"));
    for (HydraulicControlActionType type : {HydraulicControlActionType::Open, HydraulicControlActionType::Close, HydraulicControlActionType::Setting})
        action->addItem(simpleActionText(type), static_cast<int>(type));
    action->setCurrentIndex(action->findData(static_cast<int>(draft.action)));
    LiveUiText::bind(action, [action] {
        const QSignalBlocker blocker(action);
        for (int row = 0; row < action->count(); ++row)
            action->setItemText(row, simpleActionText(static_cast<HydraulicControlActionType>(action->itemData(row).toInt())));
    });
    localizeRow(form, id, QT_TRANSLATE_NOOP("HydraulicControlsWidget", "ID"), &dialog);
    localizeRow(form, enabled, QT_TRANSLATE_NOOP("HydraulicControlsWidget", "Enabled"), &dialog);
    localizeRow(form, link, QT_TRANSLATE_NOOP("HydraulicControlsWidget", "Target link"), &dialog);
    localizeRow(form, trigger, QT_TRANSLATE_NOOP("HydraulicControlsWidget", "Trigger"), &dialog);
    localizeRow(form, node, QT_TRANSLATE_NOOP("HydraulicControlsWidget", "Trigger node"), &dialog);
    const std::function<UnitNumericSpinBox *(double *, const std::string &, const std::string &, double, double, double)> addNumber =
        [&dialog, &numeric](double *value, const std::string &quantity, const std::string &unit, double min, double max, double step) {
            UnitNumericSpinBox *field = new UnitNumericSpinBox([value]() -> std::optional<double> { return *value; },
                [value](double edited) { *value = edited; return true; }, quantity, unit, min, max, step, 3, &dialog);
            numeric.append(field);
            field->refreshUnits(UnitProfileManager::instance().presentation());
            return field;
        };
    UnitNumericSpinBox *pressure_field = addNumber(&pressure, AOWIS_QUANTITY("pressure_head"), "m", -10000.0, 1000000.0, 0.1);
    UnitNumericSpinBox *level_field = addNumber(&level, AOWIS_QUANTITY("water_level"), "m", -10000.0, 1000000.0, 0.1);
    UnitNumericSpinBox *elapsed_field = addNumber(&elapsed, AOWIS_QUANTITY("elapsed_time"), "s", 0.0, 596523.0 * 3600.0, 60.0);
    QTimeEdit *clock = new QTimeEdit(&dialog);
    clock->setDisplayFormat(QStringLiteral("HH:mm:ss"));
    clock->setTime(QTime(0, 0).addSecs(static_cast<int>(draft.trigger_time_of_day_s % 86400)));
    localizeRow(form, pressure_field, QT_TRANSLATE_NOOP("HydraulicControlsWidget", "Pressure"), &dialog);
    localizeRow(form, level_field, QT_TRANSLATE_NOOP("HydraulicControlsWidget", "Level"), &dialog);
    localizeRow(form, elapsed_field, QT_TRANSLATE_NOOP("HydraulicControlsWidget", "Time"), &dialog);
    localizeRow(form, clock, QT_TRANSLATE_NOOP("HydraulicControlsWidget", "Clock Time"), &dialog);
    localizeRow(form, action, QT_TRANSLATE_NOOP("HydraulicControlsWidget", "Action"), &dialog);
    UnitNumericSpinBox *setting_fields[] = {
        addNumber(&settings[0], AOWIS_QUANTITY("pump_speed_ratio"), "1", 0.0, 1000.0, 0.05),
        addNumber(&settings[1], AOWIS_QUANTITY("pressure_head"), "m", 0.0, 1000000.0, 1.0),
        addNumber(&settings[2], AOWIS_QUANTITY("volumetric_flow_rate"), "m3/h", 0.0, 1000000.0, 1.0),
        addNumber(&settings[3], AOWIS_QUANTITY("minor_loss_coefficient"), "1", 0.0, 1000000.0, 0.1),
        addNumber(&settings[4], AOWIS_QUANTITY("valve_position"), "%", 0.0, 100.0, 1.0)};
    const char *const labels[] = {QT_TRANSLATE_NOOP("HydraulicControlsWidget", "Pump speed ratio"),
        QT_TRANSLATE_NOOP("HydraulicControlsWidget", "Pressure"), QT_TRANSLATE_NOOP("HydraulicControlsWidget", "Flow"),
        QT_TRANSLATE_NOOP("HydraulicControlsWidget", "Valve loss coefficient"), QT_TRANSLATE_NOOP("HydraulicControlsWidget", "Valve position")};
    for (int index = 0; index < 5; ++index)
    {
        setting_fields[index]->setObjectName(QStringLiteral("simpleControlSetting%1").arg(index));
        localizeRow(form, setting_fields[index], labels[index], &dialog);
    }
    elapsed_field->setObjectName(QStringLiteral("simpleControlElapsed"));
    pressure_field->setObjectName(QStringLiteral("simpleControlPressure"));
    level_field->setObjectName(QStringLiteral("simpleControlLevel"));
    new UnitAwareView(&dialog, UnitProfileManager::instance().presentation(), [&numeric] {
        for (UnitNumericSpinBox *field : numeric) field->refreshUnits(UnitProfileManager::instance().presentation());
    });
    const std::function<void()> visibility = [&] {
        const HydraulicControlSimpleType type = static_cast<HydraulicControlSimpleType>(trigger->currentData().toInt());
        const bool threshold = levelControl(type);
        const bool junction = lookup(network.nodes_junctions, node->currentData().toUuid()) != nullptr;
        form->setRowVisible(node, threshold);
        form->setRowVisible(pressure_field, threshold && junction);
        form->setRowVisible(level_field, threshold && !junction);
        form->setRowVisible(elapsed_field, type == HydraulicControlSimpleType::Timer);
        form->setRowVisible(clock, type == HydraulicControlSimpleType::TimeOfDay);
        const bool setting = action->currentData().toInt() == static_cast<int>(HydraulicControlActionType::Setting);
        const int kind = simpleSettingKind(network, link->currentData().toUuid());
        for (int index = 0; index < 5; ++index)
            form->setRowVisible(setting_fields[index], setting && index == kind);
    };
    for (QComboBox *combo : {trigger, node, link, action})
        QObject::connect(combo, &QComboBox::currentIndexChanged, &dialog, [visibility](int) { visibility(); });
    visibility();
    addDialogButtons(&dialog, layout);
    QObject::connect(dialog.findChild<QDialogButtonBox *>(), &QDialogButtonBox::accepted, &dialog, [&] {
        draft.id = id->text().trimmed();
        draft.enabled = enabled->isChecked();
        draft.link_uuid = link->currentData().toUuid();
        draft.type = static_cast<HydraulicControlSimpleType>(trigger->currentData().toInt());
        draft.action = static_cast<HydraulicControlActionType>(action->currentData().toInt());
        draft.trigger_node_uuid = levelControl(draft.type) ? node->currentData().toUuid() : QUuid();
        const int kind = simpleSettingKind(network, draft.link_uuid);
        const bool setting = draft.action == HydraulicControlActionType::Setting;
        const bool valid_node = !levelControl(draft.type) || lookup(network.nodes_junctions, draft.trigger_node_uuid) ||
            lookup(network.nodes_tanks, draft.trigger_node_uuid) || lookup(network.nodes_reservoirs, draft.trigger_node_uuid);
        const bool valid_link = lookup(network.links_pipes, draft.link_uuid) || lookup(network.links_pumps, draft.link_uuid) || lookup(network.links_valves, draft.link_uuid);
        bool valid = trigger->currentIndex() >= 0 && action->currentIndex() >= 0 && valid_link && valid_node && (!setting || kind >= 0);
        for (UnitNumericSpinBox *field : numeric)
        {
            if (!field->isVisible()) continue;
            const NumericPropertyBinding::Result result = field->commitEdit();
            valid = valid && (result == NumericPropertyBinding::Result::Unchanged || result == NumericPropertyBinding::Result::Committed);
        }
        if (!valid)
        {
            QMessageBox::warning(&dialog, controlText(QT_TRANSLATE_NOOP("HydraulicControlsWidget", "Cannot save hydraulic edit")),
                controlText(QT_TRANSLATE_NOOP("HydraulicControlsWidget", "Select a valid target, trigger and compatible action setting.")));
            return;
        }
        draft.trigger_pressure_head_m = pressure;
        draft.trigger_water_level_m = level;
        if (draft.type == HydraulicControlSimpleType::Timer)
            draft.trigger_elapsed_time_s = static_cast<quint64>(std::llround(elapsed));
        if (draft.type == HydraulicControlSimpleType::TimeOfDay)
            draft.trigger_time_of_day_s = static_cast<quint64>(QTime(0, 0).secsTo(clock->time()));
        // Clear incompatible settings on action/target kind changes, not on a mere dialog open.
        if (draft.action != control->action || kind != simpleSettingKind(network, control->link_uuid))
            draft.setting = HydraulicControlLinkSetting();
        if (setting)
        {
            switch (kind)
            {
            case 0: draft.setting.pump_speed_ratio = settings[0]; break;
            case 1: draft.setting.valve_pressure_head_m = settings[1]; break;
            case 2: draft.setting.valve_flow_m3_per_h = settings[2]; break;
            case 3: draft.setting.valve_loss_coefficient = settings[3]; break;
            case 4: draft.setting.valve_position_percent = settings[4]; break;
            }
        }
        *control = draft;
        dialog.accept();
    });
    return dialog.exec() == QDialog::Accepted;
}

bool scopeAvailable(HydraulicData *data, const QUuid &uuid, bool node_filter)
{
    return uuid.isNull() || (node_filter ? data->nodeEntityType(uuid).has_value()
                                        : data->linkEntityType(uuid).has_value());
}

bool simpleReferences(const HydraulicControlSimple &control, const QUuid &uuid, bool node_filter)
{
    return uuid.isNull() || (node_filter ? levelControl(control.type) && control.trigger_node_uuid == uuid
                                        : control.link_uuid == uuid);
}

QStringList ruleRoles(const HydraulicControlRule &rule, const QUuid &uuid)
{
    QStringList roles;
    for (const HydraulicControlRulePremise &premise : rule.premises)
        if (premise.object != HydraulicControlRuleObject::System && premise.object_uuid == uuid)
        {
            roles.append(controlText(QT_TRANSLATE_NOOP("HydraulicControlsWidget", "Premises (IF / AND / OR)")));
            break;
        }
    for (const HydraulicControlRuleAction &action : rule.actions_then)
        if (action.link_uuid == uuid)
        {
            roles.append(controlText(QT_TRANSLATE_NOOP("HydraulicControlsWidget", "THEN actions")));
            break;
        }
    for (const HydraulicControlRuleAction &action : rule.actions_else)
        if (action.link_uuid == uuid)
        {
            roles.append(controlText(QT_TRANSLATE_NOOP("HydraulicControlsWidget", "ELSE actions")));
            break;
        }
    return roles;
}

QPushButton *workspaceButton(QWidget *parent, QVBoxLayout *layout)
{
    QPushButton *button = new QPushButton(parent);
    button->setObjectName(QStringLiteral("openControlWorkspace"));
    LiveUiText::bind(button, [button] {
        button->setText(QCoreApplication::translate("MainNavigationWidget", "Libraries & Controls"));
    });
    layout->addWidget(button);
    return button;
}
}

HydraulicControlsWidget::HydraulicControlsWidget(HydraulicData *hydraulic_data, QWidget *parent,
    const QUuid &entity_filter, bool node_filter)
    : QWidget(parent), hydraulic_data(hydraulic_data), entity_filter(entity_filter), node_filter(node_filter)
{
    QVBoxLayout *layout = new QVBoxLayout(this);
    if (!this->entity_filter.isNull()) layout->setContentsMargins(0, 0, 0, 0);
    QLabel *description = LiveUiText::caption<QLabel>(QT_TRANSLATE_NOOP("LiveUiText", "Rule controls belong to the currently loaded hydraulic network. "
        "Changes use its durable working-copy autosave transactions."), this);
    description->setWordWrap(true);
    layout->addWidget(description);
    if (!this->entity_filter.isNull()) description->hide();
    QHBoxLayout *toolbar = new QHBoxLayout();
    if (this->entity_filter.isNull()) toolbar->addStretch(1);
    this->add_button = LiveUiText::caption<QPushButton>(QT_TRANSLATE_NOOP("LiveUiText", "+ Add"), this);
    this->edit_button = LiveUiText::caption<QPushButton>(QT_TRANSLATE_NOOP("LiveUiText", "Edit"), this);
    this->delete_button = LiveUiText::caption<QPushButton>(QT_TRANSLATE_NOOP("LiveUiText", "Delete"), this);
    this->locate_button = new QPushButton(this);
    LiveUiText::bind(this->locate_button, [this] { this->locate_button->setText(controlText(QT_TRANSLATE_NOOP("HydraulicControlsWidget", "Locate asset"))); });
    toolbar->addWidget(this->add_button);
    toolbar->addWidget(this->edit_button);
    toolbar->addWidget(this->delete_button);
    if (this->entity_filter.isNull()) toolbar->addWidget(this->locate_button);
    else this->locate_button->hide();
    layout->addLayout(toolbar);
    this->entries = new QListWidget(this);
    this->entries->setObjectName(QStringLiteral("ruleControlEntries"));
    if (!this->entity_filter.isNull())
    {
        this->entries->setWordWrap(true);
        this->entries->setTextElideMode(Qt::ElideNone);
        this->entries->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        this->entries->setMinimumHeight(110);
    }
    layout->addWidget(this->entries, 1);
    if (!this->entity_filter.isNull())
    {
        this->workspace_button = workspaceButton(this, layout);
        connect(this->workspace_button, &QPushButton::clicked, this, [this] {
            this->hydraulic_data->requestControlEntry(true, selectedUuid());
        });
    }
    connect(this->entries, &QListWidget::itemSelectionChanged,
            this, [this]() { updateButtons(); });
    connect(this->entries, &QListWidget::itemDoubleClicked,
            this, [this](QListWidgetItem *) { editEntry(false); });
    connect(this->add_button, &QPushButton::clicked, this, [this]() { editEntry(true); });
    connect(this->locate_button, &QPushButton::clicked, this, [this] { locateEntry(); });
    connect(this->edit_button, &QPushButton::clicked, this, [this]() { editEntry(false); });
    connect(this->delete_button, &QPushButton::clicked, this, [this]() { deleteEntry(); });
    connect(this->hydraulic_data, &HydraulicData::signalNetworkLoaded,
            this, [this]() { refresh(); });
    connect(this->hydraulic_data, &HydraulicData::signalLogicalEditCaptureChanged, this, [this] { updateButtons(); });
    connect(this->hydraulic_data, &HydraulicData::signalLogicalEditRecorded, this, [this] { refresh(selectedUuid()); }, Qt::QueuedConnection);
    LiveUiText::bind(this->entries, [this] { refresh(selectedUuid()); });
}

void HydraulicControlsWidget::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
    refresh(selectedUuid());
}

HydraulicControlsWidget::~HydraulicControlsWidget()
{
    // The list can emit selection signals during child destruction.
    disconnect(this->entries, nullptr, this, nullptr);
}

QUuid HydraulicControlsWidget::selectedUuid() const
{
    const QListWidgetItem *item = this->entries->currentItem();
    return item && item->isSelected() ? item->data(Qt::UserRole).toUuid() : QUuid();
}

void HydraulicControlsWidget::updateButtons()
{
    const bool selected = !selectedUuid().isNull();
    const bool writable = this->hydraulic_data->logicalEditCaptureEnabled() &&
        scopeAvailable(this->hydraulic_data, this->entity_filter, this->node_filter);
    this->add_button->setEnabled(writable);
    this->edit_button->setEnabled(selected && writable);
    this->delete_button->setEnabled(selected && writable);
    this->locate_button->setEnabled(selected);
}

void HydraulicControlsWidget::refresh(const QUuid &select_uuid)
{
    const QUuid uuid = select_uuid.isNull() ? selectedUuid() : select_uuid;
    const QSignalBlocker blocker(this->entries);
    this->entries->clear();
    const NetworkHydraulicDistribution &network = this->hydraulic_data->networkHydraulicDistribution();
    for (const HydraulicControlRule &rule : network.controls_rules)
    {
        if (!this->entity_filter.isNull() && !hydraulic_rule_dependencies::referencesEntity(rule, this->entity_filter)) continue;
        const QString caption = this->entity_filter.isNull() ? rule.id : QStringLiteral("%1 — %2").arg(
            rule.id, ruleRoles(rule, this->entity_filter).join(QStringLiteral(" / ")));
        QListWidgetItem *item = new QListWidgetItem(caption, this->entries);
        item->setData(Qt::UserRole, rule.uuid);
        QStringList details;
        for (const HydraulicControlRulePremise &premise : rule.premises) details.append(premiseSummary(network, premise));
        if (!rule.actions_then.isEmpty()) details.append(controlText(QT_TRANSLATE_NOOP("HydraulicControlsWidget", "THEN actions")));
        for (const HydraulicControlRuleAction &action : rule.actions_then) details.append(actionSummary(network, action));
        if (!rule.actions_else.isEmpty()) details.append(controlText(QT_TRANSLATE_NOOP("HydraulicControlsWidget", "ELSE actions")));
        for (const HydraulicControlRuleAction &action : rule.actions_else) details.append(actionSummary(network, action));
        item->setToolTip(details.join(QLatin1Char('\n')));
        if (!rule.enabled) item->setForeground(this->palette().brush(QPalette::Disabled, QPalette::Text));
    }
    for (int index = 0; index < this->entries->count(); ++index)
    {
        if (this->entries->item(index)->data(Qt::UserRole).toUuid() != uuid) continue;
        this->entries->setCurrentRow(index);
        break;
    }
    updateButtons();
}

void HydraulicControlsWidget::editEntry(bool creating)
{
    if (!this->hydraulic_data->logicalEditCaptureEnabled() ||
        !scopeAvailable(this->hydraulic_data, this->entity_filter, this->node_filter)) return;
    const QUuid uuid = creating ? QUuid() : selectedUuid();
    if (!creating && uuid.isNull()) return;
    const NetworkHydraulicDistribution network = this->hydraulic_data->networkHydraulicDistribution();
    QUuid changed;
    HydraulicControlRule rule;
    if (!creating)
    {
        const HydraulicControlRule *existing = lookup(network.controls_rules, uuid);
        if (!existing) return;
        rule = *existing;
    }
    const QPointer<HydraulicControlsWidget> guard(this);
    if (!editRule(this, this->hydraulic_data, network, &rule, this->entity_filter, this->node_filter) || !guard || !this->hydraulic_data->logicalEditCaptureEnabled() ||
        this->hydraulic_data->networkHydraulicDistribution().uuid != network.uuid ||
        !scopeAvailable(this->hydraulic_data, this->entity_filter, this->node_filter)) return;
    if (!creating)
    {
        const HydraulicControlRule *before = lookup(network.controls_rules, uuid);
        const HydraulicControlRule *now = lookup(this->hydraulic_data->networkHydraulicDistribution().controls_rules, uuid);
        if (!before || !now || aowis::model::ModelCodec<HydraulicControlRule>::encode(*before) !=
            aowis::model::ModelCodec<HydraulicControlRule>::encode(*now)) return;
    }
    if (creating) changed = this->hydraulic_data->addRuleControl(rule);
    else if (this->hydraulic_data->updateRuleControl(rule)) changed = rule.uuid;
    if (!guard) return;
    if (changed.isNull())
    {
        QMessageBox::warning(this, controlText(QT_TRANSLATE_NOOP("HydraulicControlsWidget", "Cannot save hydraulic edit")),
            controlText(QT_TRANSLATE_NOOP("HydraulicControlsWidget", "The edit was rejected. Check entity references and the active network.")));
        return;
    }
    refresh(changed);
}

void HydraulicControlsWidget::deleteEntry()
{
    const QUuid uuid = selectedUuid();
    if (uuid.isNull() || !this->hydraulic_data->logicalEditCaptureEnabled()) return;
    const NetworkHydraulicDistribution &network = this->hydraulic_data->networkHydraulicDistribution();
    const QUuid network_uuid = network.uuid;
    const HydraulicControlRule *before = lookup(network.controls_rules, uuid);
    if (!before) return;
    const QByteArray original = aowis::model::ModelCodec<HydraulicControlRule>::encode(*before);
    QMessageBox confirmation(QMessageBox::Question,
        controlText(QT_TRANSLATE_NOOP("HydraulicControlsWidget", "Delete hydraulic entity")),
        controlText(QT_TRANSLATE_NOOP("HydraulicControlsWidget", "Delete the selected entry from this network?")),
        QMessageBox::Yes | QMessageBox::No, window());
    QObject::connect(this, &QObject::destroyed, &confirmation, &QDialog::reject);
    const QPointer<QWidget> guard(this);
    confirmation.setDefaultButton(QMessageBox::No);
    rejectOnSessionChange(this->hydraulic_data, &confirmation);
    if (confirmation.exec() != QMessageBox::Yes || !guard || !this->hydraulic_data->logicalEditCaptureEnabled()) return;
    const NetworkHydraulicDistribution &current = this->hydraulic_data->networkHydraulicDistribution();
    const HydraulicControlRule *now = lookup(current.controls_rules, uuid);
    if (current.uuid != network_uuid || !now ||
        aowis::model::ModelCodec<HydraulicControlRule>::encode(*now) != original) return;
    const bool removed = this->hydraulic_data->removeRuleControl(uuid);
    if (!guard) return;
    if (!removed)
    {
        QMessageBox::warning(this, controlText(QT_TRANSLATE_NOOP("HydraulicControlsWidget", "Cannot delete")),
            controlText(QT_TRANSLATE_NOOP("HydraulicControlsWidget", "The entry could not be removed from the current network.")));
        return;
    }
    refresh();
}

HydraulicSimpleControlsWidget::HydraulicSimpleControlsWidget(HydraulicData *hydraulic_data,
    QWidget *parent, const QUuid &entity_filter, bool node_filter)
    : QWidget(parent), hydraulic_data(hydraulic_data), entity_filter(entity_filter), node_filter(node_filter)
{
    QVBoxLayout *layout = new QVBoxLayout(this);
    if (!this->entity_filter.isNull()) layout->setContentsMargins(0, 0, 0, 0);
    QHBoxLayout *toolbar = new QHBoxLayout();
    this->add_button = LiveUiText::caption<QPushButton>(QT_TRANSLATE_NOOP("LiveUiText", "+ Add"), this);
    this->edit_button = LiveUiText::caption<QPushButton>(QT_TRANSLATE_NOOP("LiveUiText", "Edit"), this);
    this->delete_button = LiveUiText::caption<QPushButton>(QT_TRANSLATE_NOOP("LiveUiText", "Delete"), this);
    this->locate_button = new QPushButton(this);
    LiveUiText::bind(this->locate_button, [this] {
        this->locate_button->setText(controlText(QT_TRANSLATE_NOOP("HydraulicControlsWidget", "Locate asset")));
    });
    toolbar->addWidget(this->add_button);
    toolbar->addWidget(this->edit_button);
    toolbar->addWidget(this->delete_button);
    if (this->entity_filter.isNull()) toolbar->addWidget(this->locate_button);
    else this->locate_button->hide();
    layout->addLayout(toolbar);
    this->entries = new QListWidget(this);
    this->entries->setObjectName(QStringLiteral("simpleControlEntries"));
    this->entries->setWordWrap(true);
    this->entries->setTextElideMode(Qt::ElideNone);
    if (!this->entity_filter.isNull())
    {
        this->entries->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        this->entries->setMinimumHeight(110);
    }
    layout->addWidget(this->entries, 1);
    if (!this->entity_filter.isNull())
    {
        this->workspace_button = workspaceButton(this, layout);
        connect(this->workspace_button, &QPushButton::clicked, this, [this] {
            this->hydraulic_data->requestControlEntry(false, selectedUuid());
        });
    }
    connect(this->entries, &QListWidget::itemSelectionChanged, this, [this] { updateButtons(); });
    connect(this->entries, &QListWidget::itemDoubleClicked, this, [this](QListWidgetItem *) { editEntry(false); });
    connect(this->add_button, &QPushButton::clicked, this, [this] { editEntry(true); });
    connect(this->edit_button, &QPushButton::clicked, this, [this] { editEntry(false); });
    connect(this->delete_button, &QPushButton::clicked, this, [this] { deleteEntry(); });
    connect(this->locate_button, &QPushButton::clicked, this, [this] { locateEntry(); });
    connect(this->hydraulic_data, &HydraulicData::signalNetworkLoaded, this, [this] { refresh(); });
    connect(this->hydraulic_data, &HydraulicData::signalLogicalEditCaptureChanged, this, [this] { updateButtons(); });
    connect(this->hydraulic_data, &HydraulicData::signalLogicalEditRecorded, this, [this] { refresh(); }, Qt::QueuedConnection);
    LiveUiText::bind(this->entries, [this] { refresh(); });
    new UnitAwareView(this, UnitProfileManager::instance().presentation(), [this] { refresh(); });
}

HydraulicSimpleControlsWidget::~HydraulicSimpleControlsWidget()
{
    // The list can emit selection signals during child destruction.
    disconnect(this->entries, nullptr, this, nullptr);
}

QUuid HydraulicSimpleControlsWidget::selectedUuid() const
{
    const QListWidgetItem *item = this->entries->currentItem();
    return item && item->isSelected() ? item->data(Qt::UserRole).toUuid() : QUuid();
}

void HydraulicSimpleControlsWidget::updateButtons()
{
    const bool writable = this->hydraulic_data->logicalEditCaptureEnabled() &&
        scopeAvailable(this->hydraulic_data, this->entity_filter, this->node_filter);
    const bool selected = !selectedUuid().isNull();
    this->add_button->setEnabled(writable);
    this->edit_button->setEnabled(writable && selected);
    this->delete_button->setEnabled(writable && selected);
    this->locate_button->setEnabled(selected);
}

void HydraulicSimpleControlsWidget::refresh(const QUuid &select_uuid)
{
    const QUuid uuid = select_uuid.isNull() ? selectedUuid() : select_uuid;
    const QSignalBlocker blocker(this->entries);
    this->entries->clear();
    const NetworkHydraulicDistribution &network = this->hydraulic_data->networkHydraulicDistribution();
    for (const HydraulicControlSimple &control : network.controls_simple)
    {
        if (!simpleReferences(control, this->entity_filter, this->node_filter)) continue;
        QString caption = QStringLiteral("%1 — %2 — %3 — %4").arg(control.id, assetName(network, control.link_uuid),
            simpleCondition(network, control), simpleAction(network, control));
        if (!this->entity_filter.isNull())
            caption += QStringLiteral("\n") + (this->node_filter
                ? controlText(QT_TRANSLATE_NOOP("HydraulicControlsWidget", "Trigger node"))
                : controlText(QT_TRANSLATE_NOOP("HydraulicControlsWidget", "Target link")));
        QListWidgetItem *row = new QListWidgetItem(caption, this->entries);
        row->setData(Qt::UserRole, control.uuid);
        row->setToolTip(caption);
        if (!control.enabled) row->setForeground(this->palette().brush(QPalette::Disabled, QPalette::Text));
        if (control.uuid == uuid) this->entries->setCurrentItem(row);
    }
    updateButtons();
}

void HydraulicSimpleControlsWidget::editEntry(bool creating)
{
    if (!this->hydraulic_data->logicalEditCaptureEnabled() ||
        !scopeAvailable(this->hydraulic_data, this->entity_filter, this->node_filter)) return;
    const NetworkHydraulicDistribution snapshot = this->hydraulic_data->networkHydraulicDistribution();
    HydraulicControlSimple draft;
    QByteArray original;
    if (creating)
    {
        draft.link_uuid = this->node_filter ? QUuid() : this->entity_filter;
        draft.trigger_node_uuid = this->node_filter ? this->entity_filter : QUuid();
        draft.type = this->node_filter ? HydraulicControlSimpleType::LowLevel : HydraulicControlSimpleType::Timer;
        draft.action = HydraulicControlActionType::Open;
    }
    else
    {
        const HydraulicControlSimple *stored = lookup(snapshot.controls_simple, selectedUuid());
        if (!stored || !simpleReferences(*stored, this->entity_filter, this->node_filter)) return;
        draft = *stored;
        original = aowis::model::ModelCodec<HydraulicControlSimple>::encode(draft);
    }
    const QPointer<HydraulicSimpleControlsWidget> guard(this);
    if (!editSimple(this, this->hydraulic_data, snapshot, this->node_filter ? QUuid() : this->entity_filter, &draft) || !guard ||
        !this->hydraulic_data->logicalEditCaptureEnabled()) return;
    const NetworkHydraulicDistribution &current = this->hydraulic_data->networkHydraulicDistribution();
    if (current.uuid != snapshot.uuid || !scopeAvailable(this->hydraulic_data, this->entity_filter, this->node_filter)) return;
    if (!creating)
    {
        const HydraulicControlSimple *stored = lookup(current.controls_simple, draft.uuid);
        if (!stored || aowis::model::ModelCodec<HydraulicControlSimple>::encode(*stored) != original) return;
    }
    // Do not reinterpret a pending pressure/flow setting after another edit changes the valve type.
    if (simpleSettingKind(current, draft.link_uuid) != simpleSettingKind(snapshot, draft.link_uuid)) return;
    QUuid saved;
    if (creating) saved = this->hydraulic_data->addSimpleControl(draft);
    else if (this->hydraulic_data->updateSimpleControl(draft)) saved = draft.uuid;
    if (!guard) return;
    if (saved.isNull())
    {
        QMessageBox::warning(this, controlText(QT_TRANSLATE_NOOP("HydraulicControlsWidget", "Cannot save hydraulic edit")),
            controlText(QT_TRANSLATE_NOOP("HydraulicControlsWidget", "The edit was rejected. Check entity references and the active network.")));
        return;
    }
    refresh(saved);
}

void HydraulicSimpleControlsWidget::deleteEntry()
{
    const QUuid uuid = selectedUuid();
    if (uuid.isNull() || !this->hydraulic_data->logicalEditCaptureEnabled()) return;
    const NetworkHydraulicDistribution &network = this->hydraulic_data->networkHydraulicDistribution();
    const QUuid network_uuid = network.uuid;
    const HydraulicControlSimple *before = lookup(network.controls_simple, uuid);
    if (!before) return;
    const QByteArray original = aowis::model::ModelCodec<HydraulicControlSimple>::encode(*before);
    QMessageBox confirmation(QMessageBox::Question,
        controlText(QT_TRANSLATE_NOOP("HydraulicControlsWidget", "Delete hydraulic entity")),
        controlText(QT_TRANSLATE_NOOP("HydraulicControlsWidget", "Delete the selected entry from this network?")),
        QMessageBox::Yes | QMessageBox::No, window());
    QObject::connect(this, &QObject::destroyed, &confirmation, &QDialog::reject);
    const QPointer<QWidget> guard(this);
    confirmation.setDefaultButton(QMessageBox::No);
    rejectOnSessionChange(this->hydraulic_data, &confirmation);
    if (confirmation.exec() != QMessageBox::Yes || !guard || !this->hydraulic_data->logicalEditCaptureEnabled()) return;
    const NetworkHydraulicDistribution &current = this->hydraulic_data->networkHydraulicDistribution();
    const HydraulicControlSimple *now = lookup(current.controls_simple, uuid);
    if (current.uuid != network_uuid || !now ||
        aowis::model::ModelCodec<HydraulicControlSimple>::encode(*now) != original) return;
    if (this->hydraulic_data->removeSimpleControl(uuid) && guard) refresh();
}

void HydraulicSimpleControlsWidget::locateEntry()
{
    const HydraulicControlSimple *control = lookup(this->hydraulic_data->networkHydraulicDistribution().controls_simple, selectedUuid());
    if (control) showAssetMenu(this->locate_button, this->hydraulic_data, {control->link_uuid, control->trigger_node_uuid});
}

void HydraulicControlsWidget::locateEntry()
{
    const HydraulicControlRule *rule = lookup(this->hydraulic_data->networkHydraulicDistribution().controls_rules, selectedUuid());
    if (!rule) return;
    QList<QUuid> references;
    for (const HydraulicControlRulePremise &premise : rule->premises)
        if (premise.object != HydraulicControlRuleObject::System) references.append(premise.object_uuid);
    for (const HydraulicControlRuleAction &action : rule->actions_then) references.append(action.link_uuid);
    for (const HydraulicControlRuleAction &action : rule->actions_else) references.append(action.link_uuid);
    showAssetMenu(this->locate_button, this->hydraulic_data, references);
}
