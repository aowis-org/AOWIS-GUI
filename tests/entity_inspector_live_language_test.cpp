#include "hydraulic_library_table_test_helpers.h"
// Acceptance test running inside the actual GUI executable. Linking the normal
// application target gives this test the same inspector, model and Qt resources
// as a user session without launching MainWindow or initializing bgfx.
#include "config/gui_language.h"
#include "entity_inspector/entity_inspector_tank.h"
#include "entity_inspector/entity_inspector_reservoir.h"
#include "entity_inspector/entity_inspector_junction.h"
#include "entity_inspector/entity_inspector_demand_point.h"
#include "entity_inspector/entity_inspector_pipe.h"
#include "entity_inspector/entity_inspector_pump.h"
#include "entity_inspector/entity_inspector_valve.h"
#include "entity_inspector/entity_inspector_dock.h"
#include "network/hydraulic_data.h"
#include "map/core/map_annotation_distribution_targets.h"
#include "widgets/group_box_collapsible.h"

#include <aowis/model/edit/model_edit_transaction.h>
#include <aowis/model/uuid.h>
#include <aowis/model/serialization/model_codec.h>

#include <QApplication>
#include <QAction>
#include <QMenu>
#include <QToolButton>
#include <QMessageBox>
#include <QTableWidget>
#include <QPointer>
#include <QComboBox>
#include <QCheckBox>
#include <QCoreApplication>
#include <QDebug>
#include <QDoubleSpinBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDate>
#include <QTimer>
#include <QElapsedTimer>
#include <QEvent>
#include <QLineEdit>
#include <QListWidget>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QTabWidget>

#include <array>
#include <functional>
#include <memory>

namespace
{
bool expect(bool condition, const QString &language, const char *description)
{
    if (condition)
        return true;
    qCritical().noquote() << "Live Entity Inspector" << language << "FAIL:" << description;
    return false;
}
}

