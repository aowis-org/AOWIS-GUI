#include "drainage/rainfall_simulation_widget.h"

#include "config/gui_configuration.h"
#include "drainage/rainfall_selection_panel.h"

#include <QCheckBox>
#include <QDebug>
#include <QEvent>
#include <QLabel>
#include <QProgressBar>
#include <QPushButton>
#include <QShowEvent>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QStringList>
#include <QVBoxLayout>

#include <array>
#include <cmath>
#include <numbers>

namespace
{
QLabel *createTextLabel(QWidget *parent)
{
    QLabel *label = new QLabel(parent);
    label->setWordWrap(true);
    label->setTextFormat(Qt::PlainText);
    return label;
}
}

RainfallSimulationWidget::RainfallSimulationWidget(RainfallSelectionPanel *panel)
    : QGroupBox(panel), panel(panel), simulation(&this->client), depth(&this->client),
      tools(&this->client),
      palette(guiConfiguration().symbology_palettes.rainfall_palette),
      palette_flipped(guiConfiguration().symbology_palettes.rainfall_palette_flipped)
{
    buildUi();
    connectControls();
    retranslate();
    refresh();
}

void RainfallSimulationWidget::buildUi()
{
    QVBoxLayout *layout = new QVBoxLayout(this);
    this->run_button = new QPushButton(this);
    this->run_button->setObjectName(QStringLiteral("rainfallRunSimulation"));
    this->cancel_button = new QPushButton(this);
    this->cancel_button->setObjectName(QStringLiteral("rainfallCancelSimulation"));
    this->progress = new QProgressBar(this);
    this->status = createTextLabel(this);
    this->status->setObjectName(QStringLiteral("rainfallSimulationStatus"));
    this->job = createTextLabel(this);
    this->job->setTextInteractionFlags(Qt::TextSelectableByMouse);

    this->result_controls = new QGroupBox(this);
    QVBoxLayout *result_layout = new QVBoxLayout(this->result_controls);
    this->opacity_label = new QLabel(this->result_controls);
    this->opacity = new QSpinBox(this->result_controls);
    this->opacity->setObjectName(QStringLiteral("rainfallDepthOpacity"));
    this->opacity->setRange(0, 100);
    this->opacity->setValue(Rainfall::HeatmapStyle().opacity_percent);
    this->opacity->setSuffix(QStringLiteral(" %"));
    this->opacity_label->setBuddy(this->opacity);
    this->show_grid = new QCheckBox(this->result_controls);
    this->show_grid->setObjectName(QStringLiteral("rainfallShowGrid"));
    this->show_directions = new QCheckBox(this->result_controls);
    this->show_directions->setObjectName(QStringLiteral("rainfallShowDirections"));
    this->inspect_mode = new QCheckBox(this->result_controls);
    this->inspect_mode->setObjectName(QStringLiteral("rainfallInspectCell"));
    this->inspection = createTextLabel(this->result_controls);
    this->inspection->setTextInteractionFlags(Qt::TextSelectableByMouse);
    result_layout->addWidget(this->opacity_label);
    result_layout->addWidget(this->opacity);
    result_layout->addWidget(this->show_grid);
    result_layout->addWidget(this->show_directions);
    result_layout->addWidget(this->inspect_mode);
    result_layout->addWidget(this->inspection);

    this->retry_button = new QPushButton(this);
    this->retry_button->setObjectName(QStringLiteral("rainfallRetryDepth"));

    layout->addWidget(this->run_button);
    layout->addWidget(this->cancel_button);
    layout->addWidget(this->progress);
    layout->addWidget(this->status);
    layout->addWidget(this->job);
    layout->addWidget(this->result_controls);
    layout->addWidget(this->retry_button);
}

