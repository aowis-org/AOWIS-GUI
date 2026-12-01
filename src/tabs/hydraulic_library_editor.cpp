#include "tabs/hydraulic_library_editor.h"
#include "config/live_ui_text.h"
#include "network/hydraulic_data.h"
#include "network/hydraulic_library_references.h"

#include <QDialog>
#include <QDialogButtonBox>
#include <QEvent>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QVBoxLayout>
#include <QVariant>

#include <cmath>
#include <optional>

namespace
{
// Stable Qt translation context; hydraulic IDs, UUIDs and numeric payloads
// deliberately remain untranslated. Use QCoreApplication::translate directly
// so lupdate discovers all renderer-independent presentation strings.
// QDialogButtonBox automatically replaces standard-button captions when it
// handles LanguageChange. Apply our application translations *after* Qt's
// standard-button update, including while an edit dialog is already open.
class HydraulicLibraryDialogButtons final : public QDialogButtonBox
{
public:
    explicit HydraulicLibraryDialogButtons(QWidget *parent)
        : QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, parent)
    {
        retranslate();
    }

protected:
    bool event(QEvent *event) override
    {
        const bool result = QDialogButtonBox::event(event);
        if (event->type() == QEvent::LanguageChange)
            retranslate();
        return result;
    }

private:
    void retranslate()
    {
        QPushButton *save_button = button(QDialogButtonBox::Save);
        QPushButton *cancel_button = button(QDialogButtonBox::Cancel);
        if (save_button != nullptr)
            save_button->setText(QCoreApplication::translate("HydraulicLibrariesWidget", "Save"));
        if (cancel_button != nullptr)
            cancel_button->setText(QCoreApplication::translate("HydraulicLibrariesWidget", "Cancel"));
    }
};

QString displayNumber(double value)
{
    return QString::number(value, 'g', 17);
}

bool parseFinite(const QString &value, double *result)
{
    bool ok = false;
    const double parsed = value.toDouble(&ok);
    if (!ok || !std::isfinite(parsed))
        return false;
    *result = parsed;
    return true;
}

QStringList cells(const QString &line)
{
    return line.split(QRegularExpression(QStringLiteral("[,;\\s]+")),
                      Qt::SkipEmptyParts);
}

QStringList dataLines(const QString &content)
{
    QStringList result;
    for (const QString &line : content.split('\n'))
    {
        if (!line.trimmed().isEmpty())
            result.append(line.trimmed());
    }
    return result;
}

template<typename Point>
QString pointText(const QList<Point> &points, double Point::*first, double Point::*second)
{
    QStringList lines;
    for (const Point &point : points)
        lines.append(displayNumber(point.*first) + QStringLiteral(", ")
                     + displayNumber(point.*second));
    return lines.join('\n');
}

template<typename Point>
bool readPoints(const QString &content, QList<Point> *points,
                double Point::*first, double Point::*second, QString *error)
{
    QList<Point> parsed;
    int line_number = 0;
    for (const QString &line : dataLines(content))
    {
        ++line_number;
        const QStringList values = cells(line);
        Point point;
        if (values.size() != 2 || !parseFinite(values.at(0), &(point.*first))
            || !parseFinite(values.at(1), &(point.*second)))
        {
            *error = QCoreApplication::translate("HydraulicLibrariesWidget", "Point row %1 needs two finite numbers.").arg(line_number);
            return false;
        }
        parsed.append(point);
    }
    *points = parsed;
    return true;
}

QString materialText(const HydraulicPipeMaterial &material)
{
    QStringList lines;
    for (const HydraulicPipeMaterialRoughnessAtAge &roughness : material.roughness_by_age)
    {
        const QString hw = roughness.roughness_hazen_williams.has_value()
            ? displayNumber(roughness.roughness_hazen_williams.value()) : QStringLiteral("-");
        const QString dw = roughness.roughness_darcy_weisbach_mm.has_value()
            ? displayNumber(roughness.roughness_darcy_weisbach_mm.value()) : QStringLiteral("-");
        const QString cm = roughness.roughness_chezy_manning.has_value()
            ? displayNumber(roughness.roughness_chezy_manning.value()) : QStringLiteral("-");
        lines.append(QString::number(roughness.age_years) + QStringLiteral(", ") + hw
                     + QStringLiteral(", ") + dw + QStringLiteral(", ") + cm);
    }
    return lines.join('\n');
}

