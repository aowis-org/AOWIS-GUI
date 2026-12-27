#include "config/gui_configuration.h"
#include "config/hydrology_server_client_configuration.h"
#include "drainage/rainfall_depth_overlay.h"
#include "drainage/rainfall_legend_content.h"
#include "drainage/rainfall_selection_panel.h"
#include "drainage/rainfall_simulation_widget.h"
#include "map/bgfx/map_bgfx_hud.h"

#include <QApplication>
#include <QElapsedTimer>
#include <QHostAddress>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPushButton>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QThread>

#include <algorithm>
#include <bit>
#include <cstdio>
#include <functional>
#include <optional>

// The Drainage Editor heatmap is driven by the map's HUD legend exactly like
// the Distribution Monitor: quantity drop-down (with None), palette menu with
// flip, depth display drop-down. Uses the real sidebar widget against a local
// HTTP fixture and the real HUD, without a GPU.
namespace
{
int failures = 0;

void check(bool good, const char *description)
{
    if (good)
        return;
    ++failures;
    std::fprintf(stderr, "FAILED: %s\n", description);
}

bool waitFor(const std::function<bool()> &predicate, int timeout_ms = 10000)
{
    QElapsedTimer timer;
    timer.start();
    while (!predicate() && timer.elapsed() < timeout_ms)
    {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
        QThread::msleep(2);
    }
    return predicate();
}

const QString job_id = QStringLiteral("10000000-0000-4000-8000-000000000001");
const QString task_id = QStringLiteral("10000000-0000-4000-8000-000000000002");
const QString scenario_id = QStringLiteral("10000000-0000-4000-8000-000000000003");

// Answers every simulation stage as already completed and serves 10 x 10
// rasters whose first DEM node carries the only positive value.
class Fixture
{
public:
    bool depth_available = true;
    bool truncate_rasters = false;
    int raster_requests = 0;

    bool listen()
    {
        QObject::connect(&this->server, &QTcpServer::newConnection, &this->server, [this]
        {
            while (QTcpSocket *socket = this->server.nextPendingConnection())
            {
                QObject::connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
                QObject::connect(socket, &QTcpSocket::readyRead, socket, [this, socket] { read(socket); });
            }
        });
        return this->server.listen(QHostAddress::LocalHost);
    }
    QString url() const
    {
        return QStringLiteral("http://127.0.0.1:%1/").arg(this->server.serverPort());
    }

private:
    QTcpServer server;

    void read(QTcpSocket *socket)
    {
        const QByteArray raw = socket->property("request").toByteArray() + socket->readAll();
        socket->setProperty("request", raw);
        const qsizetype boundary = raw.indexOf("\r\n\r\n");
        if (boundary < 0 || socket->property("answered").toBool())
            return;
        qsizetype length = 0;
        for (const QByteArray &line : raw.left(boundary).split('\n'))
        {
            if (line.toLower().startsWith("content-length:"))
                length = line.mid(15).trimmed().toInt();
        }
        if (raw.size() < boundary + 4 + length)
            return;
        socket->setProperty("answered", true);
        const QString path = QString::fromUtf8(raw.split(' ').value(1));
        QByteArray type = "application/json";
        const QByteArray body = path.contains(QStringLiteral("?x="))
            ? raster(path, &type) : QJsonDocument(state(path)).toJson(QJsonDocument::Compact);
        socket->write("HTTP/1.1 200 OK\r\nContent-Type: " + type
                      + "\r\nConnection: close\r\nContent-Length: " + QByteArray::number(body.size())
                      + "\r\n\r\n" + body);
        socket->disconnectFromHost();
    }

