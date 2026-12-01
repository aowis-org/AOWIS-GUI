#include "tabs/hydraulic_library_editor.h"
#include "config/live_ui_text.h"
#include "config/unit_profile_manager.h"
#include "config/unit_table_presentation.h"
#include "network/hydraulic_data.h"
#include "network/hydraulic_library_references.h"

#include <QApplication>
#include <QDialog>
#include <QPointer>
#include <QDialogButtonBox>
#include <QEvent>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QTableWidget>
#include <QAbstractItemDelegate>
#include <QHeaderView>
#include <QHBoxLayout>
#include <QPainter>
#include <QPainterPath>
#include <QFontMetrics>
#include <QPalette>
#include <QSignalBlocker>
#include <QItemSelectionModel>
#include <QSizePolicy>
#include <QVBoxLayout>
#include <QVariant>

#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>

namespace
{
// Stable Qt translation context; hydraulic IDs, UUIDs and numeric payloads
// deliberately remain untranslated (numbers use the active numeric locale).
// Use QCoreApplication::translate directly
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

using NumericRow = QList<std::optional<double>>;
using NumericRows = QList<NumericRow>;

struct LibraryColumn
{
    const char *label;
    std::string_view quantity;
    QString fixedUnit;
};

QList<LibraryColumn> libraryColumns(int collection)
{
    switch (collection)
    {
    case 0: return {
        {QT_TRANSLATE_NOOP("HydraulicLibrariesWidget", "Age (years)"), {}, {}},
        {QT_TRANSLATE_NOOP("HydraulicLibrariesWidget", "Hazen-Williams"), AOWIS_QUANTITY("hazen_williams_roughness_coefficient"), {}},
        {QT_TRANSLATE_NOOP("HydraulicLibrariesWidget", "Darcy-Weisbach roughness"), AOWIS_QUANTITY("darcy_weisbach_roughness_height"), {}},
        {QT_TRANSLATE_NOOP("HydraulicLibrariesWidget", "Chezy-Manning"), AOWIS_QUANTITY("chezy_manning_roughness_coefficient"), {}}};
    case 1: return {{QT_TRANSLATE_NOOP("HydraulicLibrariesWidget", "Multiplier"), {}, {}}};
    case 2: return {
        {QT_TRANSLATE_NOOP("HydraulicLibrariesWidget", "Water level"), AOWIS_QUANTITY("water_level"), {}},
        {QT_TRANSLATE_NOOP("HydraulicLibrariesWidget", "Volume"), AOWIS_QUANTITY("volume"), {}}};
    case 3: return {
        {QT_TRANSLATE_NOOP("HydraulicLibrariesWidget", "Flow"), AOWIS_QUANTITY("volumetric_flow_rate"), {}},
        {QT_TRANSLATE_NOOP("HydraulicLibrariesWidget", "Head gain"), AOWIS_QUANTITY("head_gain"), {}}};
    case 4: return {
        {QT_TRANSLATE_NOOP("HydraulicLibrariesWidget", "Flow"), AOWIS_QUANTITY("volumetric_flow_rate"), {}},
        {QT_TRANSLATE_NOOP("HydraulicLibrariesWidget", "Efficiency"), AOWIS_QUANTITY("efficiency"), {}}};
    case 5: return {
        {QT_TRANSLATE_NOOP("HydraulicLibrariesWidget", "Flow"), AOWIS_QUANTITY("volumetric_flow_rate"), {}},
        {QT_TRANSLATE_NOOP("HydraulicLibrariesWidget", "Head loss"), AOWIS_QUANTITY("head_loss"), {}}};
    case 6: return {
        {QT_TRANSLATE_NOOP("HydraulicLibrariesWidget", "Valve position"), AOWIS_QUANTITY("valve_position"), {}},
        {QT_TRANSLATE_NOOP("HydraulicLibrariesWidget", "Relative flow"), {}, QStringLiteral("%")}};
    default: return {{QT_TRANSLATE_NOOP("HydraulicLibrariesWidget", "X"), {}, {}},
                     {QT_TRANSLATE_NOOP("HydraulicLibrariesWidget", "Y"), {}, {}}};
    }
}

template<typename Point>
NumericRows pointRows(const QList<Point> &points, double Point::*first, double Point::*second)
{
    NumericRows rows;
    for (const Point &point : points)
        rows.append(NumericRow{point.*first, point.*second});
    return rows;
}

template<typename Point>
void assignPoints(const NumericRows &rows, QList<Point> *points,
                  double Point::*first, double Point::*second)
{
    points->clear();
    for (const NumericRow &row : rows)
    {
        Point point;
        point.*first = *row.at(0);
        point.*second = *row.at(1);
        points->append(point);
    }
}

NumericRows materialRows(const HydraulicPipeMaterial &material)
{
    NumericRows rows;
    for (const HydraulicPipeMaterialRoughnessAtAge &row : material.roughness_by_age)
        rows.append(NumericRow{static_cast<double>(row.age_years), row.roughness_hazen_williams,
                               row.roughness_darcy_weisbach_mm, row.roughness_chezy_manning});
    return rows;
}

void assignMaterial(const NumericRows &rows, HydraulicPipeMaterial *material)
{
    material->roughness_by_age.clear();
    for (const NumericRow &values : rows)
    {
        HydraulicPipeMaterialRoughnessAtAge row;
        row.age_years = static_cast<int>(*values.at(0));
        row.roughness_hazen_williams = values.at(1);
        row.roughness_darcy_weisbach_mm = values.at(2);
        row.roughness_chezy_manning = values.at(3);
        material->roughness_by_age.append(row);
    }
}

// A simple painter-based preview avoids a Qt Charts dependency (including WASM).
// Curves retain entered order; time patterns are steps, not interpolated values.
class LibraryPreview final : public QWidget
{
public:
    explicit LibraryPreview(QWidget *parent) : QWidget(parent)
    {
        setObjectName(QStringLiteral("hydraulicLibraryPreview"));
        setMinimumHeight(160);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    }