bool readMaterial(const QString &content, HydraulicPipeMaterial *material, QString *error)
{
    QList<HydraulicPipeMaterialRoughnessAtAge> parsed;
    int line_number = 0;
    for (const QString &line : dataLines(content))
    {
        ++line_number;
        const QStringList values = cells(line);
        HydraulicPipeMaterialRoughnessAtAge row;
        bool age_ok = false;
        if (values.size() != 4)
        {
            *error = QCoreApplication::translate("HydraulicLibrariesWidget", "Material row %1 needs age, HW, DW, CM (use - for unset).").arg(line_number);
            return false;
        }
        row.age_years = values.at(0).toInt(&age_ok);
        if (!age_ok || row.age_years < 0)
        {
            *error = QCoreApplication::translate("HydraulicLibrariesWidget", "Invalid non-negative age in row %1.").arg(line_number);
            return false;
        }
        std::optional<double> *columns[3] = {
            &row.roughness_hazen_williams, &row.roughness_darcy_weisbach_mm,
            &row.roughness_chezy_manning
        };
        for (int col = 0; col < 3; ++col)
        {
            if (values.at(col + 1) == QStringLiteral("-"))
                continue;
            double number = 0.0;
            if (!parseFinite(values.at(col + 1), &number) || number < 0.0)
            {
                *error = QCoreApplication::translate("HydraulicLibrariesWidget", "Invalid roughness in row %1, column %2.")
                    .arg(line_number).arg(col + 2);
                return false;
            }
            *columns[col] = number;
        }
        parsed.append(row);
    }
    material->roughness_by_age = parsed;
    return true;
}

template<typename T>
const T *findEntity(const QList<T> &entities, const QUuid &uuid)
{
    for (const T &entity : entities)
        if (entity.uuid == uuid)
            return &entity;
    return nullptr;
}
}

QList<HydraulicLibraryEditor::Item> HydraulicLibraryEditor::items(
    const NetworkHydraulicDistribution &network, int collection)
{
    QList<Item> result;
    switch (collection)
    {
    case 0:
        for (const HydraulicPipeMaterial &item : network.pipe_materials)
        {
            result.append({item.uuid, item.id});
        }
        break;
    case 1:
        for (const HydraulicPatternTime &item : network.patterns_time)
        {
            result.append({item.uuid, item.id});
        }
        break;
    case 2:
        for (const HydraulicCurveTankVolume &item : network.curves_tank_volume)
        {
            result.append({item.uuid, item.id});
        }
        break;
    case 3:
        for (const HydraulicCurvePumpHead &item : network.curves_pump_head)
        {
            result.append({item.uuid, item.id});
        }
        break;
    case 4:
        for (const HydraulicCurvePumpEfficiency &item : network.curves_pump_efficiency)
        {
            result.append({item.uuid, item.id});
        }
        break;
    case 5:
        for (const HydraulicCurveValveHeadloss &item : network.curves_valve_headloss)
        {
            result.append({item.uuid, item.id});
        }
        break;
    case 6:
        for (const HydraulicCurveValveCharacteristic &item : network.curves_valve_characteristic)
        {
            result.append({item.uuid, item.id});
        }
        break;
    case 7:
        for (const HydraulicCurveGeneric &item : network.curves_generic)
        {
            result.append({item.uuid, item.id});
        }
        break;
    default:
        break;
    }
    return result;
}

