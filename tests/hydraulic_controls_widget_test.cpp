#include "network/hydraulic_data.h"
#include "projects/hydraulic_draft_event_adapter.h"
#include "tabs/tab_hydraulic_controls_widget.h"

#include <aowis/model/serialization/model_codec.h>
#include <aowis/model/uuid.h>

#include <QAbstractButton>
#include <QApplication>
#include <QTemporaryDir>
#include <QComboBox>
#include <QCoreApplication>
#include <QFormLayout>
#include <QLabel>
#include <QDialog>
#include <QDialogButtonBox>
#include <QLineEdit>
#include <QListWidget>
#include <QItemSelectionModel>
#include <QMessageBox>
#include <QPushButton>
#include <QTimer>
#include <QCheckBox>
#include <QTranslator>

#include <cstdio>

namespace
{
class ControlTestTranslator final : public QTranslator
{
public:
    // A synthetic translator without a .qm must be nonempty for Qt to post
    // LanguageChange to existing top-level widgets and their children.
    bool isEmpty() const override { return false; }

    QString translate(const char *context, const char *source, const char *, int) const override
    {
        if (qstrcmp(context, "HydraulicControlsWidget") != 0)
            return QString();
        return QStringLiteral("TEST: ") + QString::fromUtf8(source);
    }
};

bool hasLabel(QWidget *widget, const QString &label)
{
    for (QLabel *entry : widget->findChildren<QLabel *>())
        if (entry->text() == label)
            return true;
    return false;
}

bool require(bool valid, const char *message)
{
    if (!valid) std::fprintf(stderr, "FAIL: %s\n", message);
    return valid;
}

QPushButton *buttonWithText(QWidget *widget, const QString &text)
{
    for (QPushButton *button : widget->findChildren<QPushButton *>())
        if (button->text() == text) return button;
    return nullptr;
}

bool clickSave(QDialog *dialog)
{
    QDialogButtonBox *box = dialog->findChild<QDialogButtonBox *>();
    if (!box || !box->button(QDialogButtonBox::Save)) return false;
    box->button(QDialogButtonBox::Save)->click();
    return true;
}

bool ruleDialog(HydraulicControlsWidget *widget, bool creating, const QString &id)
{
    QPushButton *button = buttonWithText(widget, creating ? QStringLiteral("+ Add")
                                                         : QStringLiteral("Edit"));
    if (!button || !button->isEnabled()) return false;
    bool completed = false;
    QTimer::singleShot(0, widget, [&]()
    {
        QDialog *rule = qobject_cast<QDialog *>(QApplication::activeModalWidget());
        if (!rule) return;
        QLineEdit *name = rule->findChild<QLineEdit *>(QStringLiteral("ruleId"));
        if (!name) return;
        name->setText(id);
        if (!creating)
        {
            completed = clickSave(rule);
            return;
        }
        QPushButton *add_premise = buttonWithText(rule, QStringLiteral("+ Premise"));
        QPushButton *add_action = buttonWithText(rule, QStringLiteral("+ Action"));
        if (!add_premise || !add_action) return;
        QTimer::singleShot(0, rule, [rule, add_action, &completed]()
        {
            QDialog *premise = qobject_cast<QDialog *>(QApplication::activeModalWidget());
            if (!premise || premise == rule) return;
            QComboBox *object = premise->findChild<QComboBox *>(QStringLiteral("premiseObject"));
            QComboBox *variable = premise->findChild<QComboBox *>(QStringLiteral("premiseVariable"));
            QLineEdit *elapsed = premise->findChild<QLineEdit *>(QStringLiteral("premiseElapsedTime"));
            if (!object || !variable || !elapsed) return;
            object->setCurrentIndex(2); // System (no referenced node)
            variable->setCurrentIndex(9); // Time
            elapsed->setText(QStringLiteral("60"));
            if (!clickSave(premise)) return;
            QTimer::singleShot(0, rule, [rule, add_action, &completed]()
            {
                QTimer::singleShot(0, rule, [rule, &completed]()
                {
                    QDialog *action = qobject_cast<QDialog *>(QApplication::activeModalWidget());
                    if (!action || action == rule) return;
                    QComboBox *link = action->findChild<QComboBox *>(QStringLiteral("actionLink"));
                    QComboBox *status = action->findChild<QComboBox *>(QStringLiteral("actionStatus"));
                    if (!link || !status) return;
                    link->setCurrentIndex(1); // existing pipe
                    status->setCurrentIndex(1); // Open
                    if (!clickSave(action)) return;
                    QTimer::singleShot(0, rule, [rule, &completed]()
                    {
                        completed = clickSave(rule);
                    });
                });
                add_action->click();
            });
        });
        add_premise->click();
    });
    button->click();
    return completed;
}

bool deleteSelected(HydraulicControlsWidget *widget)
{
    QPushButton *button = buttonWithText(widget, QStringLiteral("Delete"));
    if (!button || !button->isEnabled()) return false;
    bool confirmed = false;
    QTimer::singleShot(0, widget, [&]()
    {
        QMessageBox *question = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
        if (!question) return;
        QAbstractButton *yes = question->button(QMessageBox::Yes);
        if (!yes) return;
        yes->click();
        confirmed = true;
    });
    button->click();
    return confirmed;
}
}

