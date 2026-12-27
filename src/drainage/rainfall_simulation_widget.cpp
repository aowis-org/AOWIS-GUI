#include "drainage/rainfall_simulation_widget.h"
#include "drainage/rainfall_selection_panel.h"
#include "network/network_symbology_rendering.h"

#include <QEvent>
#include <QCheckBox>
#include <QComboBox>
#include <QSpinBox>
#include <QSignalBlocker>
#include <QStandardItemModel>
#include <QStringList>
#include <QLabel>
#include <QProgressBar>
#include <QPushButton>
#include <QShowEvent>
#include <QVBoxLayout>
#include <numbers>

RainfallSimulationWidget::RainfallSimulationWidget(RainfallSelectionPanel *panel)
    : QGroupBox(panel), panel(panel), simulation(&client), depth(&client), tools(&client)
{
    auto *layout = new QVBoxLayout(this);
    run_button = new QPushButton(this);
    run_button->setObjectName(QStringLiteral("rainfallRunSimulation"));
    cancel_button = new QPushButton(this);
    cancel_button->setObjectName(QStringLiteral("rainfallCancelSimulation"));
    progress = new QProgressBar(this);
    progress->setRange(0, 0); // Server exposes stages, not fractional progress.
    progress->setTextVisible(false);
    status = new QLabel(this);
    status->setObjectName(QStringLiteral("rainfallSimulationStatus"));
    status->setWordWrap(true);
    status->setTextFormat(Qt::PlainText);
    job = new QLabel(this);
    job->setWordWrap(true);
    job->setTextFormat(Qt::PlainText);
    job->setTextInteractionFlags(Qt::TextSelectableByMouse);
    layout->addWidget(run_button);
    layout->addWidget(cancel_button);
    layout->addWidget(progress);
    layout->addWidget(status);
    layout->addWidget(job);

    depth_controls = new QGroupBox(this);
    auto *depth_layout = new QVBoxLayout(depth_controls);
    metric_label = new QLabel(depth_controls);
    metric_combo = new QComboBox(depth_controls);
    metric_combo->setObjectName(QStringLiteral("rainfallRasterMetric"));
    for (auto metric : {Rainfall::RasterMetric::StandingDepth, Rainfall::RasterMetric::GeneratedRunoff,
                        Rainfall::RasterMetric::ContributingArea})
        metric_combo->addItem(QString(), int(metric));
    metric_label->setBuddy(metric_combo);
    depth_layout->addWidget(metric_label);
    depth_layout->addWidget(metric_combo);
    show_depth = new QCheckBox(depth_controls);
    show_depth->setObjectName(QStringLiteral("rainfallShowDepth"));
    show_depth->setChecked(true);
    depth_display_label = new QLabel(depth_controls);
    depth_display = new QComboBox(depth_controls);
    depth_display->setObjectName(QStringLiteral("rainfallDepthDisplay"));
    depth_display->addItem(QString(),int(Rainfall::DepthDisplayMode::Engineering));
    depth_display->addItem(QString(),int(Rainfall::DepthDisplayMode::Smooth));
    depth_display_label->setBuddy(depth_display);
    palette_label = new QLabel(depth_controls);
    depth_palette = new QComboBox(depth_controls);
    depth_palette->setObjectName(QStringLiteral("rainfallDepthPalette"));
    for (auto palette : {NetworkSymbologyPalette::Viridis, NetworkSymbologyPalette::Cividis,
                         NetworkSymbologyPalette::Plasma, NetworkSymbologyPalette::Inferno,
                         NetworkSymbologyPalette::Magma, NetworkSymbologyPalette::Batlow,
                         NetworkSymbologyPalette::Turbo, NetworkSymbologyPalette::CoolWarm,
                         NetworkSymbologyPalette::RedBlue}) {
        depth_palette->addItem(networkSymbologyPaletteName(palette), int(palette));
    }
    flip_palette = new QCheckBox(depth_controls);
    opacity_label = new QLabel(depth_controls);
    depth_opacity = new QSpinBox(depth_controls);
    depth_opacity->setObjectName(QStringLiteral("rainfallDepthOpacity"));
    depth_opacity->setRange(0,100);
    depth_opacity->setValue(75);
    depth_opacity->setSuffix(QStringLiteral(" %"));
    palette_label->setBuddy(depth_palette);
    opacity_label->setBuddy(depth_opacity);
    for (QWidget *control : {static_cast<QWidget *>(show_depth), static_cast<QWidget *>(depth_display_label),
                             static_cast<QWidget *>(depth_display), static_cast<QWidget *>(palette_label),
                             static_cast<QWidget *>(depth_palette), static_cast<QWidget *>(flip_palette),
                             static_cast<QWidget *>(opacity_label), static_cast<QWidget *>(depth_opacity)})
        depth_layout->addWidget(control);
    show_grid = new QCheckBox(depth_controls);
    show_grid->setObjectName(QStringLiteral("rainfallShowGrid"));
    show_directions = new QCheckBox(depth_controls);
    show_directions->setObjectName(QStringLiteral("rainfallShowDirections"));
    inspect_mode = new QCheckBox(depth_controls);
    inspect_mode->setObjectName(QStringLiteral("rainfallInspectCell"));
    inspection = new QLabel(depth_controls);
    inspection->setWordWrap(true);
    inspection->setTextFormat(Qt::PlainText);
    inspection->setTextInteractionFlags(Qt::TextSelectableByMouse);
    depth_layout->addWidget(show_grid);
    depth_layout->addWidget(show_directions);
    depth_layout->addWidget(inspect_mode);
    depth_layout->addWidget(inspection);
    tools.changed = [this] { refresh(); emit resultToolsChanged(); };
    connect(show_grid, &QCheckBox::toggled, this, &RainfallSimulationWidget::resultToolsChanged);
    connect(show_directions, &QCheckBox::toggled, this, [this](bool on) {
        if (on && simulation.phase()==RainfallSimulation::Phase::Completed && !tools.busy())
            tools.loadDirections(simulation.result());
        else if (!on && tools.work()==RainfallResultTools::Work::Directions) tools.cancel();
        refresh(); emit resultToolsChanged();
    });
    connect(inspect_mode, &QCheckBox::toggled, this, [this] { refresh(); emit resultToolsChanged(); });
    layout->addWidget(depth_controls);
    retry_depth = new QPushButton(this);
    retry_depth->setObjectName(QStringLiteral("rainfallRetryDepth"));
    layout->addWidget(retry_depth);
    connect(show_depth, &QCheckBox::toggled, this, &RainfallSimulationWidget::depthVisualizationChanged);
    connect(depth_display, &QComboBox::currentIndexChanged, this, [this] {
        refresh();
        emit depthVisualizationChanged();
    });
    connect(depth_palette, &QComboBox::currentIndexChanged, this, &RainfallSimulationWidget::depthVisualizationChanged);
    connect(flip_palette, &QCheckBox::toggled, this, &RainfallSimulationWidget::depthVisualizationChanged);
    connect(depth_opacity, &QSpinBox::valueChanged, this, &RainfallSimulationWidget::depthVisualizationChanged);
    connect(metric_combo, &QComboBox::currentIndexChanged, this, [this] { loadSelectedMetric(); });
    connect(retry_depth, &QPushButton::clicked, this, &RainfallSimulationWidget::loadSelectedMetric);
    connect(&depth, &RainfallDepthLayer::changed, this, [this] {
        refresh();
        emit depthVisualizationChanged();
    });


    connect(run_button, &QPushButton::clicked, this, [this] {
        if (this->panel->selection().mode() == RainfallArea::Mode::Idle)
            simulation.start(this->panel->selection().completed(), this->panel->parameters());
    });
    connect(cancel_button, &QPushButton::clicked, this, [this] {
        if (depth.state() == RainfallDepthLayer::State::Loading) depth.cancel();
        else if (tools.busy()) {
            const bool directions=tools.work()==RainfallResultTools::Work::Directions;
            tools.cancel();
            if (directions) show_directions->setChecked(false);
        } else simulation.cancel();
    });
    connect(panel, &RainfallSelectionPanel::areaChanged, this, &RainfallSimulationWidget::refresh);
    connect(panel, &RainfallSelectionPanel::parametersChanged, this, &RainfallSimulationWidget::refresh);
    connect(&client, &HydrologyServerClient::statusChanged, this, &RainfallSimulationWidget::refresh);
    connect(&simulation, &RainfallSimulation::changed, this, [this] {
        if (simulation.running()) {
            depth.clear();
            if (show_directions->isChecked()) show_directions->setChecked(false);
            if (inspect_mode->isChecked()) inspect_mode->setChecked(false);
            if (tools.geometry().valid() || tools.directionsReady() || tools.selected || tools.busy() || !tools.error.isEmpty()) tools.clear();
        }
        else if (simulation.phase() == RainfallSimulation::Phase::Completed &&
                 depth.scenarioId() != simulation.result().scenario_id) {
            tools.setResult(simulation.result());
            loadSelectedMetric();
        }
        refresh();
    });
    refresh();
}

