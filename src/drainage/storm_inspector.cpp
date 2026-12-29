#include "drainage/storm_inspector.h"

#include "drainage/drainage_basin.h"
#include "drainage/drainage_marker_hint.h"
#include "drainage/drainage_style.h"
#include "drainage/rainfall_heatmap.h"
#include "drainage/rainfall_parameters_panel.h"
#include "drainage/rainfall_reliability.h"
#include "drainage/rainfall_result_geometry.h"
#include "drainage/storm_result_view.h"
#include "drainage/storm_store.h"
#include "map/core/map_snap_slider.h"

#include <QComboBox>
#include <QEvent>
#include <QGroupBox>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QMessageBox>
#include <QProgressBar>
#include <QPushButton>
#include <QScopedValueRollback>
#include <QScrollArea>
#include <QStringList>
#include <QVBoxLayout>

#include <array>
#include <cmath>
#include <numbers>

namespace
{
// Finer steps where the difference matters; the server takes 1 to 64.
constexpr int GridCoarsenings[] = {1, 2, 3, 4, 6, 10, 20, 30, 60};
constexpr int ProgressSteps = 1000;
constexpr double MetresPerDegree = 111195.08;

QLabel *createTextLabel(const QString &object_name, QWidget *parent)
{
    QLabel *label = new QLabel(parent);
    label->setObjectName(object_name);
    label->setWordWrap(true);
    label->setTextFormat(Qt::PlainText);
    label->setTextInteractionFlags(Qt::TextSelectableByMouse);
    return label;
}

// Rounded, because further digits of a modelled volume mean nothing.
double threeDigits(double value)
{
    if (!(value > 0.0))
        return 0.0;
    const double unit = std::pow(10.0, std::floor(std::log10(value)) - 2.0);
    return std::round(value / unit) * unit;
}

// Metres from the clicked cell to the one that was taken instead.
double snapDistance(const Rainfall::DepthGeometry &grid, double latitude, const Rainfall::Cell &offset)
{
    return MetresPerDegree * std::hypot(
        offset.x * grid.step_lon * std::cos(latitude * std::numbers::pi / 180.0), offset.y * grid.step_lat);
}

void setTextOrHide(QLabel *label, const QString &text)
{
    label->setText(text);
    label->setVisible(!text.isEmpty());
}
}

StormInspector::StormInspector(StormStore *storms, StormResultView *view, QWidget *parent)
    : QWidget(parent), storms(storms), view(view)
{
    buildUi();
    connectControls();
    retranslate();
    refresh();
}