// Annotation editor acceptance in the real QWidget dock. This specifically
// exercises the synchronous handoff of the inspector's 350-ms text debounce;
// the MODEL/queue replay suite covers the resulting canonical transactions.
int runAnnotationInspectorAcceptance(QApplication &app)
{
    const QString check = QStringLiteral("annotation inspector");
    NetworkHydraulicDistribution network;
    network.uuid = QUuid(QStringLiteral("{019a6010-0001-7000-8000-000000000011}"));
    network.id = QStringLiteral("Inspection network");

    MapAnnotation first;
    first.uuid = QUuid(QStringLiteral("{019a6010-0001-7000-8000-000000000012}"));
    first.text = QStringLiteral("First annotation");
    first.position_wgs84.latitude_deg = 50.0;
    first.position_wgs84.longitude_deg = 8.0;

    MapAnnotation second;
    second.uuid = QUuid(QStringLiteral("{019a6010-0001-7000-8000-000000000013}"));
    second.text = QStringLiteral("Second annotation");
    second.position_wgs84.latitude_deg = 50.1;
    second.position_wgs84.longitude_deg = 8.1;

    // A right-click starts a visible, empty GUI placeholder immediately.
    // MODEL requires nonblank text, so no persisted event may be created yet.
    {
        HydraulicData draft_data;
        draft_data.replaceNetworkHydraulicDistribution(network, {});
        QList<QByteArray> draft_events;
        QObject::connect(&draft_data, &HydraulicData::signalLogicalEditRecorded,
                         &draft_data, [&draft_events](const QByteArray &event)
        {
            draft_events.append(event);
        });
        draft_data.setLogicalEditCaptureEnabled(true);
        EntityInspectorDock draft_dock(&draft_data);
        QList<MapAnnotation> previews;
        int clears = 0;
        QUuid selected_uuid;
        QObject::connect(&draft_dock, &EntityInspectorDock::mapAnnotationDraftUpdated,
                         &draft_dock, [&previews](const MapAnnotation &value)
        {
            previews.append(value);
        });
        QObject::connect(&draft_dock, &EntityInspectorDock::mapAnnotationDraftCleared,
                         &draft_dock, [&clears] { ++clears; });
        QObject::connect(&draft_dock, &EntityInspectorDock::mapAnnotationSelected,
                         &draft_dock, [&selected_uuid](const QUuid &id)
        {
            selected_uuid = id;
        });
        CoordinateWGS84 position;
        position.latitude_deg = 50.2;
        position.longitude_deg = 8.3;
        draft_dock.beginMapAnnotation(position);
        EntityInspectorAnnotation *draft_inspector =
            qobject_cast<EntityInspectorAnnotation *>(draft_dock.widget());
        QPlainTextEdit *draft_text = draft_inspector
            ? draft_inspector->findChild<QPlainTextEdit *>() : nullptr;
        bool has_create_button = false;
        if (draft_inspector)
            for (QPushButton *button : draft_inspector->findChildren<QPushButton *>())
                has_create_button |= button->text() == QStringLiteral("Create annotation");
        if (!expect(draft_text && !draft_text->isReadOnly() && !has_create_button &&
                    previews.size() == 1 && previews.last().text.isEmpty() &&
                    previews.last().style.visible && !previews.last().uuid.isNull() &&
                    draft_data.mapAnnotations().isEmpty() && draft_events.isEmpty(),
                    check, "right-click did not show an editable, blank unsaved draft"))
            return 28;

        // A second right click MUST retain the first empty marker, and the
        // Inspector must allow reselecting either draft without recreating it.
        const QUuid first_draft_id = previews.last().uuid;
        CoordinateWGS84 other_position = position;
        other_position.latitude_deg = 50.4;
        other_position.longitude_deg = 8.5;
        draft_dock.beginMapAnnotation(other_position);
        const QList<MapAnnotation> two_drafts = draft_dock.pendingMapAnnotations();
        if (!expect(two_drafts.size() == 2 && two_drafts[0].uuid == first_draft_id &&
                    two_drafts[0].text.isEmpty() && two_drafts[1].uuid != first_draft_id &&
                    two_drafts[1].position_wgs84.latitude_deg == 50.4 &&
                    draft_events.isEmpty(), check,
                    "second placement replaced the first annotation placeholder"))
            return 29;
        const QUuid second_draft_id = two_drafts[1].uuid;
        EntityInspectorAnnotation *second_inspector =
            qobject_cast<EntityInspectorAnnotation *>(draft_dock.widget());
        QComboBox *pending_selector = second_inspector
            ? second_inspector->findChild<QComboBox *>() : nullptr;
        if (!expect(pending_selector && pending_selector->count() >= 2 &&
                    pending_selector->itemData(0).toString() ==
                        first_draft_id.toString(QUuid::WithoutBraces), check,
                    "Inspector picker did not list both unsaved annotations"))
            return 38;
        pending_selector->setCurrentIndex(0);
        draft_inspector = qobject_cast<EntityInspectorAnnotation *>(draft_dock.widget());
        if (!expect(draft_inspector && draft_inspector->draftUuid() == first_draft_id,
                    check, "Inspector dropdown could not reopen the first placeholder"))
            return 39;
        draft_dock.selectPendingMapAnnotation(first_draft_id);
        draft_inspector = qobject_cast<EntityInspectorAnnotation *>(draft_dock.widget());
        draft_text = draft_inspector ? draft_inspector->findChild<QPlainTextEdit *>() : nullptr;
        if (!expect(draft_inspector && draft_inspector->draftUuid() == first_draft_id &&
                    draft_text && !draft_text->isReadOnly() &&
                    draft_dock.pendingMapAnnotations().size() == 2, check,
                    "reselecting a pending annotation did not restore its editable Inspector"))
            return 30;
        draft_dock.selectPendingMapAnnotation(second_draft_id);
        draft_inspector = qobject_cast<EntityInspectorAnnotation *>(draft_dock.widget());
        draft_text = draft_inspector ? draft_inspector->findChild<QPlainTextEdit *>() : nullptr;
        if (!expect(draft_inspector && draft_inspector->draftUuid() == second_draft_id &&
                    draft_text && !draft_text->isReadOnly() &&
                    draft_dock.pendingMapAnnotations().size() == 2, check,
                    "selecting the second placeholder lost the first one"))
            return 34;
        // The currently selected draft can become a real, revisioned entity;
        // other blank drafts stay on the map and remain independently usable.
        const QWidget *original_inspector = draft_inspector;
        draft_text->setPlainText(QStringLiteral("Annotation created automatically"));
        draft_inspector->flushPendingEdit();
        const QUuid persisted_uuid = selected_uuid;
        const std::optional<MapAnnotation> created = draft_data.mapAnnotation(persisted_uuid);
        if (!expect(draft_events.size() == 1 && created &&
                    created->text == QStringLiteral("Annotation created automatically") &&
                    draft_dock.widget() == original_inspector &&
                    !draft_inspector->isCreating() && !draft_text->isReadOnly() &&
                    draft_dock.pendingMapAnnotations().size() == 1 &&
                    draft_dock.pendingMapAnnotations().first().uuid == first_draft_id, check,
                    "typing did not auto-create only the selected placeholder"))
            return 31;
        draft_text->setPlainText(QStringLiteral("Edited again"));
        draft_inspector->flushPendingEdit();
        const std::optional<MapAnnotation> edited = draft_data.mapAnnotation(persisted_uuid);
        if (!expect(draft_events.size() == 2 && edited &&
                    edited->text == QStringLiteral("Edited again"), check,
                    "in-place auto-created inspector could not keep editing"))
            return 32;

        draft_data.setLogicalEditCaptureEnabled(false);
        CoordinateWGS84 third_position = position;
        third_position.latitude_deg = 50.6;
        draft_dock.beginMapAnnotation(third_position);
        draft_inspector = qobject_cast<EntityInspectorAnnotation *>(draft_dock.widget());
        draft_text = draft_inspector ? draft_inspector->findChild<QPlainTextEdit *>() : nullptr;
        if (!expect(draft_text && !draft_text->isReadOnly() &&
                    draft_dock.pendingMapAnnotations().size() == 2 &&
                    draft_events.size() == 2, check,
                    "read-only session prevented local placeholder editing"))
            return 33;
        const QUuid third_draft_id = draft_inspector->draftUuid();
        draft_text->setPlainText(QStringLiteral("Unsaved while read-only"));
        draft_inspector->flushPendingEdit();
        const std::optional<MapAnnotation> unsaved = draft_dock.pendingMapAnnotation(third_draft_id);
        if (!expect(unsaved && unsaved->text == QStringLiteral("Unsaved while read-only") &&
                    draft_events.size() == 2 && !draft_data.mapAnnotation(third_draft_id),
                    check, "local-only draft was silently saved or lost in read-only mode"))
            return 35;
        // Local drafts must obey the same Inspector visibility/background
        // checkboxes as persisted annotations, without writing to DVMDB.
        QCheckBox *draft_visible = draft_inspector->findChild<QCheckBox *>(
            QStringLiteral("mapAnnotationVisible"));
        QCheckBox *draft_background = draft_inspector->findChild<QCheckBox *>(
            QStringLiteral("mapAnnotationBackground"));
        if (!expect(draft_visible && draft_background, check,
                    "draft Inspector style controls are unavailable"))
            return 40;
        draft_visible->setChecked(false);
        draft_background->setChecked(true);
        const std::optional<MapAnnotation> hidden_draft =
            draft_dock.pendingMapAnnotation(third_draft_id);
        if (!expect(hidden_draft && !hidden_draft->style.visible &&
                    hidden_draft->style.show_background && draft_events.size() == 2,
                    check, "draft visibility/background toggles ignored or saved unexpectedly"))
            return 41;
        draft_visible->setChecked(true);
        if (!expect(draft_dock.pendingMapAnnotation(third_draft_id)->style.visible,
                    check, "showing a hidden draft again did not restore map visibility"))
            return 42;
        // A fourth placement must not erase that already-typed local draft.
        CoordinateWGS84 fourth_position = position;
        fourth_position.latitude_deg = 50.7;
        draft_dock.beginMapAnnotation(fourth_position);
        if (!expect(draft_dock.pendingMapAnnotations().size() == 3 &&
                    draft_dock.pendingMapAnnotation(third_draft_id) &&
                    draft_dock.pendingMapAnnotation(third_draft_id)->text ==
                        QStringLiteral("Unsaved while read-only"),
                    check, "placing another marker lost unsaved Inspector text"))
            return 36;
        const QUuid fourth_draft_id = draft_dock.pendingMapAnnotations().last().uuid;
        draft_dock.removePendingMapAnnotation(fourth_draft_id);
        if (!expect(draft_dock.pendingMapAnnotations().size() == 2 && clears > 0 &&
                    draft_events.size() == 2, check,
                    "discarding one blank draft also removed unrelated placeholders"))
            return 37;
    }

    HydraulicData data;
    data.replaceNetworkHydraulicDistribution(network, {}, {first, second});
    QList<QByteArray> events;
    QObject::connect(&data, &HydraulicData::signalLogicalEditRecorded, &data,
        [&events](const QByteArray &encoded) { events.append(encoded); });
    data.setLogicalEditCaptureEnabled(true);

    EntityInspectorDock dock(&data);
    dock.showMapAnnotation(first.uuid);
    app.processEvents();
    EntityInspectorAnnotation *inspector =
        qobject_cast<EntityInspectorAnnotation *>(dock.widget());
    QPlainTextEdit *text = inspector ? inspector->findChild<QPlainTextEdit *>() : nullptr;
    if (!expect(text != nullptr && !text->isReadOnly(), check,
                "writable annotation inspector did not open"))
        return 20;

    auto *free_latitude = inspector->findChild<QDoubleSpinBox *>(QStringLiteral("mapAnnotationLatitude"));
    auto *free_longitude = inspector->findChild<QDoubleSpinBox *>(QStringLiteral("mapAnnotationLongitude"));
    if (!expect(free_latitude && free_longitude && !free_latitude->isHidden()
                && !free_longitude->isHidden(), check, "free-standing annotation coordinates disappeared"))
        return 68;

    // Switch before the debounce timer has elapsed. Exactly one edit must be
    // recorded against the old UUID, not lost or written to the next item.
    text->setPlainText(QStringLiteral("First annotation edited"));
    dock.showMapAnnotation(second.uuid);
    const std::optional<MapAnnotation> saved_first = data.mapAnnotation(first.uuid);
    const std::optional<MapAnnotation> unchanged_second = data.mapAnnotation(second.uuid);
    if (!expect(events.size() == 1 && saved_first && unchanged_second &&
                saved_first->text == QStringLiteral("First annotation edited") &&
                unchanged_second->text == second.text,
                check, "switching selection dropped or misrouted a pending edit"))
        return 21;
    app.processEvents();
    inspector = qobject_cast<EntityInspectorAnnotation *>(dock.widget());
    text = inspector ? inspector->findChild<QPlainTextEdit *>() : nullptr;
    if (!expect(text != nullptr && text->toPlainText() == second.text,
                check, "the second inspector did not load its own annotation"))
        return 22;

    // Closing a writable session must flush before revoking write permission,
    // otherwise a rapid History/Monitor transition silently drops the edit.
    text->setPlainText(QStringLiteral("Second annotation edited"));
    data.setLogicalEditCaptureEnabled(false);
    const std::optional<MapAnnotation> saved_second = data.mapAnnotation(second.uuid);
    if (!expect(events.size() == 2 && saved_second &&
                saved_second->text == QStringLiteral("Second annotation edited") &&
                !data.logicalEditCaptureEnabled() && text->isReadOnly(), check,
                "leaving the writable draft did not flush the pending edit"))
        return 23;
    dock.clearEntity();
    app.processEvents();
    if (!expect(events.size() == 2, check,
                "delayed inspector destruction produced an extra edit"))
        return 24;

    // Network replacement must flush the old inspector BEFORE loading the new
    // network and annotation layer; it must not mutate the incoming layer.
    data.setLogicalEditCaptureEnabled(true);
    dock.showMapAnnotation(first.uuid);
    inspector = qobject_cast<EntityInspectorAnnotation *>(dock.widget());
    text = inspector ? inspector->findChild<QPlainTextEdit *>() : nullptr;
    if (!expect(text != nullptr, check, "could not reopen annotation inspector"))
        return 25;
    text->setPlainText(QStringLiteral("Before network replacement"));
    NetworkHydraulicDistribution different_network = network;
    different_network.uuid = QUuid(QStringLiteral("{019a6010-0001-7000-8000-000000000014}"));
    MapAnnotation incoming = first;
    incoming.text = QStringLiteral("From a different revision");
    data.replaceNetworkHydraulicDistribution(different_network, {}, {incoming});
    const std::optional<MapAnnotation> loaded = data.mapAnnotation(first.uuid);
    if (!expect(events.size() == 3 && !data.logicalEditCaptureEnabled() && loaded &&
                loaded->text == incoming.text,
                check, "network replacement misapplied or dropped a pending annotation edit"))
        return 26;
    dock.clearEntity();
    app.processEvents();
    if (!expect(events.size() == 3, check, "post-replacement inspector committed a stale edit"))
        return 27;

    // The two Inspector checkboxes must change the canonical style; they
    // are not merely visual controls. Rendering checks are in the bgfx suite.
    {
        HydraulicData style_data;
        style_data.replaceNetworkHydraulicDistribution(network, {}, {first});
        style_data.setLogicalEditCaptureEnabled(true);
        EntityInspectorDock style_dock(&style_data);
        style_dock.showMapAnnotation(first.uuid);
        EntityInspectorAnnotation *style_inspector =
            qobject_cast<EntityInspectorAnnotation *>(style_dock.widget());
        QCheckBox *background = style_inspector
            ? style_inspector->findChild<QCheckBox *>(QStringLiteral("mapAnnotationBackground"))
            : nullptr;
        QCheckBox *visible = style_inspector
            ? style_inspector->findChild<QCheckBox *>(QStringLiteral("mapAnnotationVisible"))
            : nullptr;
        QCheckBox *show_on_map = style_inspector
            ? style_inspector->findChild<QCheckBox *>(QStringLiteral("mapAnnotationShowOnMap"))
            : nullptr;
        if (!expect(background && visible && show_on_map && background->isEnabled()
                    && visible->isEnabled() && show_on_map->isEnabled(),
                    check, "annotation style checkboxes are missing or disabled"))
            return 28;
        background->setChecked(true);
        style_inspector->flushPendingEdit();
        std::optional<MapAnnotation> updated = style_data.mapAnnotation(first.uuid);
        if (!expect(updated && updated->style.show_background, check,
                    "Show background did not persist into the annotation MODEL"))
            return 29;
        visible->setChecked(false);
        style_inspector->flushPendingEdit();
        updated = style_data.mapAnnotation(first.uuid);
        if (!expect(updated && !updated->style.visible, check,
                    "Visible on monitor map did not persist the hidden annotation"))
            return 30;
        visible->setChecked(true);
        style_inspector->flushPendingEdit();
        updated = style_data.mapAnnotation(first.uuid);
        if (!expect(updated && updated->style.visible, check,
                    "Visible on monitor map could not restore the hidden annotation"))
            return 31;
        show_on_map->setChecked(false);
        style_inspector->flushPendingEdit();
        updated = style_data.mapAnnotation(first.uuid);
        if (!expect(updated && !updated->style.show_on_map && updated->style.visible,
                    check, "master map visibility did not persist independently"))
            return 60;
        style_dock.clearEntity();
        style_dock.showMapAnnotation(first.uuid);
        style_inspector = qobject_cast<EntityInspectorAnnotation *>(style_dock.widget());
        show_on_map = style_inspector
            ? style_inspector->findChild<QCheckBox *>(QStringLiteral("mapAnnotationShowOnMap")) : nullptr;
        if (!expect(show_on_map && !show_on_map->isChecked(), check,
                    "hidden annotation not recoverable in inspector"))
            return 61;
        style_dock.clearEntity();
        app.processEvents();
    }
    // Attached notes are recoverable from the actual hydraulic entity
    // inspector even when master visibility prevents all map hit testing.
    {
        HydraulicData attached_data;
        attached_data.replaceNetworkHydraulicDistribution(network, {});
        const QUuid a = attached_data.addJunction(first.position_wgs84);
        const QUuid b = attached_data.addJunction(second.position_wgs84);
        const QUuid pipe = attached_data.addPipe(a, b, {});
        attached_data.setLogicalEditCaptureEnabled(true);
        EntityInspectorDock attached_dock(&attached_data);
        attached_dock.beginAttachedMapAnnotation(pipe, 0.25);
        auto *annotation_inspector = qobject_cast<EntityInspectorAnnotation *>(attached_dock.widget());
        auto *edit = annotation_inspector
            ? annotation_inspector->findChild<QPlainTextEdit *>() : nullptr;
        if (!expect(edit && !pipe.isNull(), check, "could not create attached pipe annotation draft"))
            return 62;
        auto *latitude = annotation_inspector->findChild<QDoubleSpinBox *>(
            QStringLiteral("mapAnnotationLatitude"));
        auto *longitude = annotation_inspector->findChild<QDoubleSpinBox *>(
            QStringLiteral("mapAnnotationLongitude"));
        if (!expect(latitude && longitude && latitude->isHidden() && longitude->isHidden()
                    && !annotation_inspector->findChild<QDoubleSpinBox *>(
                        QStringLiteral("mapAnnotationLinkFraction")),
                    check, "attached annotation exposes numeric placement controls"))
            return 69;
        const QUuid draft_id = annotation_inspector->draftUuid();
        const auto original_draft = attached_dock.pendingMapAnnotation(draft_id);
        if (!expect(original_draft && original_draft->anchor &&
                    original_draft->anchor->link_fraction == 0.25, check,
                    "draft did not start at the picked pipe fraction"))
            return 70;
        const double moved_fraction = 0.712345678901;
        const auto &attached_network = attached_data.networkHydraulicDistribution();
        const auto original_position = MapAnnotationPosition::resolve(attached_network, *original_draft);
        if (!expect(attached_dock.movePendingMapAnnotationAttachment(draft_id, moved_fraction),
                    check, "map could not move the pending attachment"))
            return 71;
        const auto moved_draft = attached_dock.pendingMapAnnotation(draft_id);
        const auto moved_position = moved_draft
            ? MapAnnotationPosition::resolve(attached_network, *moved_draft) : std::nullopt;
        if (!expect(moved_draft && moved_draft->anchor
                    && moved_draft->anchor->link_fraction == moved_fraction
                    && original_position && moved_position
                    && MapAnnotationPosition::segmentLength(*original_position, *moved_position) < 0.001,
                    check, "pending attachment movement changed the note or rounded the fraction"))
            return 72;
        auto *height_control = annotation_inspector->findChild<QDoubleSpinBox *>(
            QStringLiteral("mapAnnotationHeight"));
        if (!expect(height_control && attached_dock.setPendingMapAnnotationHeight(draft_id, 15.25)
                    && height_control->value() == 15.25,
                    check, "map could not set pending flag height"))
            return 76;
        const QString multiline_text = QStringLiteral("Pipe annotation\n\nDN 150\nInstalled 2026");
        edit->setPlainText(multiline_text);
        annotation_inspector->flushPendingEdit();
        if (!expect(attached_data.mapAnnotations().size() == 1
                    && attached_data.mapAnnotations().first().anchor
                    && attached_data.mapAnnotations().first().anchor->link_fraction == moved_fraction
                    && attached_data.mapAnnotations().first().text == multiline_text
                    && attached_data.mapAnnotations().first().style.height_above_ground_m == 15.25,
                    check, "creating attached pipe annotation did not preserve fraction or line breaks"))
            return 63;
        const QUuid note_id = attached_data.mapAnnotations().first().uuid;
        const auto pipe_entity = attached_data.pipe(pipe);
        if (!pipe_entity)
            return 64;
        attached_dock.showEntityPipe(*pipe_entity);
        auto *entity_visibility = attached_dock.widget()->findChild<QCheckBox *>(
            QStringLiteral("entityAnnotationShowOnMap"));
        auto *open_note = attached_dock.widget()->findChild<QPushButton *>(
            QStringLiteral("entityAnnotationEdit"));
        if (!expect(entity_visibility && open_note && entity_visibility->isChecked(),
                    check, "pipe Inspector lacks attached annotation controls"))
            return 65;
        entity_visibility->setChecked(false);
        if (!expect(attached_data.mapAnnotation(note_id)
                    && !attached_data.mapAnnotation(note_id)->style.show_on_map,
                    check, "entity visibility checkbox did not change canonical annotation"))
            return 66;
        open_note->click();
        annotation_inspector = qobject_cast<EntityInspectorAnnotation *>(attached_dock.widget());
        auto *master = annotation_inspector ? annotation_inspector->findChild<QCheckBox *>(
            QStringLiteral("mapAnnotationShowOnMap")) : nullptr;
        if (!expect(master && !master->isChecked(), check,
                    "hidden attached annotation cannot be opened from owning entity"))
            return 67;
        auto *reopened_text = annotation_inspector->findChild<QPlainTextEdit *>();
        if (!expect(reopened_text && reopened_text->toPlainText() == multiline_text,
                    check, "reopening the attached annotation lost line breaks"))
            return 75;
        auto *saved_latitude = annotation_inspector->findChild<QDoubleSpinBox *>(
            QStringLiteral("mapAnnotationLatitude"));
        auto *saved_longitude = annotation_inspector->findChild<QDoubleSpinBox *>(
            QStringLiteral("mapAnnotationLongitude"));
        if (!expect(saved_latitude && saved_longitude && saved_latitude->isHidden()
                    && saved_longitude->isHidden(), check,
                    "persisted attached annotation exposes numeric coordinates"))
            return 73;
        auto *saved_height = annotation_inspector->findChild<QDoubleSpinBox *>(
            QStringLiteral("mapAnnotationHeight"));
        if (!expect(saved_height && saved_height->value() == 15.25,
                    check, "reopened flag lost its height"))
            return 77;
        saved_height->setValue(22.5);
        master->setChecked(true);
        annotation_inspector->flushPendingEdit();
        const auto persisted = attached_data.mapAnnotation(note_id);
        if (!expect(persisted && persisted->anchor
                    && persisted->anchor->link_fraction == moved_fraction
                    && persisted->style.height_above_ground_m == 22.5,
                    check, "style edit rounded or reset the map-placed attachment"))
            return 74;
        const QString longer_text = multiline_text + QStringLiteral("\nFurther detail").repeated(65);
        reopened_text->setPlainText(longer_text);
        annotation_inspector->flushPendingEdit();
        const auto long_note = attached_data.mapAnnotation(note_id);
        if (!expect(long_note && long_note->text == longer_text,
                    check, "valid multiline text was truncated by an Inspector block limit"))
            return 76;
        attached_dock.clearEntity();
        app.processEvents();
    }
    // Typing with pauses publishes each pause to the live annotation (the map
    // follows), but the whole editing session is ONE History item.
    {
        HydraulicData typing_data;
        typing_data.replaceNetworkHydraulicDistribution(network, {}, {first});
        QList<QByteArray> typing_events;
        QObject::connect(&typing_data, &HydraulicData::signalLogicalEditRecorded, &typing_data,
            [&typing_events](const QByteArray &encoded) { typing_events.append(encoded); });
        typing_data.setLogicalEditCaptureEnabled(true);
        EntityInspectorDock typing_dock(&typing_data);
        typing_dock.showMapAnnotation(first.uuid);
        EntityInspectorAnnotation *typing_inspector =
            qobject_cast<EntityInspectorAnnotation *>(typing_dock.widget());
        QPlainTextEdit *typing_text = typing_inspector
            ? typing_inspector->findChild<QPlainTextEdit *>() : nullptr;
        if (!expect(typing_text != nullptr, check, "typing fixture inspector did not open"))
            return 43;
        const std::function<void()> pause = [&app]
        {
            QElapsedTimer waited;
            waited.start();
            while (waited.elapsed() < 500)
                app.processEvents(QEventLoop::AllEvents, 50);
        };
        for (const QString &value : {QStringLiteral("F"), QStringLiteral("Fi"),
                                     QStringLiteral("First, typed")})
        {
            typing_text->setPlainText(value);
            pause();
        }
        const std::optional<MapAnnotation> live = typing_data.mapAnnotation(first.uuid);
        if (!expect(typing_events.isEmpty() && live &&
                    live->text == QStringLiteral("First, typed") &&
                    typing_text->toPlainText() == QStringLiteral("First, typed"), check,
                    "typing with pauses recorded History items before the edit ended"))
            return 44;
        typing_inspector->flushPendingEdit();
        QString decode_error;
        const std::optional<aowis::model::ModelEditTransaction> one = typing_events.size() == 1
            ? aowis::model::ModelEditTransactionCodec::decode(typing_events.first(), &decode_error)
            : std::nullopt;
        if (!expect(one && one->edits.size() == 1 &&
                    one->edits.first().before ==
                        aowis::model::ModelCodec<MapAnnotation>::encode(first) &&
                    one->edits.first().after ==
                        aowis::model::ModelCodec<MapAnnotation>::encode(*live), check,
                    "an editing session with pauses was not ONE update from start to end"))
            return 45;
        typing_text->setPlainText(QStringLiteral("Second session"));
        pause();
        typing_dock.clearEntity();
        app.processEvents();
        if (!expect(typing_events.size() == 2, check,
                    "a second editing session was not its own History item"))
            return 46;
    }
    qInfo() << "PASS: annotation inspector flushes safely across selection,"
               " session close, and network replacement; style toggles persist;"
               " one History item per editing session";
    return 0;
}

