#include "drainage/rainfall_simulation.h"
#include "drainage/rainfall_depth_layer.h"
#include "drainage/rainfall_result_tools.h"
#include "config/hydrology_server_client_configuration.h"

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QHostAddress>
#include <QJsonArray>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QThread>
#include <QTimer>
#include <cstdio>

namespace
{
bool check(bool good, const char *description)
{
    if (!good) std::fprintf(stderr, "FAILED: %s\n", description);
    return good;
}
bool waitFor(const std::function<bool()> &predicate, int timeout_ms = 10000)
{
    QElapsedTimer timer;
    timer.start();
    while (!predicate() && timer.elapsed() < timeout_ms) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
        QThread::msleep(5);
    }
    return predicate();
}
const QString job_id = QStringLiteral("10000000-0000-4000-8000-000000000001");
const QString task_id = QStringLiteral("10000000-0000-4000-8000-000000000002");
const QString scenario_id = QStringLiteral("10000000-0000-4000-8000-000000000003");
const QString jobs = QStringLiteral("/hydrology/v1/jobs");
const QString terrain = jobs + QLatin1Char('/') + job_id;
const QString task = terrain + QStringLiteral("/rainfall-scenario-tasks");
const QString task_status = task + QLatin1Char('/') + task_id;
const QString scenario = terrain + QStringLiteral("/rainfall-scenarios/") + scenario_id;
struct Call { QString method, path; QJsonObject body; };
struct Answer {
    int status;
    QJsonObject body;
    int delay_ms = 0;
    QByteArray binary = {};
    QByteArray content_type = "application/json";
};

class MockServer
{
public:
    QTcpServer server;
    QList<Call> calls;
    std::function<Answer(const Call &)> handle;
    bool listen()
    {
        QObject::connect(&server, &QTcpServer::newConnection, &server, [this] {
            while (server.hasPendingConnections()) {
                auto *socket = server.nextPendingConnection();
                QObject::connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
                QObject::connect(socket, &QTcpSocket::readyRead, socket, [this, socket] {
                    const QByteArray raw = socket->property("request").toByteArray() + socket->readAll();
                    socket->setProperty("request", raw);
                    const auto boundary = raw.indexOf("\r\n\r\n");
                    if (boundary < 0 || socket->property("answered").toBool()) return;
                    const QByteArray headers = raw.left(boundary);
                    int length = 0;
                    for (const auto &line : headers.split('\n')) {
                        if (line.toLower().startsWith("content-length:"))
                            length = line.mid(15).trimmed().toInt();
                    }
                    if (raw.size() < boundary + 4 + length) return;
                    const auto words = headers.left(headers.indexOf("\r\n")).split(' ');
                    if (words.size() < 2) return;
                    socket->setProperty("answered", true);
                    const Call call{QString::fromUtf8(words[0]), QString::fromUtf8(words[1]),
                        QJsonDocument::fromJson(raw.mid(boundary + 4, length)).object()};
                    Answer answer;
                    if (call.path == QStringLiteral("/hydrology/status")) {
                        answer = {200, {{QStringLiteral("status"), QStringLiteral("ok")},
                            {QStringLiteral("service"), QStringLiteral("aowis-server-hydrology")}}};
                    } else {
                        calls.append(call);
                        answer = handle(call);
                    }
                    const auto body = answer.content_type == "application/json"
                        ? QJsonDocument(answer.body).toJson(QJsonDocument::Compact) : answer.binary;
                    const QByteArray response = "HTTP/1.1 " + QByteArray::number(answer.status) +
                        " Response\r\nContent-Type: " + answer.content_type + "\r\nConnection: close\r\nContent-Length: " +
                        QByteArray::number(body.size()) + "\r\n\r\n" + body;
                    QTimer::singleShot(answer.delay_ms, socket, [socket, response] {
                        socket->write(response);
                        socket->disconnectFromHost();
                    });
                });
            }
        });
        return server.listen(QHostAddress::LocalHost);
    }
};
QJsonObject terrainState(const QString &state)
{
    return {{QStringLiteral("id"), job_id}, {QStringLiteral("state"), state},
            {QStringLiteral("grid_mode"), QStringLiteral("native")},
            {QStringLiteral("grid_topology"), QStringLiteral("dem-vertex-quads")},
            {QStringLiteral("grid_ready"), state == QStringLiteral("completed")},
            {QStringLiteral("columns"), state == QStringLiteral("completed") ? 10 : 0},
            {QStringLiteral("rows"), state == QStringLiteral("completed") ? 10 : 0},
            {QStringLiteral("west"), 7.9}, {QStringLiteral("north"), 51.1},
            {QStringLiteral("step_lon_deg"), .1}, {QStringLiteral("step_lat_deg"), .1},
            {QStringLiteral("horizontal_crs"), QStringLiteral("EPSG:4326")}};
}
QJsonObject taskState(const QString &state)
{
    return {{QStringLiteral("job_id"), job_id}, {QStringLiteral("task_id"), task_id},
            {QStringLiteral("state"), state}, {QStringLiteral("scenario"), QJsonObject{
                {QStringLiteral("id"), scenario_id}, {QStringLiteral("job_id"), job_id}}}};
}
QJsonObject derivedState(const QString &state, bool ready, bool depth)
{
    return {{QStringLiteral("job_id"), job_id}, {QStringLiteral("scenario_id"), scenario_id},
            {QStringLiteral("state"), state}, {QStringLiteral("cache_ready"), ready},
            {QStringLiteral("depth_available"), depth},
            {QStringLiteral("columns"), 10}, {QStringLiteral("rows"), 10},
            {QStringLiteral("inundation_status"), depth ? QStringLiteral("available")
                                                       : QStringLiteral("unresolved_partial_merge")}};
}
Answer unexpected()
{
    return {400, {{QStringLiteral("error"), QStringLiteral("unexpected request")}}};
}
}