    void setPlot(const QList<QPointF> &points, bool steps, const QString &x, const QString &y,
                 const QLocale &locale, const QString &emptyText)
    {
        this->points_ = points;
        this->steps_ = steps;
        this->x_ = x;
        this->y_ = y;
        this->locale_ = locale;
        this->empty_text_ = emptyText;
        update();
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.fillRect(rect(), palette().base());
        painter.setPen(palette().color(QPalette::Text));
        if (this->points_.isEmpty())
        {
            painter.drawText(rect().adjusted(8, 8, -8, -8), Qt::AlignCenter | Qt::TextWordWrap, this->empty_text_);
            return;
        }
        double xmin = this->points_.first().x(), xmax = xmin;
        double ymin = this->points_.first().y(), ymax = ymin;
        for (const QPointF &point : this->points_)
        {
            xmin = std::min(xmin, point.x()); xmax = std::max(xmax, point.x());
            ymin = std::min(ymin, point.y()); ymax = std::max(ymax, point.y());
        }
        if (this->steps_) xmax += 1.0;
        const QFontMetrics metrics = painter.fontMetrics();
        const QString yminText = this->locale_.toString(ymin, 'g', 6);
        const QString ymaxText = this->locale_.toString(ymax, 'g', 6);
        const int left = std::max(metrics.horizontalAdvance(yminText), metrics.horizontalAdvance(ymaxText)) + 14;
        const int line = metrics.height();
        const QRectF plot = QRectF(rect()).adjusted(left, line + 8, -20, -2 * line - 10);
        if (plot.width() < 20 || plot.height() < 20) return;
        painter.drawText(QRectF(8, 2, width() - 16, line), Qt::AlignLeft,
                         metrics.elidedText(this->y_, Qt::ElideRight, width() - 16));
        painter.drawText(QRectF(0, (ymin == ymax ? plot.center().y() : plot.top()) - line / 2.0,
                                 left - 6, line), Qt::AlignRight, ymaxText);
        if (ymin != ymax)
            painter.drawText(QRectF(0, plot.bottom() - line / 2.0, left - 6, line), Qt::AlignRight, yminText);
        painter.drawText(QRectF(plot.left(), plot.bottom() + 2, plot.width(), line), xmin == xmax ? Qt::AlignHCenter : Qt::AlignLeft,
                         this->locale_.toString(xmin, 'g', 6));
        if (xmin != xmax)
            painter.drawText(QRectF(plot.left(), plot.bottom() + 2, plot.width(), line), Qt::AlignRight,
                             this->locale_.toString(xmax, 'g', 6));
        painter.drawText(QRectF(8, height() - line - 2, width() - 16, line), Qt::AlignCenter,
                         metrics.elidedText(this->x_, Qt::ElideRight, width() - 16));
        painter.setPen(palette().color(QPalette::Mid));
        painter.drawLine(plot.bottomLeft(), plot.topLeft());
        painter.drawLine(plot.bottomLeft(), plot.bottomRight());
        // Normalize before subtraction to avoid overflow for very large finite values.
        const std::function<double(double, double, double)> fraction = [](double value, double low, double high) {
            if (low == high) return 0.5;
            const double scale = std::max(std::abs(low), std::abs(high));
            const double span = high / scale - low / scale;
            if (span == 0.0) return 0.5;
            return std::clamp((value / scale - low / scale) / span, 0.0, 1.0);
        };
        const std::function<QPointF(QPointF)> map = [&](QPointF p) {
            return QPointF(plot.left() + fraction(p.x(), xmin, xmax) * plot.width(),
                           plot.bottom() - fraction(p.y(), ymin, ymax) * plot.height());
        };
        painter.save();
        painter.setClipRect(plot.adjusted(-3, -3, 3, 3));
        painter.setPen(QPen(palette().color(QPalette::Highlight), 2));
        QPainterPath path;
        path.moveTo(map(this->points_.first()));
        for (int index = 1; index < this->points_.size(); ++index)
        {
            const QPointF point = this->points_.at(index);
            if (this->steps_) path.lineTo(map(QPointF(point.x(), this->points_.at(index - 1).y())));
            path.lineTo(map(point));
        }
        if (this->steps_) path.lineTo(map(QPointF(xmax, this->points_.last().y())));
        painter.drawPath(path);
        if (!this->steps_)
        {
            painter.setBrush(palette().highlight());
            for (const QPointF &point : this->points_) painter.drawEllipse(map(point), 2.5, 2.5);
        }
        painter.restore();
    }

private:
    QList<QPointF> points_;
    bool steps_ = false;
    QString x_, y_, empty_text_;
    QLocale locale_;
};

QString libraryHeading(const UnitPresentationContext &units, const LibraryColumn &column)
{
    const QString label = QCoreApplication::translate("HydraulicLibrariesWidget", column.label);
    const QString unit = column.quantity.empty() ? column.fixedUnit : UnitTablePresentation::selectedUnit(units, column.quantity);
    return NumericText::heading(label, unit == QStringLiteral("1") ? QString() : unit);
}

void displayLibraryPlot(LibraryPreview *preview, int collection, const NumericRows &rows,
                        const UnitPresentationContext &units, const QString &empty_text)
{
    const QList<LibraryColumn> columns = libraryColumns(collection);
    const bool steps = collection == 1;
    const int ycol = steps ? 0 : 1;
    QList<QPointF> points;
    for (int row = 0; row < rows.size(); ++row)
    {
        const NumericRow &values = rows.at(row);
        if (values.size() <= ycol || !values.at(0) || !values.at(ycol))
        {
            points.clear();
            break;
        }
        const std::optional<double> x = steps ? std::optional<double>(row + 1.0)
            : UnitTablePresentation::toDisplay(units, columns.at(0).quantity, *values.at(0));
        const std::optional<double> y = UnitTablePresentation::toDisplay(units, columns.at(ycol).quantity, *values.at(ycol));
        if (!x || !y || !std::isfinite(*x) || !std::isfinite(*y))
        {
            points.clear();
            break;
        }
        points.append(QPointF(*x, *y));
    }
    preview->setPlot(points, steps, steps ? QCoreApplication::translate("HydraulicLibrariesWidget", "Pattern step") : libraryHeading(units, columns.at(0)),
                     libraryHeading(units, columns.at(ycol)), units.locale(), empty_text);
}

// Owns only a dialog-local draft. Keep its unit/locale snapshot fixed for the
// lifetime of the modal dialog, so even an external profile/language change
// cannot reinterpret a partly typed value. Labels still retranslate live.
class LibraryTable final : public QTableWidget
{
public:
    explicit LibraryTable(QWidget *parent) : QTableWidget(parent) {}

