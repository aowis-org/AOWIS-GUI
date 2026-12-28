#include "drainage/storm_result_view.h"

#include "config/gui_configuration.h"
#include "drainage/rainfall_result_geometry.h"
#include "drainage/storm_store.h"

#include <QDebug>
#include <QPointer>

#include <utility>

StormResultView::StormResultView(HydrologyServerClient *client, StormStore *storms, QObject *parent)
    : QObject(parent), client(client), storms(storms), depth(client), tools(client),
      basin(client, storms),
      palette(guiConfiguration().symbology_palettes.rainfall_palette),
      palette_flipped(guiConfiguration().symbology_palettes.rainfall_palette_flipped)
{
    connect(storms, &StormStore::changed, this, &StormResultView::followStorm);
    connect(client, &HydrologyServerClient::connectionReset, this, &StormResultView::clear);
    connect(&this->depth, &RainfallDepthLayer::changed, this, [this]
    {
        // Another client may have replaced the result during the download.
        if (this->depth.state() == RainfallDepthLayer::State::Failed)
            this->storms->refresh();
        // The flow directions may have waited for it.
        if (!heatmapLoading() && this->depth.state() != RainfallDepthLayer::State::Empty)
            loadNext();
        emit heatmapChanged();
    });
    connect(&this->basin, &DrainageBasin::changed, this, &StormResultView::toolsChanged);
    this->tools.changed = [this]
    {
        if (!this->tools.busy() && !this->tools.error.isEmpty())
            this->directions_wanted = this->directions_wanted && this->tools.directionsReady();
        loadNext();
        emit toolsChanged();
    };
}

// --- The result ---------------------------------------------------------------------

void StormResultView::setDetail(Detail detail)
{
    if (this->detail == detail)
        return;
    this->detail = detail;
    if (detail != Detail::Full)
        clearInspection();
    followStorm();
    loadNext();
    emit heatmapChanged();
    emit toolsChanged();
}

void StormResultView::followStorm()
{
    const Storm *storm = this->storms->selected();
    const QString scenario_id = storm != nullptr && storm->result ? storm->result->scenario_id : QString();
    if (scenario_id == this->wanted_scenario)
        return;
    if (!this->wanted_scenario.isEmpty())
        clear();
    // Hidden results are read when they are asked for.
    if (scenario_id.isEmpty() || this->detail == Detail::Hidden || storm->result->verifying)
        return;
    const Storm::Result &result = *storm->result;
    this->simulated_area = result.ring;
    this->shown.depth_available = result.depth_available;
    readTerrain(result.job_id, result.scenario_id);
}

void StormResultView::clear()
{
    this->wanted_scenario.clear();
    this->shown = {};
    this->simulated_area.clear();
    this->read_error.clear();
    this->inspect_next.reset();
    this->basin.clear();
    this->tools.clear();
    this->depth.clear();
    emit heatmapChanged();
    emit toolsChanged();
}

void StormResultView::readTerrain(const QString &job_id, const QString &scenario_id)
{
    this->wanted_scenario = scenario_id;
    this->shown.job_id = job_id;
    const QPointer<StormResultView> self(this);
    this->storms->requestTerrain(job_id,
        [self, scenario_id](const HydrologyServerClient::JsonReply &reply)
        {
            if (self && self->wanted_scenario == scenario_id && !self->hasResult())
                self->receiveTerrain(reply);
        });
}

void StormResultView::receiveTerrain(const HydrologyServerClient::JsonReply &reply)
{
    if (!reply.ok() || !Rainfall::nativeResultGeometry(reply.object))
    {
        this->read_error = reply.ok()
            ? tr("This result has no native terrain grid and cannot be shown.") : reply.error;
        if (!reply.ok())
            this->storms->refresh();
        emit heatmapChanged();
        return;
    }
    this->read_error.clear();
    this->shown.endpoint = this->client->endpoint();
    this->shown.terrain = reply.object;
    this->shown.scenario_id = this->wanted_scenario;
    this->tools.setResult(this->shown);
    loadNext();
    // Also shows the legend when no quantity is chosen.
    emit heatmapChanged();
    emit toolsChanged();
}

bool StormResultView::hasResult() const
{
    return this->detail != Detail::Hidden && !this->shown.scenario_id.isEmpty();
}

const RainfallArea::Ring *StormResultView::simulatedArea() const
{
    return hasResult() && !this->simulated_area.empty() ? &this->simulated_area : nullptr;
}

QString StormResultView::error() const
{
    return this->depth.state() == RainfallDepthLayer::State::Failed
        ? this->depth.error() : this->read_error;
}

void StormResultView::retry()
{
    if (!this->read_error.isEmpty())
    {
        this->wanted_scenario.clear();
        followStorm();
        return;
    }
    this->depth.clear();
    loadNext();
}

void StormResultView::loadNext()
{
    if (!hasResult() || this->tools.busy() || heatmapLoading())
        return;
    if (this->inspect_next && inspectable())
    {
        const RainfallArea::Point point = *std::exchange(this->inspect_next, std::nullopt);
        if (this->tools.inspect(this->shown, point.longitude, point.latitude))
            return;
    }
    const std::optional<Rainfall::RasterMetric> wanted = heatmapQuantity();
    const bool present = this->depth.state() != RainfallDepthLayer::State::Empty
        && wanted == this->depth.metric() && this->depth.scenarioId() == this->shown.scenario_id;
    // Only one quantity occupies memory; loading replaces the previous one.
    if (wanted && !present)
        this->depth.load(this->shown, *wanted);
    else if (this->detail == Detail::Full && this->directions_wanted && !this->tools.directionsReady())
        this->tools.loadDirections(this->shown);
}