void StormInspector::buildUi()
{
    QVBoxLayout *outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    QScrollArea *scroll = new QScrollArea(this);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidgetResizable(true);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    outer->addWidget(scroll);
    this->content = new QWidget(scroll);
    scroll->setWidget(this->content);
    QVBoxLayout *layout = new QVBoxLayout(this->content);
    layout->setContentsMargins(6, 6, 6, 6);

    this->name_label = new QLabel(this->content);
    this->name = new QLineEdit(this->content);
    this->name->setObjectName(QStringLiteral("stormName"));
    this->name->setMaxLength(128);
    this->name_label->setBuddy(this->name);
    layout->addWidget(this->name_label);
    layout->addWidget(this->name);
    this->place = createTextLabel(QStringLiteral("stormPlace"), this->content);
    layout->addWidget(this->place);

    this->cell_group = new QGroupBox(this->content);
    QVBoxLayout *cell_layout = new QVBoxLayout(this->cell_group);
    this->marker_hint = createTextLabel(QStringLiteral("stormMarkerHint"), this->cell_group);
    this->cell = createTextLabel(QStringLiteral("stormCell"), this->cell_group);
    this->basin_button = new QPushButton(this->cell_group);
    this->basin_button->setObjectName(QStringLiteral("stormBasin"));
    this->basin_progress = new QProgressBar(this->cell_group);
    this->basin_progress->setObjectName(QStringLiteral("stormBasinProgress"));
    this->basin_progress->setRange(0, 0);
    this->basin_progress->setTextVisible(false);
    this->basin = createTextLabel(QStringLiteral("stormBasinText"), this->cell_group);
    this->basin_strength_label = new QLabel(this->cell_group);
    this->basin_strength = new MapSnapSlider(DrainageStyle::MinimumBasinStrength, DrainageStyle::MaximumBasinStrength,
                                             DrainageStyle::DefaultBasinStrength, QString(), QStringLiteral(" %"),
                                             this->cell_group);
    this->basin_strength->setObjectName(QStringLiteral("stormBasinStrength"));
    this->basin_strength_label->setBuddy(this->basin_strength);
    cell_layout->addWidget(this->marker_hint);
    cell_layout->addWidget(this->cell);
    cell_layout->addWidget(this->basin_button);
    cell_layout->addWidget(this->basin_progress);
    cell_layout->addWidget(this->basin);
    cell_layout->addWidget(this->basin_strength_label);
    cell_layout->addWidget(this->basin_strength);
    layout->addWidget(this->cell_group);

    this->reliability_group = new QGroupBox(this->content);
    this->reliability_group->setObjectName(QStringLiteral("stormReliabilityGroup"));
    QVBoxLayout *reliability_layout = new QVBoxLayout(this->reliability_group);
    this->reliability = createTextLabel(QStringLiteral("stormReliability"), this->reliability_group);
    reliability_layout->addWidget(this->reliability);
    layout->addWidget(this->reliability_group);

    this->rain = new RainfallParametersPanel(this->content);
    layout->addWidget(this->rain);

    this->calculation_group = new QGroupBox(this->content);
    QVBoxLayout *calculation_layout = new QVBoxLayout(this->calculation_group);
    this->grid_label = new QLabel(this->calculation_group);
    this->grid = new QComboBox(this->calculation_group);
    this->grid->setObjectName(QStringLiteral("stormGrid"));
    this->grid_label->setBuddy(this->grid);
    this->estimate = createTextLabel(QStringLiteral("stormEstimate"), this->calculation_group);
    this->calculate_button = new QPushButton(this->calculation_group);
    this->calculate_button->setObjectName(QStringLiteral("stormCalculate"));
    this->abort_button = new QPushButton(this->calculation_group);
    this->abort_button->setObjectName(QStringLiteral("stormAbort"));
    this->progress = new QProgressBar(this->calculation_group);
    this->progress->setObjectName(QStringLiteral("stormProgress"));
    this->status = createTextLabel(QStringLiteral("stormStatus"), this->calculation_group);
    calculation_layout->addWidget(this->grid_label);
    calculation_layout->addWidget(this->grid);
    calculation_layout->addWidget(this->estimate);
    calculation_layout->addWidget(this->calculate_button);
    calculation_layout->addWidget(this->progress);
    calculation_layout->addWidget(this->abort_button);
    calculation_layout->addWidget(this->status);
    layout->addWidget(this->calculation_group);

    this->result_group = new QGroupBox(this->content);
    QVBoxLayout *result_layout = new QVBoxLayout(this->result_group);
    this->details = createTextLabel(QStringLiteral("stormResultDetails"), this->result_group);
    result_layout->addWidget(this->details);
    layout->addWidget(this->result_group);
    layout->addStretch();
}

void StormInspector::connectControls()
{
    connect(this->storms, &StormStore::changed, this, &StormInspector::refresh);
    connect(this->view, &StormResultView::heatmapChanged, this, &StormInspector::refreshResult);
    connect(this->view, &StormResultView::toolsChanged, this, &StormInspector::refreshResult);
    connect(this->name, &QLineEdit::editingFinished, this, &StormInspector::saveName);
    connect(this->calculate_button, &QPushButton::clicked, this, &StormInspector::calculateClicked);
    connect(this->storms, &StormStore::chunksNeeded, this, &StormInspector::askForChunks);
    connect(this->abort_button, &QPushButton::clicked, this->storms, &StormStore::cancelCalculation);
    connect(this->basin_button, &QPushButton::clicked, this, &StormInspector::basinClicked);
    connect(this->basin_strength, &QSlider::valueChanged, this->view,
            [this] { this->view->setBasinStrength(this->basin_strength->activeValue()); });
    connect(this->grid, &QComboBox::activated, this, [this](int index)
    {
        this->storms->edit(stormGridChange(this->grid->itemData(index).toInt()));
    });
    const auto edited = [this]
    {
        return this->editable && !this->filling
            && Rainfall::validate(this->rain->parameters()) == Rainfall::ParameterError::None;
    };
    connect(this->rain, &RainfallParametersPanel::rainChanged, this, [this, edited]
    {
        if (edited())
            this->storms->edit(stormRainChange(this->rain->parameters()));
    });
    connect(this->rain, &RainfallParametersPanel::runoffChanged, this, [this, edited]
    {
        if (edited())
            this->storms->edit(stormRunoffChange(this->rain->parameters()));
    });
}