int main(int argc, char **argv)
{
    QTemporaryDir root;
    if (!check(root.isValid(), "temporary root")) return 1;
    qputenv("XDG_CONFIG_HOME", root.path().toUtf8());
    QCoreApplication app(argc, argv);
    MockServer mock;
    if (!check(mock.listen(), "listen")) return 1;
    HydrologyServerClientConfiguration config;
    config.base_url = QStringLiteral("http://127.0.0.1:%1/hydrology/").arg(mock.server.serverPort());
    if (!check(saveHydrologyServerClientConfiguration(config), "configuration")) return 1;
    HydrologyServerClient client;
    RainfallSimulation simulation(&client);
    using Phase = RainfallSimulation::Phase;
    client.start();
    if (!check(waitFor([&] { return client.state() == HydrologyServerClient::State::Healthy; }),
               "connection ready")) return 1;

    bool depth = true;
    bool corrupt = false;
    bool wrong_mime = false;
    int runoff_delay = 0;
    mock.handle = [&](const Call &c) -> Answer {
        if (c.method == QStringLiteral("POST") && c.path == jobs)
            return {202, terrainState(QStringLiteral("queued"))};
        if (c.method == QStringLiteral("GET") && c.path == terrain)
            return {200, terrainState(QStringLiteral("completed"))};
        if (c.method == QStringLiteral("POST") && c.path == task)
            return {202, taskState(QStringLiteral("running"))};
        if (c.method == QStringLiteral("GET") && c.path == task_status)
            return {200, taskState(QStringLiteral("completed"))};
        if (c.method == QStringLiteral("POST") && c.path == scenario + QStringLiteral("/redistribution"))
            return {200, derivedState(QStringLiteral("completed"), true, false)};
        if (c.method == QStringLiteral("POST") && c.path == scenario + QStringLiteral("/inundation"))
            return {202, derivedState(QStringLiteral("queued"), false, false)};
        if (c.method == QStringLiteral("GET") && c.path == scenario + QStringLiteral("/inundation/status"))
            return {200, derivedState(QStringLiteral("completed"), true, depth)};
        if (c.method == QStringLiteral("GET") && c.path == scenario +
                QStringLiteral("/inundation/depth?x=0&y=0&width=10&height=10")) {
            QByteArray raster(400, char(0));
            raster[2] = char(0x20);
            raster[3] = char(0x40); // first cell: f32 little-endian 2.5 m
            if (corrupt) raster.chop(1);
            return {200, {}, 0, raster, "application/vnd.aowis.raster-f32le"};
        }
        if (c.method == QStringLiteral("GET") &&
            (c.path == scenario + QStringLiteral("/runoff?x=0&y=0&width=10&height=10") ||
             c.path == terrain + QStringLiteral("/raster/upstream-area?x=0&y=0&width=10&height=10"))) {
            const bool area = c.path.contains(QStringLiteral("upstream-area"));
            QByteArray raster(800, char(0));
            const auto bits = std::bit_cast<std::uint64_t>(area ? 9000000.0 : 125.25);
            for (int i=0;i<8;++i) raster[i] = char((bits >> (8*i)) & 255);
            if (corrupt) raster.chop(1);
            return {200, {}, area ? 0 : runoff_delay, raster,
                wrong_mime ? "application/vnd.aowis.raster-f32le" : "application/vnd.aowis.raster-f64le"};
        }
        const QString single = QStringLiteral("?x=0&y=0&width=1&height=1");
        if (c.method==QStringLiteral("GET")) {
            if (c.path==terrain+QStringLiteral("/raster/downstream?x=0&y=0&width=10&height=10") ||
                c.path==terrain+QStringLiteral("/raster/downstream")+single) {
                const bool all=!c.path.endsWith(single);
                QByteArray bytes(all ? 800 : 8, char(255)); // other cells -1
                for (int i=0;i<8;++i) bytes[i]=char(i==0 ? 1 : 0); // first -> east
                return {200,{},0,bytes,"application/vnd.aowis.raster-i64le"};
            }
            if (c.path==terrain+QStringLiteral("/raster/elevation")+single ||
                c.path==terrain+QStringLiteral("/raster/conditioned")+single) {
                const auto bits=std::bit_cast<std::uint32_t>(
                    c.path.contains(QStringLiteral("conditioned")) ? -10.0f : -12.5f);
                QByteArray bytes(4,char(0));
                for (int i=0;i<4;++i) bytes[i]=char(bits>>(8*i));
                return {200,{},0,bytes,"application/vnd.aowis.raster-f32le"};
            }
            if (c.path==scenario+QStringLiteral("/inundation/depth")+single) {
                QByteArray bytes(4,char(0)); bytes[2]=char(0x20); bytes[3]=char(0x40);
                return {200,{},0,bytes,"application/vnd.aowis.raster-f32le"};
            }
            if (c.path==scenario+QStringLiteral("/runoff")+single ||
                c.path==terrain+QStringLiteral("/raster/upstream-area")+single) {
                const auto bits=std::bit_cast<std::uint64_t>(c.path.contains(QStringLiteral("upstream-area"))?9000000.0:125.25);
                QByteArray bytes(8,char(0));
                for (int i=0;i<8;++i) bytes[i]=char(bits>>(8*i));
                return {200,{},0,bytes,"application/vnd.aowis.raster-f64le"};
            }
        }
        return unexpected();
    };
    auto ring = RainfallArea::rectangle({8, 50}, {9, 51});
    Rainfall::Parameters p;
    p.intensity_mm_per_hour = 50;
    p.rainfall_duration_seconds = 1800;
    p.effective_runoff_fraction = 0.65;
    if (!check(simulation.start(ring, p), "start") ||
        !check(!simulation.start(ring, p), "no duplicate run") ||
        !check(waitFor([&] { return !simulation.running(); }), "completed chain") ||
        !check(simulation.phase() == Phase::Completed && simulation.result().depthAvailable(), "depth ready") ||
        !check(mock.calls.size() == 7, "ordered four-stage chain")) return 1;
    const auto terrain_request = mock.calls[0].body;
    const auto rainfall_request = mock.calls[2].body;
    const auto coordinates = rainfall_request.value(QStringLiteral("geometry")).toObject()
        .value(QStringLiteral("coordinates")).toArray();
    const auto vertices = coordinates.isEmpty() ? QJsonArray() : coordinates.first().toArray();
    if (!check(terrain_request.value(QStringLiteral("west")).toDouble() < 8 &&
               terrain_request.value(QStringLiteral("north")).toDouble() > 51 &&
               terrain_request.value(QStringLiteral("grid_mode")).toString() == QStringLiteral("native") &&
               !terrain_request.contains(QStringLiteral("resolution_m")),
               "terrain envelope and native grid request") ||
        !check(rainfall_request.value(QStringLiteral("depth_mm")).toDouble() == 25 &&
               rainfall_request.value(QStringLiteral("duration_seconds")).toDouble() == 1800 &&
               rainfall_request.value(QStringLiteral("effective_runoff_fraction")).toDouble() == .65 &&
               !rainfall_request.contains(QStringLiteral("simulation_duration_seconds")) &&
               vertices.size() == 5 && vertices.first().toArray() == vertices.last().toArray() &&
               vertices.first().toArray().at(0).toDouble() == 8,
               "scenario request uses event-total canonical values and closed WGS84 polygon")) return 1;
    RainfallDepthLayer layer(&client);
    layer.load(simulation.result());
    if (!check(waitFor([&] { return layer.state() != RainfallDepthLayer::State::Loading; }), "depth download") ||
        !check(layer.raster() && layer.raster()->maximum() == 2.5f &&
               layer.raster()->geometry().north == 51.1 && layer.progressPercent() == 100,
               "binary depth transport and geometry")) return 1;
    auto nodal_result=simulation.result();
    nodal_result.terrain.insert(QStringLiteral("grid_topology"),QStringLiteral("dem-sample-centres"));
    const auto node_geometry=Rainfall::nativeResultGeometry(nodal_result.terrain);
    if (!check(node_geometry && node_geometry->sample_centres &&
        node_geometry->columns==10 && node_geometry->displayQuads().columns==9,
        "native sample-centred job geometry")) return 1;
    layer.load(nodal_result);
    if (!check(waitFor([&] { return layer.state() != RainfallDepthLayer::State::Loading; }), "native nodal depth download") ||
        !check(layer.raster() && layer.raster()->cornerMaximumDisplay() && layer.raster()->hasNativeNodeDepths() &&
               layer.raster()->geometry().columns==9 && layer.raster()->geometry().rows==9 &&
               std::abs(layer.raster()->geometry().north-51.05)<1e-10 &&
               layer.raster()->maximum()==2.5f && layer.progressPercent()==100,
               "unchanged server node window, aligned display quads")) return 1;
    corrupt = true;
    layer.load(simulation.result());
    if (!check(waitFor([&] { return layer.state() != RainfallDepthLayer::State::Loading; }), "corrupt download") ||
        !check(layer.state() == RainfallDepthLayer::State::Failed && !layer.raster(),
               "truncated raster never published")) return 1;
    corrupt = false;
    using Metric = Rainfall::RasterMetric;
    layer.load(simulation.result(), Metric::GeneratedRunoff);
    if (!check(waitFor([&] { return layer.state() != RainfallDepthLayer::State::Loading; }), "runoff download") ||
        !check(layer.metric() == Metric::GeneratedRunoff && layer.raster() &&
               layer.raster()->maximum() == 125.25f, "correct event-total runoff f64le")) return 1;
    layer.load(simulation.result(), Metric::ContributingArea);
    if (!check(waitFor([&] { return layer.state() != RainfallDepthLayer::State::Loading; }), "area download") ||
        !check(layer.metric() == Metric::ContributingArea && layer.raster() &&
               layer.raster()->maximum() == 9000000.0f, "correct upstream area f64le")) return 1;
    wrong_mime = true;
    layer.load(simulation.result(), Metric::GeneratedRunoff);
    if (!check(waitFor([&] { return layer.state() != RainfallDepthLayer::State::Loading; }), "wrong MIME download") ||
        !check(layer.state() == RainfallDepthLayer::State::Failed && !layer.raster(), "reject f32 response for f64 metric")) return 1;
    wrong_mime = false;

    // Switching quantity in flight cannot publish old data under the new legend.
    runoff_delay = 250;
    const auto prior_calls = mock.calls.size();
    layer.load(simulation.result(), Metric::GeneratedRunoff);
    if (!check(waitFor([&] { return mock.calls.size() > prior_calls; }), "runoff request in flight")) return 1;
    layer.load(simulation.result(), Metric::ContributingArea);
    if (!check(waitFor([&] { return layer.state() != RainfallDepthLayer::State::Loading; }), "metric switched") ||
        !check(layer.raster() && layer.metric() == Metric::ContributingArea &&
               layer.raster()->maximum() == 9000000.0f, "old download invalidated")) return 1;
    runoff_delay = 0;
    layer.clear();

    RainfallResultTools tools(&client);
    const auto beforeGrid=mock.calls.size();
    tools.setResult(simulation.result());
    if (!check(tools.geometry().valid() && !tools.directionsReady() && mock.calls.size()==beforeGrid,
               "native grid available without raster reads")) return 1;
    if (!check(tools.inspect(simulation.result(),7.95,51.05) &&
               waitFor([&] { return !tools.busy(); }), "inspect six cell rasters") ||
        !check(tools.inspected && tools.depth==2.5 && tools.runoff==125.25 &&
               tools.area==9000000 && tools.downstream==3 && tools.original_elevation==-12.5 &&
               tools.conditioned_elevation==-10.0, "native quantities, signed elevations and east D8 link")) return 1;
    tools.loadDirections(simulation.result());
    if (!check(waitFor([&] { return !tools.busy(); }) && tools.directionsReady() &&
               tools.directions().size()==100 && tools.directions().front()==3 &&
               tools.directions().back()==0, "direction raster conversion")) return 1;
    const auto callsBefore=mock.calls.size();
    if (!check(tools.inspect(simulation.result(),7.95,51.05) &&
               waitFor([&] { return !tools.busy(); }) && tools.downstream==3 &&
               mock.calls.size()==callsBefore+5, "cached direction avoids duplicate read")) return 1;
    tools.clear();
    if (!check(!tools.inspect(simulation.result(),0,0) && !tools.selected,
               "outside grid does not query raster")) return 1;

    // Unresolved partial merge must never be shown as an available zero raster.
    depth = false;
    mock.calls.clear();
    if (!check(simulation.start(ring, p) && waitFor([&] { return !simulation.running(); }),
               "second chain") ||
        !check(simulation.phase() == Phase::Completed && !simulation.result().depthAvailable(),
               "unavailable model outcome")) return 1;
    layer.load(simulation.result());
    if (!check(layer.state() == RainfallDepthLayer::State::Failed && !layer.raster(),
               "unavailable depth never requested")) return 1;
    layer.load(simulation.result(), Metric::GeneratedRunoff);
    if (!check(waitFor([&] { return layer.state() != RainfallDepthLayer::State::Loading; }), "runoff despite unavailable depth") ||
        !check(layer.raster() && layer.raster()->maximum()==125.25f, "runoff independent of depth availability")) return 1;
    layer.clear();

    tools.clear();
    if (!check(tools.inspect(simulation.result(),7.95,51.05) &&
               waitFor([&] { return !tools.busy(); }) &&
               tools.inspected && !tools.depth && tools.downstream==3,
               "inspect without unavailable depth")) return 1;
    tools.clear();

    // A legacy or non-ready result must not advance into rainfall work.
    mock.calls.clear();
    mock.handle = [](const Call &c) -> Answer {
        if (c.method==QStringLiteral("POST") && c.path==jobs) {
            auto legacy=terrainState(QStringLiteral("completed"));
            legacy.remove(QStringLiteral("grid_mode"));
            legacy.remove(QStringLiteral("grid_ready"));
            return {202,legacy};
        }
        return unexpected();
    };
    if (!check(simulation.start(ring,p) && waitFor([&] { return !simulation.running(); }) &&
               simulation.phase()==Phase::Failed && mock.calls.size()==1,
               "non-native terrain result rejected without starting scenario")) return 1;

    // Cancel while the first POST is in flight: wait for its UUID, then DELETE;
    // a completed/canceled previous phase must not launch another POST.
    mock.calls.clear();
    mock.handle = [](const Call &c) -> Answer {
        if (c.method == QStringLiteral("POST") && c.path == jobs)
            return {202, terrainState(QStringLiteral("queued")), 150};
        if (c.method == QStringLiteral("DELETE") && c.path == terrain)
            return {202, terrainState(QStringLiteral("canceled"))};
        if (c.method == QStringLiteral("GET") && c.path == terrain)
            return {200, terrainState(QStringLiteral("canceled"))};
        return unexpected();
    };
    if (!check(simulation.start(ring, p), "cancel run start") ||
        !check(waitFor([&] { return mock.calls.size() == 1; }), "submit in flight")) return 1;
    simulation.cancel();
    if (!check(waitFor([&] { return !simulation.running(); }), "cancel finished") ||
        !check(simulation.phase() == Phase::Canceled && mock.calls.size() == 3 &&
               mock.calls[1].method == QStringLiteral("DELETE") && mock.calls[1].path == terrain,
               "cancel active UUID only")) return 1;

    mock.calls.clear();
    mock.handle = [](const Call &) -> Answer {
        return {429, {{QStringLiteral("error"), QStringLiteral("server capacity reached")}}};
    };
    if (!check(simulation.start(ring, p) && waitFor([&] { return !simulation.running(); }), "rejected run") ||
        !check(simulation.phase() == Phase::Failed && mock.calls.size() == 1 &&
               simulation.error().contains(QStringLiteral("server capacity reached")), "server error shown, no retry")) return 1;

    // Config changes invalidate an in-flight workflow; no request is redirected
    // to the replacement service.
    mock.calls.clear();
    mock.handle = [](const Call &) -> Answer { return {202, terrainState(QStringLiteral("queued")), 250}; };
    if (!check(simulation.start(ring, p) && waitFor([&] { return mock.calls.size() == 1; }), "active submit")) return 1;
    config.base_url += QStringLiteral("replacement");
    if (!check(saveHydrologyServerClientConfiguration(config), "changed endpoint") ||
        !check(simulation.phase() == Phase::Failed && !simulation.running(), "workflow invalidated")) return 1;
    client.stop();
    std::puts("Rainfall simulation HTTP lifecycle passed.");
}