void RainfallSimulationWidget::connectControls()
{
    connect(this->run_button, &QPushButton::clicked, this, [this]
    {
        if (this->panel->selection().ready())
            this->simulation.start(this->panel->selection().completed(), this->panel->parameters());
    });
    connect(this->cancel_button, &QPushButton::clicked,
            this, &RainfallSimulationWidget::cancelCurrentWork);
    connect(this->retry_button, &QPushButton::clicked,
            this, &RainfallSimulationWidget::retryHeatmap);
    connect(this->opacity, &QSpinBox::valueChanged,
            this, &RainfallSimulationWidget::depthVisualizationChanged);
    connect(this->show_grid, &QCheckBox::toggled,
            this, &RainfallSimulationWidget::resultToolsChanged);
    connect(this->show_directions, &QCheckBox::toggled, this, [this](bool on)
    {
        if (on && hasResult() && !this->tools.busy())
            this->tools.loadDirections(this->simulation.result());
        else if (!on && this->tools.work() == RainfallResultTools::Work::Directions)
            this->tools.cancel();
        refresh();
        emit resultToolsChanged();
    });
    connect(this->inspect_mode, &QCheckBox::toggled, this, [this](bool on)
    {
        // Inspection needs the right clicks of an active area tool.
        if (on && this->panel->selection().mode() != RainfallArea::Mode::Idle)
            this->panel->selection().stop();
        refresh();
        emit resultToolsChanged();
    });

    connect(this->panel, &RainfallSelectionPanel::areaChanged,
            this, &RainfallSimulationWidget::refresh);
    connect(this->panel, &RainfallSelectionPanel::parametersChanged,
            this, &RainfallSimulationWidget::refresh);
    connect(&this->client, &HydrologyServerClient::statusChanged,
            this, &RainfallSimulationWidget::refresh);
    connect(&this->simulation, &RainfallSimulation::changed,
            this, &RainfallSimulationWidget::onSimulationChanged);
    connect(&this->depth, &RainfallDepthLayer::changed, this, [this]
    {
        refresh();
        emit depthVisualizationChanged();
    });
    this->tools.changed = [this]
    {
        // A quantity chosen while a tool was reading is downloaded now.
        loadHeatmap();
        refresh();
        emit resultToolsChanged();
    };
}

void RainfallSimulationWidget::showEvent(QShowEvent *event)
{
    QGroupBox::showEvent(event);
    if (!this->started)
    {
        this->started = true;
        this->client.start();
    }
}

void RainfallSimulationWidget::changeEvent(QEvent *event)
{
    QGroupBox::changeEvent(event);
    if (event->type() == QEvent::LanguageChange && this->result_controls != nullptr)
    {
        retranslate();
        refresh();
    }
}

void RainfallSimulationWidget::onSimulationChanged()
{
    if (this->simulation.running())
    {
        this->presented_scenario.clear();
        this->depth.clear();
        this->show_directions->setChecked(false);
        this->inspect_mode->setChecked(false);
        if (this->tools.geometry().valid() || this->tools.busy() || !this->tools.error.isEmpty())
            this->tools.clear();
    }
    else if (hasResult() && this->presented_scenario != this->simulation.result().scenario_id)
    {
        this->presented_scenario = this->simulation.result().scenario_id;
        this->tools.setResult(this->simulation.result());
        loadHeatmap();
        // Also shows the legend when no quantity is chosen.
        emit depthVisualizationChanged();
    }
    refresh();
    // The outline of the simulated area comes and goes with the run.
    emit resultToolsChanged();
}

const RainfallArea::Ring *RainfallSimulationWidget::outdatedArea() const
{
    if (!this->simulation.running() && !hasResult())
        return nullptr;
    const RainfallArea::Ring &simulated = this->simulation.result().ring;
    return simulated != this->panel->selection().ring() ? &simulated : nullptr;
}

void RainfallSimulationWidget::cancelCurrentWork()
{
    if (heatmapLoading())
    {
        this->depth.cancel();
    }
    else if (this->tools.busy())
    {
        const bool directions = this->tools.work() == RainfallResultTools::Work::Directions;
        this->tools.cancel();
        if (directions)
            this->show_directions->setChecked(false);
    }
    else
    {
        this->simulation.cancel();
    }
}

// --- Heatmap ------------------------------------------------------------------

bool RainfallSimulationWidget::hasResult() const
{
    return this->simulation.phase() == RainfallSimulation::Phase::Completed;
}

std::optional<Rainfall::RasterMetric> RainfallSimulationWidget::heatmapQuantity() const
{
    if (this->quantity == Rainfall::RasterMetric::StandingDepth && hasResult()
        && !this->simulation.result().depthAvailable())
        return Rainfall::RasterMetric::GeneratedRunoff;
    return this->quantity;
}

