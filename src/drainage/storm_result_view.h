#pragma once

#include "drainage/drainage_basin.h"
#include "drainage/drainage_style.h"
#include "drainage/rainfall_area_selection.h"
#include "drainage/rainfall_depth_detail.h"
#include "drainage/rainfall_depth_layer.h"
#include "drainage/rainfall_heatmap.h"
#include "drainage/rainfall_legend_content.h"
#include "drainage/rainfall_result_tools.h"
#include "drainage/storm_flow_preparation.h"
#include "drainage/storm_result.h"
#include "drainage/storm_waterways.h"

#include <QImage>
#include <QObject>

#include <functional>
#include <optional>

class StormStore;

// The picked storm's calculated result on the map, for Drainage Editor and
// Drainage Monitor alike. Quantity, colours and depth display of the heatmap
// are chosen on the map's HUD legend, like in the Distribution Monitor; the
// map controller passes those choices to the setters below.
class StormResultView final : public QObject
{
    Q_OBJECT
public:
    enum class Detail
    {
        Hidden,
        // A background behind the Editor's drawing.
        Heatmap,
        // Also grid, waterways, flow directions and cell inspection.
        Full
    };

    StormResultView(HydrologyServerClient *client, StormStore *storms, QObject *parent = nullptr);

    void setDetail(Detail detail);
    // A result is on the map: the HUD legend is shown for it.
    bool hasResult() const;
    const StormResult &result() const { return this->shown; }
    // The area the result on the map was calculated for, else null.
    const RainfallArea::Ring *simulatedArea() const;
    // Why the result cannot be shown; empty when it can.
    QString error() const;
    // Reads the result again after an error.
    void retry();

    // --- Heatmap ----------------------------------------------------------
    Rainfall::LegendState legendState() const;
    // The raster to draw, or null (none chosen, still loading, transparent).
    const Rainfall::DepthRaster *heatmapRaster() const;
    // A finer part of a very large result, for the map as last told to
    // followHeatmap(); drawn in place of the raster there. Null for none.
    const Rainfall::DepthRaster *heatmapDetail() const;
    // Draws the heatmap into map tiles for the globe; empty without a heatmap.
    // It keeps the present raster and style, so other threads can call it.
    using TileMaker = std::function<QImage(int zoom, int x, int y)>;
    TileMaker heatmapTiles() const;
    // The visible part of the map, told with every frame while there is a
    // heatmap, and the number of blocks that may be drawn on it.
    void followHeatmap(const Rainfall::DepthView &view, std::int64_t maximum_blocks)
    { this->detail_part.follow(view, maximum_blocks); }
    // Why the finer part is missing; empty when it is not.
    const QString &detailError() const { return this->detail_part.error(); }
    // The chosen quantity, or runoff when the model has no depth raster.
    std::optional<Rainfall::RasterMetric> heatmapQuantity() const;
    // A very large result is shown in blocks of n x n cells; otherwise 1.
    int overviewStride() const { return this->depth.stride(); }
    Rainfall::HeatmapStyle heatmapStyle() const;
    // Empty hides the heatmap. Choosing a quantity whose download failed
    // tries again.
    void setHeatmapQuantity(std::optional<Rainfall::RasterMetric> quantity);
    void setHeatmapPalette(NetworkSymbologyPalette palette, bool flipped);
    void setDepthDisplayMode(Rainfall::DepthDisplayMode mode);
    void setOpacityPercent(int percent);

