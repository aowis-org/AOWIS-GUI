#include "hydrology_fixture.h"

#include "config/hydrology_server_client_configuration.h"
#include "drainage/rainfall_depth_detail.h"
#include "drainage/rainfall_depth_layer.h"
#include "drainage/rainfall_result_geometry.h"
#include "drainage/rainfall_result_tools.h"
#include "drainage/storm_store.h"

#include <QCoreApplication>
#include <QTemporaryDir>

using HydrologyFixture::check;
using HydrologyFixture::waitFor;

namespace
{
const QString Patch = QStringLiteral("PATCH");
const QString Post = QStringLiteral("POST");
const QString Get = QStringLiteral("GET");
const QString Storms = QStringLiteral("/v1/storms");

RainfallArea::Ring square(double size)
{
    return RainfallArea::rectangle({8.0, 50.0}, {8.0 + size, 50.0 + size});
}

void checkJson()
{
    const RainfallArea::Ring ring = square(1.0);
    QJsonObject json = stormAreaChange(ring);
    const QJsonArray corners = json.value(QStringLiteral("geometry")).toObject()
        .value(QStringLiteral("coordinates")).toArray().at(0).toArray();
    check(corners.size() == 5 && corners.first() == corners.last()
              && corners.at(1).toArray().at(0).toDouble() == 9.0, "closed WGS84 polygon");
    check(Storm::fromJson(json).ring == ring && Storm::fromJson(json).has_area, "area round trip");
    check(stormAreaChange({}).value(QStringLiteral("geometry")).isNull(), "no area is null");

    // An area this editor cannot draw is recognised, not misread.
    QJsonObject geometry = json.value(QStringLiteral("geometry")).toObject();
    QJsonArray rings = geometry.value(QStringLiteral("coordinates")).toArray();
    rings.append(rings.first());
    geometry.insert(QStringLiteral("coordinates"), rings);
    const Storm with_hole = Storm::fromJson({{QStringLiteral("geometry"), geometry}});
    check(with_hole.has_area && with_hole.ring.empty(), "an area with a hole");

    // It is still drawn, ring by ring.
    check(stormOutline(geometry) == std::vector<RainfallArea::Ring>{ring, ring}, "outline with a hole");
    const QJsonObject parts{{QStringLiteral("type"), QStringLiteral("MultiPolygon")},
                            {QStringLiteral("coordinates"), QJsonArray{QJsonValue(rings), QJsonValue(rings)}}};
    check(stormOutline(parts).size() == 4 && stormOutline(QJsonValue()).empty(), "outline of several parts");

    // Depth is what the server stores; an intensity survives the conversion.
    Rainfall::Parameters rain;
    rain.intensity_mm_per_hour = 171.43;
    rain.rainfall_duration_seconds = 420.0;
    const QJsonObject first = stormRainChange(rain);
    check(first.value(QStringLiteral("depth_mm")).toDouble() == 20.000167, "event total");
    check(stormRainChange(Storm::fromJson(first).parameters) == first, "stable after loading");
}

void checkRasters(HydrologyFixture::Server &server, HydrologyServerClient &client, StormStore &store)
{
    using Metric = Rainfall::RasterMetric;
    using LayerState = RainfallDepthLayer::State;
    StormResult result;
    result.endpoint = client.endpoint();
    result.job_id = store.selected()->result->job_id;
    result.scenario_id = store.selected()->result->scenario_id;
    result.depth_available = true;
    store.requestTerrain(result.job_id, [&result](const HydrologyServerClient::JsonReply &reply)
                         { result.terrain = reply.object; });
    check(waitFor([&] { return !result.terrain.isEmpty(); }), "terrain job read");

    RainfallDepthLayer layer(&client);
    const auto load = [&](Metric metric)
    {
        layer.load(result, metric);
        return waitFor([&] { return layer.state() != LayerState::Loading; });
    };
    check(load(Metric::StandingDepth) && layer.raster() && layer.raster()->maximum() == 2.5f
              && layer.raster()->hasNativeNodeDepths() && layer.raster()->geometry().columns == 9
              && layer.progressPercent() == 100, "depths on DEM nodes, aligned display quads");
    StormResult quads = result;
    quads.terrain.insert(QStringLiteral("grid_topology"), QStringLiteral("dem-vertex-quads"));
    layer.load(quads);
    check(waitFor([&] { return layer.state() != LayerState::Loading; }) && layer.raster()
              && layer.raster()->geometry().columns == 10 && layer.raster()->geometry().north == 51.1,
          "older cell results");
    server.truncate_rasters = true;
    check(load(Metric::StandingDepth) && layer.state() == LayerState::Failed && !layer.raster(),
          "a truncated raster is never shown");
    server.truncate_rasters = false;
    check(load(Metric::GeneratedRunoff) && layer.raster() && layer.raster()->maximum() == 125.25f, "runoff");
    server.wrong_raster_type = true;
    check(load(Metric::GeneratedRunoff) && layer.state() == LayerState::Failed, "wrong sample type");
    server.wrong_raster_type = false;

    // Switching the quantity cannot publish old data under the new legend.
    // Meanwhile the storms are still being read: rasters do not block them.
    server.raster_delay_ms = 200;
    server.calls.clear();
    layer.load(result, Metric::GeneratedRunoff);
    store.refresh();
    check(waitFor([&] { return server.count(Get, QStringLiteral("/runoff")) == 1
                            && server.count(Get, Storms) == 1; }), "raster and storms side by side");
    check(layer.state() == LayerState::Loading, "still downloading");
    check(load(Metric::ContributingArea) && layer.raster() && layer.metric() == Metric::ContributingArea
              && layer.raster()->maximum() == 9000000.0f, "old download dropped");
    server.raster_delay_ms = 0;

    StormResult without_depth = result;
    without_depth.depth_available = false;
    layer.load(without_depth);
    check(layer.state() == LayerState::Failed && !layer.raster(), "unavailable depth is never requested");
    layer.clear();

    RainfallResultTools tools(&client);
    const qsizetype before_grid = server.calls.size();
    tools.setResult(result);
    check(tools.geometry().valid() && !tools.directionsReady() && server.calls.size() == before_grid,
          "the grid needs no raster");
    const auto inspect = [&](const StormResult &from)
    {
        return tools.inspect(from, 7.95, 51.05) && waitFor([&] { return !tools.busy(); }) && tools.inspected;
    };
    check(inspect(result) && tools.depth == 2.5 && tools.runoff == 125.25 && tools.area == 9000000
              && tools.downstream == 3 && tools.original_elevation == -12.5
              && tools.conditioned_elevation == -10.0, "six quantities of a node");
    tools.loadDirections(result);
    check(waitFor([&] { return !tools.busy(); }) && tools.directionsReady() && tools.directions().size() == 100
              && tools.directions().front() == 3 && tools.directions().back() == 0, "flow directions");
    const qsizetype before_cached = server.calls.size();
    check(inspect(result) && server.calls.size() == before_cached + 5, "known direction is not read again");
    tools.clear();
    check(!tools.inspect(result, 0, 0) && !tools.selected, "outside the grid");
    check(inspect(without_depth) && !tools.depth, "a node without depth");

    // A very large result is shown as an overview, but inspected exactly.
    server.grid_side = 6001;
    StormResult large = result;
    large.terrain = {};
    store.requestTerrain(result.job_id, [&large](const HydrologyServerClient::JsonReply &reply)
                         { large.terrain = reply.object; });
    check(waitFor([&] { return !large.terrain.isEmpty(); }), "large terrain job");
    server.calls.clear();
    layer.load(large, Metric::ContributingArea);
    check(waitFor([&] { return layer.state() != LayerState::Loading; }, 60000) && layer.raster()
              && layer.stride() == 2 && layer.raster()->geometry().columns == 3001
              && !layer.raster()->hasNativeNodeDepths() && layer.raster()->maximum() == 9000000.0f
              && server.count(Get, QStringLiteral("stride=2")) == 36, "overview of a large result");
    // --- The visible part of it in full resolution ---------------------------------
    {
        const Rainfall::DepthGeometry grid = layer.resultGrid();
        const auto viewAt = [&grid](double column, double row, double cell_pixels)
        {
            return Rainfall::DepthView{(grid.west + column * grid.step_lon + 180.0) / 360.0,
                                       Rainfall::mercatorY(grid.north - row * grid.step_lat),
                                       cell_pixels * 360.0 / grid.step_lon, 1600.0, 1000.0};
        };
        const std::int64_t budget = Rainfall::MaximumDrawnCells;
        server.numbered_nodes = true;
        server.calls.clear();
        RainfallDepthDetail detail(&client);
        int changes = 0;
        QObject::connect(&detail, &RainfallDepthDetail::dueNow, &detail, &RainfallDepthDetail::load);
        QObject::connect(&detail, &RainfallDepthDetail::changed, &detail, [&changes] { ++changes; });
        const auto reads = [&server] { return server.count(Get, QStringLiteral("upstream-area?x=")); };
        const auto readAt = [&](const Rainfall::DepthView &view)
        {
            const int before = changes;
            detail.follow(view, budget);
            return waitFor([&] { return changes > before && !detail.loading(); });
        };
        // The raster has the numbers of the nodes where they are on the map.
        const auto rightPlaces = [&]
        {
            const Rainfall::DepthRaster *raster = detail.raster();
            if (raster == nullptr)
                return false;
            const Rainfall::DepthGeometry &part = raster->geometry();
            const auto &level = raster->levels().front();
            for (const int y : {0, part.rows / 2, part.rows - 1})
                for (const int x : {0, part.columns / 2, part.columns - 1})
                {
                    // The south-east corner: a node for quads, else the end of a block.
                    const double shift = raster->cornerMaximumDisplay() ? 0.5 : 0.0;
                    const double column = (part.west + (x + 1) * part.step_lon - grid.west) / grid.step_lon + shift;
                    const double row = (grid.north - part.north + (y + 1) * part.step_lat) / grid.step_lat + shift;
                    const double number = (std::lround(std::min(row, 6001.0)) - 1.0) * 6001.0
                        + std::lround(std::min(column, 6001.0));
                    if (level.at(x, y) != float(number))
                        return false;
                }
            return true;
        };

        detail.setResult(large, Metric::ContributingArea, grid, 8);
        detail.follow(viewAt(3000, 3000, 0.3), budget);
        check(!detail.due() && !waitFor([&] { return reads() > 0; }, 200), "zoomed out, the overview is enough");
        check(readAt(viewAt(3000, 3000, 6)) && detail.stride() == 1 && rightPlaces()
                  && detail.raster()->cornerMaximumDisplay(), "zoomed in, single cells");
        const int first_reads = reads();
        const Rainfall::DepthRaster *first = detail.raster();
        const double view_columns = 1600.0 / 6.0;
        detail.follow(viewAt(3000 + 0.25 * view_columns, 3000, 6), budget);
        check(!waitFor([&] { return reads() > first_reads; }, 200), "a short pan stays inside the margin");
        detail.follow(viewAt(3000 + 0.4 * view_columns, 3000, 6), budget);
        check(detail.raster() == first
                  && Rainfall::visibleGrid(detail.raster()->geometry(), viewAt(3000 + 0.4 * view_columns, 3000, 6)).x1
                      < detail.raster()->geometry().columns, "read again while the margin still fills the map");
        check(waitFor([&] { return detail.raster() != first; }) && rightPlaces(), "and replaced when it has arrived");
        check(readAt(viewAt(3000, 3000, 2)) && detail.stride() == 2 && rightPlaces(), "blocks in between");
        const int before_closer = reads();
        const int stride_before = detail.stride();
        detail.follow(viewAt(3000, 3000, 12), budget);
        check(detail.stride() == stride_before && waitFor([&] { return detail.stride() == 1; })
                  && reads() > before_closer && rightPlaces(), "closer still");
        for (const auto &corner : {std::pair<int, int>(0, 0), std::pair<int, int>(6000, 6000)})
        {
            check(readAt(viewAt(corner.first, corner.second, 6)) && detail.stride() == 1 && rightPlaces(), "at a corner");
            check(readAt(viewAt(corner.first, corner.second, 1.2)) && detail.stride() == 2 && rightPlaces(),
                  "blocks at a corner");
        }
        const int settled = reads();
        detail.follow(viewAt(6000, 6000, 1.2), budget);
        check(!waitFor([&] { return reads() > settled; }, 200), "the end of the result is not asked for again");

        // Another reader comes first.
        server.raster_delay_ms = 100;
        detail.follow(viewAt(2000, 2000, 6), budget);
        check(waitFor([&] { return detail.loading(); }), "reading");
        detail.stop();
        check(!detail.loading() && detail.due() && detail.raster() != nullptr, "gives way, and what was read stays");
        check(client.requestRasterWindow(Metric::ContributingArea, large.job_id, large.scenario_id, 0, 0, 1, 1,
                                         [](HydrologyServerClient::RasterReply) {}), "the request is free");
        client.cancelRasterWindow();
        server.raster_delay_ms = 0;
        detail.load();
        check(waitFor([&] { return !detail.loading(); }) && rightPlaces() && !detail.due(), "then goes on");

        server.truncate_rasters = true;
        check(readAt(viewAt(4000, 2000, 6)) && !detail.error().isEmpty() && detail.raster() != nullptr, "failed");
        server.truncate_rasters = false;
        const int after_failure = reads();
        detail.follow(viewAt(4000, 2000, 6), budget);
        check(!waitFor([&] { return reads() > after_failure; }, 1000), "not again at once");
        check(waitFor([&] { detail.follow(viewAt(4000, 2000, 6), budget); return detail.error().isEmpty(); })
                  && rightPlaces(), "but later");
        detail.follow(viewAt(4000, 2000, 0.3), budget);
        check(detail.raster() == nullptr, "nothing is kept zoomed out");
        detail.setResult(large, Metric::ContributingArea, grid, 1);
        detail.follow(viewAt(4000, 2000, 6), budget);
        check(!waitFor([&] { return detail.loading(); }, 200), "a complete raster needs no details");
        server.numbered_nodes = false;
    }

    layer.clear();
    check(layer.stride() == 1, "no overview without a raster");
    tools.loadDirections(large);
    check(waitFor([&] { return !tools.busy(); }, 60000) && tools.directionsReady()
              && tools.directionGrid().columns == 3001 && tools.directions().size() == 3001U * 3001U
              && tools.directions().front() == 3, "overview of the directions");
    server.calls.clear();
    check(inspect(large) && tools.geometry().columns == 6001 && tools.downstream == 3
              && server.count(Get, QStringLiteral("width=1&height=1")) == 6
              && server.count(Get, QStringLiteral("stride")) == 0, "a cell of the full grid");
    server.grid_side = 10;
}

void checkEstimates(HydrologyFixture::Server &server, HydrologyServerClient &client, StormStore &store)
{
    using Obstacle = StormEstimate::Obstacle;
    const QString Estimate = QStringLiteral("/estimate");
    check(store.estimate() == nullptr && server.count(Get, Estimate) == 0, "an older server is not asked");
    server.estimate = QJsonObject();
    client.start();
    check(waitFor([&] { return store.estimate() != nullptr; }) && store.estimate()->measured
              && stormEstimateText(*store.estimate()).contains(QStringLiteral("3 min"))
              && stormEstimateText(*store.estimate()).contains(QStringLiteral("168 million")), "estimate");
    server.calls.clear();
    store.edit(stormRunoffChange(store.selected()->parameters));
    store.edit({{QStringLiteral("name"), QStringLiteral("Zebra")}});
    waitFor([] { return false; }, 700);
    check(store.estimate() && server.count(Get, Estimate) == 0, "a new name takes no longer");

    server.estimate = QJsonObject{{QStringLiteral("obstacle"), QStringLiteral("memory")},
                                  {QStringLiteral("memory_bytes"), 40.0e9},
                                  {QStringLiteral("suggested_grid_coarsening"), 3}};
    store.edit(stormAreaChange(square(2.0)));
    check(store.estimate() == nullptr, "a changed area has no estimate yet");
    check(waitFor([&] { return store.estimate() != nullptr; })
              && store.estimate()->obstacle == Obstacle::Memory
              && stormEstimateText(*store.estimate()).contains(QStringLiteral("90 m")), "too large, with a way out");
    server.estimate = QJsonObject();
    check(waitFor([&] { return store.estimate() && store.estimate()->obstacle == Obstacle::None; }),
          "asked again until it fits");

    // --- In chunks ---
    int asked = 0;
    const QMetaObject::Connection counting = QObject::connect(&store, &StormStore::chunksNeeded, [&asked] { ++asked; });
    // Less memory is free than the estimate still says.
    server.estimate = HydrologyFixture::Server::chunksEstimate();
    server.needs_chunks = true;
    store.calculate();
    check(waitFor([&] { return asked == 1; }) && store.estimate()->needsChunks() && store.error().isEmpty()
              && store.selected()->state != Storm::State::Calculating, "asks before a calculation in chunks");
    waitFor([] { return false; }, 300);
    check(asked == 1, "asks once");
    const QString question = stormChunksQuestion(*store.estimate());
    check(question.contains(QStringLiteral("40.0 GB")) && question.contains(QStringLiteral("50.0 GB"))
              && question.contains(QStringLiteral("2 h")) && question.contains(QStringLiteral("90 m"))
              && question.contains(QStringLiteral("rough guess")), "says why and what it costs");
    server.finish_calculations = false;
    store.calculate(true);
    check(waitFor([&] { return store.selected()->state == Storm::State::Calculating; }), "starts with the consent");
    store.cancelCalculation();
    check(waitFor([&] { return store.selected()->state != Storm::State::Calculating; }), "chunks aborted");
    server.finish_calculations = true;
    server.needs_chunks = false;
    QObject::disconnect(counting);
    // A disk that is too small for the chunks.
    QJsonObject small_disk = HydrologyFixture::Server::chunksEstimate();
    QJsonObject chunks = small_disk.value(QStringLiteral("chunks")).toObject();
    chunks.insert(QStringLiteral("feasible"), false);
    small_disk.insert(QStringLiteral("chunks"), chunks);
    const StormEstimate refused = StormEstimate::fromJson(
        HydrologyFixture::Server::merged(HydrologyFixture::Server::feasibleEstimate(), small_disk));
    check(!refused.feasible() && stormEstimateText(refused).contains(QStringLiteral("50.0 GB")), "no disk space for chunks");
    server.estimate = QJsonObject();
    client.start();
    check(waitFor([&] { return store.estimate() && store.estimate()->obstacle == Obstacle::None; }), "fits again");
    server.calls.clear();
    store.edit(stormGridChange(3));
    check(store.selected()->grid_coarsening == 3 && waitFor([&] { return store.estimate() != nullptr; })
              && server.count(Get, Estimate) == 1
              && server.storms.value(store.selectedId()).value(QStringLiteral("grid_coarsening")).toInt() == 3,
          "a coarser grid is saved and estimated");

    server.progress = {{QStringLiteral("progress"), 0.42}, {QStringLiteral("remaining_seconds"), 130.0}};
    server.finish_calculations = false;
    store.calculate();
    check(waitFor([&] { return store.selected()->state == Storm::State::Calculating; })
              && store.selected()->progress == 0.42 && store.estimate() == nullptr
              && stormRemainingText(*store.selected()).contains(QStringLiteral("2 min")), "progress");
    store.cancelCalculation();
    check(waitFor([&] { return store.selected()->state != Storm::State::Calculating; })
              && waitFor([&] { return store.estimate() != nullptr; }), "aborted and estimated again");
    server.finish_calculations = true;
    server.progress = {};
    server.calculation_error = QStringLiteral("Storm too large: it needs about 40 GB of memory");
    store.calculate();
    check(waitFor([&] { return store.selected()->state == Storm::State::Failed; })
              && stormFailureText(*store.selected()).contains(QStringLiteral("cell size")), "refused at the start");
    server.calculation_error.clear();
    store.edit(stormGridChange(1));
    store.edit(stormAreaChange(square(1.0)));
    server.estimate.reset();
    client.start();
    check(waitFor([&] { return store.estimate() == nullptr; }), "back to the older server");
}
}

