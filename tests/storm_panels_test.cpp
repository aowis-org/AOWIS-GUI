#include "hydrology_fixture.h"

#include "config/gui_configuration.h"
#include "config/hydrology_server_client_configuration.h"
#include "drainage/rainfall_depth_overlay.h"
#include "drainage/rainfall_legend_content.h"
#include "drainage/rainfall_selection_overlay.h"
#include "drainage/rainfall_selection_panel.h"
#include "drainage/storm_editor_panel.h"
#include "drainage/storm_inspector.h"
#include "drainage/storm_inspector_dock.h"
#include "drainage/storm_monitor_panel.h"
#include "drainage/storm_result_view.h"
#include "drainage/storm_store.h"
#include "map/bgfx/map_bgfx_hud.h"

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
#include <QTemporaryDir>

#include <algorithm>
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
    QObject::connect(&editor, &StormEditorPanel::resultWantedChanged, &view,
                     [&view](bool wanted) { view.setDetail(wanted ? Detail::Heatmap : Detail::Hidden); });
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
    QCheckBox *show_result = editor.findChild<QCheckBox *>(QStringLiteral("stormShowResult"));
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
    show_result->setChecked(false);
    check(!view.hasResult() && !view.heatmapRaster() && !view.simulatedArea(), "background off");
    const int downloads = server.count(QStringLiteral("GET"), QStringLiteral("?x="));
    show_result->setChecked(true);
    check(heatmapShown() && server.count(QStringLiteral("GET"), QStringLiteral("?x=")) == downloads,
          "back on without a download");
    view.setDetail(Detail::Full);
    check(view.showGrid() && view.inspectable() && cell->isVisible()
              && cell->text().contains(QStringLiteral("Click")) && details->isVisible(), "monitor tools");
    check(view.inspectAt(7.95, 51.05) && waitFor([&] { return cell->text().contains(QStringLiteral("125.25")); }), "a node is described");
    QCheckBox *directions = monitor.findChild<QCheckBox *>(QStringLiteral("rainfallShowDirections"));
    view.clearInspection();
    directions->click();
    check(view.resultTools().work() == RainfallResultTools::Work::Directions && view.inspectAt(7.95, 51.05)
              && cell->text().contains(QStringLiteral("Reading"))
              && waitFor([&] { return cell->text().contains(QStringLiteral("125.25")); }),
          "a click during a download is answered after it");
    check(waitFor([&] { return view.showDirections(); }) && directions->isChecked(), "flow directions");

    // --- Drainage basin of a cell ------------------------------------------------------
    using Basin = DrainageBasin::State;
    const DrainageBasin &basin = view.drainageBasin();
    QPushButton *basin_button = viewer.findChild<QPushButton *>(QStringLiteral("stormBasin"));
    QProgressBar *basin_progress = viewer.findChild<QProgressBar *>(QStringLiteral("stormBasinProgress"));
    QLabel *basin_text = viewer.findChild<QLabel *>(QStringLiteral("stormBasinText"));
    const auto deletions = [&] { return server.count(QStringLiteral("DELETE"), QStringLiteral("/catchment-tasks/")); };
    check(basin_button->isVisible() && basin_button->isEnabled() && basin_progress->isHidden()
              && basin_text->isHidden(), "a cell with terrain offers its basin");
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
        false);
    check(!map.vertices().isEmpty(), "the basin is drawn");

    const int served = deletions();
    // The outline stays while its cells are looked at.
    check(view.inspectAt(8.45, 50.55) && basin.state() == Basin::Shown
              && waitFor([&] { return view.resultTools().inspected; })
              && basin_button->text() == QStringLiteral("Show drainage basin") && basin_text->isHidden(),
          "another cell keeps the outline");
    check(view.inspectAt(7.95, 51.05) && waitFor([&] { return view.resultTools().inspected; })
              && basin_button->text() == QStringLiteral("Hide drainage basin") && !basin_text->isHidden(),
          "back on the outlet");
    basin_button->click();
    check(basin.state() == Basin::None && basin.rings().empty() && basin_text->isHidden()
              && basin_button->text() == QStringLiteral("Show drainage basin"), "basin hidden");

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

    check(!view.inspectAt(0.0, 0.0) && basin.state() == Basin::None && !view.inspecting() && cell->text().contains(QStringLiteral("Click")),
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
                               int(Metric::StandingDepth), int(Metric::GeneratedRunoff)}),
          "None and every quantity are offered");
    check(quantityGroup(shown).current == 1 && quantityGroup(shown).ramp.maximum == 9000000.0
              && view.heatmapStyle().metric == Metric::ContributingArea,
          "contributing area is shown without choosing it");
    view.setHeatmapQuantity(Metric::StandingDepth);
    check(waitFor([&] { return view.heatmapRaster() != nullptr; }), "depth downloaded");
    shown = legend();
    check(quantityGroup(shown).current == 2
              && quantityGroup(shown).items.at(2).contains(QStringLiteral("Standing-water depth [m]")),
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
              && quantityGroup(shown).items.size() == 4 && !quantityGroup(shown).ramp.visible,
          "None hides the heatmap but keeps the legend");
    view.setHeatmapQuantity(Metric::ContributingArea);
    check(view.heatmapRaster() != nullptr && server.count(QStringLiteral("GET"), QStringLiteral("?x=")) == requests,
          "switching back on needs no download");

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
          }) && quantityGroup(legend()).items.at(3).contains(QStringLiteral("Download failed"))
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

    if (HydrologyFixture::failures == 0)
        std::puts("Storm panels passed.");
    return HydrologyFixture::failures == 0 ? 0 : 1;
}