    void finishEditing()
    {
        // A keyboard shortcut or programmatic Save need not transfer focus.
        QPointer<QWidget> editor = QApplication::focusWidget();
        if (state() != EditingState || !editor || !viewport()->isAncestorOf(editor)) return;
        commitData(editor);
        if (editor) closeEditor(editor, QAbstractItemDelegate::NoHint);
    }
};

class LibraryValuesEditor final : public QWidget
{
public:
    LibraryValuesEditor(int collection, const NumericRows &rows, bool creating, QWidget *parent)
        : QWidget(parent), collection_(collection), columns_(libraryColumns(collection))
    {
        const UnitPresentationContext &active = UnitProfileManager::instance().presentation();
        this->units_.initialize(active.effectiveUnits());
        this->units_.setLocale(active.locale());
        this->units_.setSpecificGravity(active.specificGravity());
        QVBoxLayout *layout = new QVBoxLayout(this);
        layout->setContentsMargins(0, 0, 0, 0);
        this->table_ = new LibraryTable(this);
        this->table_->setObjectName(QStringLiteral("hydraulicLibraryValues"));
        this->table_->setColumnCount(this->columns_.size());
        this->table_->setMinimumHeight(150);
        this->table_->setSelectionBehavior(QAbstractItemView::SelectRows);
        this->table_->setSelectionMode(QAbstractItemView::ExtendedSelection);
        this->table_->horizontalHeader()->setSectionResizeMode(QHeaderView::Interactive);
        this->table_->horizontalHeader()->setStretchLastSection(true);
        this->table_->horizontalHeader()->setDefaultSectionSize(collection == 0 ? 150 : 220);
        this->table_->horizontalHeader()->setMinimumSectionSize(80);
        this->table_->setSortingEnabled(false);
        layout->addWidget(this->table_, 2);
        QHBoxLayout *actions = new QHBoxLayout();
        this->add_ = new QPushButton(this);
        this->remove_ = new QPushButton(this);
        this->add_->setObjectName(QStringLiteral("hydraulicLibraryAddRow"));
        this->remove_->setObjectName(QStringLiteral("hydraulicLibraryRemoveRows"));
        actions->addWidget(this->add_);
        actions->addWidget(this->remove_);
        actions->addStretch();
        layout->addLayout(actions);
        if (collection != 0)
        {
            this->preview_ = new LibraryPreview(this);
            layout->addWidget(this->preview_, 1);
        }
        for (const NumericRow &row : rows) appendRow(this->table_->rowCount(), row);
        if (creating && rows.isEmpty()) appendRow(0, {});
        QObject::connect(this->add_, &QPushButton::clicked, this, [this] {
            this->table_->finishEditing();
            const int index = this->table_->currentRow() < 0 ? this->table_->rowCount() : this->table_->currentRow() + 1;
            appendRow(index, {});
            this->table_->setCurrentCell(index, 0);
            this->table_->editItem(this->table_->item(index, 0));
            refreshPreview();
        });
        QObject::connect(this->remove_, &QPushButton::clicked, this, [this] {
            this->table_->finishEditing();
            QList<int> rows;
            for (const QModelIndex &index : this->table_->selectionModel()->selectedRows()) rows.append(index.row());
            std::sort(rows.begin(), rows.end(), std::greater<int>());
            for (int row : rows) this->table_->removeRow(row);
            refreshPreview();
        });
        QObject::connect(this->table_, &QTableWidget::itemSelectionChanged, this, [this] {
            this->remove_->setEnabled(!this->table_->selectionModel()->selectedRows().isEmpty());
        });
        QObject::connect(this->table_, &QTableWidget::itemChanged, this, [this](QTableWidgetItem *) { refreshPreview(); });
        this->remove_->setEnabled(false);
        LiveUiText::bind(this, [this] { retranslate(); });
    }