int main(int argc, char **argv)
{
    QTemporaryDir root;
    qputenv("XDG_CONFIG_HOME", root.path().toUtf8());
    QCoreApplication app(argc, argv);
    HydrologyFixture::Server server;
    HydrologyServerClientConfiguration configuration;
    if (!root.isValid() || !server.listen())
        return 1;
    configuration.base_url = server.url();
    if (!saveHydrologyServerClientConfiguration(configuration))
        return 1;

    checkJson();

    HydrologyServerClient client;
    StormStore store(&client);
    using State = Storm::State;
    const auto stateIs = [&store](State state) { return store.selected() && store.selected()->state == state; };
    check(!store.unavailableText().isEmpty() && server.calls.isEmpty(), "nothing is read before it is needed");

    // --- An older server ------------------------------------------------------------
    server.saved_storms = false;
    store.activate();
    check(waitFor([&] { return store.unavailableText().contains(QStringLiteral("too old")); })
              && server.calls.isEmpty(), "an old server is named and left alone");
    server.saved_storms = true;
    client.start();
    check(waitFor([&] { return store.listed(); }) && store.storms().isEmpty()
              && store.unavailableText().isEmpty(), "empty list");

    // --- Creating and editing ---------------------------------------------------------
    int created = 0;
    QObject::connect(&store, &StormStore::created, &store, [&created] { ++created; });
    store.create();
    store.create();
    check(waitFor([&] { return created == 1; }) && store.storms().size() == 1 && store.selected()
              && !store.selected()->has_area && stateIs(State::NotCalculated), "one new storm, picked");
    const QString first = store.selectedId();
    const QString first_name = store.selected()->name;

    server.calls.clear();
    store.edit(stormAreaChange(square(1.0)));
    store.edit({{QStringLiteral("name"), QStringLiteral("Zebra")}});
    check(store.selected()->ring == square(1.0) && store.selected()->name == QStringLiteral("Zebra")
              && server.calls.isEmpty(), "edits show at once");
    check(waitFor([&] { return server.storms.value(first).value(QStringLiteral("name"))
                            == QStringLiteral("Zebra"); }) && server.count(Patch, first) == 1,
          "and are saved together");
    check(server.calls.first().body.size() == 2, "only what was changed is sent");

    // Edited, calculated and edited again without waiting for the server.
    Rainfall::Parameters rain = store.selected()->parameters;
    rain.intensity_mm_per_hour = 50.0;
    server.calls.clear();
    server.finish_calculations = false;
    store.edit(stormRainChange(rain));
    store.calculate();
    check(waitFor([&] { return stateIs(State::Calculating); }) && server.calls.at(0).method == Patch
              && server.calls.at(1).method == Post, "saved before it is calculated");
    check(waitFor([&] { return store.selected()->stage == QStringLiteral("terrain"); })
              && stormStageText(*store.selected()).contains(QStringLiteral("Analyzing")), "stage");
    store.cancelCalculation();
    check(waitFor([&] { return stateIs(State::NotCalculated); }), "canceled");
    store.cancelCalculation();
    check(waitFor([&] { return server.count(QStringLiteral("DELETE"), first) == 2; })
              && store.error().isEmpty(), "canceling too late is no error");
    server.finish_calculations = true;
    store.calculate();
    check(waitFor([&] { return stateIs(State::Ready); }) && store.selected()->result
              && store.selected()->result->ring == square(1.0), "calculated by polling");
    server.calls.clear();
    waitFor([] { return false; }, 1300);
    check(server.calls.isEmpty(), "polling ends with the calculation");

    checkRasters(server, client, store);
    store.edit(stormAreaChange(square(1.5)));
    waitFor([&] { return stateIs(State::Outdated); });
    checkEstimates(server, client, store);
    check(waitFor([&] { return store.unavailableText().isEmpty() && store.listed(); }), "connected");
    store.calculate();
    waitFor([&] { return stateIs(State::Ready); });

    store.edit(stormAreaChange(square(0.5)));
    check(waitFor([&] { return stateIs(State::Outdated); }) && store.selected()->result->ring == square(1.0),
          "outdated, with the calculated area");
    server.calculation_error = QStringLiteral("Too many DEM cells within rainfall polygon bounding box");
    store.calculate();
    check(waitFor([&] { return stateIs(State::Failed); }) && store.selected()->result
              && stormFailureText(*store.selected()).contains(QStringLiteral("too large")),
          "a failure keeps the old result");
    server.calculation_error.clear();

    // --- Saving problems ---------------------------------------------------------------
    server.refuse_method = Patch;
    server.refuse_status = 400;
    store.edit({{QStringLiteral("name"), QStringLiteral("Refused")}});
    check(waitFor([&] { return !store.error().isEmpty(); }) && waitFor([&]
          { return store.selected()->name == QStringLiteral("Zebra"); }), "a refused edit is taken back");
    server.refuse_method = Patch;
    server.refuse_status = 503;
    store.edit(stormAreaChange(square(0.25)));
    check(waitFor([&] { return !server.refuse_method.contains(Patch); })
              && waitFor([&] { return store.error().contains(QStringLiteral("503")); }), "busy server");
    store.edit({{QStringLiteral("name"), QStringLiteral("Yak")}});
    check(store.selected()->ring == square(0.25), "an unsaved edit stays visible");
    check(waitFor([&]
          {
              const Storm saved = Storm::fromJson(server.storms.value(first));
              return saved.ring == square(0.25) && saved.name == QStringLiteral("Yak");
          }) && waitFor([&] { return store.error().isEmpty(); }), "and is saved later");

    // --- Several storms ------------------------------------------------------------------
    store.edit({{QStringLiteral("name"), QStringLiteral("Yak 2")}});
    store.duplicate();
    check(waitFor([&] { return created == 2; }) && store.selectedId() != first
              && store.selected()->name == QStringLiteral("Yak 2 (copy)")
              && store.selected()->ring == square(0.25), "copy with the last edit, picked");
    const QString copy = store.selectedId();
    store.create();
    check(waitFor([&] { return created == 3; }) && store.selected()->name == first_name
              && store.storms().size() == 3 && store.storms().first().name == first_name, "sorted by name");
    store.edit({{QStringLiteral("name"), QStringLiteral("Late edit")}});
    const QString third = store.selectedId();
    store.select(copy);
    check(store.selected() == nullptr, "nothing of the previous storm is shown meanwhile");
    check(waitFor([&] { return store.selected() && store.selected()->id == copy; })
              && server.storms.value(third).value(QStringLiteral("name")) == QStringLiteral("Late edit"),
          "picking another storm saves the edit of the first");
    // The map draws the areas of the others too.
    check(store.outline(first) != nullptr && store.outline(third) != nullptr, "outlines of storms once picked");
    client.start();
    store.activate();
    StormStore outlines(&client);
    outlines.activate();
    client.start();
    check(waitFor([&] { return outlines.listed(); }) && outlines.storms().size() == 3
              && outlines.outline(first) == nullptr, "not read before they are wanted");
    server.calls.clear();
    outlines.setOutlinesWanted(true);
    check(waitFor([&] { return outlines.outline(first) && outlines.outline(copy); })
              && *outlines.outline(first) == std::vector<RainfallArea::Ring>{square(0.25)}
              && outlines.outline(third) == nullptr && server.calls.size() == 2,
          "one request per storm with an area");
    store.edit(stormAreaChange(square(0.75)));
    waitFor([&] { return Storm::fromJson(server.storms.value(copy)).ring == square(0.75); });
    outlines.refresh();
    check(waitFor([&] { return *outlines.outline(copy) == std::vector<RainfallArea::Ring>{square(0.75)}; }),
          "a changed area is read again");
    const qsizetype before_refresh = server.calls.size();
    outlines.refresh();
    waitFor([] { return false; }, 300);
    check(server.calls.size() == before_refresh + 1, "unchanged areas are not");
    store.removeSelected();
    check(waitFor([&] { return store.storms().size() == 2; }) && store.selectedId().isEmpty()
              && !server.storms.contains(copy), "deleted");
    store.select(third);
    check(waitFor([&] { return store.selected() != nullptr; }), "picked again");
    server.storms.remove(third);
    store.activate();
    check(waitFor([&] { return store.selectedId().isEmpty(); }) && store.storms().size() == 1,
          "deleted by somebody else");

    // --- Another server ---------------------------------------------------------------------
    store.select(first);
    check(waitFor([&] { return store.selected() != nullptr; }), "picked before the switch");
    HydrologyFixture::Server other;
    if (!other.listen())
        return 1;
    server.calls.clear();
    configuration.base_url = other.url();
    check(saveHydrologyServerClientConfiguration(configuration) && !store.listed(), "connection changed");
    check(waitFor([&] { return store.listed(); }) && store.storms().isEmpty() && store.selected() == nullptr
              && server.calls.isEmpty(), "the other server's storms");

    client.stop();
    if (HydrologyFixture::failures == 0)
        std::puts("Saved storms passed.");
    return HydrologyFixture::failures == 0 ? 0 : 1;
}