void StormInspector::setEditable(bool editable)
{
    if (this->editable == editable)
        return;
    // A name being typed is saved, like when clicking elsewhere.
    if (this->editable && this->name->isModified())
        saveName();
    this->editable = editable;
    refresh();
}

void StormInspector::focusName()
{
    this->name->setFocus();
    this->name->selectAll();
}

void StormInspector::saveName()
{
    const Storm *storm = this->storms->selected();
    if (!this->editable || storm == nullptr || storm->id != this->shown_id)
        return;
    const QString text = this->name->text().trimmed();
    if (text.isEmpty())
        this->name->setText(storm->name);
    else if (text != storm->name)
        this->storms->edit({{QStringLiteral("name"), text}});
    this->name->setModified(false);
}

// --- Texts and control states -----------------------------------------------------

void StormInspector::retranslate()
{
    this->name_label->setText(tr("Name"));
    this->cell_group->setTitle(tr("Cell"));
    this->reliability_group->setTitle(tr("How reliable is this?"));
    this->calculation_group->setTitle(tr("Calculation"));
    this->calculate_button->setText(tr("Calculate"));
    // The static solver uses an open analysis envelope, not an entire watershed.
    this->calculate_button->setToolTip(tr("Static standing-water simulation. The terrain domain extends around the rainfall area; runoff may leave the domain."));
    this->grid_label->setText(tr("Cell size"));
    this->grid->setToolTip(tr("Larger cells average the terrain. They make very large areas fast enough, but narrow valleys and dams disappear."));
    this->abort_button->setText(tr("Abort"));
    this->result_group->setTitle(tr("Result"));
    this->basin_strength_label->setText(tr("Drainage basin on the map"));
    this->basin_strength->setAccessibleName(tr("Drainage basin on the map"));
    this->basin_strength->setDescription(tr("How strongly the basin is tinted and how wide its border is."));
}

void StormInspector::refresh()
{
    const QScopedValueRollback<bool> guard(this->filling, true);
    const Storm *storm = this->storms->selected();
    this->content->setVisible(storm != nullptr);
    this->content->setEnabled(this->storms->unavailableText().isEmpty());
    if (storm == nullptr)
    {
        this->shown_id.clear();
        return;
    }
    // A name being typed is not overwritten, except by another storm's.
    if (storm->id != this->shown_id || !this->name->isModified())
        this->name->setText(storm->name);
    this->shown_id = storm->id;
    const QString place_text = stormPlaceText(*storm);
    setTextOrHide(this->place, place_text.isEmpty() ? QString() : tr("Stored in: %1").arg(place_text));
    // Nothing can be saved in a place that is not there.
    const bool changeable = this->editable && storm->state != Storm::State::Unavailable;
    this->name->setReadOnly(!changeable);
    // The Monitor shows a result, so it names the settings of that result.
    const bool calculated = !this->editable && storm->result && storm->result->parameters;
    this->rain->setParameters(calculated ? *storm->result->parameters : storm->parameters);
    this->rain->setReadOnly(!changeable);
    this->grid->setEnabled(changeable);
    refreshCalculation(*storm);
    refreshResult();
}