namespace
{
QPushButton *libraryAction(QComboBox *selector, const QString &caption)
{
    if (!selector) return nullptr;
    for (QPushButton *button : selector->parentWidget()->findChildren<QPushButton *>())
        if (button->text() == caption) return button;
    return nullptr;
}

bool createInspectorLibraryEntry(QPushButton *button, const QString &name, const QString &values)
{
    if (!button || !button->isEnabled()) return false;
    bool filled = false;
    QTimer::singleShot(0, button, [&filled, name, values]()
    {
        QDialog *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
        if (!dialog) return;
        QLineEdit *id = dialog->findChild<QLineEdit *>(QStringLiteral("hydraulicLibraryId"));
        QTableWidget *table = HydraulicLibraryTableTest::table(dialog);
        QDialogButtonBox *buttons = dialog->findChild<QDialogButtonBox *>();
        if (!id || !table || !buttons || !buttons->button(QDialogButtonBox::Save))
        {
            dialog->reject();
            return;
        }
        id->setText(name);
        if (!HydraulicLibraryTableTest::fill(table, values)) { dialog->reject(); return; }
        filled = true;
        buttons->button(QDialogButtonBox::Save)->click();
    });
    button->click();
    return filled;
}

bool runContextualLibraryAcceptance(QApplication &app)
{
    const QString check = QStringLiteral("contextual pipe and tank libraries");
    HydraulicData data;
    NetworkHydraulicDistribution network;
    network.uuid = createUuidV7();
    network.id = QStringLiteral("Inspector library fixture");
    data.replaceNetworkHydraulicDistribution(network, {});
    CoordinateWGS84 first;
    first.latitude_deg = 50.0;
    first.longitude_deg = 8.0;
    CoordinateWGS84 second = first;
    second.longitude_deg = 8.1;
    const QUuid junction = data.addJunction(first);
    const QUuid tank = data.addTank(second);
    const QUuid pipe = data.addPipe(junction, tank, {});
    if (!expect(!junction.isNull() && !tank.isNull() && !pipe.isNull(), check, "invalid fixture")) return false;
    data.setSimulationHeadlossFormula(HydraulicHeadlossFormula::HazenWilliams);
    data.setLinkDateInstalled(pipe, QDate(2020, 1, 1));
    data.setPipeRoughnessMode(pipe, HydraulicPipeRoughnessMode::Explicit);
    data.setTankGeometryInputType(tank, HydraulicNodeTankGeometryInputType::Cylindrical);
    data.setTankWaterLevelMinimumM(tank, 0.0);
    data.setTankWaterLevelMaximumM(tank, 5.0);
    EntityInspectorPipe pipe_inspector(&data, data.pipe(pipe).value());
    EntityInspectorTank tank_inspector(&data, tank);
    for (QWidget *inspector : {static_cast<QWidget *>(&pipe_inspector), static_cast<QWidget *>(&tank_inspector)})
    {
        QWidget *group = inspector->findChild<QWidget *>(QStringLiteral("associatedControlsGroup"));
        if (!expect(group && group->findChild<QListWidget *>(QStringLiteral("simpleControlEntries")) &&
                    group->findChild<QListWidget *>(QStringLiteral("ruleControlEntries")), check,
                    "pipe or tank associated controls absent")) return false;
    }
    pipe_inspector.show();
    tank_inspector.show();
    pipe_inspector.setCurrentTabIndex(1);
    tank_inspector.setCurrentTabIndex(1);
    app.processEvents();
    QComboBox *material = pipe_inspector.findChild<QComboBox *>(QStringLiteral("entityInspectorPipeMaterial"));
    QComboBox *curve = tank_inspector.findChild<QComboBox *>(QStringLiteral("entityInspectorTankVolumeCurve"));
    QComboBox *geometry = tank_inspector.findChild<QComboBox *>(QStringLiteral("entityInspectorTankGeometryType"));
    QPushButton *add_material = libraryAction(material, QStringLiteral("+ Add"));
    QPushButton *add_curve = libraryAction(curve, QStringLiteral("+ Add"));
    QPushButton *open_curve = libraryAction(curve, QStringLiteral("Libraries"));
    QDoubleSpinBox *roughness = pipe_inspector.findChild<QDoubleSpinBox *>(QStringLiteral("entityInspectorPipeRoughnessHw"));
    QDoubleSpinBox *maximum = tank_inspector.findChild<QDoubleSpinBox *>(QStringLiteral("entityInspectorTankMaximumVolume"));
    if (!expect(material && curve && geometry && add_material && add_curve && open_curve && roughness && maximum,
                check, "real inspectors lack shared library fields")) return false;
    if (!expect(!material->isEnabled() && !add_material->isEnabled() && !add_curve->isEnabled() &&
                curve->parentWidget()->isHidden(), check, "read-only fields or cylindrical mode are incorrect")) return false;
    data.setLogicalEditCaptureEnabled(true);
    QList<QByteArray> events;
    QObject::connect(&data, &HydraulicData::signalLogicalEditRecorded, &data,
                     [&events](const QByteArray &event) { events.append(event); });
    if (!expect(createInspectorLibraryEntry(add_material, QStringLiteral("Inspector material"), QStringLiteral("0, 110, 0.15, -")) &&
                events.size() == 1 && data.networkHydraulicDistribution().pipe_materials.size() == 1 &&
                material->currentData().toUuid() == data.pipe(pipe)->material_uuid &&
                data.pipe(pipe)->roughness_mode == HydraulicPipeRoughnessMode::Explicit,
                check, "pipe create-and-assign must be one edit and preserve explicit mode")) return false;
    const QUuid material_uuid = data.pipe(pipe)->material_uuid;
    if (!expect(!material_uuid.isNull() && data.setPipeRoughnessMode(pipe, HydraulicPipeRoughnessMode::MaterialLibrary),
                check, "cannot select material roughness mode")) return false;
    const double original_roughness = roughness->value();
    HydraulicPipeMaterial changed_material = data.networkHydraulicDistribution().pipe_materials.first();
    changed_material.id = QStringLiteral("Renamed material");
    changed_material.roughness_by_age[0].roughness_hazen_williams = 130.0;
    if (!expect(data.updatePipeMaterial(changed_material), check, "shared material edit failed")) return false;
    app.processEvents();
    if (!expect(material->currentText() == changed_material.id && roughness->value() > original_roughness,
                check, "pipe derived roughness did not follow shared material edit")) return false;
    const int curve_mode = geometry->findData(static_cast<int>(HydraulicNodeTankGeometryInputType::VolumeCurve));
    if (!expect(curve_mode >= 0, check, "volume curve mode missing")) return false;
    geometry->setCurrentIndex(curve_mode);
    const int before_curve = events.size();
    if (!expect(!curve->parentWidget()->isHidden() &&
                createInspectorLibraryEntry(add_curve, QStringLiteral("Inspector curve"), QStringLiteral("0, 0\n5, 100")) &&
                events.size() == before_curve + 1 && data.networkHydraulicDistribution().curves_tank_volume.size() == 1 &&
                curve->currentData().toUuid() == data.tank(tank)->volume_curve_uuid &&
                data.tank(tank)->geometry_input_type == HydraulicNodeTankGeometryInputType::VolumeCurve,
                check, "tank create-and-assign must be one edit and preserve curve mode")) return false;
    const QUuid curve_uuid = data.tank(tank)->volume_curve_uuid;
    const double original_maximum = maximum->value();
    HydraulicCurveTankVolume changed_curve = data.networkHydraulicDistribution().curves_tank_volume.first();
    changed_curve.id = QStringLiteral("Renamed curve");
    changed_curve.points[1].volume_m3 = 200.0;
    if (!expect(!curve_uuid.isNull() && data.updateCurveTankVolume(changed_curve), check, "shared curve edit failed")) return false;
    app.processEvents();
    if (!expect(curve->currentText() == changed_curve.id && maximum->value() > original_maximum,
                check, "tank derived volume did not follow shared curve edit")) return false;
    int requested_collection = -1;
    QUuid requested_uuid;
    QObject::connect(&data, &HydraulicData::signalLibraryEntryRequested, &data,
                     [&requested_collection, &requested_uuid](int collection, const QUuid &uuid)
                     { requested_collection = collection; requested_uuid = uuid; });
    const int before_navigation = events.size();
    open_curve->click();
    if (!expect(requested_collection == 2 && requested_uuid == curve_uuid && events.size() == before_navigation,
                check, "library navigation changed model or lost UUID")) return false;
    material->setCurrentIndex(0);
    if (!expect(events.size() == before_navigation, check, "programmatic selection wrote model")) return false;
    material->activated(0);
    if (!expect(events.size() == before_navigation + 1 && data.pipe(pipe)->material_uuid.isNull() &&
                data.pipe(pipe)->roughness_mode == HydraulicPipeRoughnessMode::Explicit,
                check, "clearing material did not restore explicit roughness")) return false;
    data.setLogicalEditCaptureEnabled(false);
    if (!expect(!material->isEnabled() && !curve->isEnabled() && !add_curve->isEnabled() && open_curve->isEnabled(),
                check, "read-only transition did not disable contextual mutations")) return false;
    qInfo() << "PASS: real pipe and tank inspectors use shared library editing and derived refresh";
    return true;
}

bool runPumpValveLibraryAcceptance(QApplication &app)
{
    const QString check = QStringLiteral("contextual pump and valve libraries");
    HydraulicData data;
    NetworkHydraulicDistribution network;
    network.uuid = createUuidV7();
    network.id = QStringLiteral("Pump and valve library fixture");
    data.replaceNetworkHydraulicDistribution(network, {});
    CoordinateWGS84 first;
    first.latitude_deg = 50.0;
    first.longitude_deg = 8.0;
    CoordinateWGS84 second = first;
    second.longitude_deg = 8.1;
    CoordinateWGS84 third = first;
    third.longitude_deg = 8.2;
    const QUuid a = data.addJunction(first);
    const QUuid b = data.addJunction(second);
    const QUuid c = data.addJunction(third);
    const QUuid pump = data.addPump(a, b, first);
    const QUuid valve = data.addValve(b, c, second);
    if (!expect(!pump.isNull() && !valve.isNull() &&
                data.setPumpDefinitionType(pump, HydraulicLinkPumpDefinitionType::Library),
                check, "invalid fixture")) return false;
    EntityInspectorPump pump_inspector(&data, data.pump(pump).value());
    EntityInspectorValve valve_inspector(&data, data.valve(valve).value());
    for (QWidget *inspector : {static_cast<QWidget *>(&pump_inspector), static_cast<QWidget *>(&valve_inspector)})
    {
        QWidget *group = inspector->findChild<QWidget *>(QStringLiteral("associatedControlsGroup"));
        if (!expect(group && group->findChild<QListWidget *>(QStringLiteral("simpleControlEntries")) &&
                    group->findChild<QListWidget *>(QStringLiteral("ruleControlEntries")), check,
                    "pump or valve associated controls absent")) return false;
    }
    pump_inspector.show();
    valve_inspector.show();
    pump_inspector.setCurrentTabIndex(1);
    valve_inspector.setCurrentTabIndex(1);
    app.processEvents();
    QComboBox *head = pump_inspector.findChild<QComboBox *>(QStringLiteral("entityInspectorPumpHeadCurve"));
    QComboBox *speed = pump_inspector.findChild<QComboBox *>(QStringLiteral("entityInspectorPumpSpeedPattern"));
    QComboBox *efficiency = pump_inspector.findChild<QComboBox *>(QStringLiteral("entityInspectorPumpEfficiencyCurve"));
    QComboBox *price = pump_inspector.findChild<QComboBox *>(QStringLiteral("entityInspectorPumpPricePattern"));
    QComboBox *headloss = valve_inspector.findChild<QComboBox *>(QStringLiteral("entityInspectorValveHeadlossCurve"));
    QComboBox *characteristic = valve_inspector.findChild<QComboBox *>(QStringLiteral("entityInspectorValveCharacteristicCurve"));
    const std::array<QComboBox *, 6> selectors = {head, speed, efficiency, price, headloss, characteristic};
    for (QComboBox *selector : selectors)
        if (!expect(selector && !selector->isEnabled() && libraryAction(selector, QStringLiteral("+ Add")) &&
                    !libraryAction(selector, QStringLiteral("+ Add"))->isEnabled(),
                    check, "contextual reference missing or writable in read-only session")) return false;
    data.setLogicalEditCaptureEnabled(true);
    QList<QByteArray> events;
    QObject::connect(&data, &HydraulicData::signalLogicalEditRecorded, &data,
                     [&events](const QByteArray &event) { events.append(event); });
    InfrastructureEntity changed_type = InfrastructureEntity::Pipe;
    QUuid changed_uuid;
    QObject::connect(&data, &HydraulicData::signalLinkChanged, &data,
                     [&changed_type, &changed_uuid](InfrastructureEntity type, const QUuid &uuid)
                     { changed_type = type; changed_uuid = uuid; });
    const std::array<QString, 6> names = {QStringLiteral("Pump head"), QStringLiteral("Pump speed"),
        QStringLiteral("Pump efficiency"), QStringLiteral("Pump price"), QStringLiteral("Valve loss"),
        QStringLiteral("Valve characteristic")};
    const std::array<QString, 6> values = {QStringLiteral("5, 40\n10, 30"), QStringLiteral("1.0\n0.8"),
        QStringLiteral("5, 75"), QStringLiteral("1.2"), QStringLiteral("5, 0.4"), QStringLiteral("50, 70")};
    const std::array<int, 6> collections = {3, 1, 4, 1, 5, 6};
    int requested_collection = -1;
    QUuid requested_uuid;
    QObject::connect(&data, &HydraulicData::signalLibraryEntryRequested, &data,
                     [&requested_collection, &requested_uuid](int collection, const QUuid &uuid)
                     { requested_collection = collection; requested_uuid = uuid; });
    for (int index = 0; index < static_cast<int>(selectors.size()); ++index)
    {
        if (index == 4 && !data.setValveType(valve, HydraulicLinkValveType::GPV)) return false;
        if (index == 5 && !data.setValveType(valve, HydraulicLinkValveType::PCV)) return false;
        app.processEvents();
        QComboBox *selector = selectors[index];
        const int before = events.size();
        if (!expect(createInspectorLibraryEntry(libraryAction(selector, QStringLiteral("+ Add")), names[index], values[index]) &&
                    events.size() == before + 1, check, "contextual create must emit one transaction")) return false;
        QString error;
        const std::optional<aowis::model::ModelEditTransaction> transaction =
            aowis::model::ModelEditTransactionCodec::decode(events.last(), &error);
        if (!expect(transaction && transaction->edits.size() == 2 && error.isEmpty(),
                    check, "library creation and assignment were not captured together")) return false;
        const HydraulicLinkPump live_pump = data.pump(pump).value();
        const HydraulicLinkValve live_valve = data.valve(valve).value();
        const std::array<QUuid, 6> references = {live_pump.head_curve_uuid, live_pump.speed_pattern_uuid,
            live_pump.efficiency_curve_uuid, live_pump.price_pattern_uuid, live_valve.head_loss_curve_uuid,
            live_valve.characteristic_curve_uuid};
        const QUuid uuid = references[index];
        if (!expect(!uuid.isNull() && selector->currentData().toUuid() == uuid &&
                    changed_type == (index < 4 ? InfrastructureEntity::Pump : InfrastructureEntity::Valve) &&
                    changed_uuid == (index < 4 ? pump : valve), check, "reference or asset notification is wrong")) return false;
        libraryAction(selector, QStringLiteral("Libraries"))->click();
        if (!expect(requested_collection == collections[index] && requested_uuid == uuid && events.size() == before + 1,
                    check, "library navigation did not preserve collection and UUID")) return false;
    }
    if (!expect(data.pump(pump)->definition_type == HydraulicLinkPumpDefinitionType::Library &&
                data.pump(pump)->efficiency_input_type == HydraulicLinkPumpEfficiencyInputType::Curve &&
                data.pump(pump)->energy_price_input_type == HydraulicLinkPumpEnergyPriceInputType::Pattern,
                check, "create-and-assign lost the active pump mode")) return false;
    const QUuid efficiency_uuid = data.pump(pump)->efficiency_curve_uuid;
    const int before_mode = events.size();
    const int global = efficiency->findText(QStringLiteral("Global"));
    if (!expect(global >= 0, check, "Global mode missing")) return false;
    efficiency->setCurrentIndex(global);
    if (!expect(events.size() == before_mode, check, "programmatic selection wrote model")) return false;
    efficiency->activated(global);
    if (!expect(data.pump(pump)->efficiency_input_type == HydraulicLinkPumpEfficiencyInputType::Global &&
                data.pump(pump)->efficiency_curve_uuid.isNull() && events.size() == before_mode + 1,
                check, "Global mode did not clear the active curve")) return false;
    const int curve_index = efficiency->findData(efficiency_uuid);
    if (!expect(curve_index >= 0, check, "existing curve missing")) return false;
    efficiency->activated(curve_index);
    if (!expect(data.pump(pump)->efficiency_input_type == HydraulicLinkPumpEfficiencyInputType::Curve &&
                data.pump(pump)->efficiency_curve_uuid == efficiency_uuid && events.size() == before_mode + 2,
                check, "switching back did not restore curve input")) return false;
    HydraulicCurvePumpEfficiency renamed = data.networkHydraulicDistribution().curves_pump_efficiency.first();
    renamed.id = QStringLiteral("Renamed efficiency");
    if (!expect(data.updateCurvePumpEfficiency(renamed), check, "shared edit failed")) return false;
    app.processEvents();
    if (!expect(efficiency->currentText() == renamed.id, check, "shared rename not reflected in inspector")) return false;
    const int before_wrong_type = events.size();
    if (!expect(data.addCurveValveHeadlossAndAssign(data.networkHydraulicDistribution().curves_valve_headloss.first(), valve).isNull() &&
                events.size() == before_wrong_type && !headloss->isEnabled() && characteristic->isEnabled(),
                check, "inactive GPV field can mutate PCV")) return false;
    data.setLogicalEditCaptureEnabled(false);
    for (QComboBox *selector : selectors)
        if (!expect(!selector->isEnabled() && !libraryAction(selector, QStringLiteral("+ Add"))->isEnabled(),
                    check, "read-only transition failed")) return false;
    qInfo() << "PASS: real pump and valve inspectors use all six shared library references";
    return true;
}
bool runPatternInspectorAcceptance(QApplication &app)
{
    const QString check = QStringLiteral("contextual node and demand patterns");
    // Keep signal capture storage alive until all inspectors and the model are destroyed.
    QList<QByteArray> events;
    HydraulicData data;
    NetworkHydraulicDistribution network;
    network.uuid = createUuidV7();
    network.id = QStringLiteral("Pattern inspector fixture");
    data.replaceNetworkHydraulicDistribution(network, {});
    CoordinateWGS84 coordinate;
    coordinate.latitude_deg = 50.0;
    coordinate.longitude_deg = 8.0;
    const QUuid reservoir = data.addReservoir(coordinate);
    const QUuid junction = data.addJunction(coordinate);
    const QUuid tank = data.addTank(coordinate);
    const QUuid point = data.addDemandPoint(coordinate);
    HydraulicDemand first;
    first.category_name = QStringLiteral("First");
    HydraulicDemand second;
    second.category_name = QStringLiteral("Second");
    if (!expect(data.addJunctionDemand(junction, first) && data.addJunctionDemand(junction, second) &&
                data.addDemandPointDemand(point, first) && data.addDemandPointDemand(point, second) &&
                data.setNodeQualitySourceType(junction, HydraulicNodeQualitySourceType::Concentration) &&
                data.setNodeQualitySourceType(reservoir, HydraulicNodeQualitySourceType::Concentration) &&
                data.setNodeQualitySourceType(tank, HydraulicNodeQualitySourceType::Concentration), check, "invalid fixture")) return false;
    EntityInspectorReservoir reservoir_inspector(&data, reservoir);
    std::unique_ptr<EntityInspectorJunction> junction_inspector =
        std::make_unique<EntityInspectorJunction>(&data, junction);
    EntityInspectorTank tank_inspector(&data, tank);
    std::unique_ptr<EntityInspectorDemandPoint> point_inspector =
        std::make_unique<EntityInspectorDemandPoint>(&data, point);
    for (QWidget *inspector : {static_cast<QWidget *>(&reservoir_inspector), static_cast<QWidget *>(junction_inspector.get())})
    {
        QWidget *group = inspector->findChild<QWidget *>(QStringLiteral("associatedControlsGroup"));
        if (!expect(group && group->findChild<QListWidget *>(QStringLiteral("simpleControlEntries")) &&
                    group->findChild<QListWidget *>(QStringLiteral("ruleControlEntries")), check,
                    "reservoir or junction associated controls absent")) return false;
    }
    if (!expect(!point_inspector->findChild<QWidget *>(QStringLiteral("associatedControlsGroup")), check,
                "demand point cannot be a control reference")) return false;
    reservoir_inspector.show();
    junction_inspector->show();
    tank_inspector.show();
    point_inspector->show();
    app.processEvents();
    QComboBox *head = reservoir_inspector.findChild<QComboBox *>(QStringLiteral("entityInspectorReservoirHeadPattern"));
    QComboBox *reservoir_quality = reservoir_inspector.findChild<QComboBox *>(QStringLiteral("entityInspectorQualitySourcePattern"));
    QComboBox *junction_quality = junction_inspector->findChild<QComboBox *>(QStringLiteral("entityInspectorQualitySourcePattern"));
    QComboBox *tank_quality = tank_inspector.findChild<QComboBox *>(QStringLiteral("entityInspectorQualitySourcePattern"));
    const std::array<QComboBox *, 4> selectors = {head, reservoir_quality, junction_quality, tank_quality};
    for (QComboBox *selector : selectors)
        if (!expect(selector && !selector->isEnabled(), check, "missing or writable read-only selector")) return false;
    data.setLogicalEditCaptureEnabled(true);
    QObject::connect(&data, &HydraulicData::signalLogicalEditRecorded, &data,
                     [&events](const QByteArray &event) { events.append(event); });
    if (!expect(createInspectorLibraryEntry(libraryAction(head, QStringLiteral("+ Add")), QStringLiteral("Head pattern"), QStringLiteral("1.0\n0.8")) &&
                events.size() == 1, check, "reservoir creation failed")) return false;
    const QUuid uuid = data.reservoir(reservoir)->head_pattern_uuid;
    if (!expect(!uuid.isNull() && head->currentData().toUuid() == uuid, check, "reservoir assignment failed")) return false;
    const int constant = head->findText(QStringLiteral("Constant"));
    if (!expect(constant >= 0, check, "constant mode missing")) return false;
    head->activated(constant);
    if (!expect(events.size() == 2 && data.reservoir(reservoir)->head_pattern_uuid.isNull() &&
                data.reservoir(reservoir)->head_pattern_mode == HydraulicTimePatternMode::Constant,
                check, "constant mode not atomic")) return false;
    app.processEvents();
    for (QComboBox *selector : {reservoir_quality, junction_quality, tank_quality})
    {
        const int index = selector->findData(uuid);
        if (!expect(index >= 0 && selector->isEnabled(), check, "shared pattern unavailable")) return false;
        selector->activated(index);
    }
    if (!expect(events.size() == 5 && data.reservoir(reservoir)->quality_source.pattern_uuid == uuid &&
                data.junction(junction)->quality_source.pattern_uuid == uuid && data.tank(tank)->quality_source.pattern_uuid == uuid,
                check, "quality references failed")) return false;
    data.setNodeQualitySourceType(tank, HydraulicNodeQualitySourceType::None);
    if (!expect(!tank_quality->isEnabled() && tank_quality->currentData().toUuid() == uuid,
                check, "inactive quality input did not preserve its value")) return false;

    const std::array<EntityInspectorWidget *, 2> inspectors = {junction_inspector.get(), point_inspector.get()};
    std::array<QPointer<QDialog>, 2> open_dialogs;
    std::array<QPointer<QTableWidget>, 2> open_tables;
    int inspector_index = 0;
    for (EntityInspectorWidget *inspector : inspectors)
    {
        QPushButton *open = nullptr;
        for (QPushButton *button : inspector->findChildren<QPushButton *>())
            if (button->text() == QStringLiteral("Open Editor")) { open = button; break; }
        if (!expect(open != nullptr, check, "demand editor missing")) return false;
        open->click();
        app.processEvents();
        QTableWidget *table = nullptr;
        for (QTableWidget *candidate : inspector->findChildren<QTableWidget *>())
            if (candidate->columnCount() == 6 && candidate->rowCount() == 2 && candidate->cellWidget(1, 2))
            { table = candidate; break; }
        if (!expect(table != nullptr, check, "demand table missing")) return false;
        QWidget *field = table->cellWidget(1, 2);
        QComboBox *selector = field->findChild<QComboBox *>(QStringLiteral("entityInspectorDemandPattern"));
        QToolButton *actions = field->findChild<QToolButton *>(QStringLiteral("hydraulicLibraryReferenceActions"));
        if (!expect(selector && actions && actions->menu() && actions->menu()->actions().size() == 3,
                    check, "compact demand actions missing")) return false;
        const int index = selector->findData(uuid);
        const int before = events.size();
        if (!expect(index >= 0, check, "demand pattern unavailable")) return false;
        selector->activated(index);
        const std::optional<QList<HydraulicDemand>> demands = inspector == junction_inspector.get()
            ? std::optional<QList<HydraulicDemand>>(data.junction(junction)->demands)
            : std::optional<QList<HydraulicDemand>>(data.demandPoint(point)->demands);
        if (!expect(events.size() == before + 1 && demands->at(1).pattern_uuid == uuid &&
                    demands->at(0).pattern_uuid.isNull(), check, "wrong demand row or multiple edits")) return false;
        // Delete the earlier row and restore the row count with a replacement
        // while the nested editor is open. The old index is still in range
        // but now addresses another category. Reject the stale assignment.
        if (inspector == junction_inspector.get())
        {
            QAction *create = actions->menu()->actions().at(1);
            const int pattern_count = data.networkHydraulicDistribution().patterns_time.size();
            const int before_delete = events.size();
            bool attempted = false;
            QTimer::singleShot(0, &data, [&data, junction, &attempted]() {
                QDialog *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
                if (!dialog) return;
                QLineEdit *id = dialog->findChild<QLineEdit *>(QStringLiteral("hydraulicLibraryId"));
                QTableWidget *table = HydraulicLibraryTableTest::table(dialog);
                QDialogButtonBox *buttons = dialog->findChild<QDialogButtonBox *>();
                if (!id || !table || !buttons || !buttons->button(QDialogButtonBox::Save))
                { dialog->reject(); return; }
                id->setText(QStringLiteral("Stale pattern"));
                if (!HydraulicLibraryTableTest::fill(table, QStringLiteral("1.0"))) { dialog->reject(); return; }
                HydraulicDemand replacement;
                replacement.category_name = QStringLiteral("Replacement");
                attempted = data.removeJunctionDemand(junction, 0) && data.addJunctionDemand(junction, replacement);
                QTimer::singleShot(0, dialog, []() {
                    QMessageBox *warning = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
                    if (warning) warning->accept();
                });
                buttons->button(QDialogButtonBox::Save)->click();
                dialog->reject();
            });
            create->trigger();
            if (!expect(attempted && events.size() == before_delete + 2 &&
                        data.networkHydraulicDistribution().patterns_time.size() == pattern_count &&
                        data.junction(junction)->demands.size() == 2 &&
                        data.junction(junction)->demands.first().pattern_uuid == uuid &&
                        data.junction(junction)->demands.last().pattern_uuid.isNull(),
                        check, "stale demand dialog assigned to a different row or created an orphan")) return false;
        }

        // Closing the non-modal demand editor must release its table and
        // allow a fresh dialog to be opened for the same inspector.
        QPointer<QDialog> closed_dialog = qobject_cast<QDialog *>(table->window());
        QPointer<QTableWidget> closed_table = table;
        if (!expect(closed_dialog && closed_dialog->close(), check, "could not close demand dialog")) return false;
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        app.processEvents();
        if (!expect(!closed_dialog && !closed_table, check, "closed demand dialog or table survived")) return false;
        open->click();
        app.processEvents();
        for (QTableWidget *candidate : inspector->findChildren<QTableWidget *>())
            if (candidate->columnCount() == 6 && candidate->rowCount() == 2 && candidate->cellWidget(1, 2))
            {
                open_tables[inspector_index] = candidate;
                open_dialogs[inspector_index] = qobject_cast<QDialog *>(candidate->window());
                break;
            }
        if (!expect(open_dialogs[inspector_index] && open_tables[inspector_index],
                    check, "demand dialog did not reopen")) return false;
        ++inspector_index;
    }
    data.setLogicalEditCaptureEnabled(false);
    if (!expect(!head->isEnabled() && !reservoir_quality->isEnabled(), check, "read-only transition failed")) return false;
    // Destroy the actual inspectors while the demand dialogs remain open.
    // Their child-destruction callbacks previously accessed dead QPointers.
    data.setLogicalEditCaptureEnabled(true);
    const int before_teardown = events.size();
    point_inspector.reset();
    junction_inspector.reset();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    app.processEvents();
    if (!expect(!open_dialogs[0] && !open_dialogs[1] && !open_tables[0] && !open_tables[1] &&
                events.size() == before_teardown, check, "inspector teardown leaked demand editors or recorded edits")) return false;
    qInfo() << "PASS: reservoir, source and demand pattern inspectors, including demand dialog teardown";
    return true;
}

}

