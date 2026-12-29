#include "hydrology_fixture.h"

#include "config/gui_configuration.h"
#include "config/hydrology_server_client_configuration.h"
#include "drainage/drainage_basin_fill.h"
#include "drainage/drainage_marker_hint.h"
#include "drainage/drainage_overlay_cache.h"
#include "drainage/drainage_style.h"
#include "drainage/rainfall_depth_overlay.h"
#include "drainage/rainfall_direction_overlay.h"
#include "drainage/rainfall_legend_content.h"
#include "drainage/rainfall_reliability.h"
#include "drainage/rainfall_selection_overlay.h"
#include "drainage/rainfall_selection_panel.h"
#include "drainage/rainfall_waterway_overlay.h"
#include "drainage/rainfall_waterway_sight.h"
#include "drainage/storm_editor_panel.h"
#include "drainage/storm_inspector.h"
#include "drainage/storm_inspector_dock.h"
#include "drainage/storm_monitor_panel.h"
#include "drainage/storm_result_view.h"
#include "drainage/storm_store.h"
#include "map/bgfx/map_bgfx_hud.h"
#include "map/core/map_snap_slider.h"
#include "widgets/group_box_collapsible.h"

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QLabel>
#include <QLineEdit>
#include <QMainWindow>
#include <QMessageBox>
#include <QProgressBar>
#include <QPushButton>
#include <QSlider>
#include <QTemporaryDir>
#include <QThread>

#include <QSet>

#include <algorithm>
#include <cmath>
#include <functional>
#include <memory>
#include <optional>

// Drainage Editor and Drainage Monitor with their one shared storm. The heatmap
// is driven by the map's HUD legend exactly like in the Distribution Monitor:
// quantity drop-down (with None), palette menu with flip, depth display
// drop-down. Uses the real left sidebars and the inspector against a local HTTP fixture and the real
// HUD, without a GPU.
using HydrologyFixture::check;
using HydrologyFixture::waitFor;

namespace
{
// Whether what is drawn on the map only moves along with it when the
// map is panned, except near the edges. Compares points of the given colour.
bool onlyMoves(const std::function<void(MapBgfxHudCanvas *, const MapBgfx2d::Camera &)> &draw,
               const MapBgfx2d::Camera &start, quint32 argb)
{
    const auto points = [&](double x, double y)
    {
        MapBgfx2d::Camera camera = start;
        camera.center.x += x / start.world_pixels;
        camera.center.y += y / start.world_pixels;
        MapBgfxHudCanvas canvas;
        draw(&canvas, camera);
        std::vector<QPointF> found;
        for (const MapBgfxHudVertex &vertex : canvas.vertices())
            if (vertex.abgr == MapBgfxHudCanvas::premultipliedAbgr(argb))
                found.push_back(QPointF(vertex.x + x, vertex.y + y));
        return found;
    };
    const auto contained = [&start](const std::vector<QPointF> &some, const std::vector<QPointF> &all)
    {
        const QRectF inner(start.viewport_width * 0.25, start.viewport_height * 0.25,
                           start.viewport_width * 0.5, start.viewport_height * 0.5);
        return std::all_of(some.begin(), some.end(), [&](const QPointF &point)
        {
            return !inner.contains(point) || std::any_of(all.begin(), all.end(), [&](const QPointF &other)
                { return (point - other).manhattanLength() < 0.1; });
        });
    };
    const std::vector<QPointF> first = points(0.0, 0.0);
    bool same = first.size() > 20;
    for (int step = 1; step <= 40; ++step)
    {
        const double part = start.viewport_width * 0.005 * step;
        const std::vector<QPointF> next = points(part, -0.5 * part);
        same = same && contained(first, next) && contained(next, first);
    }
    return same;
}

// The HUD as the map shows it, clicked like a user would.
class HudProbe
{
public:
    HudProbe() { this->hud.setFont(QApplication::font()); }

    void show(const MapBgfxHud::Legend &legend)
    {
        this->hud.closePopup();
        this->hud.setLegend(legend);
        build();
    }
    // Opens a drop-down or menu at (x, y) and clicks through its popup until
    // an entry reports the wanted command.
    std::optional<MapBgfxHud::Command> choose(double x, double y,
        const std::function<bool(const MapBgfxHud::Command &)> &wanted)
    {
        const MapBgfxHud::Legend shown = this->hud.legend();
        for (double row = 4.0; row < Height; row += 8.0)
        {
            for (double column = x; column < Width; column += 12.0)
            {
                show(shown);
                click(x, y);
                if (!this->hud.popupOpen())
                    return std::nullopt;
                build();
                const MapBgfxHud::Command command = click(column, row);
                if (wanted(command))
                    return command;
                // Drop-down entries span the whole list.
                if (command.action == MapBgfxHud::Action::LegendVisual)
                    break;
            }
        }
        return std::nullopt;
    }
    // First y (from the top) at which the closed legend opens a popup.
    std::optional<double> popupRow(double x, int number)
    {
        const MapBgfxHud::Legend shown = this->hud.legend();
        bool inside = false;
        for (double y = 0.5; y < Height; y += 2.0)
        {
            show(shown);
            click(x, y);
            const bool opens = this->hud.popupOpen();
            if (opens && !inside && number-- == 0)
            {
                show(shown);
                return y + 4.0;
            }
            inside = opens;
        }
        show(shown);
        return std::nullopt;
    }

    static constexpr double Width = 800.0;
    static constexpr double Height = 600.0;

private:
    MapBgfxHud hud;
    MapBgfxHudCanvas canvas;
    MapBgfxHudTextCache cache;

    void build()
    {
        MapBgfxHud::FrameInputs inputs;
        inputs.viewport = QSizeF(Width, Height);
        inputs.camera = MapBgfx2d::cameraFor(8.0, 50.0, 10.0, Width, Height);
        this->hud.build(&this->canvas, &this->cache, inputs, MapBgfxHud::Palette());
    }
    MapBgfxHud::Command click(double x, double y)
    {
        MapBgfxHud::Command command;
        bool consumed = false;
        this->hud.mouseMove(x, y, nullptr);
        this->hud.mousePress(x, y);
        this->hud.mouseRelease(x, y, &consumed, &command);
        return command;
    }
};

const MapBgfxHud::LegendGroup &quantityGroup(const MapBgfxHud::Legend &legend)
{
    return legend.groups[std::size_t(Rainfall::LegendQuantityGroup)];
}
const MapBgfxHud::LegendGroup &displayGroup(const MapBgfxHud::Legend &legend)
{
    return legend.groups[std::size_t(Rainfall::LegendDisplayModeGroup)];
}
}