void StormInspector::refreshResult()
{
    // Cells and result belong to the Monitor.
    this->cell_group->setVisible(!this->editable && this->view->inspectable());
    if (!this->cell_group->isHidden())
    {
        this->marker_hint->setText(this->view->inspecting() ? DrainageMarkerHint::moveText()
                                                            : DrainageMarkerHint::setText());
        setTextOrHide(this->cell, cellText());
        refreshBasin();
    }
    const QString reliability_text = reliabilityText();
    this->reliability->setText(reliability_text);
    this->reliability_group->setVisible(!this->editable && this->view->hasResult()
                                        && !reliability_text.isEmpty());
    QStringList lines{heatmapText(), gridText()};
    lines.removeAll(QString());
    this->details->setText(lines.join(QLatin1Char('\n')));
    this->result_group->setVisible(!this->editable && this->view->hasResult() && !lines.isEmpty());
}

void StormInspector::refreshBasin()
{
    using State = DrainageBasin::State;
    const DrainageBasin &shown = this->view->drainageBasin();
    const RainfallResultTools &tools = this->view->resultTools();
    const bool terrain = tools.inspected && tools.selected && tools.area.value_or(0.0) > 0.0;
    const bool own = tools.selected && shown.isOutlet(*tools.selected);
    const bool running = own && shown.state() == State::Running;
    this->basin_button->setVisible(terrain && !(own && shown.state() == State::Shown));
    this->basin_button->setEnabled(shown.supported());
    this->basin_button->setText(running ? tr("Abort") : tr("Show drainage basin"));
    this->basin_button->setToolTip(shown.supported()
        ? tr("Outlines everything that drains to this cell.")
        : tr("This Hydrology server is too old to outline basins. Please update AOWIS-SERVER-HYDROLOGY."));
    this->basin_progress->setVisible(terrain && running);
    setTextOrHide(this->basin, terrain && own ? basinText() : QString());
    // Also for the basin of a cell that was clicked before.
    this->basin_strength_label->setVisible(shown.state() == State::Shown);
    this->basin_strength->setVisible(shown.state() == State::Shown);
    this->basin_strength->setActiveValue(this->view->basinStrength());
}

void StormInspector::basinClicked()
{
    using State = DrainageBasin::State;
    const DrainageBasin &shown = this->view->drainageBasin();
    const std::optional<Rainfall::Cell> &selected = this->view->resultTools().selected;
    const bool own = selected && shown.isOutlet(*selected);
    if (own && shown.state() == State::Running)
        this->view->clearBasin();
    else
        this->view->outlineBasin();
}

void StormInspector::refreshCalculation(const Storm &storm)
{
    const bool calculating = storm.state == Storm::State::Calculating;
    const StormEstimate *expected = this->storms->estimate();
    const bool fits = expected == nullptr || expected->feasible();
    refreshGrid(this->editable || !storm.result ? storm.grid_coarsening : storm.result->grid_coarsening);
    this->estimate->setText(expected != nullptr ? stormEstimateText(*expected) : QString());
    this->estimate->setVisible(this->editable && expected != nullptr);
    this->calculate_button->setVisible(this->editable && !calculating);
    this->calculate_button->setEnabled(storm.state != Storm::State::Ready
                                       && missingText(storm).isEmpty() && fits);
    this->abort_button->setVisible(this->editable && calculating);
    // Without a percentage the bar only shows that something is going on.
    this->progress->setRange(0, storm.progress ? ProgressSteps : 0);
    this->progress->setTextVisible(storm.progress.has_value());
    if (storm.progress)
        this->progress->setValue(int(std::lround(*storm.progress * ProgressSteps)));
    this->progress->setVisible(calculating);
    setTextOrHide(this->status, this->editable ? editorStatusText(storm) : monitorStatusText(storm));
}

void StormInspector::calculateClicked()
{
    const StormEstimate *expected = this->storms->estimate();
    if (expected != nullptr && expected->needsChunks())
        askForChunks();
    else
        this->storms->calculate();
}