// --- Heatmap ------------------------------------------------------------------------

bool StormResultView::heatmapLoading() const
{
    return this->depth.state() == RainfallDepthLayer::State::Loading;
}

bool StormResultView::nodeResults() const
{
    const std::optional<Rainfall::DepthGeometry> grid = Rainfall::nativeResultGeometry(this->shown.terrain);
    return grid && grid->sample_centres;
}

std::optional<Rainfall::RasterMetric> StormResultView::heatmapQuantity() const
{
    if (this->quantity == Rainfall::RasterMetric::StandingDepth && hasResult()
        && !this->shown.depth_available)
        return Rainfall::RasterMetric::GeneratedRunoff;
    return this->quantity;
}

const Rainfall::DepthRaster *StormResultView::quantityRaster() const
{
    return hasResult() && heatmapQuantity() == this->depth.metric() ? this->depth.raster() : nullptr;
}

const Rainfall::DepthRaster *StormResultView::heatmapRaster() const
{
    return this->opacity_percent > 0 ? quantityRaster() : nullptr;
}

Rainfall::HeatmapStyle StormResultView::heatmapStyle() const
{
    Rainfall::HeatmapStyle style;
    style.metric = heatmapQuantity().value_or(Rainfall::RasterMetric::StandingDepth);
    // Only depths on native DEM nodes can be smoothed.
    const Rainfall::DepthRaster *raster = quantityRaster();
    style.mode = raster != nullptr && raster->hasNativeNodeDepths()
        ? this->display_mode : Rainfall::DepthDisplayMode::Engineering;
    style.palette = this->palette;
    style.palette_flipped = this->palette_flipped;
    style.opacity_percent = this->opacity_percent;
    return style;
}

Rainfall::LegendState StormResultView::legendState() const
{
    using Download = Rainfall::LegendState::Download;
    Rainfall::LegendState state;
    state.quantity = heatmapQuantity();
    state.style = heatmapStyle();
    state.raster = quantityRaster();
    state.depth_available = this->shown.depth_available;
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

void StormResultView::setHeatmapQuantity(std::optional<Rainfall::RasterMetric> quantity)
{
    if (this->quantity == quantity && heatmapLoading())
        return;
    this->quantity = quantity;
    // "None" keeps a finished raster for switching it on again, but stops a
    // download nobody is waiting for. A failed one is requested anew.
    if (heatmapLoading() || this->depth.state() == RainfallDepthLayer::State::Failed)
        this->depth.clear();
    loadNext();
    emit heatmapChanged();
}

void StormResultView::setHeatmapPalette(NetworkSymbologyPalette palette, bool flipped)
{
    if (this->palette == palette && this->palette_flipped == flipped)
        return;
    this->palette = palette;
    this->palette_flipped = flipped;
    if (!saveGuiRainfallSymbologyPalette(palette, flipped))
        qWarning() << "Failed to save rainfall heatmap palette preference.";
    emit heatmapChanged();
}

void StormResultView::setDepthDisplayMode(Rainfall::DepthDisplayMode mode)
{
    if (this->display_mode == mode)
        return;
    this->display_mode = mode;
    emit heatmapChanged();
}

void StormResultView::setOpacityPercent(int percent)
{
    if (this->opacity_percent == percent)
        return;
    this->opacity_percent = percent;
    emit heatmapChanged();
}

// --- Result tools -------------------------------------------------------------------

void StormResultView::setShowGrid(bool on)
{
    this->grid_wanted = on;
    emit toolsChanged();
}

bool StormResultView::showGrid() const
{
    return hasResult() && this->detail == Detail::Full && this->grid_wanted
        && this->tools.geometry().valid();
}

void StormResultView::setShowDirections(bool on)
{
    if (this->directions_wanted == on)
        return;
    this->directions_wanted = on;
    if (!on && this->tools.work() == RainfallResultTools::Work::Directions)
        this->tools.cancel();
    loadNext();
    emit toolsChanged();
}

bool StormResultView::showDirections() const
{
    return hasResult() && this->detail == Detail::Full && this->directions_wanted
        && this->tools.directionsReady();
}

bool StormResultView::inspectable() const
{
    return hasResult() && this->detail == Detail::Full && this->tools.geometry().valid();
}

bool StormResultView::inspectAt(double lon, double lat)
{
    if (!inspectable())
        return false;
    if (!Rainfall::cellAt(this->tools.geometry(), lon, lat))
    {
        clearInspection();
        return false;
    }
    // Nobody waits any longer for the basin of the previous cell.
    if (this->basin.state() != DrainageBasin::State::Shown)
        this->basin.clear();
    this->inspect_next = RainfallArea::Point{lon, lat};
    if (this->tools.work() == RainfallResultTools::Work::Inspect)
        this->tools.clearInspection();
    loadNext();
    emit toolsChanged();
    return true;
}

void StormResultView::clearInspection()
{
    this->inspect_next.reset();
    this->basin.clear();
    this->tools.clearInspection();
    emit toolsChanged();
}

void StormResultView::outlineBasin()
{
    if (inspectable() && this->tools.selected)
        this->basin.outline(this->shown.job_id, *this->tools.selected);
}

bool StormResultView::inspecting() const
{
    return this->inspect_next.has_value() || this->tools.selected.has_value();
}
