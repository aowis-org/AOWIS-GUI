#include "drainage/storm_editor_panel.h"

#include "drainage/rainfall_selection_panel.h"
#include "drainage/storm_selector.h"
#include "drainage/storm_store.h"

#include <QCheckBox>
#include <QComboBox>
#include <QEvent>
#include <QGridLayout>
#include <QGroupBox>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QMessageBox>
#include <QProgressBar>
#include <QPushButton>
#include <QScopedValueRollback>
#include <QStringList>
#include <QVBoxLayout>

#include <cmath>

namespace
{
// Finer steps where the difference matters; the server takes 1 to 64.
constexpr int GridCoarsenings[] = {1, 2, 3, 4, 6, 10, 20, 30, 60};
constexpr int ProgressSteps = 1000;
}

StormEditorPanel::StormEditorPanel(StormStore *storms, QWidget *parent)
    : QWidget(parent), storms(storms)
{
    buildUi();
    connectControls();
    retranslate();
    refresh();
}

void StormEditorPanel::buildUi()
{
    QVBoxLayout *layout = new QVBoxLayout(this);
    layout->setContentsMargins(4, 4, 4, 4);

    this->storm_group = new QGroupBox(this);
    QGridLayout *storm_layout = new QGridLayout(this->storm_group);
    this->selector = new StormSelector(this->storms, StormSelector::Offer::All, this->storm_group);
    this->selector->setObjectName(QStringLiteral("stormSelector"));
    this->name = new QLineEdit(this->storm_group);
    this->name->setObjectName(QStringLiteral("stormName"));
    this->name->setMaxLength(128);
    this->new_button = new QPushButton(this->storm_group);
    this->new_button->setObjectName(QStringLiteral("stormNew"));
    this->duplicate_button = new QPushButton(this->storm_group);
    this->duplicate_button->setObjectName(QStringLiteral("stormDuplicate"));
    this->delete_button = new QPushButton(this->storm_group);
    this->delete_button->setObjectName(QStringLiteral("stormDelete"));
    this->problem = new QLabel(this->storm_group);
    this->problem->setObjectName(QStringLiteral("stormProblem"));
    this->problem->setWordWrap(true);
    this->problem->setTextFormat(Qt::PlainText);
    storm_layout->addWidget(this->selector, 0, 0, 1, 2);
    storm_layout->addWidget(this->new_button, 1, 0, 1, 2);
    storm_layout->addWidget(this->name, 2, 0, 1, 2);
    storm_layout->addWidget(this->duplicate_button, 3, 0);
    storm_layout->addWidget(this->delete_button, 3, 1);
    storm_layout->addWidget(this->problem, 4, 0, 1, 2);
    layout->addWidget(this->storm_group);

    this->rain = new RainfallSelectionPanel(this);
    layout->addWidget(this->rain);

    this->calculation_group = new QGroupBox(this);
    QVBoxLayout *calculation_layout = new QVBoxLayout(this->calculation_group);
    this->grid_label = new QLabel(this->calculation_group);
    this->grid = new QComboBox(this->calculation_group);
    this->grid->setObjectName(QStringLiteral("stormGrid"));
    this->grid_label->setBuddy(this->grid);
    this->estimate = new QLabel(this->calculation_group);
    this->estimate->setObjectName(QStringLiteral("stormEstimate"));
    this->estimate->setWordWrap(true);
    this->estimate->setTextFormat(Qt::PlainText);
    this->calculate_button = new QPushButton(this->calculation_group);
    this->calculate_button->setObjectName(QStringLiteral("stormCalculate"));
    this->abort_button = new QPushButton(this->calculation_group);
    this->abort_button->setObjectName(QStringLiteral("stormAbort"));
    this->progress = new QProgressBar(this->calculation_group);
    this->progress->setObjectName(QStringLiteral("stormProgress"));
    this->status = new QLabel(this->calculation_group);
    this->status->setObjectName(QStringLiteral("stormStatus"));
    this->status->setWordWrap(true);
    this->status->setTextFormat(Qt::PlainText);
    this->show_result = new QCheckBox(this->calculation_group);
    this->show_result->setObjectName(QStringLiteral("stormShowResult"));
    this->show_result->setChecked(true);
    calculation_layout->addWidget(this->grid_label);
    calculation_layout->addWidget(this->grid);
    calculation_layout->addWidget(this->calculate_button);
    calculation_layout->addWidget(this->progress);
    calculation_layout->addWidget(this->abort_button);
    calculation_layout->addWidget(this->estimate);
    calculation_layout->addWidget(this->status);
    calculation_layout->addWidget(this->show_result);
    layout->addWidget(this->calculation_group);
    layout->addStretch();
}