const Rainfall::DepthRaster *RainfallSimulationWidget::quantityRaster() const
{
    return heatmapQuantity() == this->depth.metric() ? this->depth.raster() : nullptr;
}

const Rainfall::DepthRaster *RainfallSimulationWidget::heatmapRaster() const
{
    return this->opacity->value() > 0 ? quantityRaster() : nullptr;
}

Rainfall::HeatmapStyle RainfallSimulationWidget::heatmapStyle() const
{
    Rainfall::HeatmapStyle style;
    style.metric = heatmapQuantity().value_or(Rainfall::RasterMetric::StandingDepth);
    // Only depths on native DEM nodes can be smoothed.
    const Rainfall::DepthRaster *raster = quantityRaster();
    style.mode = raster != nullptr && raster->hasNativeNodeDepths()
        ? this->display_mode : Rainfall::DepthDisplayMode::Engineering;
    style.palette = this->palette;
    style.palette_flipped = this->palette_flipped;
    style.opacity_percent = this->opacity->value();
    return style;
}

Rainfall::LegendState RainfallSimulationWidget::legendState() const
{
    using Download = Rainfall::LegendState::Download;
    Rainfall::LegendState state;
    state.quantity = heatmapQuantity();
    state.style = heatmapStyle();
    state.raster = quantityRaster();
    state.depth_available = this->simulation.result().depthAvailable();
    state.per_node = nodeResults();
    if (state.quantity && state.raster == nullptr)
    {
        // Before its download starts, the quantity waits for a result tool.
        const bool requested = this->depth.metric() == *state.quantity;
        const bool failed = requested && this->depth.state() == RainfallDepthLayer::State::Failed;
        state.download = failed ? Download::Failed : Download::Running;
        state.download_percent = requested ? this->depth.progressPercent() : 0;
    }
    return state;
}

void RainfallSimulationWidget::setHeatmapQuantity(std::optional<Rainfall::RasterMetric> quantity)
{
    this->quantity = quantity;
    // "None" keeps a finished raster for switching it on again, but stops a
    // download nobody is waiting for. A failed one is requested anew.
    if ((!quantity && heatmapLoading()) || this->depth.state() == RainfallDepthLayer::State::Failed)
        this->depth.clear();
    loadHeatmap();
    refresh();
    emit depthVisualizationChanged();
}

void RainfallSimulationWidget::setHeatmapPalette(NetworkSymbologyPalette palette, bool flipped)
{
    if (this->palette == palette && this->palette_flipped == flipped)
        return;
    this->palette = palette;
    this->palette_flipped = flipped;
    if (!saveGuiRainfallSymbologyPalette(palette, flipped))
        qWarning() << "Failed to save rainfall heatmap palette preference.";
    emit depthVisualizationChanged();
}

void RainfallSimulationWidget::setDepthDisplayMode(Rainfall::DepthDisplayMode mode)
{
    if (this->display_mode == mode)
        return;
    this->display_mode = mode;
    refresh();
    emit depthVisualizationChanged();
}

bool RainfallSimulationWidget::heatmapLoading() const
{
    return this->depth.state() == RainfallDepthLayer::State::Loading;
}

bool RainfallSimulationWidget::nodeResults() const
{
    const std::optional<Rainfall::DepthGeometry> grid =
        Rainfall::nativeResultGeometry(this->simulation.result().terrain);
    return grid && grid->sample_centres;
}

void RainfallSimulationWidget::loadHeatmap()
{
    const std::optional<Rainfall::RasterMetric> wanted = heatmapQuantity();
    if (!wanted || !hasResult() || this->tools.busy())
        return;
    const RainfallSimulation::Result &result = this->simulation.result();
    if (this->depth.state() != RainfallDepthLayer::State::Empty
        && this->depth.metric() == *wanted && this->depth.scenarioId() == result.scenario_id)
        return;
    // Only one quantity occupies memory; loading replaces the previous one.
    this->depth.load(result, *wanted);
}

void RainfallSimulationWidget::retryHeatmap()
{
    this->depth.clear();
    loadHeatmap();
}

// --- Result tools ---------------------------------------------------------------

bool RainfallSimulationWidget::showGrid() const
{
    return hasResult() && this->show_grid->isChecked() && this->tools.geometry().valid();
}

bool RainfallSimulationWidget::showDirections() const
{
    return this->show_directions->isChecked() && this->tools.directionsReady();
}