    ~LibraryValuesEditor() override
    {
        // The table may emit selection changes during QObject child teardown.
        QObject::disconnect(this->table_, nullptr, this, nullptr);
        QObject::disconnect(this->add_, nullptr, this, nullptr);
        QObject::disconnect(this->remove_, nullptr, this, nullptr);
    }

    void finishEditing() { this->table_->finishEditing(); }

    bool read(NumericRows *rows, QString *error) const
    {
        rows->clear();
        for (int row = 0; row < this->table_->rowCount(); ++row)
        {
            NumericRow values;
            for (int col = 0; col < this->columns_.size(); ++col)
            {
                const QTableWidgetItem *item = this->table_->item(row, col);
                const QString text = item ? item->text().trimmed() : QString();
                const bool optional = this->collection_ == 0 && col > 0;
                if (optional && (text.isEmpty() || text == QStringLiteral("-")))
                {
                    values.append(std::nullopt);
                    continue;
                }
                std::optional<double> value;
                if (item && item->data(Qt::UserRole).isValid() && item->text() == item->data(Qt::UserRole + 1).toString())
                    value = item->data(Qt::UserRole).toDouble(); // exact canonical value, no rounding on an unchanged cell
                else
                {
                    const NumericText::ParseResult parsed = NumericText::parse(text, this->units_.locale());
                    if (parsed.value) value = UnitTablePresentation::toCanonical(this->units_, this->columns_.at(col).quantity, *parsed.value);
                }
                if (!value || !std::isfinite(*value))
                {
                    *error = QCoreApplication::translate("HydraulicLibrariesWidget", "Invalid number in row %1, column %2.").arg(row + 1).arg(col + 1);
                    return false;
                }
                if (this->collection_ == 0 && col == 0 && (*value < 0.0 || *value > std::numeric_limits<int>::max() || std::floor(*value) != *value))
                {
                    *error = QCoreApplication::translate("HydraulicLibrariesWidget", "Invalid non-negative age in row %1.").arg(row + 1);
                    return false;
                }
                if (optional && *value < 0.0)
                {
                    *error = QCoreApplication::translate("HydraulicLibrariesWidget", "Invalid roughness in row %1, column %2.").arg(row + 1).arg(col + 1);
                    return false;
                }
                values.append(value);
            }
            rows->append(values);
        }
        return true;
    }

private:
    QString heading(int col) const
    {
        return libraryHeading(this->units_, this->columns_.at(col));
    }