void StormInspector::askForChunks()
{
    const StormEstimate *expected = this->storms->estimate();
    // The Monitor has an inspector as well.
    if (!this->editable || !isVisible() || expected == nullptr)
        return;
    QMessageBox *box = new QMessageBox(QMessageBox::Question, tr("Calculate in chunks?"),
        stormChunksQuestion(*expected), QMessageBox::NoButton, this);
    box->setAttribute(Qt::WA_DeleteOnClose);
    box->setTextFormat(Qt::PlainText);
    const QPushButton *confirm = box->addButton(tr("Calculate in chunks"), QMessageBox::AcceptRole);
    QPushButton *cancel = box->addButton(QMessageBox::Cancel);
    box->setDefaultButton(cancel);
    box->setEscapeButton(cancel);
    connect(confirm, &QPushButton::clicked, this, [this, id = this->storms->selectedId()]
    {
        if (this->storms->selectedId() == id)
            this->storms->calculate(true);
    });
    box->open();
}

void StormInspector::refreshGrid(int coarsening)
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

QString StormInspector::missingText(const Storm &storm) const
{
    if (const QString problem = stormPlaceProblemText(storm); !problem.isEmpty())
        return problem;
    if (!storm.has_area)
        return tr("Draw a rainfall area to calculate this storm.");
    if (Rainfall::validate(storm.parameters) != Rainfall::ParameterError::None)
        return tr("Correct the rainfall parameters to calculate this storm.");
    return QString();
}

QString StormInspector::editorStatusText(const Storm &storm) const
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
            storm.result ? storm.result->calculated_at.toLocalTime() : QDateTime(), QLocale::ShortFormat))
              << stormPlaceProblemText(storm);
        break;
    case Storm::State::Outdated:
        lines << tr("The storm has changed since it was calculated. The dashed outline shows the calculated area where it differs.")
              << missingText(storm);
        break;
    case Storm::State::Failed:
        lines << stormFailureText(storm) << missingText(storm);
        break;
    case Storm::State::Unavailable:
        lines << stormPlaceProblemText(storm);
        break;
    }
    if (storm.has_area && storm.ring.empty())
        lines << tr("This area has several parts or holes and cannot be edited here. Drawing a new one replaces it.");
    lines.removeAll(QString());
    return lines.join(QLatin1Char('\n'));
}

QString StormInspector::monitorStatusText(const Storm &storm) const
{
    QStringList lines;
    if (storm.state == Storm::State::Calculating)
        lines << stormStageText(storm) << stormRemainingText(storm);
    else if (storm.state == Storm::State::Failed)
        lines << stormFailureText(storm);
    if (!storm.result)
    {
        lines << stormPlaceProblemText(storm);
        if (storm.state == Storm::State::NotCalculated)
            lines << tr("This storm is not calculated yet. Calculate it in the Drainage Editor.");
        lines.removeAll(QString());
        return lines.join(QLatin1Char('\n'));
    }
    lines << tr("Calculated: %1").arg(locale().toString(
        storm.result->calculated_at.toLocalTime(), QLocale::ShortFormat));
    if (storm.state == Storm::State::Outdated)
        lines << tr("The storm has been edited since. Shown are the values it was calculated with. Calculate it again in the Drainage Editor.");
    if (storm.result->verifying)
        lines << tr("The server is checking the saved result…");
    if (!storm.result->depth_available)
        lines << tr("No water-depth raster is available for this model outcome.");
    if (storm.result->allocation_assumed)
        lines << tr("Pond allocation is conditional on the static model.");
    lines.removeAll(QString());
    return lines.join(QLatin1Char('\n'));
}