    // --- Result tools -----------------------------------------------------
    const RainfallResultTools &resultTools() const { return this->tools; }
    void setShowGrid(bool on);
    bool showGrid() const;
    void setShowDirections(bool on);
    bool directionsWanted() const { return this->directions_wanted; }
    bool showDirections() const;
    // The streams that matter at the scale of the map, with arrows. Unlike
    // the D8 directions they are on by default and read for the visible part.
    // Width of the lines in percent; 0 hides lines and arrows.
    void setWaterwayWidth(int percent);
    int waterwayWidth() const { return this->waterway_width; }
    // How many streams are shown, one of DrainageStyle's steps.
    void setWaterwayDetail(int detail);
    int waterwayDetail() const { return this->waterway_detail; }
    bool showWaterways() const;
    const StormWaterways &waterways() const { return this->streams; }
    // The visible part of the map, told with every frame while they are shown.
    void followMap(const StormWaterways::View &map) { this->streams.follow(map); }
    // Cells can be clicked on the map.
    bool inspectable() const;
    // Reads the values of the cell there, after a running download. False
    // where the result has no cell; that ends the inspection. Within the reach,
    // in degrees, the strongest stream is taken instead of the exact cell,
    // because nobody hits a line one cell wide on a small-scale map. Not with
    // a heatmap whose values are not about streams.
    bool inspectAt(double lon, double lat, double reach_lon = 0.0, double reach_lat = 0.0);
    void clearInspection();
    // A cell is shown, being read or waiting for a download.
    bool inspecting() const;
    // Volume and speed of the storm, which the server calculates on request.
    const StormFlowPreparation &flow() const { return this->flow_result; }
    // What drains to a cell. It stays while other cells are inspected and
    // ends with the inspection.
    const DrainageBasin &drainageBasin() const { return this->basin; }
    // Of the inspected cell. Also shows basins again after they were hidden.
    void outlineBasin();
    void clearBasin() { this->basin.clear(); }
    // Border width and tint, in percent; 0 hides the basin but keeps it.
    void setBasinStrength(int percent);
    int basinStrength() const { return this->basin_strength; }
    bool showBasin() const;

signals:
    void heatmapChanged();
    // Only the opacity: what was drawn into the globe's tiles stays valid.
    void opacityChanged();
    // The finer part of a very large result was read.
    void detailChanged();
    void toolsChanged();
    // The basin on the map, or how it is drawn there. Follows toolsChanged().
    void basinChanged();

private:
    void followStorm();
    void clear();
    void readTerrain(const QString &job_id, const QString &scenario_id);
    void receiveTerrain(const HydrologyServerClient::JsonReply &reply);
    // Downloads what is wanted and missing, one raster at a time.
    void loadNext();
    // The downloaded raster of the chosen quantity, independent of opacity.
    const Rainfall::DepthRaster *quantityRaster() const;
    // Results belong to DEM nodes; older jobs reported raster cells.
    bool nodeResults() const;
    bool heatmapLoading() const;
    // The chosen quantity has yet to be calculated by the server.
    bool heatmapWaitsForFlow() const;
    void flowChanged();
    void redrawBasin();

    HydrologyServerClient *client;
    StormStore *storms;
    RainfallDepthLayer depth;
    RainfallDepthDetail detail_part;
    RainfallResultTools tools;
    DrainageBasin basin;
    StormFlowPreparation flow_result;
    StormWaterways streams;
    Detail detail = Detail::Hidden;

    // The scenario being shown or read; empty for none.
    QString wanted_scenario;
    StormResult shown;
    RainfallArea::Ring simulated_area;
    QString read_error;

    std::optional<Rainfall::RasterMetric> quantity = Rainfall::HeatmapQuantities.front();
    Rainfall::DepthDisplayMode display_mode = Rainfall::DepthDisplayMode::Engineering;
    NetworkSymbologyPalette palette;
    bool palette_flipped;
    int opacity_percent = Rainfall::HeatmapStyle().opacity_percent;
    bool grid_wanted = false;
    bool directions_wanted = false;
    int waterway_width = DrainageStyle::DefaultWaterwayWidth;
    int waterway_detail = DrainageStyle::DefaultWaterwayDetail;
    int basin_strength = DrainageStyle::DefaultBasinStrength;
    bool basin_shown = false;
    struct Click
    {
        double longitude = 0.0;
        double latitude = 0.0;
        RainfallResultTools::Reach reach{0.0, 0.0};
    };
    // The place that was clicked during a download.
    std::optional<Click> inspect_next;
};