void StormEditorPanel::connectControls()
{
    connect(this->storms, &StormStore::changed, this, &StormEditorPanel::refresh);
    connect(this->storms, &StormStore::created, this, [this]
    {
        this->name->setFocus();
        this->name->selectAll();
    });
    connect(this->selector, &StormSelector::picked, this, &StormEditorPanel::stormPicked);
    connect(this->new_button, &QPushButton::clicked, this->storms, &StormStore::create);
    connect(this->duplicate_button, &QPushButton::clicked, this->storms, &StormStore::duplicate);
    connect(this->delete_button, &QPushButton::clicked, this, &StormEditorPanel::askToDelete);
    connect(this->name, &QLineEdit::editingFinished, this, &StormEditorPanel::saveName);
    connect(this->calculate_button, &QPushButton::clicked, this->storms, &StormStore::calculate);
    connect(this->grid, &QComboBox::activated, this, [this](int index)
    {
        this->storms->edit(stormGridChange(this->grid->itemData(index).toInt()));
    });
    connect(this->abort_button, &QPushButton::clicked, this->storms, &StormStore::cancelCalculation);
    connect(this->show_result, &QCheckBox::toggled, this, &StormEditorPanel::resultWantedChanged);

    connect(this->rain, &RainfallSelectionPanel::areaChanged, this, [this]
    {
        const Storm *storm = this->storms->selected();
        const RainfallArea::Selection &area = this->rain->selection();
        if (!this->filling && storm != nullptr && !area.dragging() && area.completed() != storm->ring)
            this->storms->edit(stormAreaChange(area.completed()));
    });
    const auto valid = [this]
    {
        return !this->filling
            && Rainfall::validate(this->rain->parameters()) == Rainfall::ParameterError::None;
    };
    connect(this->rain, &RainfallSelectionPanel::rainChanged, this, [this, valid]
    {
        if (valid())
            this->storms->edit(stormRainChange(this->rain->parameters()));
    });
    connect(this->rain, &RainfallSelectionPanel::runoffChanged, this, [this, valid]
    {
        if (valid())
            this->storms->edit(stormRunoffChange(this->rain->parameters()));
    });
}

bool StormEditorPanel::resultWanted() const
{
    return this->show_result->isChecked();
}

void StormEditorPanel::saveName()
{
    const Storm *storm = this->storms->selected();
    if (storm == nullptr || storm->id != this->shown_id)
        return;
    const QString text = this->name->text().trimmed();
    if (text.isEmpty())
        this->name->setText(storm->name);
    else if (text != storm->name)
        this->storms->edit({{QStringLiteral("name"), text}});
    this->name->setModified(false);
}

void StormEditorPanel::askToDelete()
{
    const Storm *storm = this->storms->selected();
    if (storm == nullptr)
        return;
    QMessageBox *box = new QMessageBox(QMessageBox::Warning, tr("Delete storm?"),
        tr("“%1” and its calculated result will be deleted from the Hydrology server. This cannot be undone.")
            .arg(storm->name), QMessageBox::NoButton, this);
    box->setAttribute(Qt::WA_DeleteOnClose);
    box->setTextFormat(Qt::PlainText);
    const QPushButton *confirm = box->addButton(tr("Delete"), QMessageBox::DestructiveRole);
    QPushButton *cancel = box->addButton(QMessageBox::Cancel);
    box->setDefaultButton(cancel);
    box->setEscapeButton(cancel);
    connect(confirm, &QPushButton::clicked, this, [this, id = storm->id]
    {
        if (this->storms->selectedId() == id)
            this->storms->removeSelected();
    });
    box->open();
}

// --- Texts and control states -----------------------------------------------------

void StormEditorPanel::retranslate()
{
    this->storm_group->setTitle(tr("Storm"));
    this->name->setPlaceholderText(tr("Name"));
    this->name->setAccessibleName(tr("Name"));
    this->new_button->setText(tr("New storm"));
    this->duplicate_button->setText(tr("Duplicate"));
    this->delete_button->setText(tr("Delete"));
    this->calculation_group->setTitle(tr("Calculation"));
    this->calculate_button->setText(tr("Calculate"));
    // The static solver uses an open analysis envelope, not an entire watershed.
    this->calculate_button->setToolTip(tr("Static standing-water simulation. The terrain domain extends around the rainfall area; runoff may leave the domain."));
    this->grid_label->setText(tr("Cell size"));
    this->grid->setToolTip(tr("Larger cells average the terrain. They make very large areas fast enough, but narrow valleys and dams disappear."));
    this->abort_button->setText(tr("Abort"));
    this->show_result->setText(tr("Show result on map"));
    this->show_result->setToolTip(tr("Choose the quantity and colours in the map legend."));
}