bool RainfallSimulationWidget::inspectMode() const
{
    return hasResult() && this->inspect_mode->isChecked() && !this->tools.busy()
        && !heatmapLoading();
}

bool RainfallSimulationWidget::inspectAt(double lon, double lat)
{
    return inspectMode() && this->tools.inspect(this->simulation.result(), lon, lat);
}

void RainfallSimulationWidget::stopInspect()
{
    this->inspect_mode->setChecked(false);
}

// --- Texts and control states -----------------------------------------------------

void RainfallSimulationWidget::retranslate()
{
    setTitle(tr("Rainfall simulation"));
    this->run_button->setText(tr("Run Simulation"));
    // The static solver uses an open analysis envelope, not an entire watershed.
    this->run_button->setToolTip(tr("Static standing-water simulation. The terrain domain extends around the rainfall area; runoff may leave the domain."));
    this->result_controls->setTitle(tr("Result visualization"));
    this->result_controls->setToolTip(tr("Displays the last completed run, independent of the current rainfall selection."));
    this->opacity_label->setText(tr("Opacity"));
    this->show_grid->setText(tr("Show simulation grid"));
    this->show_grid->setToolTip(tr("Native DEM cell boundaries, independent of the renderer's terrain wireframe. Zoom in to see individual cells."));
    this->show_directions->setText(tr("Show D8 flow directions"));
    this->show_directions->setToolTip(tr("Terrain-derived downstream links, not flow velocity. Arrows are sampled for readability."));
    this->inspect_mode->setText(tr("Inspect cell (right-click map)"));
    this->inspect_mode->setToolTip(tr("Inspect the completed result while no rainfall selection tool is active."));
    this->retry_button->setText(tr("Retry raster download"));
}

void RainfallSimulationWidget::refresh()
{
    refreshRunControls();
    refreshResultControls();

    QStringList lines;
    if (this->simulation.running())
        lines << stageText() << serverStateText();
    else
        lines << outcomeText() << readinessText();
    if (outdatedArea() != nullptr)
        lines << tr("The area has changed since this run. The dashed outline shows the simulated area.");
    lines << heatmapText();
    lines.removeAll(QString());
    this->status->setText(lines.join(QLatin1Char('\n')));

    const QString job_text = jobText();
    this->job->setText(job_text);
    this->job->setVisible(!job_text.isEmpty());
}

bool RainfallSimulationWidget::serverReady() const
{
    return this->client.state() == HydrologyServerClient::State::Healthy
        && !this->client.endpoint().isEmpty()
        && !this->client.capabilities().value(QStringLiteral("authentication_required")).toBool();
}

void RainfallSimulationWidget::refreshRunControls()
{
    const bool running = this->simulation.running();
    const bool downloading = heatmapLoading();
    const bool querying = this->tools.busy();
    const bool busy = running || downloading || querying;

    this->run_button->setEnabled(!busy && readinessText().isEmpty());
    this->cancel_button->setText(querying ? tr("Cancel result query")
                                 : downloading ? tr("Cancel raster download")
                                               : tr("Cancel Simulation"));
    this->cancel_button->setEnabled(querying || downloading
                                    || (running && !this->simulation.canceling()));
    // The server exposes simulation stages, not fractional progress.
    this->progress->setVisible(running || downloading);
    this->progress->setRange(0, downloading ? 100 : 0);
    this->progress->setTextVisible(downloading);
    if (downloading)
        this->progress->setValue(this->depth.progressPercent());
    this->panel->setSimulationRunning(busy);
}

void RainfallSimulationWidget::refreshResultControls()
{
    const bool downloading = heatmapLoading();
    const bool querying = this->tools.busy();
    if (this->show_directions->isChecked() && !this->tools.directionsReady() && !querying)
    {
        const QSignalBlocker blocker(this->show_directions);
        this->show_directions->setChecked(false);
    }
    this->result_controls->setVisible(hasResult());
    this->show_grid->setEnabled(this->tools.geometry().valid());
    this->show_directions->setEnabled(
        !downloading && (!querying || this->tools.work() == RainfallResultTools::Work::Directions));
    this->inspect_mode->setEnabled(!downloading && !querying);

    const QString inspection_text = inspectionText();
    this->inspection->setText(inspection_text);
    this->inspection->setVisible(!inspection_text.isEmpty());

    this->retry_button->setVisible(
        hasResult() && this->depth.state() == RainfallDepthLayer::State::Failed);
    this->retry_button->setEnabled(!querying && serverReady()
        && this->simulation.result().endpoint == this->client.endpoint());
}