    QJsonObject state(const QString &path) const
    {
        if (path == QStringLiteral("/status"))
            return {{QStringLiteral("status"), QStringLiteral("ok")},
                    {QStringLiteral("service"), QStringLiteral("aowis-server-hydrology")}};
        QJsonObject object{{QStringLiteral("state"), QStringLiteral("completed")},
                           {QStringLiteral("columns"), 10}, {QStringLiteral("rows"), 10}};
        if (path.contains(QStringLiteral("rainfall-scenario-tasks")))
        {
            object.insert(QStringLiteral("job_id"), job_id);
            object.insert(QStringLiteral("task_id"), task_id);
            object.insert(QStringLiteral("scenario"), QJsonObject{
                {QStringLiteral("id"), scenario_id}, {QStringLiteral("job_id"), job_id}});
        }
        else if (path.contains(QStringLiteral("rainfall-scenarios")))
        {
            object.insert(QStringLiteral("job_id"), job_id);
            object.insert(QStringLiteral("scenario_id"), scenario_id);
            object.insert(QStringLiteral("cache_ready"), true);
            object.insert(QStringLiteral("depth_available"), this->depth_available);
        }
        else
        {
            object.insert(QStringLiteral("id"), job_id);
            object.insert(QStringLiteral("grid_mode"), QStringLiteral("native"));
            object.insert(QStringLiteral("grid_topology"), QStringLiteral("dem-sample-centres"));
            object.insert(QStringLiteral("grid_ready"), true);
            object.insert(QStringLiteral("west"), 7.9);
            object.insert(QStringLiteral("north"), 51.1);
            object.insert(QStringLiteral("step_lon_deg"), 0.1);
            object.insert(QStringLiteral("step_lat_deg"), 0.1);
            object.insert(QStringLiteral("horizontal_crs"), QStringLiteral("EPSG:4326"));
        }
        return object;
    }

    QByteArray raster(const QString &path, QByteArray *type)
    {
        ++this->raster_requests;
        const bool depth = path.contains(QStringLiteral("/inundation/depth"));
        const bool area = path.contains(QStringLiteral("upstream-area"));
        const int sample_bytes = depth ? 4 : 8;
        const quint64 bits = depth ? std::bit_cast<quint32>(2.5f)
                                   : std::bit_cast<quint64>(area ? 9000000.0 : 125.25);
        QByteArray bytes(100 * sample_bytes, char(0));
        for (int index = 0; index < sample_bytes; ++index)
            bytes[index] = char((bits >> (8 * index)) & 255);
        if (this->truncate_rasters)
            bytes.chop(1);
        *type = depth ? "application/vnd.aowis.raster-f32le" : "application/vnd.aowis.raster-f64le";
        return bytes;
    }
};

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
    Fixture fixture;
    HydrologyServerClientConfiguration configuration;
    if (!root.isValid() || !fixture.listen())
        return 1;
    configuration.base_url = fixture.url();
    if (!saveHydrologyServerClientConfiguration(configuration))
        return 1;

    using Metric = Rainfall::RasterMetric;
    using Mode = Rainfall::DepthDisplayMode;
    using Action = MapBgfxHud::Action;
    RainfallSelectionPanel panel;
    RainfallSimulationWidget *widget = new RainfallSimulationWidget(&panel);
    panel.show();
    widget->show();
    QPushButton *run = widget->findChild<QPushButton *>(QStringLiteral("rainfallRunSimulation"));
    const auto legend = [widget] { return Rainfall::legendContent(widget->legendState()); };
    const auto simulate = [&]
    {
        if (!waitFor([&] { return run->isEnabled(); }))
            return false;
        run->click();
        return waitFor([&] { return widget->hasResult() && widget->heatmapRaster() != nullptr; });
    };

    panel.selection().start(RainfallArea::Mode::Rectangle);
    panel.selection().beginRectangle({8.0, 50.0});
    panel.selection().finishDrag({9.0, 51.0});
    check(!widget->hasResult() && widget->heatmapRaster() == nullptr, "no legend before a run");
    if (!simulate())
    {
        std::fprintf(stderr, "FAILED: simulation did not complete\n");
        return 1;
    }