QString StormInspector::heatmapText() const
{
    const Rainfall::LegendState state = this->view->legendState();
    if (!state.quantity)
        return QString();
    const QString title = Rainfall::quantityTitle(*state.quantity, state.per_node);
    if (state.raster == nullptr)
        return state.download == Rainfall::LegendState::Download::Preparing
            ? tr("The server is calculating: %1").arg(title)
            : state.download == Rainfall::LegendState::Download::Running
            ? tr("Downloading %1: %2%").arg(title).arg(state.download_percent) : QString();
    QStringList lines{tr("Global maximum — %1: %2").arg(
        title, locale().toString(double(state.raster->maximum()), 'g', 6))};
    if (state.raster->hasNativeNodeDepths())
        lines << (state.style.mode == Rainfall::DepthDisplayMode::Smooth
            ? tr("Smooth heatmap: visual interpolation and edge fading only; overview uses maxima. Inspect a DEM node for its exact value.")
            : tr("Native mesh heatmap: interpolated node depths; overview uses maxima. Inspect a DEM node for its exact value."));
    else if (state.raster->cornerMaximumDisplay())
        lines << tr("Native mesh heatmap: maximum of four corner results per quad. Inspect a DEM node for its exact value.");
    if (this->view->overviewStride() > 1)
        lines << tr("Large result: zoomed out, the map shows the maximum of every %1 × %1 cells or more. Zoomed in, it reads the visible part in full resolution.")
                     .arg(this->view->overviewStride());
    if (*state.quantity == Rainfall::RasterMetric::StandingDepth && !(state.raster->maximum() > 0))
        lines << tr("No retained standing water in this simulation.");
    lines << QString();
    return lines.join(QLatin1Char('\n'));
}

QString StormInspector::reliabilityText() const
{
    const std::optional<Rainfall::RasterMetric> quantity = this->view->heatmapQuantity();
    if (!quantity)
        return QString();
    QStringList lines{Rainfall::quantityName(*quantity),
                      Rainfall::reliabilityTitle(Rainfall::reliability(*quantity)) + QLatin1Char('.'),
                      Rainfall::reliabilityNote(*quantity), Rainfall::reliabilityDetails(*quantity)};
    const Storm *storm = this->storms->selected();
    if (storm != nullptr && storm->result && storm->result->grid_coarsening > 1)
        lines << tr("This storm uses enlarged cells, so narrow valleys and dams are averaged away.");
    return lines.join(QLatin1Char('\n'));
}

QString StormInspector::gridText() const
{
    const std::optional<Rainfall::DepthGeometry> grid =
        Rainfall::nativeResultGeometry(this->view->result().terrain);
    if (!grid)
        return QString();
    const double latitude = (grid->north + grid->south()) * 0.5;
    const double width = grid->step_lon * MetresPerDegree
        * std::cos(latitude * std::numbers::pi / 180.0);
    const double height = grid->step_lat * MetresPerDegree;
    return (grid->sample_centres ? tr("Native grid: %1 × %2 DEM nodes") : tr("Native grid: %1 × %2 cells"))
            .arg(grid->columns).arg(grid->rows)
        + QLatin1Char('\n')
        + tr("Approx. cell size: %1 × %2 m")
            .arg(locale().toString(width, 'f', 1), locale().toString(height, 'f', 1));
}