int main(int argc, char **argv)
{
    QTemporaryDir root;
    qputenv("XDG_CONFIG_HOME", root.path().toUtf8());
    QApplication app(argc, argv);
    QLocale::setDefault(QLocale::c());
    HydrologyFixture::Server server;
    HydrologyServerClientConfiguration configuration;
    if (!root.isValid() || !server.listen())
        return 1;
    configuration.base_url = server.url();
    if (!saveHydrologyServerClientConfiguration(configuration))
        return 1;

    using Metric = Rainfall::RasterMetric;
    using Mode = Rainfall::DepthDisplayMode;
    using Action = MapBgfxHud::Action;
    using Detail = StormResultView::Detail;
    HydrologyServerClient client;
    StormStore store(&client);
    StormResultView view(&client, &store);
    StormEditorPanel editor(&store);
    StormMonitorPanel monitor(&store, &view);
    // One inspector for both modes in the application.
    StormInspector inspector(&store, &view);
    StormInspector viewer(&store, &view);
    viewer.setEditable(false);
    // As the map workspace does in the Editor and in the Monitor.
    QObject::connect(&editor, &StormEditorPanel::resultOpacityChanged, &view, [&view](int percent)
    {
        view.setOpacityPercent(percent);
        view.setDetail(percent > 0 ? Detail::Heatmap : Detail::Hidden);
    });
    QObject::connect(&monitor, &StormMonitorPanel::resultOpacityChanged, &view, &StormResultView::setOpacityPercent);
    editor.show();
    monitor.show();
    inspector.show();
    viewer.show();
    QComboBox *editor_storms = editor.findChild<QComboBox *>(QStringLiteral("stormSelector"));
    QComboBox *monitor_storms = monitor.findChild<QComboBox *>(QStringLiteral("stormSelector"));
    QPushButton *new_storm = editor.findChild<QPushButton *>(QStringLiteral("stormNew"));
    QPushButton *duplicate = editor.findChild<QPushButton *>(QStringLiteral("stormDuplicate"));
    QPushButton *remove = editor.findChild<QPushButton *>(QStringLiteral("stormDelete"));
    QPushButton *calculate = inspector.findChild<QPushButton *>(QStringLiteral("stormCalculate"));
    QPushButton *abort_calculation = inspector.findChild<QPushButton *>(QStringLiteral("stormAbort"));
    QLineEdit *name = inspector.findChild<QLineEdit *>(QStringLiteral("stormName"));
    QLabel *status = inspector.findChild<QLabel *>(QStringLiteral("stormStatus"));
    QLabel *problem = editor.findChild<QLabel *>(QStringLiteral("stormProblem"));
    QLabel *monitor_status = monitor.findChild<QLabel *>(QStringLiteral("stormStatus"));
    QLabel *viewer_status = viewer.findChild<QLabel *>(QStringLiteral("stormStatus"));
    QLabel *cell = viewer.findChild<QLabel *>(QStringLiteral("stormCell"));
    QLabel *details = viewer.findChild<QLabel *>(QStringLiteral("stormResultDetails"));
    QDoubleSpinBox *viewer_intensity = viewer.findChild<QDoubleSpinBox *>(QStringLiteral("rainfallIntensity"));
    QSlider *show_result = editor.findChild<QSlider *>(QStringLiteral("stormResultOpacity"));
    QSlider *monitor_opacity = monitor.findChild<QSlider *>(QStringLiteral("stormResultOpacity"));
    QDoubleSpinBox *intensity = inspector.findChild<QDoubleSpinBox *>(QStringLiteral("rainfallIntensity"));
    RainfallSelectionPanel *rain = editor.areaTools();
    RainfallArea::Selection &area = rain->selection();
    const auto legend = [&view] { return Rainfall::legendContent(view.legendState()); };
    const auto heatmapShown = [&view] { return view.hasResult() && view.heatmapRaster() != nullptr; };
    const auto recalculate = [&]
    {
        if (!waitFor([&] { return calculate->isEnabled(); }))
            return false;
        const QString before = view.result().scenario_id;
        calculate->click();
        return waitFor([&] { return heatmapShown() && view.result().scenario_id != before; });
    };
    const auto ready = [&store] { return store.selected() && store.selected()->state == Storm::State::Ready; };

    // --- Without a storm -------------------------------------------------------------
    server.saved_storms = false;
    store.activate();
    check(waitFor([&] { return problem->text().contains(QStringLiteral("too old")); })
              && !new_storm->isEnabled() && monitor_status->text() == problem->text(),
          "an old server is explained in both modes");
    server.saved_storms = true;
    client.start();
    check(waitFor([&] { return new_storm->isEnabled(); }) && rain->isHidden() && !name->isVisible()
              && problem->isHidden() && !editor_storms->isEnabled(), "only New storm is offered");
    check(monitor_status->text().contains(QStringLiteral("no calculated storm")), "the monitor says what to do");

    // --- A new storm -----------------------------------------------------------------
    new_storm->click();
    check(waitFor([&] { return !rain->isHidden(); }) && !name->text().isEmpty()
              && editor_storms->currentText() == name->text() && !calculate->isEnabled()
              && status->text().contains(QStringLiteral("Draw a rainfall area")), "a new storm wants an area");
    const QString id = store.selectedId();
    name->setText(QStringLiteral("  Summer storm "));
    name->setModified(true);
    store.refresh();
    waitFor([&] { return false; }, 100);
    check(name->text() == QStringLiteral("  Summer storm "), "reading storms does not disturb typing");
    emit name->editingFinished();
    area.start(RainfallArea::Mode::Rectangle);
    area.beginRectangle({8.0, 50.0});
    area.updateDrag({8.5, 50.5});
    waitFor([&] { return false; }, 500);
    check(!server.storms.value(id).value(QStringLiteral("geometry")).isObject(), "a drag is not saved");
    area.finishDrag({9.0, 51.0});
    check(calculate->isEnabled() && waitFor([&]
          {
              return Storm::fromJson(server.storms.value(id)).ring == area.completed()
                  && server.storms.value(id).value(QStringLiteral("name")) == QStringLiteral("Summer storm");
          }) && area.mode() == RainfallArea::Mode::Rectangle, "area and name are saved without a button");
    check(waitFor([&] { return editor_storms->currentText() == QStringLiteral("Summer storm"); }), "listed");
    check(!view.hasResult() && !view.heatmapRaster(), "no legend before a calculation");

    // --- Storage place ---
    QLabel *stored_in = inspector.findChild<QLabel *>(QStringLiteral("stormPlace"));
    QLineEdit *storm_name = inspector.findChild<QLineEdit *>(QStringLiteral("stormName"));
    check(stored_in->isHidden(), "a server names no storage place");
    waitFor([] { return false; }, 700); // the edits are saved
    const QJsonObject without_place = server.storms.value(id);
    QJsonObject away = without_place;
    away.insert(QStringLiteral("storage_place"), QStringLiteral("x"));
    away.insert(QStringLiteral("storage_place_name"), QStringLiteral("Big disk"));
    away.insert(QStringLiteral("state"), QStringLiteral("unavailable"));
    server.storms.insert(id, away);
    client.start();
    check(waitFor([&] { return !stored_in->isHidden(); }) && stored_in->text().contains(QStringLiteral("Big disk"))
              && status->text().contains(QStringLiteral("not available")) && storm_name->isReadOnly()
              && !calculate->isEnabled(), "nothing can be changed while its drive is away");
    server.storms.insert(id, without_place);
    client.start();
    check(waitFor([&] { return stored_in->isHidden() && !storm_name->isReadOnly(); }), "changeable again");

    // --- Estimate and grid ---------------------------------------------------------------
    QLabel *estimate = inspector.findChild<QLabel *>(QStringLiteral("stormEstimate"));
    QComboBox *grid = inspector.findChild<QComboBox *>(QStringLiteral("stormGrid"));
    QProgressBar *progress = inspector.findChild<QProgressBar *>(QStringLiteral("stormProgress"));
    check(estimate->isHidden() && grid->currentData().toInt() == 1
              && grid->currentText().contains(QStringLiteral("30 m")), "an older server has no estimate");
    server.estimate = QJsonObject{{QStringLiteral("obstacle"), QStringLiteral("disk")},
                                  {QStringLiteral("suggested_grid_coarsening"), 2}};
    client.start();
    check(waitFor([&] { return !estimate->isHidden(); }) && !calculate->isEnabled()
              && estimate->text().contains(QStringLiteral("60 m")), "what does not fit cannot be started");
    // Too large for the memory: the user is asked before it is done in chunks.
    server.estimate = HydrologyFixture::Server::chunksEstimate();
    server.needs_chunks = true;
    server.finish_calculations = false;
    client.start();
    check(waitFor([&] { return calculate->isEnabled()
                                   && estimate->text().contains(QStringLiteral("possible in chunks")); }),
          "chunks are offered");
    const auto answerChunks = [&](QMessageBox::ButtonRole role)
    {
        QMessageBox *box = inspector.findChild<QMessageBox *>();
        if (box == nullptr || !box->text().contains(QStringLiteral("40.0 GB")))
            return false;
        for (QAbstractButton *button : box->buttons())
            if (box->buttonRole(button) == role)
                button->click();
        return waitFor([&] { return inspector.findChild<QMessageBox *>() == nullptr; });
    };
    server.calls.clear();
    calculate->click();
    check(answerChunks(QMessageBox::RejectRole) && !waitFor([&] { return !abort_calculation->isHidden(); }, 300)
              && server.count(QStringLiteral("POST"), QStringLiteral("/calculation")) == 0, "nothing starts without the consent");
    calculate->click();
    check(answerChunks(QMessageBox::AcceptRole) && waitFor([&] { return !abort_calculation->isHidden(); }),
          "calculated in chunks after the consent");
    abort_calculation->click();
    check(waitFor([&] { return !calculate->isHidden(); }), "chunks aborted");
    server.needs_chunks = false;
    server.finish_calculations = true;
    server.estimate = QJsonObject();
    const int coarser = grid->findData(2);
    grid->setCurrentIndex(coarser);
    emit grid->activated(coarser);
    check(waitFor([&] { return !estimate->isHidden() && calculate->isEnabled(); })
              && estimate->text().contains(QStringLiteral("Estimated time"))
              && store.selected()->grid_coarsening == 2 && grid->currentIndex() == coarser, "a coarser grid fits");

    // --- Calculating -----------------------------------------------------------------
    view.setDetail(Detail::Heatmap);
    server.finish_calculations = false;
    calculate->click();
    check(waitFor([&] { return !abort_calculation->isHidden(); }) && calculate->isHidden()
              && status->text().contains(QStringLiteral("Analyzing terrain")) && show_result->isHidden(),
          "progress replaces the button");
    check(progress->maximum() == 0 && !progress->isTextVisible(), "busy without a percentage");
    abort_calculation->click();
    check(waitFor([&] { return !calculate->isHidden(); }), "aborted");
    server.progress = {{QStringLiteral("progress"), 0.37}, {QStringLiteral("remaining_seconds"), 5400.0}};
    calculate->click();
    check(waitFor([&] { return !abort_calculation->isHidden(); }) && progress->text() == QStringLiteral("37%")
              && status->text().contains(QStringLiteral("1 h 30 min")) && estimate->isHidden(),
          "percentage and remaining time");
    abort_calculation->click();
    check(waitFor([&] { return !calculate->isHidden(); }), "aborted again");
    server.finish_calculations = true;
    if (!check(recalculate(), "calculated and shown"))
        return 1;
    check(!calculate->isEnabled() && !show_result->isHidden() && monitor_storms->count() == 1
              && monitor_storms->currentText() == QStringLiteral("Summer storm"), "the monitor has the same storm");

    check(!inspector.findChild<QLabel *>(QStringLiteral("stormCell"))->isVisible()
              && !inspector.findChild<QLabel *>(QStringLiteral("stormResultDetails"))->isVisible(),
          "the Editor's inspector has no result");
    check(viewer.findChild<QLineEdit *>(QStringLiteral("stormName"))->isReadOnly()
              && viewer_intensity->isReadOnly()
              && !viewer.findChild<QComboBox *>(QStringLiteral("stormGrid"))->isEnabled()
              && !viewer.findChild<QPushButton *>(QStringLiteral("stormCalculate"))->isVisible()
              && viewer_status->text().contains(QStringLiteral("Calculated")), "the Monitor's is read-only");

    // --- Editor background, Monitor tools ----------------------------------------------
    view.setShowGrid(true);
    check(!view.showGrid() && !view.inspectable() && !view.inspectAt(7.95, 51.05), "the background has no tools");
    show_result->setValue(0);
    check(!view.hasResult() && !view.heatmapRaster() && !view.simulatedArea(), "background off");
    const int downloads = server.count(QStringLiteral("GET"), QStringLiteral("?x="));
    show_result->setValue(40);
    check(heatmapShown() && view.heatmapStyle().opacity_percent == 40 && server.count(QStringLiteral("GET"), QStringLiteral("?x=")) == downloads,
          "back on without a download");
    // What only opacity changes needs no new globe tiles.
    int new_tiles = 0;
    const QMetaObject::Connection tiles = QObject::connect(&view, &StormResultView::heatmapChanged,
                                                           &view, [&new_tiles] { ++new_tiles; });
    show_result->setValue(60);
    check(new_tiles == 0 && view.heatmapStyle().opacity_percent == 60, "the slider only changes the opacity");
    QObject::disconnect(tiles);

    // --- One collapsible group for all of the storm --------------------------------------
    for (QWidget *panel : {static_cast<QWidget *>(&editor), static_cast<QWidget *>(&monitor)})
    {
        GroupBoxCollapsible *group = panel->findChild<GroupBoxCollapsible *>(QStringLiteral("stormGroup"));
        const QList<QWidget *> children = panel->findChildren<QWidget *>(QString(), Qt::FindDirectChildrenOnly);
        check(children == QList<QWidget *>{group}, "everything is in the group");
        QWidget *slider = panel->findChild<QSlider *>(QStringLiteral("stormResultOpacity"));
        const int height = panel->sizeHint().height();
        check(slider->isVisible(), "expanded at first");
        group->setCollapsed(true);
        check(!slider->isVisible() && panel->sizeHint().height() < height / 2, "collapsed");
        store.refresh();
        waitFor([] { return false; }, 100);
        check(!slider->isVisible(), "an update keeps it collapsed");
        group->setCollapsed(false);
        check(slider->isVisible() && problem->isHidden() && monitor_status->isHidden(),
              "expanding shows only what was there");
    }

    view.setDetail(Detail::Full);
    monitor_opacity->setValue(0);
    check(view.hasResult() && !view.heatmapRaster() && legend().visible, "0 hides the heatmap, not the legend");
    monitor_opacity->setValue(75);
    check(heatmapShown(), "and back");
    QLabel *marker_hint = viewer.findChild<QLabel *>(QStringLiteral("stormMarkerHint"));
    check(view.showGrid() && view.inspectable() && cell->isHidden() && marker_hint->isVisible()
              && marker_hint->text() == DrainageMarkerHint::setText() && details->isVisible(), "monitor tools");
    {
        MapBgfxHudCanvas hint;
        MapBgfxHudTextCache texts;
        const auto inside = [&hint](const QSizeF &viewport)
        {
            return std::all_of(hint.vertices().cbegin(), hint.vertices().cend(), [&](const MapBgfxHudVertex &vertex)
            {
                return vertex.x >= 0.0 && vertex.y >= 0.0 && vertex.x <= viewport.width() && vertex.y <= viewport.height();
            });
        };
        for (const QSizeF &viewport : {QSizeF(800.0, 600.0), QSizeF(200.0, 600.0)})
        {
            hint.clear();
            DrainageMarkerHint::draw(&hint, &texts, viewport, QPointF(), app.font(), MapBgfxHud::Palette());
            check(!hint.vertices().isEmpty() && inside(viewport), "the map explains the right click");
            // On a drawing that is moved with the map it stays in place.
            MapBgfxHudCanvas moved;
            DrainageMarkerHint::draw(&moved, &texts, viewport, QPointF(-160.0, 30.0), app.font(), MapBgfxHud::Palette());
            check(moved.vertices().size() == hint.vertices().size()
                      && std::abs(moved.vertices().first().x - 160.0 - hint.vertices().first().x) < 0.01
                      && std::abs(moved.vertices().last().y + 30.0 - hint.vertices().last().y) < 0.01, "at the same place");
        }
        check(texts.containsText(DrainageMarkerHint::setText(), app.font()), "in full where there is room");
    }
    check(view.inspectAt(7.95, 51.05) && waitFor([&] { return cell->text().contains(QStringLiteral("125.25")); })
              && cell->isVisible() && marker_hint->text() == DrainageMarkerHint::moveText(), "a node is described");
    QCheckBox *directions = monitor.findChild<QCheckBox *>(QStringLiteral("rainfallShowDirections"));
    view.clearInspection();
    directions->click();
    check(view.resultTools().work() == RainfallResultTools::Work::Directions && view.inspectAt(7.95, 51.05)
              && cell->text().contains(QStringLiteral("Reading"))
              && waitFor([&] { return cell->text().contains(QStringLiteral("125.25")); }),
          "a click during a download is answered after it");
    check(waitFor([&] { return view.showDirections(); }) && directions->isChecked(), "flow directions");
    // Panning must not choose other cells.
    for (const double zoom : {9.0, 10.3, 11.6, 13.0})
    {
        const Rainfall::DepthGeometry grid{3600, 3600, 7.9, 51.1, 1.0 / 3600.0, 1.0 / 3600.0, true};
        const MapBgfx2d::Camera start = MapBgfx2d::cameraFor(8.4, 50.6, zoom, 800.0, 600.0);
        const auto around = [&](double x, double y)
        {
            MapBgfx2d::Camera at = start;
            at.center.x += x / at.world_pixels;
            at.center.y += y / at.world_pixels;
            std::vector<std::pair<int, int>> cells;
            for (const Rainfall::Cell &cell : RainfallDirectionOverlay::sampledCells(grid, &at, false))
            {
                const MapBgfx2d::WorldPoint world = MapBgfx2d::worldFromWgs84(
                    grid.west + (cell.x + 0.5) * grid.step_lon, grid.north - (cell.y + 0.5) * grid.step_lat);
                const MapBgfx2d::ScreenPoint point = MapBgfx2d::screenFromWorld(start, world);
                if (std::abs(point.x - 400.0) < 200.0 && std::abs(point.y - 300.0) < 200.0)
                    cells.push_back({cell.y, cell.x});
            }
            return cells;
        };
        const std::vector<std::pair<int, int>> first = around(0.0, 0.0);
        bool same = first.size() > 30;
        for (int step = 1; step <= 30; ++step)
            same = same && around(step * 3.3, step * -1.7) == first;
        check(same, "panning keeps the flow directions");
    }
    check(RainfallDirectionOverlay::firstSample(0, 8) == 0 && RainfallDirectionOverlay::firstSample(9, 8) == 16
              && RainfallDirectionOverlay::sampleStride(3.0, 1000) == 16 && RainfallDirectionOverlay::sampleStride(40.0, 1000) == 1,
          "which cells have a direction");

    // --- Drainage basin of a cell ------------------------------------------------------
    using Basin = DrainageBasin::State;
    const DrainageBasin &basin = view.drainageBasin();
    QPushButton *basin_button = viewer.findChild<QPushButton *>(QStringLiteral("stormBasin"));
    QProgressBar *basin_progress = viewer.findChild<QProgressBar *>(QStringLiteral("stormBasinProgress"));
    QLabel *basin_text = viewer.findChild<QLabel *>(QStringLiteral("stormBasinText"));
    // Found by its base class: it has no Q_OBJECT of its own.
    MapSnapSlider *basin_strength = static_cast<MapSnapSlider *>(
        viewer.findChild<QSlider *>(QStringLiteral("stormBasinStrength")));
    int basin_changes = 0;
    QObject::connect(&view, &StormResultView::basinChanged, &view, [&basin_changes] { ++basin_changes; });
    const auto deletions = [&] { return server.count(QStringLiteral("DELETE"), QStringLiteral("/catchment-tasks/")); };
    check(basin_button->isVisible() && basin_button->isEnabled() && basin_progress->isHidden()
              && basin_text->isHidden() && basin_strength->isHidden() && !view.showBasin() && basin_changes == 0,
          "a cell with terrain offers its basin");
    basin_button->click();
    check(basin.state() == Basin::Running && !basin_progress->isHidden()
              && basin_button->text() == QStringLiteral("Abort"), "outlining a basin");
    check(waitFor([&] { return basin.state() == Basin::Shown; }) && basin.rings().size() == 1
              && basin.rings().front().size() == 4 && basin_progress->isHidden()
              && basin_text->text()
                  == QStringLiteral("Drainage basin: %1 km²").arg(QLocale().toString(1234.6, 'f', 1)), "basin outlined");
    const QJsonObject asked = [&]
    {
        for (const HydrologyFixture::Call &call : std::as_const(server.calls))
            if (call.method == QStringLiteral("POST") && call.path.endsWith(QStringLiteral("/catchment-tasks")))
                return call.body;
        return QJsonObject();
    }();
    check(asked == QJsonObject({{QStringLiteral("x"), 0}, {QStringLiteral("y"), 0}, {QStringLiteral("outline"), true}}),
          "the inspected cell is asked for");
    MapBgfxHudCanvas map;
    RainfallSelectionOverlay::drawBasin(&map, basin.rings(), QSizeF(800.0, 600.0),
        RainfallSelectionOverlay::projector2d(basin.rings().front(), MapBgfx2d::cameraFor(8.4, 50.6, 9.0, 800.0, 600.0)),
        false, DrainageStyle::basinBorderWidth(view.basinStrength()));
    check(!map.vertices().isEmpty(), "the basin is drawn");

    const int served = deletions();
    // The outline stays while its cells are looked at.
    check(view.inspectAt(8.45, 50.55) && basin.state() == Basin::Shown
              && waitFor([&] { return view.resultTools().inspected; })
              && basin_button->text() == QStringLiteral("Show drainage basin") && basin_text->isHidden(),
          "another cell keeps the outline");
    check(view.inspectAt(7.95, 51.05) && waitFor([&] { return view.resultTools().inspected; })
              && basin_button->isHidden() && !basin_text->isHidden(), "back on the outlet");

    // The slider hides the basin, but keeps it.
    check(!basin_strength->isHidden() && view.showBasin() && basin_changes == 1
              && basin_strength->activeValue() == DrainageStyle::DefaultBasinStrength, "shown at the default strength");
    basin_strength->setActiveValue(80);
    check(view.basinStrength() == 80 && basin_changes == 2, "stronger");
    basin_strength->setValue(2);
    check(basin_strength->value() == 0 && view.basinStrength() == 0 && !view.showBasin() && basin_changes == 3
              && basin.state() == Basin::Shown && !basin_strength->isHidden(), "snaps to hidden");
    basin_strength->setValue(1);
    check(basin_strength->activeValue() == 1 && view.showBasin(), "a small step leaves Off");
    basin_strength->setActiveValue(0);
    check(view.inspectAt(8.45, 50.55) && waitFor([&] { return view.resultTools().inspected; })
              && !basin_strength->isHidden() && !basin_button->isHidden(), "another cell while hidden");
    basin_button->click();
    check(view.basinStrength() == DrainageStyle::DefaultBasinStrength
              && waitFor([&] { return basin.state() == Basin::Shown; }) && view.showBasin()
              && basin_strength->activeValue() == DrainageStyle::DefaultBasinStrength, "asking for a basin shows it");
    view.clearBasin();
    check(basin.rings().empty() && basin_strength->isHidden() && basin_text->isHidden(), "basin gone");
    check(view.inspectAt(7.95, 51.05) && waitFor([&] { return view.resultTools().inspected; })
              && !basin_button->isHidden(), "the outlet offers it again");

    // --- The tint of a basin -------------------------------------------------------------
    {
        const auto filled = [](const std::vector<RainfallArea::Ring> &rings, const MapBgfx2d::Camera &at)
        {
            MapBgfxHudCanvas canvas;
            DrainageBasinFill::draw(&canvas, rings, QSizeF(800.0, 600.0),
                                    RainfallSelectionOverlay::projector2d(rings.front(), at), 0x40ff5fd2);
            double sum = 0.0;
            for (qsizetype i = 0; i + 3 < canvas.vertices().size(); i += 4)
                sum += std::abs(double(canvas.vertices()[i + 1].x - canvas.vertices()[i].x)
                                * double(canvas.vertices()[i + 2].y - canvas.vertices()[i + 1].y));
            return sum;
        };
        const MapBgfx2d::Camera at = MapBgfx2d::cameraFor(8.4, 50.6, 9.0, 800.0, 600.0);
        const auto square = [](double half) -> RainfallArea::Ring
        {
            return {{8.4 - half, 50.6 - half}, {8.4 + half, 50.6 - half}, {8.4 + half, 50.6 + half}, {8.4 - half, 50.6 + half}};
        };
        const auto expected = [&at](double half)
        {
            const auto a = MapBgfx2d::worldFromWgs84(8.4 - half, 50.6 - half), b = MapBgfx2d::worldFromWgs84(8.4 + half, 50.6 + half);
            return std::abs((b.x - a.x) * (b.y - a.y)) * at.world_pixels * at.world_pixels;
        };
        const double whole = filled({square(0.2)}, at), holed = filled({square(0.2), square(0.1)}, at);
        check(std::abs(whole / expected(0.2) - 1.0) < 0.02
                  && std::abs(holed / (expected(0.2) - expected(0.1)) - 1.0) < 0.02, "filled, but not in holes");
        check(std::abs(filled({square(5.0)}, at) - 800.0 * 600.0) < 1.0
                  && filled({square(0.2)}, MapBgfx2d::cameraFor(20.0, 50.6, 9.0, 800.0, 600.0)) == 0.0,
              "limited to the view");
        const DrainageBasinFill::Rings world = DrainageBasinFill::worldRings({square(0.2)});
        const MapBgfx2d::WorldPoint middle = MapBgfx2d::worldFromWgs84(8.4, 50.6);
        const int x = int(middle.x * 1024.0), y = int(middle.y * 1024.0);
        const QPoint pixel(int((middle.x * 1024.0 - x) * 256.0), int((middle.y * 1024.0 - y) * 256.0));
        const QImage tint = DrainageBasinFill::tile(QImage(), 0.75, world, 10, x, y, 0x80ff5fd2);
        check(tint.pixelColor(pixel).alpha() == 128 && std::abs(tint.pixelColor(pixel).red() - 255) <= 2
                  && DrainageBasinFill::tile(QImage(), 0.75, world, 10, x + 5, y, 0x80ff5fd2).isNull(), "tinted tile");
        QImage heat(256, 256, QImage::Format_RGBA8888_Premultiplied);
        heat.fill(QColor(0, 0, 255));
        const QImage beside = DrainageBasinFill::tile(heat, 0.6, world, 10, x + 5, y, 0x80ff5fd2);
        const QImage both = DrainageBasinFill::tile(heat, 0.6, world, 10, x, y, 0x80ff5fd2);
        check(beside.pixelColor(0, 0).alpha() == 153 && both.pixelColor(pixel).alpha() == 204
                  && both.pixelColor(pixel).red() > 100, "the heatmap keeps its opacity below the tint");
    }

    server.basin_cut_off = true;
    basin_button->click();
    check(waitFor([&] { return basin.state() == Basin::Shown; }) && basin.cutOff()
              && basin_text->text().contains(QStringLiteral("Warning")), "warned at the edge of the terrain");
    check(deletions() == served, "nothing to abort so far");

    server.finish_outlines = false;
    const auto running = [&]
    {
        view.clearBasin();
        const int polls = server.count(QStringLiteral("GET"), QStringLiteral("/catchment-tasks/"));
        basin_button->click();
        return waitFor([&] { return server.count(QStringLiteral("GET"), QStringLiteral("/catchment-tasks/")) > polls + 1; })
            && basin.state() == Basin::Running;
    };
    check(running(), "a long outline");
    basin_button->click();
    check(basin.state() == Basin::None && waitFor([&] { return deletions() == served + 1; }), "aborted on the server");
    // Before the server has answered with the name of the task.
    basin_button->click();
    basin_button->click();
    check(basin.state() == Basin::None && waitFor([&] { return deletions() == served + 2; }), "aborted at once");
    check(running() && view.inspectAt(8.45, 50.55) && basin.state() == Basin::None
              && waitFor([&] { return deletions() == served + 3; }), "another cell ends the wait");
    check(view.inspectAt(7.95, 51.05) && waitFor([&] { return view.resultTools().inspected; }), "the outlet again");
    server.finish_outlines = true;
    server.refuse_method = QStringLiteral("POST");
    server.refuse_status = 429;
    basin_button->click();
    check(waitFor([&] { return basin.state() == Basin::Failed; })
              && basin_text->text().contains(QStringLiteral("refused by the fixture")) && basin_button->isEnabled()
              && basin_button->text() == QStringLiteral("Show drainage basin"), "a failure is explained");
    basin_button->click();
    check(waitFor([&] { return basin.state() == Basin::Shown; }), "tried again");

    check(!view.inspectAt(0.0, 0.0) && basin.state() == Basin::None && !view.inspecting() && cell->isHidden()
              && marker_hint->text() == DrainageMarkerHint::setText(),
          "a click beside the result ends the inspection");
    view.setDetail(Detail::Heatmap);
    check(!view.inspecting(), "the Editor marks no cell");
    view.setDetail(Detail::Full);

    const auto changed = [&](double mm_per_hour)
    {
        intensity->setValue(mm_per_hour);
        return waitFor([&] { return store.selected()->state == Storm::State::Outdated; });
    };
    // --- Contributing area is the first quantity and the default -------------------
    MapBgfxHud::Legend shown = legend();
    check(shown.visible && quantityGroup(shown).values
              == QVector<int>({Rainfall::LegendNoQuantity, int(Metric::ContributingArea),
                               int(Metric::StormVolume), int(Metric::FlowSpeed),
                               int(Metric::StandingDepth), int(Metric::GeneratedRunoff)}),
          "None and every quantity are offered");
    check(quantityGroup(shown).current == 1 && quantityGroup(shown).ramp.maximum == 9000000.0
              && view.heatmapStyle().metric == Metric::ContributingArea,
          "contributing area is shown without choosing it");
    view.setHeatmapQuantity(Metric::StandingDepth);
    check(waitFor([&] { return view.heatmapRaster() != nullptr; }), "depth downloaded");
    shown = legend();
    check(quantityGroup(shown).current == 4
              && quantityGroup(shown).items.at(4).contains(QStringLiteral("Standing-water depth [m]")),
          "standing water is current, with its unit");
    check(quantityGroup(shown).ramp.visible && quantityGroup(shown).ramp.maximum == 2.5
              && quantityGroup(shown).ramp.unit == QStringLiteral("m") && shown.palettes.size() == 9,
          "ramp range, unit and all palettes");
    check(displayGroup(shown).items.size() == 2 && displayGroup(shown).current == 0
              && !displayGroup(shown).ramp.visible, "native depths offer the two display modes");

    // --- The same clicks as on the Distribution Monitor --------------------------
    HudProbe hud;
    const double x = HudProbe::Width - 200.0;
    hud.show(shown);
    const std::optional<double> quantity_row = hud.popupRow(x, 0);
    check(quantity_row.has_value(), "the quantity is a drop-down");
    const std::optional<MapBgfxHud::Command> choice = hud.choose(x, quantity_row.value_or(0.0),
        [](const MapBgfxHud::Command &command)
        {
            return command.action == Action::LegendVisual
                && command.value == int(Metric::ContributingArea);
        });
    check(choice && choice->group == Rainfall::LegendQuantityGroup, "contributing area can be clicked");
    hud.show(shown);
    // Combo and ramp are separate popups with a gap between them.
    const double ramp_row = quantity_row.value_or(0.0) + 34.0;
    const std::optional<MapBgfxHud::Command> flip = hud.choose(x, ramp_row,
        [](const MapBgfxHud::Command &command)
        { return command.action == Action::LegendPalette && command.flipped; });
    check(flip && flip->group == Rainfall::LegendQuantityGroup, "the ramp's menu flips a palette");

    // --- Depth display ------------------------------------------------------------
    view.setDepthDisplayMode(Mode::Smooth);
    check(view.heatmapStyle().mode == Mode::Smooth && displayGroup(legend()).current == 1,
          "smooth display chosen");

    // --- Quantity -----------------------------------------------------------------
    view.setHeatmapQuantity(Metric::ContributingArea);
    check(view.heatmapRaster() == nullptr
              && quantityGroup(legend()).items.at(1).endsWith(QStringLiteral(" %")),
          "the new quantity reports its download in the drop-down");
    check(waitFor([&] { return view.heatmapRaster() != nullptr; }), "area downloaded");
    shown = legend();
    check(quantityGroup(shown).current == 1 && quantityGroup(shown).ramp.logarithmic
              && quantityGroup(shown).ramp.maximum == 9000000.0 && displayGroup(shown).items.isEmpty()
              && view.heatmapStyle().mode == Mode::Engineering,
          "area is logarithmic and has no depth display");
    const int requests = server.count(QStringLiteral("GET"), QStringLiteral("?x="));
    view.setHeatmapQuantity(std::nullopt);
    shown = legend();
    check(view.heatmapRaster() == nullptr && shown.visible && quantityGroup(shown).current == 0
              && quantityGroup(shown).items.size() == 6 && !quantityGroup(shown).ramp.visible,
          "None hides the heatmap but keeps the legend");
    view.setHeatmapQuantity(Metric::ContributingArea);
    check(view.heatmapRaster() != nullptr && server.count(QStringLiteral("GET"), QStringLiteral("?x=")) == requests,
          "switching back on needs no download");

    // --- Water volume and flow speed ------------------------------------------------
    QLabel *reliability = viewer.findChild<QLabel *>(QStringLiteral("stormReliability"));
    const auto count = [&server](const char *method, const char *part)
    { return server.count(QLatin1String(method), QLatin1String(part)); };
    check(quantityGroup(legend()).items.at(1).endsWith(QStringLiteral("from terrain data"))
              && quantityGroup(legend()).items.at(3).endsWith(QStringLiteral("rough estimate"))
              && quantityGroup(legend()).items.at(4).endsWith(QStringLiteral("simplified model"))
              && reliability->isVisible() && reliability->text().contains(QStringLiteral("From terrain data")),
          "every quantity says how reliable it is");
    // The cells inspected above have already made the server calculate them.
    client.start();
    check(waitFor(heatmapShown) && view.flow().state() == StormFlowPreparation::State::None,
          "nothing is calculated before somebody asks");
    server.finish_flow = false;
    const int speed_reads = count("GET", "/flow/speed");
    const int polls_before = count("GET", "/flow") - count("GET", "/flow/");
    view.setHeatmapQuantity(Metric::FlowSpeed);
    check(view.legendState().download == Rainfall::LegendState::Download::Preparing
              && quantityGroup(legend()).items.at(3).contains(QStringLiteral("Calculating"))
              && waitFor([&] { return count("GET", "/flow") - count("GET", "/flow/") > polls_before + 1; })
              && count("GET", "/flow/speed") == speed_reads,
          "the server is given time to calculate the speed");
    server.finish_flow = true;
    check(waitFor(heatmapShown) && view.heatmapStyle().metric == Metric::FlowSpeed
              && quantityGroup(legend()).ramp.maximum == double(1.23f) && !quantityGroup(legend()).ramp.logarithmic
              && quantityGroup(legend()).ramp.unit == QStringLiteral("m/s")
              && quantityGroup(legend()).ramp.note.contains(QStringLiteral("twice as fast")), "speed is shown");
    check(reliability->text().contains(QStringLiteral("Rough estimate"))
              && reliability->text().contains(QStringLiteral("not for design")), "and what it is worth");
    for (const Metric metric : Rainfall::HeatmapQuantities)
    {
        // At once, not only when its download has finished.
        view.setHeatmapQuantity(metric);
        check(reliability->isVisible() && reliability->text().startsWith(Rainfall::quantityName(metric))
                  && reliability->text().contains(Rainfall::reliabilityTitle(Rainfall::reliability(metric)))
                  && reliability->text().contains(Rainfall::reliabilityNote(metric))
                  && reliability->text().contains(Rainfall::reliabilityDetails(metric)),
              "the inspector explains every quantity");
        check(waitFor(heatmapShown) && quantityGroup(legend()).ramp.note.contains(Rainfall::reliabilityNote(metric)),
              "and so does the legend");
    }
    view.setHeatmapQuantity(std::nullopt);
    check(!reliability->isVisible(), "nothing shown, nothing to explain");
    view.setHeatmapQuantity(Metric::FlowSpeed);
    check(waitFor(heatmapShown), "speed again");
    const int prepared = count("POST", "/flow");
    view.setHeatmapQuantity(Metric::StormVolume);
    check(waitFor(heatmapShown) && quantityGroup(legend()).ramp.logarithmic
              && quantityGroup(legend()).ramp.maximum == 4321.0 && count("POST", "/flow") == prepared,
          "the volume was calculated with it");
    check(view.inspectAt(7.95, 51.05) && waitFor([&] { return cell->text().contains(QStringLiteral("[m³]: 4320")); })
              && waitFor([&] { return cell->text().contains(QStringLiteral("about 1.2 m/s, likely between 0.6 and 2.5")); })
              && cell->text().contains(QStringLiteral("Rough estimate")), "a cell has both, with the range of the speed");
    client.start();
    server.refuse_method = QStringLiteral("POST");
    server.refuse_status = 500;
    const bool failed = waitFor([&] { return view.legendState().download == Rainfall::LegendState::Download::Failed; });
    check(failed
              && monitor_status->text().contains(QStringLiteral("refused by the fixture")), "a failure is explained");
    view.setHeatmapQuantity(Metric::StormVolume);
    check(waitFor(heatmapShown), "choosing it again calculates again");
    server.storm_flow = false;
    client.start();
    check(waitFor(heatmapShown) && view.heatmapStyle().metric == Metric::ContributingArea
              && quantityGroup(legend()).items.size() == 4, "an older server has neither");
    check(view.inspectAt(7.95, 51.05) && waitFor([&] { return cell->text().contains(QStringLiteral("125.25")); })
              && !cell->text().contains(QStringLiteral("Flow speed")), "nor the cell");
    server.storm_flow = true;
    client.start();
    view.setHeatmapQuantity(Metric::ContributingArea);
    check(waitFor(heatmapShown), "the newer server is back");

    // --- A click finds the stream ---------------------------------------------------
    server.stream_column = 6;
    const auto clicked = [&](double lon, double reach)
    {
        return view.inspectAt(lon, 50.55, reach, reach) && waitFor([&] { return view.resultTools().inspected; })
            ? view.resultTools().selected->x : -1;
    };
    check(clicked(8.35, 0.25) == 6 && view.resultTools().selected->y == 5
              && cell->text().contains(QStringLiteral("Strongest stream near your click")), "the river beside the click");
    check(clicked(8.35, 0.15) == 4 && !cell->text().contains(QStringLiteral("Strongest stream")), "too far away");
    check(clicked(8.45, 0.08) == 5, "large cells are taken as they are");
    view.setHeatmapQuantity(Metric::StandingDepth);
    check(waitFor(heatmapShown) && clicked(8.35, 0.25) == 4, "water depth is wanted exactly there");
    server.stream_column = -1;
    view.setHeatmapQuantity(Metric::ContributingArea);
    view.clearInspection();
    check(waitFor(heatmapShown), "area again");

    // --- Waterways ------------------------------------------------------------------
    MapSnapSlider *waterways = static_cast<MapSnapSlider *>(
        monitor.findChild<QSlider *>(QStringLiteral("rainfallWaterways")));
    const auto camera = [](double longitude, double zoom) { return MapBgfx2d::cameraFor(longitude, 50.6, zoom, 800.0, 600.0); };
    const auto look = [&](const MapBgfx2d::Camera &at) { view.followMap(RainfallWaterwayOverlay::viewOf(at, 8.4)); };
    const auto reads = [&] { return count("GET", "/waterways?"); };
    check(waterways->activeValue() == 100 && waterways->isEnabled() && view.showWaterways() && reads() == 0,
          "waterways are on");
    look(camera(8.4, 10.0));
    look(camera(8.4, 10.0));
    check(waitFor([&] { return !view.waterways().lines().empty(); }) && reads() == 1, "read once");
    look(camera(8.42, 10.2));
    waitFor([&] { return false; }, 400);
    check(reads() == 1, "a small move needs nothing new");
    look(camera(8.4, 12.0));
    check(waitFor([&] { return reads() == 2; }), "zoomed in, asked again");
    look(camera(20.0, 12.0));
    waitFor([&] { return false; }, 400);
    check(reads() == 2, "nothing is read beside the result");
    {
        // With the usual cells of 30 m.
        StormWaterways fine(&client, &store);
        fine.setTerrain(view.result().job_id, {3600, 3600, 7.9, 51.1, 1.0 / 3600.0, 1.0 / 3600.0, true});
        const auto smallest = [&](double zoom)
        {
            fine.follow(RainfallWaterwayOverlay::viewOf(camera(8.4, zoom), 8.4));
            return waitFor([&] { return fine.upToDate() && !fine.lines().empty(); }) ? fine.minimumArea() : 0.0;
        };
        const double far = smallest(9.0), near = smallest(12.0), closest = smallest(17.0);
        check(far > 20.0 * near && near > closest && closest == 0.05, "the farther away, the larger the waterways");
        check(fine.smallest(), "as small as the terrain data allows");
        // More or less of them at the same scale, by two steps for half the land.
        const int read_before = reads();
        fine.setDetail(DrainageStyle::MaximumWaterwayDetail);
        fine.follow(RainfallWaterwayOverlay::viewOf(camera(8.4, 17.0), 8.4));
        waitFor([] { return false; }, 400);
        check(reads() == read_before, "there are no smaller ones to read");
        const double most = smallest(9.0), usual = fine.usualArea();
        fine.setDetail(DrainageStyle::MinimumWaterwayDetail);
        const double fewest = smallest(9.0);
        check(std::abs(most * 16.0 / far - 1.0) < 0.001 && std::abs(fewest / 16.0 / far - 1.0) < 0.001 && !fine.smallest(),
              "the detail decides how small they may be");
        check(usual == fine.usualArea() && std::abs(usual / far - 1.0) < 0.001, "but not how large a river looks");
        // More than the map can draw: six more streams of 1000 points, of which
        // four are smaller than the usual ones.
        server.brook_points = 1000;
        StormWaterways many(&client, &store);
        many.setTerrain(view.result().job_id, {3600, 3600, 7.9, 51.1, 1.0 / 3600.0, 1.0 / 3600.0, true});
        const auto shown = [&](int detail, std::size_t additional)
        {
            StormWaterways::View full = RainfallWaterwayOverlay::viewOf(camera(8.4, 9.0), 8.4);
            full.additional_points = additional;
            many.setDetail(detail);
            many.follow(full);
            waitFor([] { return false; }, 500);
            return std::round(many.minimumArea() / far * 1000.0) / 1000.0;
        };
        const int limited_before = reads();
        // Room for two of the four.
        const double fitting = shown(DrainageStyle::MaximumWaterwayDetail, 2500);
        check(fitting > 0.12 && fitting < 0.18 && many.lines().size() == 5
                  && std::all_of(many.lines().cbegin(), many.lines().cend(), [&](const StormWaterways::Line &line)
                         { return line.upstream_area.front() >= many.minimumArea(); }),
              "leaves out the smallest, and says so");
        check(shown(DrainageStyle::MaximumWaterwayDetail, 1500) == fitting && reads() == limited_before + 1,
              "no need to read fewer");
        check(shown(DrainageStyle::MaximumWaterwayDetail, 5000) == 0.063 && many.lines().size() == 8,
              "but more, where they can be drawn");
        check(shown(DrainageStyle::MaximumWaterwayDetail - 2, 0) <= 1.0 && many.lines().size() == 4, "never fewer than usual");
        server.brook_points = 0;
        fine.setDetail(2);
        smallest(9.0);
        fine.setDetail(DrainageStyle::DefaultWaterwayDetail);
        const int before_return = reads();
        check(smallest(9.0) == far && reads() == before_return, "the usual ones again, from memory");
    }
    {
        QSlider *detail = monitor.findChild<QSlider *>(QStringLiteral("rainfallRiverDetail"));
        QLabel *limit = monitor.findChild<QLabel *>(QStringLiteral("rainfallRiverLimit"));
        look(camera(8.4, 8.0));
        const int before = reads();
        check(waitFor([&] { return limit->text().contains(QStringLiteral("\n")); }) && limit->isVisible(),
              "names the smallest rivers");
        detail->setValue(detail->minimum());
        check(view.waterwayDetail() == DrainageStyle::MinimumWaterwayDetail, "the slider sets the detail");
        look(camera(8.4, 8.0));
        check(waitFor([&] { return !limit->text().contains(QStringLiteral("\n")); }) && reads() > before
                  && limit->text() == QStringLiteral("Rivers draining at least %1 km²")
                         .arg(QLocale().toString(view.waterways().minimumArea(), 'f', 0)),
              "only larger rivers, and how large");
        waterways->setValue(0);
        check(limit->isHidden() && !detail->isEnabled(), "no rivers, no detail");
        waterways->setActiveValue(100);
        check(limit->isVisible() && detail->isEnabled(), "rivers again");
        detail->setValue(DrainageStyle::DefaultWaterwayDetail);
        look(camera(8.4, 12.0));
        check(waitFor([&] { return limit->text().contains(QStringLiteral("\n")); }), "the usual detail again");
    }
    {
        // A brook that only more detail shows, growing into a usual stream.
        const StormWaterways::Line line{{{8.35, 50.6}, {8.4, 50.6}, {8.45, 50.6}}, {1.0, 8.0, 12.0}};
        const MapBgfx2d::Camera at = camera(8.4, 12.0);
        const std::vector<RainfallWaterwayArrows::Arrow> all = RainfallWaterwayArrows::place({line}, at.world_pixels);
        const std::vector<RainfallWaterwayArrows::Arrow> usual = RainfallWaterwayArrows::place({line}, at.world_pixels, 8.0);
        check(!usual.empty() && all.size() > usual.size()
                  && std::all_of(usual.cbegin(), usual.cend(), [](const RainfallWaterwayArrows::Arrow &arrow)
                         { return arrow.area >= 8.0 && arrow.centre.longitude >= 8.4 - 1.0e-6; }),
              "arrows only where the usual detail has the stream");
        check(RainfallWaterwayArrows::place({line}, at.world_pixels, 13.0).empty(), "none at all on a brook");
        check(RainfallWaterwayLines::thinness(8.0, 8.0) == 1.0 && RainfallWaterwayLines::thinness(800.0, 8.0) == 1.0
                  && RainfallWaterwayLines::thinness(4.0, 8.0) < 1.0
                  && RainfallWaterwayLines::thinness(0.5, 8.0) < 0.5 && RainfallWaterwayLines::thinness(0.0, 0.0) == 1.0, "small ones are thinner, large ones as usual");
        // The graphics card gets them once, and the slider's width with every frame.
        const MapBgfxTerrainLines lines = RainfallWaterwayLines::linesOf({line, line}, 8.0);
        check(lines.ends() == std::vector<std::size_t>({3, 6}) && lines.points()[1].longitude == 8.4
                  && !lines.points()[0].edge && lines.points()[1].edge
                  && lines.points()[0].width < 0.6f * lines.points()[1].width
                  && lines.points()[1].width < lines.points()[2].width, "thin without an edge, wider downstream");
        RainfallWaterwayLines kept;
        const std::shared_ptr<const MapBgfxTerrainLines> first = kept.follow({line}, 1, 8.0);
        check(kept.follow({line}, 1, 8.0) == first && kept.follow({line}, 2, 8.0) != first, "new lines only after reading");
    }
    check(RainfallWaterwayLines::style(5.0).width_scale == 5.0
              && RainfallWaterwayLines::style(0.25).edge_width == RainfallWaterwayLines::style(5.0).edge_width,
          "wider rivers, the same edge");
    {
        // A winding river and its tributaries, read for two parts of the map.
        const auto read = [](double west, double east)
        {
            const auto cut = [&](int points, double area, const std::function<RainfallArea::Point(double)> &at)
            {
                StormWaterways::Line line;
                for (int i = 0; i <= points; ++i)
                {
                    const RainfallArea::Point point = at(double(i) / points);
                    if (point.longitude < west || point.longitude > east) continue;
                    line.points.push_back(point);
                    line.upstream_area.push_back(area * (1.0 + double(i) / points));
                }
                return line;
            };
            std::vector<StormWaterways::Line> lines{cut(900, 50.0, [](double t)
                { return RainfallArea::Point{8.0 + t, 50.6 + 0.02 * std::sin(40.0 * t)}; })};
            for (int i = 0; i < 9; ++i)
                lines.push_back(cut(60, 1.0 + i, [i](double t)
                    { return RainfallArea::Point{8.05 + 0.1 * i + 0.03 * t, 50.72 - 0.12 * t}; }));
            std::erase_if(lines, [](const StormWaterways::Line &line) { return line.points.size() < 2; });
            return lines;
        };
        const std::vector<StormWaterways::Line> west = read(8.0, 8.7), east = read(8.237, 9.0);
        RainfallWaterwayArrows arrows;
        const auto draw = [&](MapBgfxHudCanvas *canvas, const MapBgfx2d::Camera &at)
        {
            // Read again on the way.
            const bool moved = at.center.x > camera(8.5, 11.0).center.x + 100.0 / at.world_pixels;
            const std::vector<StormWaterways::Line> &lines = moved ? east : west;
            const auto &placed = arrows.follow(lines, moved ? 2 : 1, at.world_pixels);
            RainfallWaterwayOverlay::drawArrows(canvas, placed, 1.0, 1.0, QSizeF(800.0, 600.0),
                                                RainfallSelectionOverlay::projector2d({{8.5, 50.6}}, at));
        };
        check(onlyMoves(draw, camera(8.5, 11.0), RainfallWaterwayOverlay::Blue), "panning and reading keep the arrows");
        const RainfallWaterwayArrows::Arrow *chosen = arrows.follow(west, 3, std::exp2(19.0)).data();
        const std::size_t count = arrows.follow(west, 3, std::exp2(19.0)).size();
        check(arrows.follow(west, 3, std::exp2(19.55)).data() == chosen, "the same arrows within a zoom step");
        check(arrows.follow(west, 3, std::exp2(20.0)).size() > count, "more after it");
        bool downstream = count > 10;
        for (const RainfallWaterwayArrows::Arrow &arrow : arrows.follow({west.front()}, 4, std::exp2(19.0)))
            downstream = downstream && arrow.behind.longitude < arrow.ahead.longitude;
        check(downstream, "arrows point downstream");
        // The globe leaves out what is beyond the screen, here between two
        // meridians. That must not change the picture.
        const MapBgfx2d::Camera at = camera(8.5, 13.0);
        const RainfallAreaPicking::Project flat = RainfallSelectionOverlay::projector2d({{8.5, 50.6}}, at);
        MapBgfxGlobeIconIndex::Frustum frustum;
        frustum.valid = true;
        const double reach = (400.0 + MapBgfxGlobeIconIndex::Frustum::ScreenMarginPixels) / at.world_pixels * 2.0 * M_PI;
        const double from = qDegreesToRadians(8.5) - reach, to = qDegreesToRadians(8.5) + reach;
        frustum.screen_sides = {{{-std::sin(from), std::cos(from), 0.0, 0.0}, {std::sin(to), -std::cos(to), 0.0, 0.0},
                                 {0.0, 0.0, 0.0, 1.0}, {0.0, 0.0, 0.0, 1.0}}};
        const std::vector<RainfallWaterwayArrows::Arrow> &placed = arrows.follow(west, 7, at.world_pixels);
        RainfallWaterwaySight sight;
        sight.look(placed, arrows.arrowsRevision(), frustum);
        int all_points = 0, near_points = 0;
        const auto drawing = [&](const RainfallWaterwaySight *used, int *projected)
        {
            MapBgfxHudCanvas canvas;
            RainfallWaterwayOverlay::drawArrows(&canvas, placed, 1.0, 1.0, QSizeF(800.0, 600.0),
                [&flat, projected](RainfallArea::Point point, QPointF *out) { ++*projected; return flat(point, out); }, used);
            QVector<float> positions;
            for (const auto &vertex : canvas.vertices()) positions << vertex.x << vertex.y;
            return positions;
        };
        const QVector<float> whole = drawing(nullptr, &all_points), part = drawing(&sight, &near_points);
        check(!whole.isEmpty() && whole == part && near_points > 0 && near_points < all_points / 2,
              "the globe skips arrows out of sight, the picture stays");
        check(arrows.follow({}, 5, std::exp2(19.0)).empty(), "no waterways, no arrows");
        // Still those of a wide view: must not take forever.
        check(arrows.follow(west, 6, std::exp2(32.0)).size() < 30000, "zoomed in far before the server answers");
    }
    waterways->setActiveValue(DrainageStyle::MaximumWaterwayWidth);
    check(view.waterwayWidth() == 500 && waterways->value() == waterways->maximum(), "the widest rivers");
    waterways->setValue(10);
    check(waterways->value() == 0 && !view.showWaterways(), "snaps to no waterways");
    waterways->setActiveValue(100);
    check(view.showWaterways() && view.waterwayWidth() == 100, "and back");
    // --- What the rivers are waiting for ----------------------------------------------
    QLabel *river_status = monitor.findChild<QLabel *>(QStringLiteral("rainfallRiverStatus"));
    QProgressBar *river_progress = monitor.findChild<QProgressBar *>(QStringLiteral("rainfallRiverProgress"));
    QCheckBox *below = monitor.findChild<QCheckBox *>(QStringLiteral("rainfallShowGrid"));
    const auto upToDate = [&]
    { return river_progress->isHidden() && river_status->text() == QStringLiteral("Rivers are up to date."); };
    // Close up and each time elsewhere, so that nothing is remembered.
    int places = 0;
    const auto lookElsewhere = [&] { look(camera(8.1 + 0.1 * places++, 14.0)); };
    look(camera(8.4, 10.0));
    check(waitFor([&] { return view.waterways().upToDate() && upToDate(); }) && river_status->isVisible(),
          "the rivers are complete");
    bool flashed = false;
    lookElsewhere();
    waitFor([&] { flashed = flashed || !river_progress->isHidden(); return false; }, 700);
    check(!flashed && upToDate() && view.waterways().upToDate(), "a short wait shows nothing");
    QCoreApplication::processEvents();
    const int place = below->y();
    const int one_line = river_status->height();
    server.waterways_delay_ms = 1000;
    server.waterways_pause_ms = 500;
    lookElsewhere();
    check(waitFor([&] { return !river_progress->isHidden(); }) && river_progress->maximum() == 0
              && river_status->text() == QStringLiteral("Server is finding rivers…"), "the server is looking for them");
    check(waitFor([&] { return river_progress->maximum() == 100; }) && river_progress->value() > 30
              && river_progress->value() < 90
              && river_status->text() == QStringLiteral("Receiving rivers: %1%").arg(river_progress->value()),
          "and how much has arrived");
    QCoreApplication::processEvents();
    check(below->y() == place, "nothing below moves");
    check(waitFor([&] { return !view.waterways().loading(); }) && !river_progress->isHidden()
              && waitFor(upToDate), "shown a moment longer, then complete");
    lookElsewhere();
    check(waitFor([&] { return !river_progress->isHidden(); }), "another wait");
    waterways->setValue(0);
    check(river_progress->isHidden() && river_status->isHidden(), "no rivers, no wait");
    waterways->setActiveValue(100);
    server.waterways_delay_ms = 0;
    server.waterways_pause_ms = 0;
    check(waitFor(upToDate) && river_status->isVisible(), "rivers again, complete");
    server.refuse_method = QStringLiteral("GET");
    server.refuse_status = 429;
    const MapBgfx2d::Camera refused = camera(8.7, 14.0);
    look(refused);
    check(waitFor([&] { return !view.waterways().error().isEmpty(); }) && !view.waterways().lines().empty(),
          "a busy server keeps the old ones");
    check(river_progress->isHidden() && river_status->text().contains(QStringLiteral("refused by the fixture"))
              && river_status->text().contains(QStringLiteral("Trying again")), "a failure is no endless wait");
    look(refused);
    check(waitFor([&] { return view.waterways().error().isEmpty(); }), "and is asked again");
    check(waitFor(upToDate), "complete after the failure");
    // --- What was read before is remembered ---------------------------------------------
    {
        const int before = reads();
        const quint64 last = view.waterways().revision();
        look(camera(8.1, 14.0));
        check(view.waterways().upToDate() && view.waterways().revision() != last && !view.waterways().loading(),
              "back at once");
        look(camera(8.4, 10.0));
        check(view.waterways().upToDate() && view.waterways().usualArea() > 1.0, "also at another scale");
        look(refused);
        waitFor([] { return false; }, 300);
        check(view.waterways().revision() == last && reads() == before, "without the server");

        // The map returns while another view is being read.
        server.waterways_delay_ms = 200;
        look(camera(8.65, 14.0));
        check(waitFor([&] { return view.waterways().loading(); }), "something new");
        look(refused);
        check(waitFor([&] { return !view.waterways().loading(); }) && view.waterways().revision() == last,
              "what arrives late does not replace it");
        server.waterways_delay_ms = 0;
        look(camera(8.65, 14.0));
        check(view.waterways().upToDate() && reads() == before + 1, "but is remembered, too");

        StormWaterways other(&client, &store);
        const Rainfall::DepthGeometry nodes{3600, 3600, 7.9, 51.1, 1.0 / 3600.0, 1.0 / 3600.0, true};
        const StormWaterways::View around = RainfallWaterwayOverlay::viewOf(camera(8.4, 10.0), 8.4);
        const auto loads = [&](const QString &job)
        {
            const int asked = reads();
            other.setTerrain(job, nodes);
            const bool empty = other.lines().empty() && !other.upToDate();
            other.follow(around);
            return empty && waitFor([&] { return other.upToDate(); }) ? reads() - asked : -1;
        };
        check(loads(QStringLiteral("one")) == 1 && loads(QStringLiteral("two")) == 1
                  && loads(QStringLiteral("one")) == 0, "every terrain has its own rivers");
        for (std::size_t i = 0; i < StormWaterways::RememberedViews; ++i)
        {
            other.follow(RainfallWaterwayOverlay::viewOf(camera(8.0 + 0.06 * double(i), 15.0), 8.4));
            check(waitFor([&] { return other.upToDate(); }), "read");
        }
        check(loads(QStringLiteral("two")) == 1, "the oldest are forgotten");
    }

    // --- A terrain from before servers had an index -------------------------------------
    const auto indexCalls = [&](const char *method) { return count(method, "/waterways/index"); };
    check(indexCalls("POST") == 0, "a server without an index is not asked for one");
    server.waterway_index = 0.42;
    client.start();
    check(waitFor(heatmapShown), "a newer server");
    const int unprepared = reads();
    look(camera(8.4, 10.0));
    check(waitFor([&] { return !river_progress->isHidden(); }) && river_progress->maximum() == 100
              && river_progress->value() == 42
              && river_status->text() == QStringLiteral("Preparing rivers: %1%").arg(42),
          "how far the preparation is");
    QCoreApplication::processEvents();
    check(river_status->height() == one_line, "in one line");
    check(reads() == unprepared && indexCalls("POST") == 1 && waitFor([&] { return indexCalls("GET") > 2; }),
          "the rivers wait for it");
    server.waterway_index = 1.0;
    check(waitFor([&] { return view.waterways().upToDate(); }) && waitFor(upToDate) && reads() == unprepared + 1,
          "then they are read");
    look(camera(8.1, 14.0));
    check(waitFor([&] { return view.waterways().upToDate(); }) && indexCalls("POST") == 1, "prepared only once");
    server.waterway_index = 0.5;
    server.waterway_index_fails = true;
    client.start();
    check(waitFor(heatmapShown), "connected again");
    look(camera(8.4, 10.0));
    check(waitFor([&] { return view.waterways().upToDate(); }) && indexCalls("POST") == 2
              && view.waterways().error().isEmpty(), "it also works without");
    server.waterway_index_fails = false;
    server.waterway_index.reset();
    server.waterways = false;
    client.start();
    check(waitFor(heatmapShown) && !waterways->isEnabled() && !view.showWaterways(), "an older server has none");
    server.waterways = true;
    client.start();
    check(waitFor(heatmapShown) && waterways->isEnabled(), "back again");

    // --- Panning moves the drawing along ----------------------------------------------
    {
        using namespace Rainfall;
        const DepthGeometry nodes{1500, 1500, 8.0, 51.0, 0.0003, 0.0003};
        DepthRaster raster(nodes);
        std::vector<float> values;
        for (int row = 0; row < nodes.rows; ++row)
            for (int column = 0; column < nodes.columns; ++column)
                values.push_back((column / 40 + row / 40) % 3 == 0 ? 0.0f : float(1 + column / 40 * 7 % 11));
        for (DepthWindow part = nextWindow(nodes, 0, 0); part.width > 0;)
        {
            std::vector<float> window;
            for (int row = 0; row < part.height; ++row)
                for (int column = 0; column < part.width; ++column)
                    window.push_back(values[std::size_t(part.y + row) * nodes.columns + part.x + column]);
            check(raster.write(part, reinterpret_cast<const char *>(window.data()), window.size() * sizeof(float)), "part written");
            const bool row_ends = part.x + part.width >= nodes.columns;
            part = nextWindow(nodes, row_ends ? 0 : part.x + part.width, row_ends ? part.y + part.height : part.y);
        }
        check(raster.seal(), "raster filled");
        const QSizeF screen(800.0, 600.0);
        MapBgfxHudTextCache texts;
        int builds = 0;
        const auto build = [&](MapBgfxHudCanvas *canvas, const MapBgfx2d::Camera &at, const QSizeF &viewport)
        {
            ++builds;
            RainfallDepthOverlay::draw(canvas, &texts, raster, at, viewport, screen, HeatmapStyle());
        };
        // Of the last rectangle there; all are drawn as four corners.
        const auto colorAt = [](const MapBgfxHudCanvas &canvas, const QPointF &offset, double x, double y)
        {
            const auto &corners = canvas.vertices();
            for (qsizetype i = corners.size() - 4; i >= 0; i -= 4)
                if (x >= corners[i].x + offset.x() && x < corners[i + 2].x + offset.x()
                    && y >= corners[i].y + offset.y() && y < corners[i + 2].y + offset.y())
                    return corners[i].abgr;
            return 0u;
        };
        for (const double zoom : {9.7, 11.0, 12.4})
        {
            DrainageOverlayCache drawing;
            const MapBgfx2d::Camera start = MapBgfx2d::cameraFor(8.2, 50.8, zoom, 800.0, 600.0);
            builds = 0;
            int points = 0, different = 0;
            bool any = false;
            for (int frame = 0; frame <= 60; ++frame)
            {
                MapBgfx2d::Camera at = start;
                at.center.x += frame * 5.0 / at.world_pixels;
                at.center.y -= frame * 2.0 / at.world_pixels;
                MapBgfxHudCanvas moved, direct;
                const QPointF offset = drawing.draw(&moved, at, screen, 1.0, 0, build);
                if (frame % 12 != 5) continue;
                RainfallDepthOverlay::draw(&direct, &texts, raster, at, screen, screen, HeatmapStyle());
                for (double y = 3.3; y < screen.height(); y += 37.0)
                    for (double x = 3.3; x < screen.width(); x += 41.0)
                    {
                        const quint32 wanted = colorAt(direct, QPointF(), x, y);
                        any = any || wanted != 0;
                        ++points;
                        different += wanted != colorAt(moved, offset, x, y);
                    }
            }
            // Only where a point is less than a pixel from an edge.
            check(any && different * 25 < points, "the moved drawing is the same as a new one");
            check(builds == 3, "made again only after a fifth of the screen");
            MapBgfxHudCanvas canvas;
            MapBgfx2d::Camera at = start;
            at.center.x += 300.0 / at.world_pixels;
            at.center.y -= 120.0 / at.world_pixels;
            drawing.draw(&canvas, at, screen, 1.0, 0, build);
            check(builds == 3, "nothing changed");
            drawing.invalidate();
            drawing.draw(&canvas, at, screen, 1.0, 0, build);
            check(builds == 4, "another content");
            drawing.draw(&canvas, at, screen, 1.0, 1, build);
            check(builds == 5, "another atlas");
            at.world_pixels *= 1.01;
            check(drawing.draw(&canvas, at, screen, 1.0, 1, build).isNull() && builds == 6, "another zoom");
        }
        // Too much around the screen: only the screen is drawn, not nothing.
        DrainageOverlayCache crowded;
        int attempts = 0;
        const auto fill = [&](MapBgfxHudCanvas *canvas, const MapBgfx2d::Camera &, const QSizeF &viewport)
        {
            ++attempts;
            for (int i = 0; i < int(viewport.width() * viewport.height() / 4.0); ++i)
                canvas->line(0.0, i, 1.0, i, 1.0, 0xffffffff);
        };
        MapBgfx2d::Camera at = camera(8.4, 12.0);
        MapBgfxHudCanvas canvas;
        for (int frame = 0; frame < 5; ++frame)
        {
            check(crowded.draw(&canvas, at, screen, 1.0, 0, fill).isNull() && !canvas.overflowed()
                      && !canvas.vertices().isEmpty(), "never nothing");
            at.center.x += 5.0 / at.world_pixels;
        }
        check(attempts == 6, "the larger one is tried once");
    }

    // --- Colours of the heatmap -------------------------------------------------------
    for (const Metric metric : {Metric::ContributingArea, Metric::StandingDepth})
        for (const double maximum : {0.3, 2.5, 1.0e4, 7.0e9})
        {
            const Rainfall::RampIndex ramp(metric, maximum);
            bool same = ramp(0.0) == 0 && ramp(maximum) == 255 && ramp(2.0 * maximum) == 255;
            for (int i = 1; i < 5000; ++i)
            {
                const double value = maximum * std::pow(i / 5000.0, 1 + i % 6);
                same = same && long(ramp(value)) == std::lround(255.0 * Rainfall::normalizedRasterValue(metric, value, maximum));
            }
            check(same, "the colour of a value");
        }

    // --- A finer part of a very large result ------------------------------------------
    {
        using namespace Rainfall;
        // Each node is wet; the overview has the maximum of 4 x 4 of them.
        const DepthGeometry nodes{400, 400, 8.0, 51.0, 0.0003, 0.0003};
        const auto filled = [](const DepthGeometry &grid, const std::function<float(int, int)> &value)
        {
            auto raster = std::make_unique<DepthRaster>(grid);
            std::vector<float> values;
            for (int row = 0; row < grid.rows; ++row)
                for (int column = 0; column < grid.columns; ++column)
                    values.push_back(value(column, row));
            check(raster->write({0, 0, grid.columns, grid.rows}, reinterpret_cast<const char *>(values.data()),
                                values.size() * sizeof(float)) && raster->seal(), "raster filled");
            return raster;
        };
        const auto coarse = filled(overviewGeometry(nodes, 4), [](int, int) { return 8.0f; });
        // Not aligned with the blocks of the overview; its own maximum is lower.
        const DepthGeometry part{101, 90, 8.0 + 150 * 0.0003, 51.0 - 150 * 0.0003, 0.0003, 0.0003};
        const auto fine = filled(part, [](int column, int) { return column < 50 ? 2.0f : 0.0f; });
        const QSizeF screen(800.0, 600.0);
        const MapBgfx2d::Camera at = MapBgfx2d::cameraFor(8.06, 50.94, 13.0, 800.0, 600.0);
        HeatmapStyle style;
        style.opacity_percent = 50;
        MapBgfxHudTextCache cache;
        const auto area = [&](const DepthRaster *raster, const DepthRaster *detail, QSet<quint32> *colors)
        {
            MapBgfxHudCanvas canvas;
            RainfallDepthOverlay::draw(&canvas, &cache, *raster, at, screen, screen, style, detail);
            double sum = 0.0;
            const auto &points = canvas.vertices();
            for (qsizetype i = 0; i + 2 < canvas.indices().size(); i += 3)
            {
                const auto &a = points[canvas.indices()[i]], &b = points[canvas.indices()[i + 1]],
                           &c = points[canvas.indices()[i + 2]];
                sum += 0.5 * std::abs((b.x - a.x) * double(c.y - a.y) - (c.x - a.x) * double(b.y - a.y));
                if (colors != nullptr)
                    colors->insert(a.abgr);
            }
            return sum;
        };
        const CellRect hole = RainfallDepthOverlay::screenRect(*fine, RainfallDepthOverlay::viewOf(at, screen));
        const double hole_area = (hole.right - hole.left) * (hole.bottom - hole.top);
        QSet<quint32> colors, coarse_colors;
        const double whole = area(coarse.get(), nullptr, &coarse_colors);
        const double both = area(coarse.get(), fine.get(), &colors);
        // The dry half of the part stays transparent.
        check(hole_area > 1000.0 && std::abs(both - (whole - hole_area * 51.0 / 101.0)) < whole * 0.001,
              "no gap and nothing drawn twice around the finer part");
        check(coarse_colors.size() == 1 && colors.size() == 2 && colors.contains(*coarse_colors.cbegin()),
              "one colour scale for both");
        style.opacity_percent = 100;
        const int tile_x = int((8.06 + 180.0) / 360.0 * 4096.0), tile_y = int(mercatorY(50.94) * 4096.0);
        const QImage plain = RainfallDepthOverlay::tileImage(*coarse, 12, tile_x, tile_y, style);
        const QImage detailed = RainfallDepthOverlay::tileImage(*coarse, 12, tile_x, tile_y, style, fine.get());
        QSet<QRgb> tile_colors;
        for (int row = 0; row < detailed.height(); ++row)
            for (int column = 0; column < detailed.width(); ++column)
                tile_colors.insert(detailed.pixel(column, row));
        check(!plain.isNull() && plain != detailed && tile_colors.size() == 3, "the globe has it too: both and dry");
    }

    // --- Tiles for the globe --------------------------------------------------------
    {
        const Rainfall::HeatmapStyle style = view.heatmapStyle();
        const QImage expected = RainfallDepthOverlay::tileImage(*view.heatmapRaster(), 5, 16, 10, style);
        const StormResultView::TileMaker tiles = view.heatmapTiles();
        const int opacity = style.opacity_percent;
        view.setOpacityPercent(0);
        check(!view.heatmapTiles(), "no tiles without a heatmap");
        view.setOpacityPercent(opacity);
        // Another quantity takes the place of the raster the tiles are made of.
        const std::optional<Metric> quantity = view.heatmapQuantity();
        view.setHeatmapQuantity(Metric::GeneratedRunoff);
        check(waitFor([&] { return view.heatmapRaster() != nullptr; }), "another raster downloaded");
        QImage late;
        QThread *thread = QThread::create([&] { late = tiles(5, 16, 10); });
        thread->start();
        thread->wait();
        delete thread;
        check(!expected.isNull() && late == expected, "tiles are made on other threads, from what they began with");
        view.setHeatmapQuantity(quantity);
        check(waitFor([&] { return view.heatmapRaster() != nullptr; }), "back to the former quantity");
    }

    // --- Colours ------------------------------------------------------------------
    int redraws = 0;
    QObject::connect(&view, &StormResultView::heatmapChanged,
                     &view, [&redraws] { ++redraws; });
    const QImage before = RainfallDepthOverlay::tileImage(*view.heatmapRaster(), 5, 16, 10,
                                                          view.heatmapStyle());
    const QVector<QRgb> unflipped = [&]
    {
        view.setHeatmapPalette(NetworkSymbologyPalette::Plasma, false);
        return quantityGroup(legend()).ramp.colors;
    }();
    view.setHeatmapPalette(NetworkSymbologyPalette::Plasma, true);
    QVector<QRgb> reversed = quantityGroup(legend()).ramp.colors;
    std::reverse(reversed.begin(), reversed.end());
    check(redraws == 2 && quantityGroup(legend()).ramp.flipped && reversed == unflipped,
          "flip inverts the ramp and redraws");
    check(!before.isNull() && RainfallDepthOverlay::tileImage(*view.heatmapRaster(), 5, 16, 10,
                                                              view.heatmapStyle()) != before,
          "the map uses the legend's colours");
    check(guiConfiguration().symbology_palettes.rainfall_palette == NetworkSymbologyPalette::Plasma
              && guiConfiguration().symbology_palettes.rainfall_palette_flipped
              && guiConfiguration().symbology_palettes.heatmap_palette
                     == NetworkSymbologyDefaultHeatmapPalette,
          "saved, apart from the monitor's palette");
    check(StormResultView(&client, &store).heatmapStyle().palette_flipped, "restored after a restart");

    // --- Failed download ------------------------------------------------------------
    server.truncate_rasters = true;
    view.setHeatmapQuantity(Metric::GeneratedRunoff);
    check(waitFor([&]
          {
              return view.legendState().download == Rainfall::LegendState::Download::Failed;
          }) && quantityGroup(legend()).items.at(5).contains(QStringLiteral("Download failed"))
              && !quantityGroup(legend()).ramp.visible, "the drop-down shows a failed download");
    server.truncate_rasters = false;
    view.setHeatmapQuantity(Metric::GeneratedRunoff);
    check(waitFor([&] { return view.heatmapRaster() != nullptr; })
              && quantityGroup(legend()).ramp.maximum == 125.25
              && quantityGroup(legend()).ramp.unit == QStringLiteral("m³/node"),
          "choosing the quantity again retries");

    // --- A model outcome without depths ------------------------------------------------
    view.setHeatmapQuantity(Metric::StandingDepth);
    check(waitFor([&] { return view.heatmapRaster() != nullptr; }), "depth downloaded again");
    server.depth_available = false;
    check(changed(30.0) && recalculate() && !quantityGroup(legend()).values.contains(int(Metric::StandingDepth))
              && view.heatmapStyle().metric == Metric::GeneratedRunoff,
          "without depths, runoff is shown and depth is not offered");
    server.depth_available = true;
    check(changed(40.0) && recalculate() && view.heatmapStyle().metric == Metric::StandingDepth,
          "the next run with depths shows them again");

    // --- The storm stays editable ---------------------------------------------------------
    const RainfallArea::Ring calculated = area.completed();
    check(view.simulatedArea() != nullptr && *view.simulatedArea() == calculated, "outline of the calculated area");
    area.beginMove(2);
    area.finishDrag({9.5, 51.5});
    check(waitFor([&] { return store.selected()->state == Storm::State::Outdated; }) && heatmapShown()
              && *view.simulatedArea() == calculated && calculate->isEnabled()
              && status->text().contains(QStringLiteral("dashed outline"))
              && viewer_status->text().contains(QStringLiteral("edited since")),
          "a changed area keeps the result and outlines the calculated one");
    area.undo();
    check(waitFor(ready) && !calculate->isEnabled(), "taking the change back makes the result fit again");
    area.beginMove(2);
    area.finishDrag({9.5, 51.5});
    const RainfallArea::Ring submitted = area.completed();
    server.finish_calculations = false;
    calculate->click();
    check(waitFor([&] { return !abort_calculation->isHidden(); }) && heatmapShown()
              && status->text().contains(QStringLiteral("previous result")), "the previous result stays meanwhile");
    area.beginMove(2);
    area.finishDrag({9.25, 51.25});
    waitFor([&] { return Storm::fromJson(server.storms.value(id)).ring == area.completed(); });
    server.finish_calculations = true;
    check(waitFor([&] { return heatmapShown() && *view.simulatedArea() == submitted; })
              && store.selected()->state == Storm::State::Outdated && area.completed() != submitted,
          "a calculation finishes with the settings it was started with");

    const double calculated_rain = intensity->value();
    check(changed(77.0) && viewer_intensity->value() == calculated_rain && intensity->value() == 77.0,
          "the Monitor names the rain of the result it shows");

    // --- The right sidebar -------------------------------------------------------------------
    QMainWindow window;
    StormInspector *content = new StormInspector(&store, &view);
    StormInspectorDock *dock = new StormInspectorDock(content, &store, &window);
    window.addDockWidget(Qt::RightDockWidgetArea, dock);
    window.show();
    check(!dock->isVisible(), "not outside the drainage modes");
    dock->setDrainageActive(true);
    check(dock->isVisible() && content->isVisible(), "there while a storm is picked");
    dock->close();
    store.refresh();
    waitFor([] { return false; }, 200);
    check(!dock->isVisible() && !dock->shouldBeVisible(), "stays closed");
    dock->reveal();
    check(dock->isVisible(), "picking a storm opens it again");
    dock->hide();
    store.refresh();
    waitFor([] { return false; }, 200);
    check(!dock->isVisible() && dock->shouldBeVisible(), "news do not bring back a hidden sidebar");
    dock->reveal();
    store.select(QString());
    check(!dock->isVisible(), "gone without a storm");
    store.select(id);
    check(dock->isVisible() && waitFor([&] { return store.selected() != nullptr; }) && waitFor(heatmapShown),
          "back with a storm");
    dock->setDrainageActive(false);
    check(!dock->isVisible(), "gone after the drainage modes");

    // --- Copy, pick, delete -----------------------------------------------------------------
    duplicate->click();
    check(waitFor([&] { return store.selectedId() != id && store.selected(); }) && editor_storms->count() == 2
              && area.completed() == store.selected()->ring && !area.completed().empty(), "copy");
    const QString copy = store.selectedId();
    int picked = 0;
    QObject::connect(&monitor, &StormMonitorPanel::stormPicked, &monitor, [&picked] { ++picked; });
    const int index = monitor_storms->findData(id);
    monitor_storms->setCurrentIndex(index);
    emit monitor_storms->activated(index);
    check(picked == 1 && store.selectedId() == id && editor_storms->currentData().toString() == id
              && area.ring().empty() && !view.hasResult(), "picking in one mode picks in both");
    check(waitFor(heatmapShown) && !area.completed().empty(), "its area and result follow");
    remove->click();
    QMessageBox *question = editor.findChild<QMessageBox *>();
    check(question != nullptr && question->text().contains(QStringLiteral("Summer storm"))
              && server.storms.size() == 2, "deleting asks first");
    if (question != nullptr)
        for (QAbstractButton *button : question->buttons())
            if (question->buttonRole(button) == QMessageBox::DestructiveRole)
                button->click();
    check(waitFor([&] { return editor_storms->count() == 1; }) && server.storms.keys() == QStringList{copy}
              && !view.hasResult() && rain->isHidden() && !name->isVisible() && area.ring().empty(), "deleted, with its area and result");

    // --- A very large result --------------------------------------------------------------
    server.grid_side = 6001;
    view.setDetail(Detail::Full);
    store.select(copy);
    check(waitFor([&] { return store.selected() != nullptr && !store.selected()->ring.empty() && calculate->isEnabled(); }),
          "the copy can be calculated");
    // Its earlier result is shown until the new one is there.
    check(waitFor(heatmapShown, 60000), "the earlier result");
    const QString earlier = view.result().scenario_id;
    calculate->click();
    check(waitFor([&] { return heatmapShown() && view.result().scenario_id != earlier; }, 60000)
              && view.overviewStride() == 2 && view.heatmapDetail() == nullptr
              && details->text().contains(QStringLiteral("full resolution")), "shown as an overview");
    MapBgfx2d::Camera close = MapBgfx2d::cameraFor(8.4, 50.6, 12.0, 800.0, 600.0);
    close.world_pixels = 8.0 * 360.0 * 6001.0;
    const Rainfall::DepthView part = RainfallDepthOverlay::viewOf(close, QSizeF(800.0, 600.0));
    const auto detailShown = [&] { return view.heatmapDetail() != nullptr; };
    int details_read = 0;
    QObject::connect(&view, &StormResultView::detailChanged, &view, [&details_read] { ++details_read; });
    view.followHeatmap(part, Rainfall::MaximumDrawnCells);
    check(waitFor(detailShown) && details_read == 1 && view.detailError().isEmpty(), "the visible part is read finely");
    // While the next part is being read, a click and another quantity come first.
    server.raster_delay_ms = 150;
    Rainfall::DepthView next = part;
    next.center_x += 0.2 / 360.0;
    view.followHeatmap(next, Rainfall::MaximumDrawnCells);
    waitFor([] { return false; }, 120);
    check(view.inspectAt(8.4, 50.6) && view.resultTools().work() == RainfallResultTools::Work::Inspect,
          "a click does not wait for it");
    server.raster_delay_ms = 0;
    check(waitFor([&] { return view.resultTools().inspected; }) && waitFor([&] { return details_read == 2; }),
          "both are read");
    server.raster_delay_ms = 150;
    view.followHeatmap(part, Rainfall::MaximumDrawnCells);
    waitFor([] { return false; }, 120);
    server.raster_delay_ms = 0;
    view.setHeatmapQuantity(Metric::GeneratedRunoff);
    check(view.heatmapDetail() == nullptr && waitFor(heatmapShown, 60000)
              && view.heatmapStyle().metric == Metric::GeneratedRunoff && !detailShown(), "nothing of the old quantity");
    view.followHeatmap(part, Rainfall::MaximumDrawnCells);
    check(waitFor(detailShown), "a part of the new one");
    server.truncate_rasters = true;
    view.followHeatmap(next, Rainfall::MaximumDrawnCells);
    QLabel *note = nullptr;
    for (QLabel *label : monitor.findChildren<QLabel *>())
        if (waitFor([&] { return !view.detailError().isEmpty(); }) && label->text().contains(QStringLiteral("Full resolution")))
            note = label;
    check(note != nullptr && heatmapShown(), "a failure is explained and the overview stays");

    if (HydrologyFixture::failures == 0)
        std::puts("Storm panels passed.");
    return HydrologyFixture::failures == 0 ? 0 : 1;
}