    // --- Contributing area is the first quantity and the default -------------------
    MapBgfxHud::Legend shown = legend();
    check(shown.visible && quantityGroup(shown).values
              == QVector<int>({Rainfall::LegendNoQuantity, int(Metric::ContributingArea),
                               int(Metric::StandingDepth), int(Metric::GeneratedRunoff)}),
          "None and every quantity are offered");
    check(quantityGroup(shown).current == 1 && quantityGroup(shown).ramp.maximum == 9000000.0
              && widget->heatmapStyle().metric == Metric::ContributingArea,
          "contributing area is shown without choosing it");
    widget->setHeatmapQuantity(Metric::StandingDepth);
    check(waitFor([&] { return widget->heatmapRaster() != nullptr; }), "depth downloaded");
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
    const std::optional<MapBgfxHud::Command> area = hud.choose(x, quantity_row.value_or(0.0),
        [](const MapBgfxHud::Command &command)
        {
            return command.action == Action::LegendVisual
                && command.value == int(Metric::ContributingArea);
        });
    check(area && area->group == Rainfall::LegendQuantityGroup, "contributing area can be clicked");
    hud.show(shown);
    // Combo and ramp are separate popups with a gap between them.
    const double ramp_row = quantity_row.value_or(0.0) + 34.0;
    const std::optional<MapBgfxHud::Command> flip = hud.choose(x, ramp_row,
        [](const MapBgfxHud::Command &command)
        { return command.action == Action::LegendPalette && command.flipped; });
    check(flip && flip->group == Rainfall::LegendQuantityGroup, "the ramp's menu flips a palette");

    // --- Depth display ------------------------------------------------------------
    widget->setDepthDisplayMode(Mode::Smooth);
    check(widget->heatmapStyle().mode == Mode::Smooth && displayGroup(legend()).current == 1,
          "smooth display chosen");

    // --- Quantity -----------------------------------------------------------------
    widget->setHeatmapQuantity(Metric::ContributingArea);
    check(widget->heatmapRaster() == nullptr
              && quantityGroup(legend()).items.at(1).endsWith(QStringLiteral(" %")),
          "the new quantity reports its download in the drop-down");
    check(waitFor([&] { return widget->heatmapRaster() != nullptr; }), "area downloaded");
    shown = legend();
    check(quantityGroup(shown).current == 1 && quantityGroup(shown).ramp.logarithmic
              && quantityGroup(shown).ramp.maximum == 9000000.0 && displayGroup(shown).items.isEmpty()
              && widget->heatmapStyle().mode == Mode::Engineering,
          "area is logarithmic and has no depth display");
    const int requests = fixture.raster_requests;
    widget->setHeatmapQuantity(std::nullopt);
    shown = legend();
    check(widget->heatmapRaster() == nullptr && shown.visible && quantityGroup(shown).current == 0
              && quantityGroup(shown).items.size() == 4 && !quantityGroup(shown).ramp.visible,
          "None hides the heatmap but keeps the legend");
    widget->setHeatmapQuantity(Metric::ContributingArea);
    check(widget->heatmapRaster() != nullptr && fixture.raster_requests == requests,
          "switching back on needs no download");

    // --- Colours ------------------------------------------------------------------
    int redraws = 0;
    QObject::connect(widget, &RainfallSimulationWidget::depthVisualizationChanged,
                     widget, [&redraws] { ++redraws; });
    const QImage before = RainfallDepthOverlay::tileImage(*widget->heatmapRaster(), 5, 16, 10,
                                                          widget->heatmapStyle());
    const QVector<QRgb> unflipped = [&]
    {
        widget->setHeatmapPalette(NetworkSymbologyPalette::Plasma, false);
        return quantityGroup(legend()).ramp.colors;
    }();
    widget->setHeatmapPalette(NetworkSymbologyPalette::Plasma, true);
    QVector<QRgb> reversed = quantityGroup(legend()).ramp.colors;
    std::reverse(reversed.begin(), reversed.end());
    check(redraws == 2 && quantityGroup(legend()).ramp.flipped && reversed == unflipped,
          "flip inverts the ramp and redraws");
    check(!before.isNull() && RainfallDepthOverlay::tileImage(*widget->heatmapRaster(), 5, 16, 10,
                                                              widget->heatmapStyle()) != before,
          "the map uses the legend's colours");
    check(guiConfiguration().symbology_palettes.rainfall_palette == NetworkSymbologyPalette::Plasma
              && guiConfiguration().symbology_palettes.rainfall_palette_flipped
              && guiConfiguration().symbology_palettes.heatmap_palette
                     == NetworkSymbologyDefaultHeatmapPalette,
          "saved, apart from the monitor's palette");
    {
        RainfallSelectionPanel other_panel;
        const RainfallSimulationWidget *other = new RainfallSimulationWidget(&other_panel);
        check(other->heatmapStyle().palette == NetworkSymbologyPalette::Plasma
                  && other->heatmapStyle().palette_flipped, "restored in a new editor");
    }