QString StormInspector::cellText() const
{
    const RainfallResultTools &tools = this->view->resultTools();
    if (!this->view->inspecting())
        return QString();
    if (!tools.inspected || !tools.selected)
        return tools.error.isEmpty() ? tr("Reading result cell…")
                                     : tr("Result query failed: %1").arg(tools.error);
    if (tools.area && *tools.area == 0)
        return tr("No terrain data at this cell.");

    const std::array<QString, 9> direction_names = {{
        tr("No downstream link"), tr("N"), tr("NE"), tr("E"), tr("SE"),
        tr("S"), tr("SW"), tr("W"), tr("NW")
    }};
    const auto number = [this](const std::optional<double> &value)
    {
        return value ? locale().toString(*value, 'g', 8) : tr("Unavailable");
    };
    const Rainfall::DepthGeometry &grid = tools.geometry();
    const Rainfall::Cell cell = *tools.selected;
    const double longitude = grid.west + (cell.x + 0.5) * grid.step_lon;
    const double latitude = grid.north - (cell.y + 0.5) * grid.step_lat;
    std::optional<double> elevation_change;
    if (tools.original_elevation && tools.conditioned_elevation)
        elevation_change = *tools.conditioned_elevation - *tools.original_elevation;

    using Rainfall::Reliability;
    QStringList lines{(grid.sample_centres ? tr("DEM node %1, %2") : tr("Cell %1, %2")).arg(cell.x).arg(cell.y)};
    if (tools.snapped)
        lines << tr("Strongest stream near your click, about %1 m away.").arg(
            locale().toString(snapDistance(grid, latitude, *tools.snapped), 'f', 0));
    lines << tr("Center (lat, lon): %1, %2").arg(locale().toString(latitude, 'f', 7),
                                                  locale().toString(longitude, 'f', 7))
          << QString() << Rainfall::reliabilityTitle(Reliability::TerrainData)
          << tr("Contributing area [m²]: %1").arg(number(tools.area))
          << tr("D8 direction: %1").arg(tools.downstream
                ? direction_names.at(*tools.downstream) : tr("Unavailable"))
          << tr("Original elevation [m]: %1").arg(number(tools.original_elevation))
          << tr("Conditioned elevation [m]: %1").arg(number(tools.conditioned_elevation))
          << tr("Elevation change [m]: %1").arg(number(elevation_change))
          << tr("Vertical datum: %1").arg(
                 this->view->result().terrain.value(QStringLiteral("vertical_datum")).toString())
          << QString() << Rainfall::reliabilityTitle(Reliability::SimplifiedModel);
    const bool flow = this->view->flow().supported();
    if (flow)
        lines << tr("Storm water volume [m³]: %1").arg(
            tools.volume ? locale().toString(threeDigits(*tools.volume), 'f', *tools.volume < 100.0 ? 1 : 0)
                         : missingFlowText());
    lines << tr("Water depth [m]: %1").arg(number(tools.depth))
          << (grid.sample_centres ? tr("Generated runoff [m³/node]: %1")
                                  : tr("Generated runoff [m³/cell]: %1")).arg(number(tools.runoff));
    if (flow)
        lines << QString() << Rainfall::reliabilityTitle(Reliability::RoughEstimate) << speedText();
    return lines.join(QLatin1Char('\n'));
}

QString StormInspector::missingFlowText() const
{
    const StormFlowPreparation &flow = this->view->flow();
    if (flow.state() == StormFlowPreparation::State::Failed)
        return tr("Unavailable") + QStringLiteral(" (%1)").arg(flow.error());
    const RainfallResultTools &tools = this->view->resultTools();
    return tools.flowMissing() || tools.busy() ? tr("Calculating…") : tr("Unavailable");
}

QString StormInspector::speedText() const
{
    const std::optional<double> &speed = this->view->resultTools().speed;
    if (!speed)
        return tr("Flow speed: %1").arg(missingFlowText());
    if (!(*speed > 0.0))
        return tr("Flow speed: no estimate here (no stream, or no measurable slope)");
    // More digits would pretend a precision that is not there.
    const auto rounded = [this](double value) { return locale().toString(value, 'g', value < 1.0 ? 1 : 2); };
    return tr("Flow speed: about %1 m/s, likely between %2 and %3").arg(
        rounded(*speed), rounded(*speed / Rainfall::SpeedUncertaintyFactor),
        rounded(*speed * Rainfall::SpeedUncertaintyFactor));
}

QString StormInspector::basinText() const
{
    const DrainageBasin &shown = this->view->drainageBasin();
    if (shown.state() == DrainageBasin::State::Failed)
        return tr("The drainage basin could not be outlined: %1").arg(shown.error());
    if (shown.state() != DrainageBasin::State::Shown)
        return QString();
    const double square_kilometres = shown.areaSquareMetres() / 1.0e6;
    QString text = tr("Drainage basin: %1 km²").arg(
        locale().toString(square_kilometres, 'f', square_kilometres < 10.0 ? 3 : 1));
    if (shown.cutOff())
        text += QLatin1Char('\n') + tr("Warning: the basin reaches the edge of the calculated terrain and may continue beyond it. Enlarge the rainfall area in that direction and calculate again to see all of it.");
    return text;
}

void StormInspector::changeEvent(QEvent *event)
{
    QWidget::changeEvent(event);
    if (event->type() == QEvent::LanguageChange && this->details != nullptr)
    {
        retranslate();
        refresh();
    }
}