int runEntityInspectorLanguageAcceptance(QApplication &app)
{
    GuiLanguage &language = GuiLanguage::instance();
    if (!language.select(QStringLiteral("en")))
        return 2;

    const QUuid tank_uuid(QStringLiteral("{019a6010-0001-7000-8000-000000000001}"));
    const QUuid curve_uuid(QStringLiteral("{019a6010-0001-7000-8000-000000000002}"));
    NetworkHydraulicDistribution network;
    HydraulicNodeTank tank;
    tank.uuid = tank_uuid;
    tank.id = QStringLiteral("Tank North");
    tank.diameter_m = 17.125;
    tank.volume_curve_uuid = curve_uuid;
    tank.geometry_input_type = HydraulicNodeTankGeometryInputType::Cylindrical;
    network.nodes_tanks.append(tank);
    const QUuid missing_tank_uuid(QStringLiteral("{019a6010-0001-7000-8000-000000000003}"));
    const QUuid missing_curve_uuid(QStringLiteral("{019a6010-0001-7000-8000-000000000004}"));
    HydraulicNodeTank missing_tank = tank;
    missing_tank.uuid = missing_tank_uuid;
    missing_tank.id = QStringLiteral("Tank with unresolved curve");
    missing_tank.volume_curve_uuid = missing_curve_uuid;
    network.nodes_tanks.append(missing_tank);
    HydraulicCurveTankVolume curve;
    curve.uuid = curve_uuid;
    curve.id = QStringLiteral("User curve name");
    network.curves_tank_volume.append(curve);

    HydraulicData model;
    model.replaceNetworkHydraulicDistribution(network, {});
    EntityInspectorTank inspector(&model, tank_uuid);
    EntityInspectorTank missing_inspector(&model, missing_tank_uuid);
    inspector.resize(460, 720);
    inspector.show();
    inspector.setCurrentTabIndex(1);
    app.processEvents();

    QLineEdit *name = inspector.findChild<QLineEdit *>(QStringLiteral("entityInspectorName"));
    QComboBox *geometry = inspector.findChild<QComboBox *>(
        QStringLiteral("entityInspectorTankGeometryType"));
    QComboBox *curves = inspector.findChild<QComboBox *>(
        QStringLiteral("entityInspectorTankVolumeCurve"));
    QComboBox *missing_curves = missing_inspector.findChild<QComboBox *>(
        QStringLiteral("entityInspectorTankVolumeCurve"));
    QDoubleSpinBox *diameter = inspector.findChild<QDoubleSpinBox *>(
        QStringLiteral("entityInspectorTankDiameter"));
    QTabWidget *tabs = inspector.findChild<QTabWidget *>();
    GroupBoxCollapsible *geometry_group = nullptr;
    const QList<GroupBoxCollapsible *> groups = inspector.findChildren<GroupBoxCollapsible *>();
    for (GroupBoxCollapsible *candidate : groups)
    {
        if (candidate->title() == QStringLiteral("Geometry / Levels"))
        {
            geometry_group = candidate;
            break;
        }
    }
    if (!expect(name && geometry && curves && missing_curves && diameter && tabs && geometry_group,
                QStringLiteral("setup"), "could not locate real Tank Inspector controls"))
        return 3;
    if (!expect(geometry->count() == 4 && curves->count() == 2 && missing_curves->count() == 3,
                QStringLiteral("setup"), "unexpected tank geometry or curve controls"))
        return 4;

    // Seed an in-progress text edit without emitting textEdited (which would
    // intentionally be a hydraulic model edit). A language switch must not
    // commit, discard, or move the selection in this retained editor.
    const QString draft = QStringLiteral("Tank north — work in progress");
    name->setText(draft);
    name->setFocus();
    app.processEvents();
    name->setSelection(5, 7);
    const int draft_selection_start = name->selectionStart();
    const QString draft_selection = name->selectedText();
    const QString curve_caption = curves->itemText(1);
    const QVariant selected_geometry = geometry->currentData();
    const double displayed_diameter = diameter->value();
    const QVariant selected_curve = curves->itemData(1, Qt::UserRole);
    const QLineEdit *const name_identity = name;
    const QComboBox *const geometry_identity = geometry;
    const QComboBox *const curve_identity = curves;
    const QDoubleSpinBox *const diameter_identity = diameter;
    const QTabWidget *const tabs_identity = tabs;

    int geometry_notifications = 0;
    int curve_notifications = 0;
    int node_mutations = 0;
    int draft_transactions = 0;
    QObject::connect(geometry, &QComboBox::currentIndexChanged,
                     [&geometry_notifications](int) { ++geometry_notifications; });
    QObject::connect(curves, &QComboBox::currentIndexChanged,
                     [&curve_notifications](int) { ++curve_notifications; });
    QObject::connect(&model, &HydraulicData::signalNodeChanged,
                     [&node_mutations](InfrastructureEntity, const QUuid &) { ++node_mutations; });
    QObject::connect(&model, &HydraulicData::signalLogicalEditRecorded,
                     [&draft_transactions](const QByteArray &) { ++draft_transactions; });

    const std::array<const char *, 9> sequence{{
        "en", "fr", "ar", "de", "es", "en", "ar", "fr", "en"
    }};
    for (const char *requested_code : sequence)
    {
        const QString code = QString::fromLatin1(requested_code);
        if (!expect(language.select(code), code, "cannot install real translation catalogue"))
            return 5;
        QCoreApplication::sendPostedEvents(nullptr, QEvent::LanguageChange);
        app.processEvents();

        const QString geometry_text = QCoreApplication::translate("LiveUiText", "Geometry / Levels");
        const QString uniform_area = QCoreApplication::translate("LiveUiText", "Uniform Area");
        const QString select_curve = QCoreApplication::translate("EntityInspectorTank", "[Select Curve]");
        const QString diameter_tip = QCoreApplication::translate(
            "EntityInspectorTank", "Stored cylindrical tank diameter.");
        const QString input_tab = QCoreApplication::translate("LiveUiText", "Hydraulic Input");

        // If a non-English catalogue silently falls back, the test cannot pass
        // by comparing two equally untranslated strings.
        if (!expect(code == QStringLiteral("en") ||
                    (geometry_text != QStringLiteral("Geometry / Levels") &&
                     uniform_area != QStringLiteral("Uniform Area") &&
                     diameter_tip != QStringLiteral("Stored cylindrical tank diameter.")),
                    code, "catalogue entries are missing"))
            return 6;
        if (!expect(geometry_group->title() == geometry_text &&
                    geometry->itemText(1) == uniform_area &&
                    curves->itemText(0) == select_curve &&
                    missing_curves->currentData().toUuid() == missing_curve_uuid &&
                    missing_curves->currentText() == QCoreApplication::translate("EntityInspectorTank", "[Missing Curve] %1")
                        .arg(missing_curve_uuid.toString(QUuid::WithoutBraces)) &&
                    diameter->toolTip() == diameter_tip &&
                    tabs->tabToolTip(1) == input_tab,
                    code, "visible/hidden Tank Inspector captions failed live translation"))
            return 7;
        if (!expect(QApplication::layoutDirection() == (code == QStringLiteral("ar")
                     ? Qt::RightToLeft : Qt::LeftToRight), code, "RTL direction is stale"))
            return 8;
        if (!expect(inspector.findChild<QLineEdit *>(QStringLiteral("entityInspectorName")) == name_identity &&
                    inspector.findChild<QComboBox *>(QStringLiteral("entityInspectorTankGeometryType")) == geometry_identity &&
                    inspector.findChild<QComboBox *>(QStringLiteral("entityInspectorTankVolumeCurve")) == curve_identity &&
                    inspector.findChild<QDoubleSpinBox *>(QStringLiteral("entityInspectorTankDiameter")) == diameter_identity &&
                    inspector.findChild<QTabWidget *>() == tabs_identity,
                    code, "language switching recreated inspector widgets"))
            return 9;
        if (!expect(tabs->currentIndex() == 1 && name->text() == draft &&
                    name->selectionStart() == draft_selection_start &&
                    name->selectedText() == draft_selection &&
                    geometry->currentData() == selected_geometry &&
                    curves->itemData(1, Qt::UserRole) == selected_curve &&
                    curves->itemText(1) == curve_caption &&
                    diameter->value() == displayed_diameter,
                    code, "a draft, selected tab, curve identity or value was modified"))
            return 10;
        if (!expect(geometry_notifications == 0 && curve_notifications == 0 &&
                    node_mutations == 0 && draft_transactions == 0,
                    code, "translation generated hydraulic-edit signals"))
            return 11;
        const std::optional<HydraulicNodeTank> current = model.tank(tank_uuid);
        if (!expect(current.has_value() && current->id == QStringLiteral("Tank North") &&
                    current->geometry_input_type == HydraulicNodeTankGeometryInputType::Cylindrical &&
                    current->volume_curve_uuid == curve_uuid && current->diameter_m == 17.125,
                    code, "underlying MODEL data changed"))
            return 12;
    }
    inspector.hide();
    language.select(QStringLiteral("en"));
    qInfo() << "PASS: real EntityInspectorTank survives 9 live language switches without edits";
    HydraulicLibraryTableTest::useCanonicalFixtureUnits();
    if (!runContextualLibraryAcceptance(app)) return 13;
    if (!runPumpValveLibraryAcceptance(app)) return 14;
    if (!runPatternInspectorAcceptance(app)) return 15;
    return runAnnotationInspectorAcceptance(app);
}