    void appendRow(int index, const NumericRow &row)
    {
        const QSignalBlocker blocker(this->table_);
        this->table_->insertRow(index);
        for (int col = 0; col < this->columns_.size(); ++col)
        {
            QTableWidgetItem *item = new QTableWidgetItem(QString());
            item->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
            if (col < row.size() && row.at(col))
            {
                const std::optional<double> displayed = UnitTablePresentation::toDisplay(this->units_, this->columns_.at(col).quantity, *row.at(col));
                if (displayed && std::isfinite(*displayed))
                {
                    item->setText(NumericText::localeFor(this->units_.locale(), false).toString(*displayed, 'g', QLocale::FloatingPointShortest));
                    item->setData(Qt::UserRole, *row.at(col));
                    item->setData(Qt::UserRole + 1, item->text());
                }
                else
                    item->setText(QStringLiteral("?")); // invalid conversion must never silently erase a stored optional value
            }
            this->table_->setItem(index, col, item);
        }
    }

    void retranslate()
    {
        QStringList headings;
        for (int col = 0; col < this->columns_.size(); ++col) headings.append(heading(col));
        this->table_->setHorizontalHeaderLabels(headings);
        for (int col = 0; col < headings.size(); ++col) this->table_->horizontalHeaderItem(col)->setToolTip(headings.at(col));
        this->add_->setText(QCoreApplication::translate("HydraulicLibrariesWidget", "Add row"));
        this->remove_->setText(QCoreApplication::translate("HydraulicLibrariesWidget", "Remove selected rows"));
        refreshPreview();
    }