QUuid HydraulicLibraryEditor::edit(HydraulicData *hydraulic_data, int collection,
                                  const QUuid &uuid, QWidget *parent,
                                  const Create &create)
{
    const bool creating = uuid.isNull();
    if (hydraulic_data == nullptr || !hydraulic_data->logicalEditCaptureEnabled())
        return {};
    const NetworkHydraulicDistribution &network = hydraulic_data->networkHydraulicDistribution();
    QString id;
    QString comment;
    QString data;
    switch (collection)
    {
    case 0:
        if (!creating)
        {
            const HydraulicPipeMaterial *item = findEntity(network.pipe_materials, uuid);
            if (item == nullptr) return {};
            id = item->id;
            comment = item->description;
            data = materialText(*item);
        }
        break;
    case 1:
        if (!creating)
        {
            const HydraulicPatternTime *item = findEntity(network.patterns_time, uuid);
            if (item == nullptr) return {};
            id = item->id;
            comment = item->comment;
            for (double multiplier : item->multipliers)
                data += (data.isEmpty() ? QString() : QStringLiteral("\n")) + displayNumber(multiplier);
        }
        break;
    case 2:
        if (!creating)
        {
            const HydraulicCurveTankVolume *item = findEntity(network.curves_tank_volume, uuid);
            if (item == nullptr) return {};
            id = item->id;
            comment = item->comment;
            data = pointText(item->points, &HydraulicCurveTankVolumePoint::water_level_m, &HydraulicCurveTankVolumePoint::volume_m3);
        }
        break;
    case 3:
        if (!creating)
        {
            const HydraulicCurvePumpHead *item = findEntity(network.curves_pump_head, uuid);
            if (item == nullptr) return {};
            id = item->id;
            comment = item->comment;
            data = pointText(item->points, &HydraulicCurvePumpHeadPoint::flow_m3_per_h, &HydraulicCurvePumpHeadPoint::head_gain_m);
        }
        break;
    case 4:
        if (!creating)
        {
            const HydraulicCurvePumpEfficiency *item = findEntity(network.curves_pump_efficiency, uuid);
            if (item == nullptr) return {};
            id = item->id;
            comment = item->comment;
            data = pointText(item->points, &HydraulicCurvePumpEfficiencyPoint::flow_m3_per_h, &HydraulicCurvePumpEfficiencyPoint::efficiency_percent);
        }
        break;
    case 5:
        if (!creating)
        {
            const HydraulicCurveValveHeadloss *item = findEntity(network.curves_valve_headloss, uuid);
            if (item == nullptr) return {};
            id = item->id;
            comment = item->comment;
            data = pointText(item->points, &HydraulicCurveValveHeadlossPoint::flow_m3_per_h, &HydraulicCurveValveHeadlossPoint::head_loss_m);
        }
        break;
    case 6:
        if (!creating)
        {
            const HydraulicCurveValveCharacteristic *item = findEntity(network.curves_valve_characteristic, uuid);
            if (item == nullptr) return {};
            id = item->id;
            comment = item->comment;
            data = pointText(item->points, &HydraulicCurveValveCharacteristicPoint::position_percent, &HydraulicCurveValveCharacteristicPoint::relative_flow_percent);
        }
        break;
    case 7:
        if (!creating)
        {
            const HydraulicCurveGeneric *item = findEntity(network.curves_generic, uuid);
            if (item == nullptr) return {};
            id = item->id;
            comment = item->comment;
            data = pointText(item->points, &HydraulicCurveGenericPoint::x, &HydraulicCurveGenericPoint::y);
        }
        break;
    default:
        return {};
    }
    // Contextual editors can be launched from a demand dialog owned by an
    // inspector. Parent the stack dialog to the outer window so destruction of
    // that intermediate editor cannot delete it during the nested event loop.
    QWidget *dialog_parent = parent ? parent->window() : nullptr;
    while (dialog_parent && dialog_parent->parentWidget())
        dialog_parent = dialog_parent->parentWidget()->window();
    QDialog dialog(dialog_parent);
    dialog.setObjectName(QStringLiteral("hydraulicLibraryItemDialog"));
    QVBoxLayout *dialog_layout = new QVBoxLayout(&dialog);
    QFormLayout *fields = new QFormLayout();
    QLineEdit *id_edit = new QLineEdit(id, &dialog);
    QPlainTextEdit *comment_edit = new QPlainTextEdit(comment, &dialog);
    QPlainTextEdit *data_edit = new QPlainTextEdit(data, &dialog);
    comment_edit->setMaximumHeight(80);
    data_edit->setMinimumHeight(180);
    QLabel *id_label = new QLabel(&dialog);
    QLabel *comment_label = new QLabel(&dialog);
    QLabel *values_label = new QLabel(&dialog);
    id_label->setBuddy(id_edit);
    comment_label->setBuddy(comment_edit);
    values_label->setBuddy(data_edit);
    fields->addRow(id_label, id_edit);
    fields->addRow(comment_label, comment_edit);
    fields->addRow(values_label, data_edit);
    dialog_layout->addLayout(fields);
    QLabel *hint = new QLabel(&dialog);
    hint->setWordWrap(true);
    dialog_layout->addWidget(hint);
    QLabel *references = new QLabel(&dialog);
    references->setWordWrap(true);
    references->setVisible(!creating);
    dialog_layout->addWidget(references);
    QDialogButtonBox *buttons = new HydraulicLibraryDialogButtons(&dialog);
    dialog_layout->addWidget(buttons);
    // QDialog is a live top-level window even during exec(). Replacing its
    // labels in place must not touch any QLineEdit/QPlainTextEdit or validators.
    LiveUiText::bind(&dialog, [&dialog, creating, collection, id_label,
                              comment_label, values_label, hint, references, hydraulic_data, uuid] {
        dialog.setWindowTitle(creating ? QCoreApplication::translate("HydraulicLibrariesWidget", "Add hydraulic library item")
                                       : QCoreApplication::translate("HydraulicLibrariesWidget", "Edit hydraulic library item"));
        id_label->setText(QCoreApplication::translate("HydraulicLibrariesWidget", "ID:"));
        comment_label->setText(collection == 0 ? QCoreApplication::translate("HydraulicLibrariesWidget", "Description:")
                                                : QCoreApplication::translate("HydraulicLibrariesWidget", "Comment:"));
        values_label->setText(collection == 0
            ? QCoreApplication::translate("HydraulicLibrariesWidget", "Age, HW, DW mm, CM (use - for missing):")
            : collection == 1 ? QCoreApplication::translate("HydraulicLibrariesWidget", "Multipliers (one value per line):")
                              : QCoreApplication::translate("HydraulicLibrariesWidget", "Curve points (x, y per line):"));
        if (!creating)
            references->setText(QCoreApplication::translate("HydraulicLibrariesWidget",
                "Referencing records: %1. Editing this entry affects every reference.")
                .arg(referenceCount(hydraulic_data->networkHydraulicDistribution(), collection, uuid)));
        hint->setText(QCoreApplication::translate("HydraulicLibrariesWidget", "Numerical values use a dot decimal separator. "
                                  "New items receive UUIDv7 identifiers."));
    });
    QObject::connect(hydraulic_data, &HydraulicData::signalNetworkLoaded, &dialog, &QDialog::reject);
    QObject::connect(hydraulic_data, &HydraulicData::signalLogicalEditCaptureChanged, &dialog,
                     [&dialog](bool enabled) { if (!enabled) dialog.reject(); });
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, [hydraulic_data, &dialog, id_edit,
                                                             comment_edit, data_edit,
                                                             collection, creating, uuid, create]()
    {
        if (!hydraulic_data->logicalEditCaptureEnabled())
        {
            dialog.reject();
            return;
        }
        const QString name = id_edit->text().trimmed();
        if (name.isEmpty())
        {
            QMessageBox::warning(&dialog, QCoreApplication::translate("HydraulicLibrariesWidget", "Invalid ID"),
                QCoreApplication::translate("HydraulicLibrariesWidget", "The library item ID cannot be empty."));
            return;
        }
        const NetworkHydraulicDistribution &current = hydraulic_data->networkHydraulicDistribution();
        const QString description = comment_edit->toPlainText();
        const QString content = data_edit->toPlainText();
        QString error;
        QUuid result;
        bool successful = false;
        switch (collection)
        {
        case 0:
        {
            HydraulicPipeMaterial entity;
            if (!creating)
            {
                const HydraulicPipeMaterial *existing = findEntity(current.pipe_materials, uuid);
                if (existing == nullptr) break;
                entity = *existing;
            }
            entity.id = name;
            entity.description = description;
            if (!readMaterial(content, &entity, &error)) break;
            result = creating ? (create ? create(entity) : hydraulic_data->addPipeMaterial(entity)) : uuid;
            successful = creating ? !result.isNull() : hydraulic_data->updatePipeMaterial(entity);
            break;
        }
        case 1:
        {
            HydraulicPatternTime entity;
            if (!creating)
            {
                const HydraulicPatternTime *existing = findEntity(current.patterns_time, uuid);
                if (existing == nullptr) break;
                entity = *existing;
            }
            entity.id = name;
            entity.comment = description;
            entity.multipliers.clear();
            int row = 0;
            for (const QString &line : dataLines(content))
            {
                ++row;
                double number = 0.0;
                if (!parseFinite(line, &number))
                {
                    error = QCoreApplication::translate("HydraulicLibrariesWidget", "Invalid multiplier on row %1.").arg(row);
                    break;
                }
                entity.multipliers.append(number);
            }
            if (!error.isEmpty()) break;
            result = creating ? (create ? create(entity) : hydraulic_data->addPatternTime(entity)) : uuid;
            successful = creating ? !result.isNull() : hydraulic_data->updatePatternTime(entity);
            break;
        }
        case 2:
        {
            HydraulicCurveTankVolume entity;
            if (!creating)
            {
                const HydraulicCurveTankVolume *existing = findEntity(current.curves_tank_volume, uuid);
                if (existing == nullptr) break;
                entity = *existing;
            }
            entity.id = name;
            entity.comment = description;
            if (!readPoints(content, &entity.points, &HydraulicCurveTankVolumePoint::water_level_m,
                            &HydraulicCurveTankVolumePoint::volume_m3, &error)) break;
            result = creating ? (create ? create(entity) : hydraulic_data->addCurveTankVolume(entity)) : uuid;
            successful = creating ? !result.isNull() : hydraulic_data->updateCurveTankVolume(entity);
            break;
        }
        case 3:
        {
            HydraulicCurvePumpHead entity;
            if (!creating)
            {
                const HydraulicCurvePumpHead *existing = findEntity(current.curves_pump_head, uuid);
                if (existing == nullptr) break;
                entity = *existing;
            }
            entity.id = name;
            entity.comment = description;
            if (!readPoints(content, &entity.points, &HydraulicCurvePumpHeadPoint::flow_m3_per_h,
                            &HydraulicCurvePumpHeadPoint::head_gain_m, &error)) break;
            result = creating ? (create ? create(entity) : hydraulic_data->addCurvePumpHead(entity)) : uuid;
            successful = creating ? !result.isNull() : hydraulic_data->updateCurvePumpHead(entity);
            break;
        }
        case 4:
        {
            HydraulicCurvePumpEfficiency entity;
            if (!creating)
            {
                const HydraulicCurvePumpEfficiency *existing = findEntity(current.curves_pump_efficiency, uuid);
                if (existing == nullptr) break;
                entity = *existing;
            }
            entity.id = name;
            entity.comment = description;
            if (!readPoints(content, &entity.points, &HydraulicCurvePumpEfficiencyPoint::flow_m3_per_h,
                            &HydraulicCurvePumpEfficiencyPoint::efficiency_percent, &error)) break;
            result = creating ? (create ? create(entity) : hydraulic_data->addCurvePumpEfficiency(entity)) : uuid;
            successful = creating ? !result.isNull() : hydraulic_data->updateCurvePumpEfficiency(entity);
            break;
        }
        case 5:
        {
            HydraulicCurveValveHeadloss entity;
            if (!creating)
            {
                const HydraulicCurveValveHeadloss *existing = findEntity(current.curves_valve_headloss, uuid);
                if (existing == nullptr) break;
                entity = *existing;
            }
            entity.id = name;
            entity.comment = description;
            if (!readPoints(content, &entity.points, &HydraulicCurveValveHeadlossPoint::flow_m3_per_h,
                            &HydraulicCurveValveHeadlossPoint::head_loss_m, &error)) break;
            result = creating ? (create ? create(entity) : hydraulic_data->addCurveValveHeadloss(entity)) : uuid;
            successful = creating ? !result.isNull() : hydraulic_data->updateCurveValveHeadloss(entity);
            break;
        }
        case 6:
        {
            HydraulicCurveValveCharacteristic entity;
            if (!creating)
            {
                const HydraulicCurveValveCharacteristic *existing = findEntity(current.curves_valve_characteristic, uuid);
                if (existing == nullptr) break;
                entity = *existing;
            }
            entity.id = name;
            entity.comment = description;
            if (!readPoints(content, &entity.points, &HydraulicCurveValveCharacteristicPoint::position_percent,
                            &HydraulicCurveValveCharacteristicPoint::relative_flow_percent, &error)) break;
            result = creating ? (create ? create(entity) : hydraulic_data->addCurveValveCharacteristic(entity)) : uuid;
            successful = creating ? !result.isNull() : hydraulic_data->updateCurveValveCharacteristic(entity);
            break;
        }
        case 7:
        {
            HydraulicCurveGeneric entity;
            if (!creating)
            {
                const HydraulicCurveGeneric *existing = findEntity(current.curves_generic, uuid);
                if (existing == nullptr) break;
                entity = *existing;
            }
            entity.id = name;
            entity.comment = description;
            if (!readPoints(content, &entity.points, &HydraulicCurveGenericPoint::x,
                            &HydraulicCurveGenericPoint::y, &error)) break;
            result = creating ? (create ? create(entity) : hydraulic_data->addCurveGeneric(entity)) : uuid;
            successful = creating ? !result.isNull() : hydraulic_data->updateCurveGeneric(entity);
            break;
        }
        default:
            break;
        }
        if (!hydraulic_data->logicalEditCaptureEnabled())
        {
            dialog.reject();
            return;
        }
        if (!successful)
        {
            QMessageBox::warning(&dialog, QCoreApplication::translate("HydraulicLibrariesWidget", "Cannot save library item"),
                error.isEmpty() ? QCoreApplication::translate("HydraulicLibrariesWidget", "The network rejected this edit.") : error);
            return;
        }
        dialog.setProperty("saved_uuid", result);
        dialog.accept();
    });
    return dialog.exec() == QDialog::Accepted ? dialog.property("saved_uuid").toUuid() : QUuid();
}

int HydraulicLibraryEditor::referenceCount(const NetworkHydraulicDistribution &network,
                                           int collection, const QUuid &uuid)
{
    return hydraulic_library_references::count(network, collection, uuid);
}
