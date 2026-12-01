#include "hydraulic_library_table_test_helpers.h"
#include "network/hydraulic_data.h"
#include "tabs/tab_hydraulic_libraries_widget.h"
#include "tabs/tab_hydraulic_libraries_controls_widget.h"
#include "widgets/hydraulic_library_reference_widget.h"
#include <aowis/model/uuid.h>
#include <QComboBox>

#include <QAbstractButton>
#include <QApplication>
#include <QTemporaryDir>
#include <QCoreApplication>
#include <QFormLayout>
#include <QLabel>
#include <QDialog>
#include <QDialogButtonBox>
#include <QLineEdit>
#include <QListWidget>
#include <QItemSelectionModel>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <cmath>
#include <QStackedWidget>
#include <QTimer>
#include <QTranslator>

#include <cstdio>

namespace
{
// Deliberately independent of installed .qm files: this test validates that
// existing widgets respond to a translator change, rather than construction.
class LibraryTestTranslator : public QTranslator
{
public:
    // No .qm file is loaded. QTranslator::isEmpty() would otherwise return
    // true, so Qt would install our synthetic translator without emitting
    // LanguageChange. That tests lookups, but not actual live UI refresh.
    bool isEmpty() const override { return false; }

    QString translate(const char *context, const char *source_text,
                      const char *, int) const override
    {
        if (qstrcmp(context, "HydraulicLibrariesWidget") != 0
            && qstrcmp(context, "HydraulicLibrariesControlsWidget") != 0
            && qstrcmp(context, "HydraulicControlsWidget") != 0)
            return QString();
        return QStringLiteral("TEST: ") + QString::fromUtf8(source_text);
    }
};

bool require(bool condition, const char *message)
{
    if (!condition)
        std::fprintf(stderr, "FAIL: %s\n", message);
    return condition;
}

QPushButton *buttonWithText(QWidget *widget, const QString &text)
{
    for (QPushButton *button : widget->findChildren<QPushButton *>())
        if (button->text() == text)
            return button;
    return nullptr;
}

bool editThroughDialog(QWidget *widget, bool creating,
                       const QString &id, const QString &data)
{
    QPushButton *button = buttonWithText(widget, creating ? QStringLiteral("+ Add")
                                                          : QStringLiteral("Edit"));
    if (button == nullptr || !button->isEnabled())
        return false;
    bool filled = false;
    QTimer::singleShot(0, widget, [&filled, id, data]()
    {
        QDialog *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
        if (dialog == nullptr)
            return;
        QLineEdit *id_field = dialog->findChild<QLineEdit *>(QStringLiteral("hydraulicLibraryId"));
        QTableWidget *values = HydraulicLibraryTableTest::table(dialog);
        QDialogButtonBox *buttons = dialog->findChild<QDialogButtonBox *>();
        if (id_field == nullptr || values == nullptr || buttons == nullptr)
        {
            dialog->reject();
            return;
        }
        id_field->setText(id);
        if (!HydraulicLibraryTableTest::fill(values, data)) { dialog->reject(); return; }
        filled = true;
        buttons->button(QDialogButtonBox::Save)->click();
    });
    button->click();
    return filled;
}

bool deleteThroughDialog(HydraulicLibrariesWidget *widget)
{
    QPushButton *button = buttonWithText(widget, QStringLiteral("Delete"));
    if (button == nullptr || !button->isEnabled())
        return false;
    bool confirmed = false;
    QTimer::singleShot(0, widget, [&confirmed]()
    {
        QMessageBox *dialog = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
        if (dialog == nullptr)
            return;
        // Exercise the actual standard button. Calling done(Yes) bypasses
        // QMessageBox's clicked-button handling and can leave its result
        // different from a user-confirmed Yes in offscreen Qt tests.
        QAbstractButton *yes_button = dialog->button(QMessageBox::Yes);
        if (yes_button == nullptr)
        {
            dialog->reject();
            return;
        }
        yes_button->click();
        confirmed = true;
    });
    button->click();
    return confirmed;
}
// Exercise actual unit conversion, localized entry, and precision preservation
// independently of the canonical fixture loop above.
bool checkEngineeringTable(QWidget *parent)
{
    UnitPresentationContext &context = UnitProfileManager::instance().presentation();
    const QJsonObject old_units = context.effectiveUnits();
    const QLocale old_locale = context.locale();
    QJsonObject units = old_units;
    units.insert(QStringLiteral("volumetric_flow_rate"), QStringLiteral("L/s"));
    units.insert(QStringLiteral("head_gain"), QStringLiteral("ft"));
    context.update(units);
    context.setLocale(QLocale(QLocale::German, QLocale::Germany));
    HydraulicData data;
    // The constructor posts an initial signalNetworkLoaded. Complete it before
    // opening the modal editor, which correctly rejects on a network reload.
    QCoreApplication::processEvents();
    data.setLogicalEditCaptureEnabled(true);
    HydraulicCurvePumpHead curve;
    curve.id = QStringLiteral("Precision curve");
    HydraulicCurvePumpHeadPoint first;
    first.flow_m3_per_h = 0.12345678901234567;
    first.head_gain_m = 30.0;
    HydraulicCurvePumpHeadPoint second;
    second.flow_m3_per_h = 7.2;
    second.head_gain_m = 20.0;
    curve.points = {first, second};
    const QUuid uuid = data.addCurvePumpHead(curve);
    int edits = 0;
    QObject::connect(&data, &HydraulicData::signalLogicalEditRecorded, &data,
                     [&edits](const QByteArray &) { ++edits; });
    bool checked = false;
    if (!uuid.isNull())
    {
        QTimer::singleShot(0, &data, [&]() {
            QDialog *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
            if (!dialog) { require(false, "engineering editor did not open"); return; }
            QTableWidget *table = HydraulicLibraryTableTest::table(dialog);
            QDialogButtonBox *buttons = dialog->findChild<QDialogButtonBox *>();
            QPushButton *add = dialog->findChild<QPushButton *>(QStringLiteral("hydraulicLibraryAddRow"));
            QPushButton *remove = dialog->findChild<QPushButton *>(QStringLiteral("hydraulicLibraryRemoveRows"));
            QWidget *preview = dialog->findChild<QWidget *>(QStringLiteral("hydraulicLibraryPreview"));
            if (!table || !buttons || !add || !remove || !preview || table->rowCount() != 2)
            { require(false, "engineering editor widgets or initial rows missing"); dialog->reject(); return; }
            const QString flow_heading = table->horizontalHeaderItem(0)->text();
            const QString head_heading = table->horizontalHeaderItem(1)->text();
            const QString first_text = table->item(0, 0)->text();
            const NumericText::ParseResult flow = NumericText::parse(table->item(1, 0)->text(), context.locale());
            const NumericText::ParseResult head = NumericText::parse(table->item(1, 1)->text(), context.locale());
            if (!flow.value || !head.value || std::abs(*flow.value - 2.0) > 1e-12 ||
                std::abs(*head.value - 20.0 / 0.3048) > 1e-9 || !first_text.contains(QLatin1Char(',')) ||
                !flow_heading.contains(QStringLiteral("L/s")) || !head_heading.contains(QStringLiteral("ft")) ||
                preview->grab().isNull())
            { require(false, "engineering editor displayed values or units incorrect"); dialog->reject(); return; }
            table->setCurrentCell(0, 0);
            table->selectRow(0);
            add->click();
            if (table->rowCount() != 3 || table->currentRow() != 1)
            { require(false, "engineering editor row insertion failed"); dialog->reject(); return; }
            table->selectRow(1);
            remove->click();
            if (table->rowCount() != 2 || table->item(0, 0)->text() != first_text ||
                NumericText::parse(table->item(1, 0)->text(), context.locale()).value != flow.value)
            { require(false, "engineering editor row removal altered existing values"); dialog->reject(); return; }
            // Reject malformed values without mutating the network or closing the draft.
            table->item(1, 0)->setText(QStringLiteral("NaN"));
            bool warned = false;
            QTimer::singleShot(0, dialog, [&warned]() {
                QMessageBox *warning = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
                if (warning) { warned = true; warning->accept(); }
            });
            buttons->button(QDialogButtonBox::Save)->click();
            if (!warned || edits != 0 || !dialog->isVisible())
            { require(false, "engineering editor accepted invalid data or closed"); dialog->reject(); return; }
            // A presentation change while the dialog is open must not reinterpret a draft.
            table->item(1, 0)->setText(QStringLiteral("2,5"));
            QJsonObject changed = units;
            changed.insert(QStringLiteral("volumetric_flow_rate"), QStringLiteral("m3/h"));
            context.update(changed);
            context.setLocale(QLocale::c());
            if (table->horizontalHeaderItem(0)->text() != flow_heading || table->item(1, 0)->text() != QStringLiteral("2,5"))
            { require(false, "engineering editor did not preserve draft presentation"); dialog->reject(); return; }
            checked = true;
            buttons->button(QDialogButtonBox::Save)->click();
        });
    }
    const QUuid result = uuid.isNull() ? QUuid() : HydraulicLibraryEditor::edit(&data, 3, uuid, parent);
    const QList<HydraulicCurvePumpHead> curves = data.networkHydraulicDistribution().curves_pump_head;
    const bool saved = checked && !uuid.isNull() && result == uuid && edits == 1 && curves.size() == 1 &&
        curves.first().points.size() == 2 && curves.first().points.first().flow_m3_per_h == first.flow_m3_per_h &&
        curves.first().points.first().head_gain_m == first.head_gain_m &&
        std::abs(curves.first().points.last().flow_m3_per_h - 9.0) < 1e-12 &&
        curves.first().points.last().head_gain_m == second.head_gain_m;
    if (!saved)
        std::fprintf(stderr, "Engineering save: checked=%d, uuid_match=%d, edits=%d, curves=%lld\n",
                     checked, result == uuid, edits, static_cast<long long>(curves.size()));
    // Reopen in different presentation units, save untouched, and verify exact no-op.
    QUuid untouched;
    if (saved)
    {
        QTimer::singleShot(0, &data, []() {
            QDialog *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
            if (!dialog) return;
            QDialogButtonBox *buttons = dialog->findChild<QDialogButtonBox *>();
            if (buttons) buttons->button(QDialogButtonBox::Save)->click();
            else dialog->reject();
        });
        untouched = HydraulicLibraryEditor::edit(&data, 3, uuid, parent);
    }
    context.update(old_units);
    context.setLocale(old_locale);
    return require(saved && untouched == uuid && edits == 1, "engineering table conversion, validation or precision preservation failed");
}

bool checkStaleLibraryDraft(QWidget *parent)
{
    HydraulicData data;
    QCoreApplication::processEvents();
    data.setLogicalEditCaptureEnabled(true);
    HydraulicPatternTime pattern;
    pattern.id = QStringLiteral("Original pattern");
    pattern.multipliers = {1.0, 2.0};
    const QUuid uuid = data.addPatternTime(pattern);
    if (!require(!uuid.isNull(), "stale draft fixture failed")) return false;
    int edits = 0;
    QObject::connect(&data, &HydraulicData::signalLogicalEditRecorded, &data,
                     [&edits](const QByteArray &) { ++edits; });
    bool changed = false;
    bool warned = false;
    QTimer::singleShot(0, &data, [&]() {
        QDialog *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
        if (!dialog) return;
        QLineEdit *id = dialog->findChild<QLineEdit *>(QStringLiteral("hydraulicLibraryId"));
        QDialogButtonBox *buttons = dialog->findChild<QDialogButtonBox *>();
        if (!id || !buttons) { dialog->reject(); return; }
        id->setText(QStringLiteral("Stale draft"));
        HydraulicPatternTime updated = data.networkHydraulicDistribution().patterns_time.first();
        updated.id = QStringLiteral("Newer pattern");
        updated.multipliers = {3.0, 4.0};
        changed = data.updatePatternTime(updated);
        QTimer::singleShot(0, dialog, [&]() {
            QMessageBox *warning = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
            if (warning) { warned = true; warning->accept(); }
        });
        buttons->button(QDialogButtonBox::Save)->click();
        if (dialog->isVisible()) dialog->reject();
    });
    const QUuid result = HydraulicLibraryEditor::edit(&data, 1, uuid, parent);
    const QList<HydraulicPatternTime> patterns = data.networkHydraulicDistribution().patterns_time;
    return require(changed && warned && result.isNull() && edits == 1 && patterns.size() == 1 &&
                   patterns.first().id == QStringLiteral("Newer pattern") &&
                   patterns.first().multipliers == QList<double>{3.0, 4.0},
                   "stale library draft overwrote a newer edit");
}

}