    void refreshPreview()
    {
        if (!this->preview_) return;
        NumericRows rows;
        QString error;
        if (!read(&rows, &error)) rows.clear();
        displayLibraryPlot(this->preview_, this->collection_, rows, this->units_,
                           QCoreApplication::translate("HydraulicLibrariesWidget", "Enter valid values to preview."));
    }

    int collection_;
    QList<LibraryColumn> columns_;
    UnitPresentationContext units_;
    LibraryTable *table_ = nullptr;
    QPushButton *add_ = nullptr;
    QPushButton *remove_ = nullptr;
    LibraryPreview *preview_ = nullptr;
};

template<typename T>
const T *findEntity(const QList<T> &entities, const QUuid &uuid)
{
    for (const T &entity : entities)
        if (entity.uuid == uuid)
            return &entity;
    return nullptr;
}

// Extract canonical values once for both the editable draft and read-only view.
bool readLibraryEntry(const NetworkHydraulicDistribution &network, int collection,
                      const QUuid &uuid, QString &id, QString &comment, NumericRows &data)
{
    switch (collection)
    {
    case 0:
    {
        const HydraulicPipeMaterial *item = findEntity(network.pipe_materials, uuid);
        if (item == nullptr) return false;
        id = item->id;
        comment = item->description;
        data = materialRows(*item);
        break;
    }
    case 1:
    {
        const HydraulicPatternTime *item = findEntity(network.patterns_time, uuid);
        if (item == nullptr) return false;
        id = item->id;
        comment = item->comment;
        for (double multiplier : item->multipliers)
            data.append(NumericRow{multiplier});
        break;
    }
    case 2:
    {
        const HydraulicCurveTankVolume *item = findEntity(network.curves_tank_volume, uuid);
        if (item == nullptr) return false;
        id = item->id;
        comment = item->comment;
        data = pointRows(item->points, &HydraulicCurveTankVolumePoint::water_level_m, &HydraulicCurveTankVolumePoint::volume_m3);
        break;
    }
    case 3:
    {
        const HydraulicCurvePumpHead *item = findEntity(network.curves_pump_head, uuid);
        if (item == nullptr) return false;
        id = item->id;
        comment = item->comment;
        data = pointRows(item->points, &HydraulicCurvePumpHeadPoint::flow_m3_per_h, &HydraulicCurvePumpHeadPoint::head_gain_m);
        break;
    }
    case 4:
    {
        const HydraulicCurvePumpEfficiency *item = findEntity(network.curves_pump_efficiency, uuid);
        if (item == nullptr) return false;
        id = item->id;
        comment = item->comment;
        data = pointRows(item->points, &HydraulicCurvePumpEfficiencyPoint::flow_m3_per_h, &HydraulicCurvePumpEfficiencyPoint::efficiency_percent);
        break;
    }
    case 5:
    {
        const HydraulicCurveValveHeadloss *item = findEntity(network.curves_valve_headloss, uuid);
        if (item == nullptr) return false;
        id = item->id;
        comment = item->comment;
        data = pointRows(item->points, &HydraulicCurveValveHeadlossPoint::flow_m3_per_h, &HydraulicCurveValveHeadlossPoint::head_loss_m);
        break;
    }
    case 6:
    {
        const HydraulicCurveValveCharacteristic *item = findEntity(network.curves_valve_characteristic, uuid);
        if (item == nullptr) return false;
        id = item->id;
        comment = item->comment;
        data = pointRows(item->points, &HydraulicCurveValveCharacteristicPoint::position_percent, &HydraulicCurveValveCharacteristicPoint::relative_flow_percent);
        break;
    }
    case 7:
    {
        const HydraulicCurveGeneric *item = findEntity(network.curves_generic, uuid);
        if (item == nullptr) return false;
        id = item->id;
        comment = item->comment;
        data = pointRows(item->points, &HydraulicCurveGenericPoint::x, &HydraulicCurveGenericPoint::y);
        break;
    }
    default:
        return false;
    }
    return true;
}
} // namespace