QString RainfallSimulationWidget::stageText() const
{
    using Phase = RainfallSimulation::Phase;
    switch (this->simulation.phase())
    {
    case Phase::Terrain: return tr("1/4: Terrain analysis");
    case Phase::Rainfall: return tr("2/4: Rainfall runoff");
    case Phase::Redistribution: return tr("3/4: Runoff redistribution");
    case Phase::Inundation: return tr("4/4: Standing-water reconstruction");
    default: return QString();
    }
}

QString RainfallSimulationWidget::serverStateText() const
{
    const QString state = this->simulation.serverState();
    if (this->simulation.canceling() || state == QStringLiteral("cancel_requested"))
        return tr("Cancellation requested");
    if (state == QStringLiteral("submitting")) return tr("Submitting");
    if (state == QStringLiteral("queued")) return tr("Queued");
    if (state == QStringLiteral("fetching-terrain")) return tr("Fetching terrain");
    if (state == QStringLiteral("analyzing")) return tr("Analyzing terrain");
    if (state == QStringLiteral("analyzing-basins")) return tr("Analyzing basins");
    if (state == QStringLiteral("saving")) return tr("Saving");
    if (state == QStringLiteral("reconnecting")) return tr("Retrying status request");
    if (state == QStringLiteral("completed")) return tr("Verifying result");
    return tr("Running");
}

QString RainfallSimulationWidget::outcomeText() const
{
    using Phase = RainfallSimulation::Phase;
    switch (this->simulation.phase())
    {
    case Phase::Completed:
    {
        const RainfallSimulation::Result &result = this->simulation.result();
        QString text = result.depthAvailable()
            ? tr("Completed. Static water depth is ready.")
            : tr("Completed. No water-depth raster is available for this model outcome.");
        if (result.inundation.value(QStringLiteral("allocation_assumed")).toBool())
            text += QLatin1Char('\n') + tr("Pond allocation is conditional on the static model.");
        return text;
    }
    case Phase::Canceled:
        return tr("Simulation stopped. Completed server artifacts are retained.");
    case Phase::Failed:
        return tr("Simulation failed: %1").arg(this->simulation.error());
    default:
        return QString();
    }
}

// Why a run cannot be started; empty when it can.
QString RainfallSimulationWidget::readinessText() const
{
    if (this->client.capabilities().value(QStringLiteral("authentication_required")).toBool())
        return tr("The server requires authentication; this GUI does not support it yet.");
    if (!serverReady())
        return this->client.state() == HydrologyServerClient::State::Checking
            ? tr("Checking Hydrology connection.")
            : tr("Hydrology server unavailable: %1").arg(this->client.error());
    if (!this->panel->selection().ready())
        return tr("Complete a rainfall area to run.");
    if (Rainfall::validate(this->panel->parameters()) != Rainfall::ParameterError::None)
        return tr("Correct the rainfall parameters to run.");
    return QString();
}

QString RainfallSimulationWidget::heatmapText() const
{
    const std::optional<Rainfall::RasterMetric> shown = heatmapQuantity();
    if (!shown)
        return QString();
    const QString title = Rainfall::quantityTitle(*shown, nodeResults());
    if (heatmapLoading())
        return tr("Downloading %1: %2%").arg(title).arg(this->depth.progressPercent());
    if (this->depth.state() == RainfallDepthLayer::State::Failed)
        return tr("Raster display failed: %1").arg(this->depth.error());
    const Rainfall::DepthRaster *raster = quantityRaster();
    if (raster == nullptr)
        return QString();

    QStringList lines{tr("Maximum — %1: %2").arg(
        title, locale().toString(double(raster->maximum()), 'g', 6))};
    if (raster->hasNativeNodeDepths())
        lines << (heatmapStyle().mode == Rainfall::DepthDisplayMode::Smooth
            ? tr("Smooth heatmap: visual interpolation and edge fading only; overview uses maxima. Inspect a DEM node for its exact value.")
            : tr("Native mesh heatmap: interpolated node depths; overview uses maxima. Inspect a DEM node for its exact value."));
    else if (raster->cornerMaximumDisplay())
        lines << tr("Native mesh heatmap: maximum of four corner results per quad. Inspect a DEM node for its exact value.");
    if (*shown == Rainfall::RasterMetric::StandingDepth && !(raster->maximum() > 0))
        lines << tr("No retained standing water in this simulation.");
    return lines.join(QLatin1Char('\n'));
}