void RainfallSimulationWidget::showEvent(QShowEvent *event)
{
    QGroupBox::showEvent(event);
    if (!started) {
        started = true;
        client.start();
    }
}

void RainfallSimulationWidget::changeEvent(QEvent *event)
{
    QGroupBox::changeEvent(event);
    if (event->type() == QEvent::LanguageChange && depth_controls) {
        refresh();
        emit depthVisualizationChanged();
    }
}

QString RainfallSimulationWidget::stageText() const
{
    using Phase = RainfallSimulation::Phase;
    switch (simulation.phase()) {
    case Phase::Terrain: return tr("1/4: Terrain analysis");
    case Phase::Rainfall: return tr("2/4: Rainfall runoff");
    case Phase::Redistribution: return tr("3/4: Runoff redistribution");
    case Phase::Inundation: return tr("4/4: Standing-water reconstruction");
    default: return {};
    }
}

QString RainfallSimulationWidget::stateText() const
{
    const QString state = simulation.serverState();
    if (simulation.canceling() || state == QStringLiteral("cancel_requested"))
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

Rainfall::RasterMetric RainfallSimulationWidget::rasterMetric() const
{
    return static_cast<Rainfall::RasterMetric>(metric_combo->currentData().toInt());
}

QString RainfallSimulationWidget::metricName() const
{
    return metric_combo->currentText();
}

void RainfallSimulationWidget::loadSelectedMetric()
{
    if (simulation.phase() != RainfallSimulation::Phase::Completed || tools.busy()) return;
    if (rasterMetric() == Rainfall::RasterMetric::StandingDepth && !simulation.result().depthAvailable()) {
        const QSignalBlocker blocker(metric_combo);
        metric_combo->setCurrentIndex(metric_combo->findData(int(Rainfall::RasterMetric::GeneratedRunoff)));
    }
    // Only the selected layer occupies memory. Changing metric cancels any
    // pending raster request and starts a fresh, generation-guarded download.
    depth.load(simulation.result(), rasterMetric());
}

void RainfallSimulationWidget::refresh()
{
    using Phase = RainfallSimulation::Phase;
    using State = HydrologyServerClient::State;
    setTitle(tr("Rainfall simulation"));
    run_button->setText(tr("Run Simulation"));
    const bool downloading = depth.state() == RainfallDepthLayer::State::Loading;
    const bool tool_busy = tools.busy();
    show_grid->setText(tr("Show simulation grid"));
    show_grid->setToolTip(tr("Native DEM cell boundaries, independent of the renderer's terrain wireframe. Zoom in to see individual cells."));
    show_grid->setEnabled(tools.geometry().valid());
    show_directions->setText(tr("Show D8 flow directions"));
    show_directions->setToolTip(tr("Terrain-derived downstream links, not flow velocity. Arrows are sampled for readability."));
    inspect_mode->setText(tr("Inspect cell (right-click map)"));
    inspect_mode->setToolTip(tr("Inspect the completed result while no rainfall selection tool is active."));
    if (show_directions->isChecked() && !tools.directionsReady() && !tool_busy) {
        const QSignalBlocker blocker(show_directions);
        show_directions->setChecked(false);
    }
    show_directions->setEnabled(!downloading && (!tool_busy || tools.work()==RainfallResultTools::Work::Directions));
    inspect_mode->setEnabled(!downloading && !tool_busy);
    metric_combo->setEnabled(!tool_busy);
    const auto value=[this](const std::optional<double> &v) {
        return v ? locale().toString(*v,'g',8) : tr("Unavailable");
    };
    QString details;
    if (tools.work()==RainfallResultTools::Work::Directions)
        details=tr("Downloading directions: %1%").arg(tools.progress());
    else if (tools.work()==RainfallResultTools::Work::Inspect) details=tr("Reading result cell…");
    else if (!tools.error.isEmpty()) details=tr("Result query failed: %1").arg(tools.error);
    else if (tools.inspected && tools.selected) {
        if (tools.area && *tools.area==0) details=tr("No terrain data at this cell.");
        else {
            const QStringList names{tr("No downstream link"),tr("N"),tr("NE"),tr("E"),tr("SE"),tr("S"),tr("SW"),tr("W"),tr("NW")};
            const auto &g=tools.geometry();
            const auto cell=*tools.selected;
            const double lon=g.west+(cell.x+.5)*g.step_lon, lat=g.north-(cell.y+.5)*g.step_lat;
            const auto datum=simulation.result().terrain.value(QStringLiteral("vertical_datum")).toString();
            const std::optional<double> change=tools.original_elevation && tools.conditioned_elevation
                ? std::optional<double>(*tools.conditioned_elevation-*tools.original_elevation) : std::nullopt;
            details=(g.sample_centres ? tr("DEM node %1, %2") : tr("Cell %1, %2")).arg(cell.x).arg(cell.y)
                + QStringLiteral("\n") + tr("Center (lat, lon): %1, %2")
                    .arg(locale().toString(lat,'f',7),locale().toString(lon,'f',7))
                + QStringLiteral("\n") + tr("Original elevation [m]: %1").arg(value(tools.original_elevation))
                + QStringLiteral("\n") + tr("Conditioned elevation [m]: %1").arg(value(tools.conditioned_elevation))
                + QStringLiteral("\n") + tr("Elevation change [m]: %1").arg(value(change))
                + QStringLiteral("\n") + tr("Vertical datum: %1").arg(datum)
                + QStringLiteral("\n") + tr("Water depth [m]: %1").arg(value(tools.depth))
                + QStringLiteral("\n") + (g.sample_centres ? tr("Generated runoff [m³/node]: %1") : tr("Generated runoff [m³/cell]: %1")).arg(value(tools.runoff))
                + QStringLiteral("\n") + tr("Contributing area [m²]: %1").arg(value(tools.area))
                + QStringLiteral("\n") + tr("D8 direction: %1").arg(tools.downstream ? names.at(*tools.downstream) : tr("Unavailable"));
        }
    }
    inspection->setText(details);
    inspection->setVisible(!details.isEmpty());
    cancel_button->setText(tool_busy ? tr("Cancel result query") : downloading ? tr("Cancel raster download") : tr("Cancel Simulation"));
    depth_controls->setTitle(tr("Result visualization"));
    metric_label->setText(tr("Quantity"));
    {
        const QSignalBlocker blocker(metric_combo);
        metric_combo->setItemText(0, tr("Standing-water depth [m]"));
        metric_combo->setItemText(1, tools.geometry().sample_centres ? tr("Generated runoff [m³/node]") : tr("Generated runoff [m³/cell]"));
        metric_combo->setItemText(2, tr("Contributing area [m²]"));
        if (auto *model = qobject_cast<QStandardItemModel *>(metric_combo->model()))
            if (auto *item = model->item(0))
                item->setEnabled(simulation.phase() == Phase::Completed && simulation.result().depthAvailable());
    }
    metric_combo->setToolTip(tr("Generated runoff is local event-total volume, not discharge. Contributing area is terrain-derived, independent of rainfall."));
    show_depth->setText(tr("Show heatmap"));
    show_depth->setToolTip(tr("Displays the last completed run, independent of the current rainfall selection."));
    depth_display_label->setText(tr("Depth display"));
    {
        const QSignalBlocker blocker(depth_display);
        depth_display->setItemText(0,tr("Engineering"));
        depth_display->setItemText(1,tr("Smooth (visual only)"));
    }
    const bool standing=rasterMetric()==Rainfall::RasterMetric::StandingDepth;
    depth_display_label->setVisible(standing);
    depth_display->setVisible(standing);
    depth_display->setEnabled(standing && depth.raster() && depth.raster()->hasNativeNodeDepths());
    depth_display->setToolTip(tr("Engineering uses linear DEM-triangle depths. Smooth rounds contours and feathers edges for display only, without modifying node results, exceeding triangle peaks or extending the wet footprint. Overview uses maxima."));
    palette_label->setText(tr("Color palette"));
    flip_palette->setText(tr("Flip palette"));
    opacity_label->setText(tr("Opacity"));
    retry_depth->setText(tr("Retry raster download"));
    // The static solver uses an open analysis envelope, not an entire watershed.
    run_button->setToolTip(tr("Static standing-water simulation. The terrain domain extends around the rainfall area; runoff may leave the domain."));
    const bool running = simulation.running();
    const bool authenticated = client.capabilities().value(QStringLiteral("authentication_required")).toBool();
    const bool ready = client.state() == State::Healthy && !client.endpoint().isEmpty() && !authenticated;
    const bool has_area = panel->selection().mode() == RainfallArea::Mode::Idle &&
                         !panel->selection().completed().empty();
    const bool valid = Rainfall::validate(panel->parameters()) == Rainfall::ParameterError::None;
    run_button->setEnabled(!running && !downloading && !tool_busy && ready && has_area && valid);
    cancel_button->setEnabled(tool_busy || downloading || (running && !simulation.canceling()));
    progress->setVisible(running || downloading);
    if (downloading) {
        progress->setRange(0, 100);
        progress->setValue(depth.progressPercent());
        progress->setTextVisible(true);
    } else {
        progress->setRange(0, 0);
        progress->setTextVisible(false);
    }
    panel->setSimulationRunning(running || downloading || tool_busy);
    depth_controls->setVisible(simulation.phase() == Phase::Completed);
    retry_depth->setVisible(depth.state() == RainfallDepthLayer::State::Failed &&
        simulation.phase() == Phase::Completed);
    retry_depth->setEnabled(!tool_busy && ready && simulation.result().endpoint == client.endpoint());
    QString text;
    if (running) {
        text = stageText() + QStringLiteral("\n") + stateText();
    } else {
        const auto &result = simulation.result();
        switch (simulation.phase()) {
        case Phase::Completed:
            text = result.depthAvailable()
                ? tr("Completed. Static water depth is ready.")
                : tr("Completed. No water-depth raster is available for this model outcome.");
            if (result.inundation.value(QStringLiteral("allocation_assumed")).toBool())
                text += QStringLiteral("\n") + tr("Pond allocation is conditional on the static model.");
            break;
        case Phase::Canceled: text = tr("Simulation stopped. Completed server artifacts are retained."); break;
        case Phase::Failed: text = tr("Simulation failed: %1").arg(simulation.error()); break;
        default: break;
        }
        QString readiness;
        if (authenticated) readiness = tr("The server requires authentication; this GUI does not support it yet.");
        else if (!ready) readiness = client.state() == State::Checking
            ? tr("Checking Hydrology connection.")
            : tr("Hydrology server unavailable: %1").arg(client.error());
        else if (!has_area) readiness = tr("Complete a rainfall area to run.");
        else if (!valid) readiness = tr("Correct the rainfall parameters to run.");
        if (!readiness.isEmpty()) {
            if (!text.isEmpty()) text += QStringLiteral("\n");
            text += readiness;
        }
    }
    if (downloading)
        text += QStringLiteral("\n") + tr("Downloading %1: %2%").arg(metricName()).arg(depth.progressPercent());
    else if (depth.state() == RainfallDepthLayer::State::Failed)
        text += QStringLiteral("\n") + tr("Raster display failed: %1").arg(depth.error());
    else if (const auto *raster = depth.raster()) {
        text += QStringLiteral("\n") + tr("Maximum — %1: %2").arg(metricName(),
            locale().toString(double(raster->maximum()), 'g', 6));
        if (raster->hasNativeNodeDepths()) {
            text += QStringLiteral("\n") + (depthDisplayMode()==Rainfall::DepthDisplayMode::Smooth
                ? tr("Smooth heatmap: visual interpolation and edge fading only; overview uses maxima. Inspect a DEM node for its exact value.")
                : tr("Native mesh heatmap: interpolated node depths; overview uses maxima. Inspect a DEM node for its exact value."));
        }
        else if (raster->cornerMaximumDisplay())
            text += QStringLiteral("\n") + tr("Native mesh heatmap: maximum of four corner results per quad. Inspect a DEM node for its exact value.");
        if (rasterMetric()==Rainfall::RasterMetric::StandingDepth && raster->maximum()==0)
            text += QStringLiteral("\n") + tr("No retained standing water in this simulation.");
    }
    status->setText(text);
    QString job_text=simulation.result().job_id.isEmpty()
        ? QString() : tr("Terrain job: %1").arg(simulation.result().job_id);
    if (const auto g=Rainfall::nativeResultGeometry(simulation.result().terrain)) {
        const double latitude=(g->north+g->south())*.5;
        constexpr double metres_per_degree=111195.08;
        const double width=g->step_lon*metres_per_degree*std::cos(latitude*std::numbers::pi/180.0);
        const double height=g->step_lat*metres_per_degree;
        job_text+=QStringLiteral("\n")+(g->sample_centres ? tr("Native grid: %1 × %2 DEM nodes") : tr("Native grid: %1 × %2 cells")).arg(g->columns).arg(g->rows)
            +QStringLiteral("\n")+tr("Approx. cell size: %1 × %2 m")
                .arg(locale().toString(width,'f',1),locale().toString(height,'f',1));
    }
    job->setText(job_text);
    job->setVisible(!simulation.result().job_id.isEmpty());
}

const Rainfall::DepthRaster *RainfallSimulationWidget::visibleDepthRaster() const
{
    return show_depth->isChecked() && depth_opacity->value() > 0 && depth.metric() == rasterMetric()
        ? depth.raster() : nullptr;
}

NetworkSymbologyPalette RainfallSimulationWidget::depthPalette() const
{
    return static_cast<NetworkSymbologyPalette>(depth_palette->currentData().toInt());
}

bool RainfallSimulationWidget::depthPaletteFlipped() const { return flip_palette->isChecked(); }
int RainfallSimulationWidget::depthOpacity() const { return depth_opacity->value(); }
Rainfall::DepthDisplayMode RainfallSimulationWidget::depthDisplayMode() const
{
    if (rasterMetric()!=Rainfall::RasterMetric::StandingDepth || !depth.raster() || !depth.raster()->hasNativeNodeDepths())
        return Rainfall::DepthDisplayMode::Engineering;
    return static_cast<Rainfall::DepthDisplayMode>(depth_display->currentData().toInt());
}

bool RainfallSimulationWidget::showGrid() const {
    return simulation.phase()==RainfallSimulation::Phase::Completed && show_grid->isChecked()
        && tools.geometry().valid();
}
bool RainfallSimulationWidget::showDirections() const { return show_directions->isChecked() && tools.directionsReady(); }
bool RainfallSimulationWidget::inspectMode() const {
    return simulation.phase()==RainfallSimulation::Phase::Completed && inspect_mode->isChecked()
        && !tools.busy() && depth.state()!=RainfallDepthLayer::State::Loading;
}
bool RainfallSimulationWidget::inspectAt(double lon, double lat) {
    return inspectMode() && tools.inspect(simulation.result(),lon,lat);
}
void RainfallSimulationWidget::stopInspect() { inspect_mode->setChecked(false); }