QWidget *HydraulicLibraryEditor::createPreview(QWidget *parent)
{
    return new LibraryPreview(parent);
}

void HydraulicLibraryEditor::updatePreview(QWidget *widget, const NetworkHydraulicDistribution &network,
                                           int collection, const QUuid &uuid)
{
    LibraryPreview *preview = dynamic_cast<LibraryPreview *>(widget);
    if (!preview) return;
    const bool plottable = collection >= 1 && collection <= 7;
    preview->setVisible(plottable);
    if (!plottable) return;
    QString id;
    QString comment;
    NumericRows rows;
    const bool found = !uuid.isNull() && readLibraryEntry(network, collection, uuid, id, comment, rows);
    const QString empty_text = found
        ? QCoreApplication::translate("HydraulicLibrariesWidget", "No plottable values.")
        : QCoreApplication::translate("HydraulicLibrariesWidget", "Select a curve or time pattern to preview.");
    preview->setAccessibleName(found ? id : empty_text);
    displayLibraryPlot(preview, collection, rows, UnitProfileManager::instance().presentation(), empty_text);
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
    NumericRows data;
    if (collection < 0 || collection > 7 ||
        (!creating && !readLibraryEntry(network, collection, uuid, id, comment, data)))
        return {};
    const QUuid network_uuid = network.uuid;
    // Contextual editors can be launched from a demand dialog owned by an
    // inspector. Parent the stack dialog to the outer window so destruction of
    // that intermediate editor cannot delete it during the nested event loop.
    QWidget *dialog_parent = parent ? parent->window() : nullptr;
    while (dialog_parent && dialog_parent->parentWidget())
        dialog_parent = dialog_parent->parentWidget()->window();
    QDialog dialog(dialog_parent);
    if (parent && parent != dialog_parent)
        QObject::connect(parent, &QObject::destroyed, &dialog, &QDialog::reject);
    dialog.setObjectName(QStringLiteral("hydraulicLibraryItemDialog"));
    QVBoxLayout *dialog_layout = new QVBoxLayout(&dialog);
    QFormLayout *fields = new QFormLayout();
    QLineEdit *id_edit = new QLineEdit(id, &dialog);
    QPlainTextEdit *comment_edit = new QPlainTextEdit(comment, &dialog);
    LibraryValuesEditor *data_edit = new LibraryValuesEditor(collection, data, creating, &dialog);
    dialog.resize(640, collection == 0 ? 420 : 620);
    id_edit->setObjectName(QStringLiteral("hydraulicLibraryId"));
    comment_edit->setMaximumHeight(80);
    QLabel *id_label = new QLabel(&dialog);
    QLabel *comment_label = new QLabel(&dialog);
    QLabel *values_label = new QLabel(&dialog);
    id_label->setBuddy(id_edit);
    comment_label->setBuddy(comment_edit);
    fields->addRow(id_label, id_edit);
    fields->addRow(comment_label, comment_edit);
    dialog_layout->addLayout(fields);
    dialog_layout->addWidget(values_label);
    dialog_layout->addWidget(data_edit, 1);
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
    // labels in place must not touch any draft fields or validators.
    LiveUiText::bind(&dialog, [&dialog, creating, collection, id_label,
                              comment_label, values_label, hint, references, hydraulic_data, uuid] {
        dialog.setWindowTitle(creating ? QCoreApplication::translate("HydraulicLibrariesWidget", "Add hydraulic library item")
                                       : QCoreApplication::translate("HydraulicLibrariesWidget", "Edit hydraulic library item"));
        id_label->setText(QCoreApplication::translate("HydraulicLibrariesWidget", "ID:"));
        comment_label->setText(collection == 0 ? QCoreApplication::translate("HydraulicLibrariesWidget", "Description:")
                                                : QCoreApplication::translate("HydraulicLibrariesWidget", "Comment:"));
        values_label->setText(collection == 0
            ? QCoreApplication::translate("HydraulicLibrariesWidget", "Roughness by age (leave optional roughness cells empty):")
            : collection == 1 ? QCoreApplication::translate("HydraulicLibrariesWidget", "Time pattern values:")
                              : QCoreApplication::translate("HydraulicLibrariesWidget", "Curve points:"));
        if (!creating)
            references->setText(QCoreApplication::translate("HydraulicLibrariesWidget",
                "Referencing records: %1. Editing this entry affects every reference.")
                .arg(referenceCount(hydraulic_data->networkHydraulicDistribution(), collection, uuid)));
        hint->setText(QCoreApplication::translate("HydraulicLibrariesWidget", "Units and number format are fixed while this editor is open."));
    });
    QObject::connect(hydraulic_data, &HydraulicData::signalNetworkLoaded, &dialog, &QDialog::reject);
    QObject::connect(hydraulic_data, &HydraulicData::signalLogicalEditCaptureChanged, &dialog,
                     [&dialog](bool enabled) { if (!enabled) dialog.reject(); });
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, [hydraulic_data, &dialog, id_edit,
                                                             comment_edit, data_edit,
                                                             collection, creating, uuid, create, network_uuid, id, comment, data]()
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
        QString current_id;
        QString current_comment;
        NumericRows current_rows;
        // Do not overwrite another edit made while this modal draft was open.
        if (current.uuid != network_uuid || (!creating &&
            (!readLibraryEntry(current, collection, uuid, current_id, current_comment, current_rows) ||
             current_id != id || current_comment != comment || current_rows != data)))
        {
            QMessageBox::warning(&dialog, QCoreApplication::translate("HydraulicLibrariesWidget", "Cannot save library item"),
                QCoreApplication::translate("HydraulicLibrariesWidget", "The library entry or network changed while this editor was open. Reopen the editor to continue."));
            dialog.reject();
            return;
        }
        const QString description = comment_edit->toPlainText();
        data_edit->finishEditing();
        NumericRows content;
        QString error;
        if (!data_edit->read(&content, &error))
        {
            QMessageBox::warning(&dialog, QCoreApplication::translate("HydraulicLibrariesWidget", "Cannot save library item"), error);
            return;
        }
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
            assignMaterial(content, &entity);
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
            for (const NumericRow &row : content)
                entity.multipliers.append(*row.at(0));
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
            assignPoints(content, &entity.points, &HydraulicCurveTankVolumePoint::water_level_m,
                         &HydraulicCurveTankVolumePoint::volume_m3);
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
            assignPoints(content, &entity.points, &HydraulicCurvePumpHeadPoint::flow_m3_per_h,
                         &HydraulicCurvePumpHeadPoint::head_gain_m);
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
            assignPoints(content, &entity.points, &HydraulicCurvePumpEfficiencyPoint::flow_m3_per_h,
                         &HydraulicCurvePumpEfficiencyPoint::efficiency_percent);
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
            assignPoints(content, &entity.points, &HydraulicCurveValveHeadlossPoint::flow_m3_per_h,
                         &HydraulicCurveValveHeadlossPoint::head_loss_m);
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
            assignPoints(content, &entity.points, &HydraulicCurveValveCharacteristicPoint::position_percent,
                         &HydraulicCurveValveCharacteristicPoint::relative_flow_percent);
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
            assignPoints(content, &entity.points, &HydraulicCurveGenericPoint::x,
                         &HydraulicCurveGenericPoint::y);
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