int main(int argc, char **argv)
{
    QTemporaryDir config_dir;
    if (!config_dir.isValid()) return 1;
    qputenv("XDG_CONFIG_HOME", config_dir.path().toUtf8());
    QApplication app(argc, argv);
    NetworkHydraulicDistribution initial;
    initial.uuid = createUuidV7();
    initial.id = QStringLiteral("HC-02.8 rule controls");
    HydraulicNodeJunction from;
    from.uuid = createUuidV7();
    from.id = QStringLiteral("J1");
    HydraulicNodeJunction to;
    to.uuid = createUuidV7();
    to.id = QStringLiteral("J2");
    HydraulicLinkPipe pipe;
    pipe.uuid = createUuidV7();
    pipe.id = QStringLiteral("P1");
    pipe.node_uuid_from = from.uuid;
    pipe.node_uuid_to = to.uuid;
    initial.nodes_junctions = {from, to};
    initial.links_pipes = {pipe};
    HydraulicLinkPump pump;
    pump.uuid = createUuidV7();
    pump.id = QStringLiteral("PUMP1");
    pump.node_uuid_from = from.uuid;
    pump.node_uuid_to = to.uuid;
    initial.links_pumps = {pump};
    HydraulicLinkValve valve;
    valve.uuid = createUuidV7();
    valve.id = QStringLiteral("VALVE1");
    valve.node_uuid_from = from.uuid;
    valve.node_uuid_to = to.uuid;
    valve.type = HydraulicLinkValveType::FCV;
    initial.links_valves = {valve};

    HydraulicData data;
    data.replaceNetworkHydraulicDistribution(initial, {});
    NetworkHydraulicDistribution staged = initial;
    QList<QByteArray> events;
    QObject::connect(&data, &HydraulicData::signalLogicalEditRecorded,
                     &data, [&events](const QByteArray &encoded)
    {
        if (!encoded.isEmpty()) events.append(encoded);
    });
    data.setLogicalEditCaptureEnabled(true);

    HydraulicControlsWidget widget(&data);
    widget.show();
    app.processEvents();
    QListWidget *rows = widget.findChild<QListWidget *>();
    if (!require(rows != nullptr, "rule controls list absent")) return 1;
    // MODEL A3: map labels are map annotations in their own layer, not a
    // hydraulic collection, so this widget offers rule controls only.
    if (!require(widget.findChild<QComboBox *>() == nullptr,
                 "rule controls widget still offers a collection selector")) return 1;

    if (!require(ruleDialog(&widget, true, QStringLiteral("R1"))
                 && rows->count() == 1 && events.size() == 1
                 && data.networkHydraulicDistribution().controls_rules.size() == 1
                 && data.networkHydraulicDistribution().controls_rules.first().premises.size() == 1
                 && data.networkHydraulicDistribution().controls_rules.first().actions_then.size() == 1,
                 "create multi-clause rule must emit transaction")) return 1;
    rows->clearSelection();
    if (!require(!buttonWithText(&widget, QStringLiteral("Edit"))->isEnabled() &&
                 !buttonWithText(&widget, QStringLiteral("Delete"))->isEnabled() &&
                 !buttonWithText(&widget, QStringLiteral("Locate asset"))->isEnabled() && events.size() == 1,
                 "deselected rule retained actionable current row")) return 1;
    rows->setCurrentRow(0, QItemSelectionModel::ClearAndSelect);
    if (!require(ruleDialog(&widget, false, QStringLiteral("R2"))
                 && rows->count() == 1 && events.size() == 2
                 && data.networkHydraulicDistribution().controls_rules.first().id == QStringLiteral("R2"),
                 "edit rule must emit transaction")) return 1;
    if (!require(ruleDialog(&widget, false, QStringLiteral("R2")) && events.size() == 2,
                 "unchanged rule must not emit transaction")) return 1;
    if (!require(deleteSelected(&widget) && rows->count() == 0 && events.size() == 3,
                 "delete rule must emit transaction")) return 1;

    ControlTestTranslator translator;
    const int edits_before_language = events.size();

    // A rule dialog has nested premise and action dialogs. Switching the
    // language with two modal loops running must also preserve the rule draft.
    bool rule_checked = false;
    bool premise_checked = false;
    QPushButton *add_rule = buttonWithText(&widget, QStringLiteral("+ Add"));
    if (!require(add_rule != nullptr, "missing rule Add button")) return 1;
    QTimer::singleShot(0, &widget, [&]()
    {
        QDialog *rule = qobject_cast<QDialog *>(QApplication::activeModalWidget());
        if (rule == nullptr) return;
        QLineEdit *id = rule->findChild<QLineEdit *>(QStringLiteral("ruleId"));
        QPushButton *add_premise = buttonWithText(rule, QStringLiteral("+ Premise"));
        if (id == nullptr || add_premise == nullptr)
        {
            rule->reject();
            return;
        }
        id->setText(QStringLiteral("pending RULE"));
        id->setCursorPosition(4);
        QCoreApplication::installTranslator(&translator);
        app.processEvents();
        rule_checked = rule->windowTitle() == QStringLiteral("TEST: Hydraulic rule control")
            && hasLabel(rule, QStringLiteral("TEST: Premises (IF / AND / OR)"))
            && id->text() == QStringLiteral("pending RULE") && id->cursorPosition() == 4;
        QTimer::singleShot(0, rule, [&]()
        {
            QDialog *premise = qobject_cast<QDialog *>(QApplication::activeModalWidget());
            if (premise == nullptr || premise == rule) return;
            QComboBox *object = premise->findChild<QComboBox *>(QStringLiteral("premiseObject"));
            QComboBox *variable = premise->findChild<QComboBox *>(QStringLiteral("premiseVariable"));
            QLineEdit *elapsed = premise->findChild<QLineEdit *>(QStringLiteral("premiseElapsedTime"));
            if (object == nullptr || variable == nullptr || elapsed == nullptr)
            {
                premise->reject();
                return;
            }
            object->setCurrentIndex(2); // System
            variable->setCurrentIndex(9); // Time
            elapsed->setText(QStringLiteral("12345"));
            elapsed->setCursorPosition(3);
            QCoreApplication::removeTranslator(&translator);
            app.processEvents();
            QCoreApplication::installTranslator(&translator);
            app.processEvents();
            premise_checked = premise->windowTitle() == QStringLiteral("TEST: Rule premise")
                && hasLabel(premise, QStringLiteral("TEST: Elapsed time (s)"))
                && object->itemText(2) == QStringLiteral("TEST: System")
                && variable->itemText(9) == QStringLiteral("TEST: Time")
                && object->currentIndex() == 2 && variable->currentIndex() == 9
                && elapsed->text() == QStringLiteral("12345") && elapsed->cursorPosition() == 3;
            premise->reject();
        });
        add_premise->click();
        QCoreApplication::removeTranslator(&translator);
        app.processEvents();
        rule_checked = rule_checked
            && id->text() == QStringLiteral("pending RULE") && id->cursorPosition() == 4
            && rule->windowTitle() == QStringLiteral("Hydraulic rule control");
        rule->reject();
    });
    add_rule->click();
    if (!require(rule_checked && premise_checked,
                 "nested rule/premise live language switch did not preserve drafts")
        || !require(events.size() == edits_before_language,
                    "cancelled localized rule dialog generated an edit")) return 1;

    // Central and pump-filtered views share the same editor and mutation pipeline.
    HydraulicSimpleControlsWidget simple(&data);
    HydraulicSimpleControlsWidget pump_controls(&data, nullptr, pump.uuid);
    simple.show();
    pump_controls.show();
    app.processEvents();
    QListWidget *simple_rows = simple.findChild<QListWidget *>(QStringLiteral("simpleControlEntries"));
    QListWidget *pump_rows = pump_controls.findChild<QListWidget *>(QStringLiteral("simpleControlEntries"));
    QPushButton *simple_add = buttonWithText(&simple, QStringLiteral("+ Add"));
    QPushButton *pump_edit = buttonWithText(&pump_controls, QStringLiteral("Edit"));
    if (!require(simple_rows && pump_rows && simple_add && pump_edit, "missing simple controls UI")) return 1;
    const int before_simple = events.size();
    bool accepted = false;
    QTimer::singleShot(0, &simple, [&] {
        QDialog *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
        if (!dialog) return;
        QComboBox *link = dialog->findChild<QComboBox *>(QStringLiteral("simpleControlLink"));
        QLineEdit *id = dialog->findChild<QLineEdit *>(QStringLiteral("simpleControlId"));
        if (!link || !id || link->findData(pump.uuid) < 0) { dialog->reject(); return; }
        link->setCurrentIndex(link->findData(pump.uuid));
        id->setText(QStringLiteral("C-test"));
        accepted = clickSave(dialog);
    });
    simple_add->click();
    app.processEvents();
    if (!require(accepted && events.size() == before_simple + 1 && simple_rows->count() == 1 && pump_rows->count() == 1,
                 "central create did not synchronize the pump inspector in one transaction")) return 1;
    const QUuid simple_uuid = data.networkHydraulicDistribution().controls_simple.first().uuid;
    simple_rows->clearSelection();
    if (!require(!buttonWithText(&simple, QStringLiteral("Edit"))->isEnabled() &&
                 !buttonWithText(&simple, QStringLiteral("Delete"))->isEnabled() &&
                 !buttonWithText(&simple, QStringLiteral("Locate asset"))->isEnabled() && events.size() == before_simple + 1,
                 "deselected simple control retained actionable current row")) return 1;
    simple_rows->setCurrentRow(0, QItemSelectionModel::ClearAndSelect);
    pump_rows->setCurrentRow(0);
    bool edited_simple = false;
    QTimer::singleShot(0, &pump_controls, [&] {
        QDialog *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
        if (!dialog) return;
        QComboBox *link = dialog->findChild<QComboBox *>(QStringLiteral("simpleControlLink"));
        QLineEdit *id = dialog->findChild<QLineEdit *>(QStringLiteral("simpleControlId"));
        if (!link || !id || link->isEnabled() || link->currentData().toUuid() != pump.uuid)
        { dialog->reject(); return; }
        id->setText(QStringLiteral("C-edited"));
        edited_simple = clickSave(dialog);
    });
    pump_edit->click();
    app.processEvents();
    if (!require(edited_simple && events.size() == before_simple + 2 &&
                 simple_rows->currentItem() && simple_rows->currentItem()->text().contains(QStringLiteral("C-edited")),
                 "filtered editor did not update central control selection")) return 1;

    HydraulicControlSimple valve_control;
    valve_control.link_uuid = valve.uuid;
    valve_control.type = HydraulicControlSimpleType::LowLevel;
    valve_control.trigger_node_uuid = from.uuid;
    valve_control.trigger_pressure_head_m = 20.0;
    valve_control.action = HydraulicControlActionType::Setting;
    valve_control.setting.valve_flow_m3_per_h = 3.5;
    const QUuid valve_control_uuid = data.addSimpleControl(valve_control);
    if (!require(!valve_control_uuid.isNull() && events.size() == before_simple + 3,
                 "generic valve simple control not recorded")) return 1;
    valve_control.link_uuid = pipe.uuid;
    if (!require(data.addSimpleControl(valve_control).isNull() && events.size() == before_simple + 3,
                 "invalid pipe numeric setting was accepted")) return 1;
    valve_control.action = HydraulicControlActionType::Open;
    valve_control.setting = HydraulicControlLinkSetting();
    valve_control.trigger_node_uuid = createUuidV7();
    if (!require(data.addSimpleControl(valve_control).isNull(), "missing trigger was accepted")) return 1;
    valve_control.trigger_node_uuid = from.uuid;
    const QUuid pipe_control_uuid = data.addSimpleControl(valve_control);
    if (!require(!pipe_control_uuid.isNull() && events.size() == before_simple + 4,
                 "generic pipe control was not recorded")) return 1;
    app.processEvents();
    if (!require(simple_rows->count() == 3 && pump_rows->count() == 1,
                 "central/filtered lists disagree after adding non-pump controls")) return 1;
    // Cancel and permission changes must never write the draft.
    QTimer::singleShot(0, &simple, [&] {
        if (QDialog *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget())) dialog->reject();
    });
    simple_add->click();
    if (!require(events.size() == before_simple + 4, "cancelled simple editor emitted an edit")) return 1;
    data.setLogicalEditCaptureEnabled(false);
    if (!require(!simple_add->isEnabled() && !pump_edit->isEnabled() && !add_rule->isEnabled(),
                 "controls are editable in a read-only network")) return 1;
    data.setLogicalEditCaptureEnabled(true);
    if (!require(data.removeSimpleControl(simple_uuid) && data.removeSimpleControl(valve_control_uuid) &&
                 data.removeSimpleControl(pipe_control_uuid) && events.size() == before_simple + 7,
                 "generic control deletion failed")) return 1;
    app.processEvents();
    if (!require(simple_rows->count() == 0 && pump_rows->count() == 0,
                 "deleted controls remained in the editors")) return 1;

    // Contextual scopes include trigger nodes, link premises and ELSE targets.
    HydraulicSimpleControlsWidget node_controls(&data, nullptr, from.uuid, true);
    HydraulicSimpleControlsWidget unrelated_simple(&data, nullptr, to.uuid, true);
    HydraulicControlsWidget node_rules(&data, nullptr, from.uuid, true);
    HydraulicControlsWidget link_rules(&data, nullptr, pipe.uuid);
    HydraulicControlsWidget else_rules(&data, nullptr, valve.uuid);
    HydraulicControlsWidget unrelated_rules(&data, nullptr, to.uuid, true);
    node_controls.show();
    node_rules.show();
    link_rules.show();
    app.processEvents();
    QListWidget *node_simple_rows = node_controls.findChild<QListWidget *>(QStringLiteral("simpleControlEntries"));
    QListWidget *node_rule_rows = node_rules.findChild<QListWidget *>(QStringLiteral("ruleControlEntries"));
    QListWidget *link_rule_rows = link_rules.findChild<QListWidget *>(QStringLiteral("ruleControlEntries"));
    QListWidget *else_rule_rows = else_rules.findChild<QListWidget *>(QStringLiteral("ruleControlEntries"));
    QPushButton *node_add = buttonWithText(&node_controls, QStringLiteral("+ Add"));
    if (!require(node_simple_rows && node_rule_rows && link_rule_rows && else_rule_rows && node_add,
                 "associated control widgets missing")) return 1;
    const int before_context = events.size();
    bool node_seeded = false;
    QTimer::singleShot(0, &node_controls, [&] {
        QDialog *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
        if (!dialog) return;
        QComboBox *node = dialog->findChild<QComboBox *>(QStringLiteral("simpleControlNode"));
        QComboBox *trigger = dialog->findChild<QComboBox *>(QStringLiteral("simpleControlTrigger"));
        QComboBox *link = dialog->findChild<QComboBox *>(QStringLiteral("simpleControlLink"));
        if (node && trigger && link && node->currentData().toUuid() == from.uuid &&
            trigger->currentData().toInt() == int(HydraulicControlSimpleType::LowLevel))
        {
            link->setCurrentIndex(link->findData(pump.uuid));
            node_seeded = clickSave(dialog);
        }
        else dialog->reject();
    });
    node_add->click();
    app.processEvents();
    if (!require(node_seeded && events.size() == before_context + 1 && node_simple_rows->count() == 1 &&
                 pump_rows->count() == 1 && simple_rows->count() == 1 &&
                 unrelated_simple.findChild<QListWidget *>()->count() == 0,
                 "node control creation or synchronization failed")) return 1;
    const QUuid contextual_simple = node_simple_rows->item(0)->data(Qt::UserRole).toUuid();

    HydraulicControlRule related_rule;
    related_rule.id = QStringLiteral("RELATED");
    HydraulicControlRulePremise node_premise;
    node_premise.object = HydraulicControlRuleObject::Node;
    node_premise.object_uuid = from.uuid;
    node_premise.variable = HydraulicControlRuleVariable::Head;
    node_premise.hydraulic_head_m = 10.0;
    HydraulicControlRulePremise link_premise;
    link_premise.object = HydraulicControlRuleObject::Link;
    link_premise.object_uuid = pipe.uuid;
    link_premise.variable = HydraulicControlRuleVariable::Flow;
    link_premise.flow_m3_per_h = 1.0;
    link_premise.logical_operator = HydraulicControlRuleLogicalOperator::And;
    related_rule.premises = {node_premise, link_premise};
    HydraulicControlRuleAction then_action;
    then_action.link_uuid = pipe.uuid;
    then_action.status = HydraulicControlRuleStatus::Open;
    HydraulicControlRuleAction else_action = then_action;
    else_action.link_uuid = valve.uuid;
    else_action.status = HydraulicControlRuleStatus::Closed;
    related_rule.actions_then = {then_action};
    related_rule.actions_else = {else_action};
    const QUuid related_uuid = data.addRuleControl(related_rule);
    app.processEvents();
    if (!require(!related_uuid.isNull() && node_rule_rows->count() == 1 && link_rule_rows->count() == 1 &&
                 else_rule_rows->count() == 1 && unrelated_rules.findChild<QListWidget *>()->count() == 0 &&
                 link_rule_rows->item(0)->text().contains(QStringLiteral("Premises")) &&
                 link_rule_rows->item(0)->text().contains(QStringLiteral("THEN actions")) &&
                 else_rule_rows->item(0)->text().contains(QStringLiteral("ELSE actions")),
                 "rule condition/THEN/ELSE filtering or roles incorrect")) return 1;
    node_rule_rows->setCurrentRow(0);
    if (!require(ruleDialog(&node_rules, false, QStringLiteral("RELATED-EDITED")), "contextual rule edit failed")) return 1;
    app.processEvents();
    if (!require(events.size() == before_context + 3 && rows->count() == 1 &&
                 rows->item(0)->text() == QStringLiteral("RELATED-EDITED") &&
                 else_rule_rows->item(0)->text().contains(QStringLiteral("RELATED-EDITED")),
                 "contextual rule edit did not synchronize other views")) return 1;

    // Opening a new clause uses the inspected entity, without saving a draft.
    QPushButton *add_node_rule = buttonWithText(&node_rules, QStringLiteral("+ Add"));
    bool premise_seeded = false;
    QTimer::singleShot(0, &node_rules, [&] {
        QDialog *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
        if (!dialog) return;
        QPushButton *add = buttonWithText(dialog, QStringLiteral("+ Premise"));
        if (add)
        {
            QTimer::singleShot(0, dialog, [&] {
                QDialog *premise = qobject_cast<QDialog *>(QApplication::activeModalWidget());
                if (!premise || premise == dialog) return;
                QComboBox *object = premise->findChild<QComboBox *>(QStringLiteral("premiseObject"));
                // Only the asset-reference combo contains this UUID.
                for (QComboBox *combo : premise->findChildren<QComboBox *>())
                    if (object && object->currentIndex() == int(HydraulicControlRuleObject::Node) &&
                        combo->currentData().toUuid() == from.uuid) premise_seeded = true;
                premise->reject();
            });
            add->click();
        }
        dialog->reject();
    });
    if (!require(add_node_rule && add_node_rule->isEnabled(), "contextual rule Add missing")) return 1;
    add_node_rule->click();
    if (!require(premise_seeded && events.size() == before_context + 3,
                 "rule premise not preselected or cancel generated an edit")) return 1;

    // Read-only users can navigate to the exact rule, but not edit it.
    QUuid requested;
    bool requested_rule = false;
    QObject::connect(&data, &HydraulicData::signalControlEntryRequested, &node_rules,
                     [&requested, &requested_rule](bool rule, const QUuid &uuid) {
        requested = uuid;
        requested_rule = rule;
    });
    data.setLogicalEditCaptureEnabled(false);
    QPushButton *navigate = node_rules.findChild<QPushButton *>(QStringLiteral("openControlWorkspace"));
    if (!require(navigate && navigate->isEnabled() && !add_node_rule->isEnabled() && !node_add->isEnabled(),
                 "contextual read-only permissions incorrect")) return 1;
    navigate->click();
    if (!require(requested_rule && requested == related_uuid && events.size() == before_context + 3,
                 "contextual navigation did not request selected rule UUID")) return 1;
    data.setLogicalEditCaptureEnabled(true);
    if (!require(data.removeRuleControl(related_uuid) && data.removeSimpleControl(contextual_simple),
                 "contextual control cleanup failed")) return 1;
    app.processEvents();
    if (!require(node_rule_rows->count() == 0 && link_rule_rows->count() == 0 && else_rule_rows->count() == 0 &&
                 node_simple_rows->count() == 0 && pump_rows->count() == 0,
                 "associated control views did not refresh after deletion")) return 1;

    QString error;
    for (const QByteArray &event : events)
    {
        QList<PersonalWorkingCopyChange> records;
        QList<HydraulicDraftMembershipEdit> membership;
        if (!require(HydraulicDraftEventAdapter::prepareWithMembership(
                         event, staged, records, membership, &error),
                     "GUI event must replay through DVMDB adapter"))
        {
            std::fprintf(stderr, "Replay error: %s\n", error.toUtf8().constData());
            return 1;
        }
    }
    if (!require(aowis::model::ModelCodec<NetworkHydraulicDistribution>::encode(staged)
                  == aowis::model::ModelCodec<NetworkHydraulicDistribution>::encode(data.networkHydraulicDistribution()),
                 "GUI edits must replay to canonical full hydraulic network")) return 1;
    return 0;
}