void StormEditorPanel::refresh()
{
    const QScopedValueRollback<bool> guard(this->filling, true);
    const QString unavailable = this->storms->unavailableText();
    const Storm *storm = this->storms->selected();
    const bool ready = unavailable.isEmpty();

    if (storm != nullptr)
    {
        // A name being typed is not overwritten, except by another storm's.
        if (storm->id != this->shown_id || !this->name->isModified())
            this->name->setText(storm->name);
        this->rain->setParameters(storm->parameters);
    }
    this->shown_id = storm != nullptr ? storm->id : QString();
    // Without a storm there is nothing on the map to edit.
    this->rain->setArea(storm != nullptr ? storm->ring : RainfallArea::Ring());
    if (storm == nullptr && this->rain->selection().mode() != RainfallArea::Mode::Idle)
        this->rain->selection().stop();

    this->new_button->setEnabled(ready && this->storms->listed());
    for (QWidget *widget : {static_cast<QWidget *>(this->name),
                            static_cast<QWidget *>(this->duplicate_button),
                            static_cast<QWidget *>(this->delete_button),
                            static_cast<QWidget *>(this->rain),
                            static_cast<QWidget *>(this->calculation_group)})
    {
        widget->setVisible(storm != nullptr);
        widget->setEnabled(ready);
    }
    const QString text = ready ? this->storms->error() : unavailable;
    this->problem->setText(text);
    this->problem->setVisible(!text.isEmpty());
    refreshCalculation(storm);
}

void StormEditorPanel::refreshCalculation(const Storm *storm)
{
    if (storm == nullptr)
        return;
    const bool calculating = storm->state == Storm::State::Calculating;
    const StormEstimate *expected = this->storms->estimate();
    const bool fits = expected == nullptr || expected->obstacle == StormEstimate::Obstacle::None;
    refreshGrid(storm->grid_coarsening);
    this->estimate->setText(expected != nullptr ? stormEstimateText(*expected) : QString());
    this->estimate->setVisible(expected != nullptr);
    this->calculate_button->setVisible(!calculating);
    this->calculate_button->setEnabled(storm->state != Storm::State::Ready
                                       && missingText(*storm).isEmpty() && fits);
    this->abort_button->setVisible(calculating);
    // Without a percentage the bar only shows that something is going on.
    this->progress->setRange(0, storm->progress ? ProgressSteps : 0);
    this->progress->setTextVisible(storm->progress.has_value());
    if (storm->progress)
        this->progress->setValue(int(std::lround(*storm->progress * ProgressSteps)));
    this->progress->setVisible(calculating);
    this->status->setText(statusText(*storm));
    this->show_result->setVisible(storm->result.has_value());
}

void StormEditorPanel::refreshGrid(int coarsening)
{
    // An open list is not rebuilt under the mouse.
    if (this->grid->count() == 0)
    {
        for (const int choice : GridCoarsenings)
            this->grid->addItem(QString(), choice);
    }
    // Other clients can choose something in between.
    if (this->grid->findData(coarsening) < 0)
        this->grid->addItem(QString(), coarsening);
    for (int index = 0; index < this->grid->count(); ++index)
    {
        const int choice = this->grid->itemData(index).toInt();
        const QString metres = tr("≈ %1 m").arg(choice * StormNativeCellMetres);
        const QString text = choice == 1 ? tr("%1 (finest)").arg(metres) : metres;
        if (this->grid->itemText(index) != text)
            this->grid->setItemText(index, text);
    }
    this->grid->setCurrentIndex(this->grid->findData(coarsening));
}

QString StormEditorPanel::missingText(const Storm &storm) const
{
    if (!storm.has_area)
        return tr("Draw a rainfall area to calculate this storm.");
    if (Rainfall::validate(storm.parameters) != Rainfall::ParameterError::None)
        return tr("Correct the rainfall parameters to calculate this storm.");
    return QString();
}

QString StormEditorPanel::statusText(const Storm &storm) const
{
    QStringList lines;
    switch (storm.state)
    {
    case Storm::State::NotCalculated:
        lines << missingText(storm);
        if (lines.last().isEmpty())
            lines << tr("Not calculated yet.");
        break;
    case Storm::State::Calculating:
        lines << stormStageText(storm) << stormRemainingText(storm);
        if (storm.result)
            lines << tr("The map shows the previous result.");
        break;
    case Storm::State::Ready:
        lines << tr("Calculated: %1").arg(locale().toString(
            storm.result ? storm.result->calculated_at.toLocalTime() : QDateTime(), QLocale::ShortFormat));
        break;
    case Storm::State::Outdated:
        lines << tr("The storm has changed since it was calculated. The dashed outline shows the calculated area where it differs.")
              << missingText(storm);
        break;
    case Storm::State::Failed:
        lines << stormFailureText(storm) << missingText(storm);
        break;
    }
    if (storm.has_area && storm.ring.empty())
        lines << tr("This area has several parts or holes and cannot be edited here. Drawing a new one replaces it.");
    lines.removeAll(QString());
    return lines.join(QLatin1Char('\n'));
}

void StormEditorPanel::changeEvent(QEvent *event)
{
    QWidget::changeEvent(event);
    if (event->type() == QEvent::LanguageChange && this->show_result != nullptr)
    {
        retranslate();
        refresh();
    }
}