int main(int argc, char **argv)
{
    QTemporaryDir config_dir;
    if (!config_dir.isValid()) return 1;
    qputenv("XDG_CONFIG_HOME", config_dir.path().toUtf8());
    QApplication app(argc, argv);
    HydraulicLibraryTableTest::useCanonicalFixtureUnits();
    HydraulicData data;
    QStackedWidget host;
    HydraulicLibrariesControlsWidget *workspace = new HydraulicLibrariesControlsWidget(&data, &host);
    QWidget *other_page = new QWidget(&host);
    host.addWidget(workspace);
    host.addWidget(other_page);
    host.show();
    app.processEvents();

    QListWidget *category = workspace->findChild<QListWidget *>(QStringLiteral("hydraulicLibrariesControlsNavigation"));
    QStackedWidget *pages = workspace->findChild<QStackedWidget *>(QStringLiteral("hydraulicLibrariesControlsPages"));
    QWidget *library_page = workspace->findChild<QWidget *>(QStringLiteral("hydraulicLibrariesPage"));
    QWidget *rule_page = workspace->findChild<QWidget *>(QStringLiteral("hydraulicRuleControlsPage"));
    if (!require(category != nullptr && pages != nullptr && library_page != nullptr && rule_page != nullptr,
                 "composite workspace navigation or editor missing")) return 1;
    HydraulicLibrariesWidget &widget = *static_cast<HydraulicLibrariesWidget *>(library_page);
    QListWidget *rows = widget.findChild<QListWidget *>();
    QWidget *selection_preview = widget.findChild<QWidget *>(QStringLiteral("hydraulicLibrarySelectionPreview"));
    if (!require(selection_preview != nullptr, "central library preview missing")) return 1;
    const int first_collection_row = 1;
    const int controls_header_row = first_collection_row + HydraulicLibrariesWidget::CollectionCount;
    const int rules_row = controls_header_row + 1;
    if (!require(rows != nullptr && category->count() == rules_row + 2
                 && pages->count() == 3 && pages->currentWidget() == library_page
                 && category->currentRow() == first_collection_row
                 && !(category->item(0)->flags() & Qt::ItemIsSelectable)
                 && !(category->item(controls_header_row)->flags() & Qt::ItemIsSelectable),
                 "incorrect composite workspace initial state")) return 1;

    const QString initial_values[] = {
        QStringLiteral("0, 110, 0.15, -"), QStringLiteral("1.25"),
        QStringLiteral("1, 20"), QStringLiteral("5, 35"),
        QStringLiteral("5, 80"), QStringLiteral("5, 0.3"),
        QStringLiteral("40, 60"), QStringLiteral("2, 4")
    };
    const QString updated_values[] = {
        QStringLiteral("2, 120, 0.25, -"), QStringLiteral("1.50"),
        QStringLiteral("2, 30"), QStringLiteral("6, 36"),
        QStringLiteral("6, 81"), QStringLiteral("6, 0.4"),
        QStringLiteral("50, 70"), QStringLiteral("3, 5")
    };
    int events = 0;
    QObject::connect(&data, &HydraulicData::signalLogicalEditRecorded,
                     &data, [&events](const QByteArray &encoded)
    {
        if (!encoded.isEmpty())
            ++events;
    });
    data.setLogicalEditCaptureEnabled(true);

    for (int index = 0; index < 8; ++index)
    {
        category->setCurrentRow(first_collection_row + index);
        if (!require(widget.currentCollection() == index && pages->currentWidget() == library_page,
                     "sidebar did not activate requested library")) return 1;
        const QString initial_name = QStringLiteral("ITEM_%1").arg(index);
        const QString changed_name = QStringLiteral("RENAMED_%1").arg(index);
        const int before = events;
        if (!require(editThroughDialog(&widget, true, initial_name, initial_values[index]),
                     "failed to create library item via GUI")) return 1;
        if (!require(rows->count() == 1 && events == before + 1,
                     "create did not update list or emit transaction")) return 1;
        if (!require(!rows->currentItem()->data(Qt::UserRole).toUuid().isNull(),
                     "new library UUID missing")) return 1;

        if (!require(index == 0 ? selection_preview->isHidden() :
                     (!selection_preview->isHidden() && selection_preview->accessibleName() == initial_name &&
                      !selection_preview->grab().isNull()), "selection preview missing for library collection")) return 1;
        if (index != 0)
        {
            data.setLogicalEditCaptureEnabled(false);
            if (!require(!selection_preview->isHidden() && selection_preview->accessibleName() == initial_name &&
                         !buttonWithText(&widget, QStringLiteral("Edit"))->isEnabled() && events == before + 1,
                         "read-only curve preview unavailable or modified the model")) return 1;
            rows->clearSelection();
            if (!require(selection_preview->accessibleName() != initial_name,
                         "deselection retained a stale curve preview")) return 1;
            rows->setCurrentRow(0, QItemSelectionModel::ClearAndSelect);
            data.setLogicalEditCaptureEnabled(true);
        }
        if (!require(editThroughDialog(&widget, false, changed_name, updated_values[index]),
                     "failed to update library item via GUI")) return 1;
        if (!require(rows->count() == 1 && rows->item(0)->text() == changed_name
                     && events == before + 2, "update did not emit transaction")) return 1;
        if (index != 0 && !require(selection_preview->accessibleName() == changed_name,
                                   "preview not refreshed after edit")) return 1;
        const NetworkHydraulicDistribution &network = data.networkHydraulicDistribution();
        bool payload_ok = false;
        switch (index)
        {
        case 0: payload_ok = network.pipe_materials.size() == 1
                    && network.pipe_materials.constFirst().roughness_by_age.size() == 1
                    && network.pipe_materials.constFirst().roughness_by_age.constFirst().age_years == 2
                    && network.pipe_materials.constFirst().roughness_by_age.constFirst().roughness_hazen_williams == 120.0
                    && network.pipe_materials.constFirst().roughness_by_age.constFirst().roughness_darcy_weisbach_mm == 0.25
                    && !network.pipe_materials.constFirst().roughness_by_age.constFirst().roughness_chezy_manning; break;
        case 1: payload_ok = network.patterns_time.size() == 1
                    && network.patterns_time.constFirst().multipliers.constFirst() == 1.5; break;
        case 2: payload_ok = network.curves_tank_volume.size() == 1
                    && network.curves_tank_volume.constFirst().points.constFirst().water_level_m == 2; break;
        case 3: payload_ok = network.curves_pump_head.size() == 1
                    && network.curves_pump_head.constFirst().points.constFirst().flow_m3_per_h == 6; break;
        case 4: payload_ok = network.curves_pump_efficiency.size() == 1
                    && network.curves_pump_efficiency.constFirst().points.constFirst().flow_m3_per_h == 6; break;
        case 5: payload_ok = network.curves_valve_headloss.size() == 1
                    && network.curves_valve_headloss.constFirst().points.constFirst().flow_m3_per_h == 6; break;
        case 6: payload_ok = network.curves_valve_characteristic.size() == 1
                    && network.curves_valve_characteristic.constFirst().points.constFirst().position_percent == 50; break;
        case 7: payload_ok = network.curves_generic.size() == 1
                    && network.curves_generic.constFirst().points.constFirst().x == 3; break;
        default: break;
        }
        if (!require(payload_ok, "dialog did not persist edited numerical payload")) return 1;
        if (!require(editThroughDialog(&widget, false, changed_name, updated_values[index])
                     && events == before + 2,
                     "no-op library edit generated an autosave transaction")) return 1;

        if (!require(deleteThroughDialog(&widget),
                     "failed to confirm library deletion via GUI")) return 1;
        if (index != 0 && !require(selection_preview->accessibleName() != changed_name,
                                   "deleted entry still displayed in preview")) return 1;
        if (rows->count() != 0 || events != before + 3)
        {
            std::fprintf(stderr,
                         "HC-02.6 delete collection=%d: remaining_rows=%d, "
                         "events=%d, expected_events=%d, capture_enabled=%d\n",
                         index, rows->count(), events, before + 3,
                         data.logicalEditCaptureEnabled() ? 1 : 0);
            if (!require(false, "delete did not emit transaction or refresh list")) return 1;
        }
    }
    // Navigation is presentation only, and each collection remembers its UUID
    // independently, even when switching to rules or leaving the main tab.
    category->setCurrentRow(first_collection_row);
    if (!require(editThroughDialog(&widget, true, QStringLiteral("MATERIAL"), initial_values[0])
                 && rows->currentItem() != nullptr,
                 "could not create selection fixture")) return 1;
    const QUuid material = rows->currentItem()->data(Qt::UserRole).toUuid();
    category->setCurrentRow(first_collection_row + 1);
    if (!require(editThroughDialog(&widget, true, QStringLiteral("PATTERN"), initial_values[1])
                 && rows->currentItem() != nullptr,
                 "could not create second selection fixture")) return 1;
    const QUuid pattern = rows->currentItem()->data(Qt::UserRole).toUuid();
    const int before_navigation = events;
    category->setCurrentRow(rules_row + 1);
    if (!require(pages->currentWidget()->objectName() == QStringLiteral("hydraulicSimpleControlsPage"),
                 "simple controls page not reachable")) return 1;
    category->setCurrentRow(rules_row);
    if (!require(pages->currentWidget() == rule_page && rule_page->isVisible(),
                 "rule controls page not reachable")) return 1;
    host.setCurrentWidget(other_page);
    host.setCurrentWidget(workspace);
    if (!require(category->currentRow() == rules_row && pages->currentWidget() == rule_page,
                 "rule page selection was lost on main tab switch")) return 1;
    category->setCurrentRow(first_collection_row);
    if (!require(rows->currentItem() != nullptr
                 && rows->currentItem()->data(Qt::UserRole).toUuid() == material,
                 "material selection was not restored by UUID")) return 1;
    category->setCurrentRow(first_collection_row + 1);
    host.setCurrentWidget(other_page);
    host.setCurrentWidget(workspace);
    if (!require(category->currentRow() == first_collection_row + 1
                 && rows->currentItem() != nullptr
                 && rows->currentItem()->data(Qt::UserRole).toUuid() == pattern
                 && events == before_navigation,
                 "navigation lost selection or generated a model edit")) return 1;

    // Switch the language on an already-constructed, active collection widget.
    // Renaming category captions must not select another collection, reload
    // hydraulic data or emit a logical edit / autosave transaction.
    category->setCurrentRow(first_collection_row + 5);
    const int edits_before_language = events;
    int category_changes = 0;
    QObject::connect(category, &QListWidget::currentRowChanged,
                     &widget, [&category_changes](int) { ++category_changes; });
    LibraryTestTranslator translator;
    if (!require(QCoreApplication::installTranslator(&translator),
                 "could not install synthetic library translator")) return 1;
    app.processEvents();
    if (!require(category->currentRow() == first_collection_row + 5 && widget.currentCollection() == 5 && category_changes == 0,
                 "language change replaced the selected library collection")
        || !require(category->item(first_collection_row + 5)->text() == QStringLiteral("TEST: Valve headloss curves"),
                    "live collection title was not retranslated")
        || !require(category->item(0)->text() == QStringLiteral("TEST: Libraries")
                    && category->item(controls_header_row)->text() == QStringLiteral("TEST: Controls")
                    && category->item(rules_row)->text() == QStringLiteral("TEST: Rule controls"),
                    "composite headings or rule caption not retranslated")
        || !require(events == edits_before_language,
                    "language change generated a hydraulic edit")) return 1;
    QCoreApplication::removeTranslator(&translator);
    app.processEvents();
    if (!require(category->currentRow() == first_collection_row + 5 && widget.currentCollection() == 5 && category_changes == 0
                 && category->item(first_collection_row + 5)->text() == QStringLiteral("Valve headloss curves"),
                 "collection did not revert to English in place")) return 1;

    // The dialog runs a nested event loop. Language changes must update its
    // title, form labels, buttons and hint without touching the user's draft.
    const int before_dialog = events;
    bool checked_modal_switch = false;
    QPushButton *add_button = buttonWithText(&widget, QStringLiteral("+ Add"));
    if (!require(add_button != nullptr, "missing library Add button")) return 1;
    QTimer::singleShot(0, &widget, [&]()
    {
        QDialog *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
        if (dialog == nullptr) return;
        QLineEdit *id_field = dialog->findChild<QLineEdit *>(QStringLiteral("hydraulicLibraryId"));
        QTableWidget *values = HydraulicLibraryTableTest::table(dialog);
        QDialogButtonBox *buttons = dialog->findChild<QDialogButtonBox *>();
        QFormLayout *form = dialog->findChild<QFormLayout *>();
        if (id_field == nullptr || values == nullptr || buttons == nullptr || form == nullptr)
        {
            dialog->reject();
            return;
        }
        const QString draft = QStringLiteral("12.25, 38.75\n14.25, 39.75");
        id_field->setText(QStringLiteral("DRAFT_NOT_SAVED"));
        if (!HydraulicLibraryTableTest::fill(values, draft)) { dialog->reject(); return; }
        values->setCurrentCell(1, 1);
        QTableWidgetItem *selected = values->currentItem();
        const QString original_heading = values->horizontalHeaderItem(0)->text();
        if (!QCoreApplication::installTranslator(&translator))
        {
            dialog->reject();
            return;
        }
        app.processEvents();
        const QLabel *id_caption = qobject_cast<QLabel *>(form->labelForField(id_field));
        const bool title_translated = dialog->windowTitle()
            == QStringLiteral("TEST: Add hydraulic library item");
        const bool id_translated = id_caption != nullptr
            && id_caption->text() == QStringLiteral("TEST: ID:");
        const bool save_translated = buttons->button(QDialogButtonBox::Save)->text()
            == QStringLiteral("TEST: Save");
        const bool cancel_translated = buttons->button(QDialogButtonBox::Cancel)->text()
            == QStringLiteral("TEST: Cancel");
        const bool collection_preserved = category->currentRow() == first_collection_row + 5 && widget.currentCollection() == 5;
        const bool draft_preserved = id_field->text() == QStringLiteral("DRAFT_NOT_SAVED")
            && values->rowCount() == 2 && values->item(0, 0)->text() == QStringLiteral("12.25")
            && values->item(1, 1)->text() == QStringLiteral("39.75");
        const bool cursor_preserved = values->currentItem() == selected && values->currentRow() == 1 && values->currentColumn() == 1;
        const bool in_translation = title_translated && id_translated && save_translated
            && cancel_translated && collection_preserved && draft_preserved && cursor_preserved
            && values->horizontalHeaderItem(0)->text() == QStringLiteral("TEST: ") + original_heading;
        if (!in_translation)
            std::fprintf(stderr, "Modal translation: title=%d id=%d save=%d cancel=%d collection=%d draft=%d cursor=%d\n",
                         title_translated, id_translated, save_translated, cancel_translated,
                         collection_preserved, draft_preserved, cursor_preserved);
        QCoreApplication::removeTranslator(&translator);
        app.processEvents();
        const bool title_restored = dialog->windowTitle()
            == QStringLiteral("Add hydraulic library item");
        const bool id_restored = id_caption != nullptr
            && id_caption->text() == QStringLiteral("ID:");
        const bool save_restored = buttons->button(QDialogButtonBox::Save)->text()
            == QStringLiteral("Save");
        const bool cancel_restored = buttons->button(QDialogButtonBox::Cancel)->text()
            == QStringLiteral("Cancel");
        const bool back_to_english = title_restored && id_restored && save_restored && cancel_restored
            && id_field->text() == QStringLiteral("DRAFT_NOT_SAVED")
            && values->rowCount() == 2 && values->item(0, 0)->text() == QStringLiteral("12.25")
            && values->item(1, 1)->text() == QStringLiteral("39.75")
            && values->currentItem() == selected && values->currentRow() == 1 && values->currentColumn() == 1
            && values->horizontalHeaderItem(0)->text() == original_heading;
        if (!back_to_english)
            std::fprintf(stderr, "Modal English restoration: title=%d id=%d save=%d cancel=%d\n",
                         title_restored, id_restored, save_restored, cancel_restored);
        checked_modal_switch = in_translation && back_to_english;
        dialog->reject();
    });
    add_button->click();
    if (!require(checked_modal_switch, "open library dialog did not retranslate while preserving draft")
        || !require(events == before_dialog, "modal language switch created an autosave edit")
        || !require(category_changes == 0, "modal language switch changed collection")) return 1;

    // Exercise the same editor outside the central page with an asset-bound
    // selector. Programmatic refresh/translation never writes references.
    NetworkHydraulicDistribution base;
    base.uuid = createUuidV7();
    base.id = QStringLiteral("Contextual library test");
    data.replaceNetworkHydraulicDistribution(base, {});
    CoordinateWGS84 a;
    a.latitude_deg = 50.0;
    a.longitude_deg = 8.0;
    CoordinateWGS84 b = a;
    b.longitude_deg = 8.1;
    const QUuid first = data.addJunction(a);
    const QUuid second = data.addJunction(b);
    const QUuid pipe = data.addPipe(first, second, {});
    if (!require(!pipe.isNull(), "could not build contextual pipe fixture")) return 1;
    HydraulicLibraryReferenceWidget::Binding binding;
    binding.current = [&data, pipe]() -> std::optional<QUuid>
    {
        const std::optional<HydraulicLinkPipe> asset = data.pipe(pipe);
        return asset ? std::optional<QUuid>(asset->material_uuid) : std::nullopt;
    };
    binding.assign = [&data, pipe](const QUuid &uuid) { return data.setPipeMaterialUuid(pipe, uuid); };
    binding.createAndAssign = [&data, pipe](const HydraulicLibraryEditor::Entry &entry) -> QUuid
    {
        const HydraulicPipeMaterial *material = std::get_if<HydraulicPipeMaterial>(&entry);
        return material ? data.addPipeMaterialAndAssign(*material, pipe) : QUuid();
    };
    HydraulicLibraryReferenceWidget reference(&data, 0, binding);
    reference.show();
    app.processEvents();
    QComboBox *selector = reference.findChild<QComboBox *>();
    QPushButton *create_button = buttonWithText(&reference, QStringLiteral("+ Add"));
    QPushButton *edit_button = buttonWithText(&reference, QStringLiteral("Edit"));
    QPushButton *library_button = buttonWithText(&reference, QStringLiteral("Libraries"));
    if (!require(selector && create_button && edit_button && library_button &&
                 !selector->isEnabled() && !create_button->isEnabled() && !edit_button->isEnabled(),
                 "read-only contextual field still offers edits")) return 1;
    data.setLogicalEditCaptureEnabled(true);
    const int before_context = events;
    QTimer::singleShot(0, &reference, []()
    {
        QDialog *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
        if (dialog) dialog->reject();
    });
    create_button->click();
    if (!require(events == before_context && data.networkHydraulicDistribution().pipe_materials.isEmpty(),
                 "cancelled contextual creation changed the model")) return 1;
    if (!require(editThroughDialog(&reference, true, QStringLiteral("CONTEXT MATERIAL"), initial_values[0]) &&
                 events == before_context + 1 && data.networkHydraulicDistribution().pipe_materials.size() == 1,
                 "contextual create and assign did not produce exactly one event")) return 1;
    const QUuid assigned = data.pipe(pipe)->material_uuid;
    if (!require(!assigned.isNull() && selector->currentData().toUuid() == assigned &&
                 HydraulicLibraryEditor::referenceCount(data.networkHydraulicDistribution(), 0, assigned) == 1,
                 "contextual selector or shared reference count is incorrect")) return 1;
    QObject::connect(&data, &HydraulicData::signalLibraryEntryRequested, workspace,
                     [workspace](int collection, const QUuid &uuid) { workspace->openCollection(collection, uuid); });
    library_button->click();
    if (!require(widget.currentCollection() == 0 && rows->currentItem() &&
                 rows->currentItem()->data(Qt::UserRole).toUuid() == assigned && events == before_context + 1,
                 "contextual library navigation did not select the entry by UUID")) return 1;
    if (!require(editThroughDialog(&reference, false, QStringLiteral("CONTEXT RENAMED"), updated_values[0]) &&
                 events == before_context + 2, "contextual edit did not reuse central editor")) return 1;
    app.processEvents();
    if (!require(selector->currentText() == QStringLiteral("CONTEXT RENAMED") &&
                 rows->currentItem() && rows->currentItem()->text() == QStringLiteral("CONTEXT RENAMED"),
                 "contextual edit did not synchronize the central list")) return 1;
    selector->setCurrentIndex(0);
    if (!require(events == before_context + 2, "programmatic selection wrote a reference")) return 1;
    selector->activated(0);
    if (!require(events == before_context + 3 && data.pipe(pipe)->material_uuid.isNull(),
                 "user selection did not assign the selected UUID")) return 1;
    data.setLogicalEditCaptureEnabled(false);
    if (!require(!selector->isEnabled() && !create_button->isEnabled() &&
                 !buttonWithText(&widget, QStringLiteral("+ Add"))->isEnabled(),
                 "capture disable did not make both editing surfaces read-only")) return 1;

    data.setLogicalEditCaptureEnabled(true);
    HydraulicControlSimple simple;
    simple.link_uuid = pipe;
    simple.type = HydraulicControlSimpleType::Timer;
    simple.action = HydraulicControlActionType::Open;
    const QUuid simple_uuid = data.addSimpleControl(simple);
    HydraulicControlRule rule;
    rule.id = QStringLiteral("navigation fixture");
    HydraulicControlRulePremise premise;
    premise.object = HydraulicControlRuleObject::System;
    premise.variable = HydraulicControlRuleVariable::Time;
    premise.elapsed_time_s = 60;
    rule.premises = {premise};
    HydraulicControlRuleAction action;
    action.link_uuid = pipe;
    action.status = HydraulicControlRuleStatus::Open;
    rule.actions_then = {action};
    const QUuid rule_uuid = data.addRuleControl(rule);
    if (!require(!simple_uuid.isNull() && !rule_uuid.isNull(), "control navigation fixtures missing")) return 1;
    const int before_control_navigation = events;
    QObject::connect(&data, &HydraulicData::signalControlEntryRequested, workspace,
                     [workspace](bool rule, const QUuid &uuid) { workspace->openControl(rule, uuid); });
    data.requestControlEntry(false, simple_uuid);
    QListWidget *simple_entries = workspace->findChild<QListWidget *>(QStringLiteral("simpleControlEntries"));
    if (!require(simple_entries && pages->currentWidget()->objectName() == QStringLiteral("hydraulicSimpleControlsPage") &&
                 simple_entries->currentItem() && simple_entries->currentItem()->data(Qt::UserRole).toUuid() == simple_uuid,
                 "simple control navigation did not select UUID")) return 1;
    data.requestControlEntry(true, rule_uuid);
    QListWidget *rule_entries = workspace->findChild<QListWidget *>(QStringLiteral("ruleControlEntries"));
    if (!require(rule_entries && pages->currentWidget() == rule_page && rule_entries->currentItem() &&
                 rule_entries->currentItem()->data(Qt::UserRole).toUuid() == rule_uuid && events == before_control_navigation,
                 "rule navigation did not select UUID or generated edits")) return 1;

    if (!checkEngineeringTable(&host) || !checkStaleLibraryDraft(&host)) return 1;
    std::puts("Hydraulic libraries GUI: eight collections, engineering tables and live language switching passed");
    return 0;
}