QString RainfallSimulationWidget::inspectionText() const
{
    if (this->tools.work() == RainfallResultTools::Work::Directions)
        return tr("Downloading directions: %1%").arg(this->tools.progress());
    if (this->tools.work() == RainfallResultTools::Work::Inspect)
        return tr("Reading result cell…");
    if (!this->tools.error.isEmpty())
        return tr("Result query failed: %1").arg(this->tools.error);
    if (!this->tools.inspected || !this->tools.selected)
        return QString();
    if (this->tools.area && *this->tools.area == 0)
        return tr("No terrain data at this cell.");

    const std::array<QString, 9> direction_names = {{
        tr("No downstream link"), tr("N"), tr("NE"), tr("E"), tr("SE"),
        tr("S"), tr("SW"), tr("W"), tr("NW")
    }};
    const auto number = [this](const std::optional<double> &value)
    {
        return value ? locale().toString(*value, 'g', 8) : tr("Unavailable");
    };
    const Rainfall::DepthGeometry &grid = this->tools.geometry();
    const Rainfall::Cell cell = *this->tools.selected;
    const double longitude = grid.west + (cell.x + 0.5) * grid.step_lon;
    const double latitude = grid.north - (cell.y + 0.5) * grid.step_lat;
    std::optional<double> elevation_change;
    if (this->tools.original_elevation && this->tools.conditioned_elevation)
        elevation_change = *this->tools.conditioned_elevation - *this->tools.original_elevation;

    const QStringList lines{
        (grid.sample_centres ? tr("DEM node %1, %2") : tr("Cell %1, %2")).arg(cell.x).arg(cell.y),
        tr("Center (lat, lon): %1, %2").arg(locale().toString(latitude, 'f', 7),
                                             locale().toString(longitude, 'f', 7)),
        tr("Original elevation [m]: %1").arg(number(this->tools.original_elevation)),
        tr("Conditioned elevation [m]: %1").arg(number(this->tools.conditioned_elevation)),
        tr("Elevation change [m]: %1").arg(number(elevation_change)),
        tr("Vertical datum: %1").arg(
            this->simulation.result().terrain.value(QStringLiteral("vertical_datum")).toString()),
        tr("Water depth [m]: %1").arg(number(this->tools.depth)),
        (grid.sample_centres ? tr("Generated runoff [m³/node]: %1")
                             : tr("Generated runoff [m³/cell]: %1")).arg(number(this->tools.runoff)),
        tr("Contributing area [m²]: %1").arg(number(this->tools.area)),
        tr("D8 direction: %1").arg(this->tools.downstream
            ? direction_names.at(*this->tools.downstream) : tr("Unavailable"))
    };
    return lines.join(QLatin1Char('\n'));
}

QString RainfallSimulationWidget::jobText() const
{
    const RainfallSimulation::Result &result = this->simulation.result();
    if (result.job_id.isEmpty())
        return QString();
    QStringList lines{tr("Terrain job: %1").arg(result.job_id)};
    if (const std::optional<Rainfall::DepthGeometry> grid = Rainfall::nativeResultGeometry(result.terrain))
    {
        constexpr double metres_per_degree = 111195.08;
        const double latitude = (grid->north + grid->south()) * 0.5;
        const double width = grid->step_lon * metres_per_degree
            * std::cos(latitude * std::numbers::pi / 180.0);
        const double height = grid->step_lat * metres_per_degree;
        lines << (grid->sample_centres ? tr("Native grid: %1 × %2 DEM nodes")
                                       : tr("Native grid: %1 × %2 cells"))
                     .arg(grid->columns).arg(grid->rows)
              << tr("Approx. cell size: %1 × %2 m")
                     .arg(locale().toString(width, 'f', 1), locale().toString(height, 'f', 1));
    }
    return lines.join(QLatin1Char('\n'));
}