    // --- Failed download ------------------------------------------------------------
    fixture.truncate_rasters = true;
    widget->setHeatmapQuantity(Metric::GeneratedRunoff);
    check(waitFor([&]
          {
              return widget->legendState().download == Rainfall::LegendState::Download::Failed;
          }) && quantityGroup(legend()).items.at(3).contains(QStringLiteral("Download failed"))
              && !quantityGroup(legend()).ramp.visible, "the drop-down shows a failed download");
    fixture.truncate_rasters = false;
    widget->setHeatmapQuantity(Metric::GeneratedRunoff);
    check(waitFor([&] { return widget->heatmapRaster() != nullptr; })
              && quantityGroup(legend()).ramp.maximum == 125.25
              && quantityGroup(legend()).ramp.unit == QStringLiteral("m³/node"),
          "choosing the quantity again retries");

    // --- A model outcome without depths ------------------------------------------------
    widget->setHeatmapQuantity(Metric::StandingDepth);
    check(waitFor([&] { return widget->heatmapRaster() != nullptr; }), "depth downloaded again");
    fixture.depth_available = false;
    check(simulate() && !quantityGroup(legend()).values.contains(int(Metric::StandingDepth))
              && widget->heatmapStyle().metric == Metric::GeneratedRunoff,
          "without depths, runoff is shown and depth is not offered");
    fixture.depth_available = true;
    check(simulate() && widget->heatmapStyle().metric == Metric::StandingDepth,
          "the next run with depths shows them again");

    // --- The area stays editable ---------------------------------------------------------
    RainfallArea::Selection &area_selection = panel.selection();
    const RainfallArea::Ring simulated = area_selection.completed();
    const auto drag = [&](RainfallArea::Point to)
    {
        area_selection.beginMove(2);
        area_selection.finishDrag(to);
    };
    check(widget->outdatedArea() == nullptr, "no outline for an unchanged area");
    drag({9.5, 51.5});
    check(widget->outdatedArea() != nullptr && *widget->outdatedArea() == simulated
              && widget->heatmapRaster() != nullptr && run->isEnabled(),
          "a changed area keeps the result and outlines the simulated one");
    area_selection.undo();
    check(widget->outdatedArea() == nullptr, "undoing the change removes the outline");
    drag({9.5, 51.5});
    const RainfallArea::Ring submitted = area_selection.completed();
    run->click();
    check(widget->outdatedArea() == nullptr && area_selection.mode() == RainfallArea::Mode::Rectangle,
          "a new run takes the changed area and leaves the tool on");
    drag({9.25, 51.25});
    check(!widget->hasResult() && widget->outdatedArea() != nullptr
              && *widget->outdatedArea() == submitted, "the area can change during a run");
    check(waitFor([&] { return widget->hasResult() && widget->heatmapRaster() != nullptr; })
              && widget->outdatedArea() != nullptr && *widget->outdatedArea() == submitted,
          "the run finishes with the submitted area");

    if (failures == 0)
        std::puts("Rainfall heatmap HUD passed.");
    return failures == 0 ? 0 : 1;
}
