#pragma once

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QHostAddress>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMap>
#include <QTcpServer>
#include <QTcpSocket>
#include <QThread>
#include <QTimer>
#include <QUrlQuery>

#include <algorithm>
#include <bit>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <optional>
#include <utility>
#include <vector>

// A small stand-in for AOWIS-SERVER-HYDROLOGY: saved storms as its
// docs/SAVED_STORMS.md describes them, and 10 x 10 rasters whose first DEM node
// carries the only positive value.
namespace HydrologyFixture
{
inline int failures = 0;

inline bool check(bool good, const char *description)
{
    if (!good)
    {
        ++failures;
        std::fprintf(stderr, "FAILED: %s\n", description);
    }
    return good;
}

inline bool waitFor(const std::function<bool()> &predicate, int timeout_ms = 10000)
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

struct Call
{
    QString method;
    QString path;
    QJsonObject body;
};

class Server
{
public:
    bool saved_storms = true;
    bool catchment_outlines = true;
    // An outline stays in the works while false.
    bool finish_outlines = true;
    bool basin_cut_off = false;
    // Without it, an older server.
    bool storm_flow = true;
    bool waterways = true;
    // Without it, a server that has no index of the streams. This is how far one
    // is that has to be made; 1 means that it is there.
    std::optional<double> waterway_index;
    bool waterway_index_fails = false;
    // Further streams, each half as large as the one before, with this many points.
    int brook_points = 0;
    // Volume and speed stay in the works while false.
    bool finish_flow = true;
    // Not negative: nodes of this column have a contributing area of 5 km².
    int stream_column = -1;
    // The contributing area of a node is its number, counted by rows from 1.
    bool numbered_nodes = false;
    // Of results calculated from now on.
    bool depth_available = true;
    bool truncate_rasters = false;
    bool wrong_raster_type = false;
    int raster_delay_ms = 0;
    // Before the waterways, and between the two halves of their answer.
    int waterways_delay_ms = 0;
    int waterways_pause_ms = 0;
    // A calculation ends when it is asked for again; otherwise it goes on.
    bool finish_calculations = true;
    // Not empty: calculations fail with this.
    QString calculation_error;
    // Refuses calculations without the user's consent to chunks.
    bool needs_chunks = false;
    // Answers the next request of this method with this status instead.
    QString refuse_method;
    int refuse_status = 0;
    // Merged over a feasible estimate; without it, an older server.
    std::optional<QJsonObject> estimate;
    // Merged over the state of a running calculation.
    QJsonObject progress;
    // Nodes of the terrain grid in each direction.
    int grid_side = 10;
    // Not empty: the Hydrology inside Standalone, with these storage places.
    QList<QJsonObject> places;
    QJsonObject move{{QStringLiteral("state"), QStringLiteral("idle")}};
    // Everything but /status.
    QList<Call> calls;
    QMap<QString, QJsonObject> storms;

    bool listen()
    {
        QObject::connect(&this->tcp, &QTcpServer::newConnection, &this->tcp, [this]
        {
            while (QTcpSocket *socket = this->tcp.nextPendingConnection())
            {
                QObject::connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
                QObject::connect(socket, &QTcpSocket::readyRead, socket, [this, socket] { read(socket); });
            }
        });
        return this->tcp.listen(QHostAddress::LocalHost);
    }
    QString url() const
    {
        return QStringLiteral("http://127.0.0.1:%1/hydrology/").arg(this->tcp.serverPort());
    }
    int count(const QString &method, const QString &path_part) const
    {
        int found = 0;
        for (const Call &call : this->calls)
            found += call.method == method && call.path.contains(path_part);
        return found;
    }

private:
    struct Answer
    {
        int status = 200;
        QByteArray body;
        QByteArray type = "application/json";
        int delay_ms = 0;
        // After half of the body.
        int pause_ms = 0;
    };

    QTcpServer tcp;
    int next_id = 0;

    static Answer json(const QJsonObject &object, int status = 200)
    {
        return {status, QJsonDocument(object).toJson(QJsonDocument::Compact)};
    }
    static Answer error(int status, const QString &text)
    {
        return json({{QStringLiteral("error"), text}}, status);
    }
    QString newId()
    {
        return QStringLiteral("10000000-0000-4000-8000-%1").arg(++this->next_id, 12, 10, QLatin1Char('0'));
    }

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
        const Call call{QString::fromUtf8(raw.split(' ').value(0)), QString::fromUtf8(raw.split(' ').value(1)),
                        QJsonDocument::fromJson(raw.mid(boundary + 4, length)).object()};
        const Answer answer = handle(call);
        const QByteArray response = "HTTP/1.1 " + QByteArray::number(answer.status)
            + " Response\r\nContent-Type: " + answer.type + "\r\nConnection: close\r\nContent-Length: "
            + QByteArray::number(answer.body.size()) + "\r\n\r\n" + answer.body;
        const qsizetype half = answer.pause_ms > 0 ? response.size() - answer.body.size() / 2 : response.size();
        QTimer::singleShot(answer.delay_ms, socket, [socket, first = response.left(half)] { socket->write(first); });
        QTimer::singleShot(answer.delay_ms + answer.pause_ms, socket, [socket, rest = response.mid(half)]
        {
            socket->write(rest);
            socket->disconnectFromHost();
        });
    }

    Answer handle(const Call &call)
    {
        const QString path = call.path.mid(int(QStringLiteral("/hydrology").size()));
        if (path == QStringLiteral("/status"))
        {
            QJsonObject status{{QStringLiteral("status"), QStringLiteral("ok")},
                               {QStringLiteral("service"), QStringLiteral("aowis-server-hydrology")}};
            if (this->saved_storms)
                status.insert(QStringLiteral("saved_storms"), true);
            if (this->catchment_outlines)
                status.insert(QStringLiteral("catchment_outlines"), true);
            if (this->storm_flow)
                status.insert(QStringLiteral("storm_flow"), true);
            if (this->waterways)
                status.insert(QStringLiteral("waterways"), true);
            if (this->waterway_index)
                status.insert(QStringLiteral("waterway_index"), true);
            if (this->estimate)
                status.insert(QStringLiteral("storm_estimates"), true);
            if (!this->places.isEmpty())
                status.insert(QStringLiteral("storage_places"), true);
            return json(status);
        }
        this->calls.append(call);
        if (call.method == this->refuse_method)
        {
            this->refuse_method.clear();
            return error(this->refuse_status, QStringLiteral("refused by the fixture"));
        }
        if (path.startsWith(QStringLiteral("/v1/storage-places")))
            return storagePlace(call.method, path.section(QLatin1Char('/'), 3), call.body);
        if (path == QStringLiteral("/v1/storage-move"))
            return storageMove(call.method, call.body);
        if (path.contains(QStringLiteral("/catchment-tasks")))
            return basin(call.method, path);
        if (path.contains(QStringLiteral("/waterways?")))
            return streams(path);
        if (path.endsWith(QStringLiteral("/waterways/index")))
        {
            const double progress = this->waterway_index.value_or(0.0);
            return json({{QStringLiteral("state"), this->waterway_index_fails ? QStringLiteral("failed")
                              : progress < 1.0 ? QStringLiteral("running") : QStringLiteral("completed")},
                         {QStringLiteral("error"), QString()}, {QStringLiteral("progress"), progress}},
                        progress < 1.0 ? 202 : 200);
        }
        if (path.endsWith(QStringLiteral("/flow")))
            return json({{QStringLiteral("state"), call.method == QStringLiteral("GET") && this->finish_flow
                              ? QStringLiteral("completed") : QStringLiteral("running")},
                         {QStringLiteral("error"), QString()}}, call.method == QStringLiteral("GET") ? 200 : 202);
        if (path.contains(QStringLiteral("?x=")))
            return raster(path);
        if (path.startsWith(QStringLiteral("/v1/jobs/")))
            return json(terrain(path.mid(9)));
        return storm(call.method, path.split(QLatin1Char('/')).mid(3), call.body);
    }

    Answer storagePlace(const QString &method, const QString &id, const QJsonObject &body)
    {
        const QString active = QStringLiteral("active");
        if (method == QStringLiteral("GET"))
        {
            QJsonArray list;
            for (const QJsonObject &place : std::as_const(this->places))
                list.append(place);
            return json({{QStringLiteral("places"), list}});
        }
        if (method == QStringLiteral("POST"))
        {
            const QString directory = body.value(QStringLiteral("directory")).toString();
            this->places.append({{QStringLiteral("id"), newId()}, {QStringLiteral("directory"), directory},
                {QStringLiteral("name"), directory.section(QLatin1Char('/'), -1)}, {active, false},
                {QStringLiteral("available"), true}, {QStringLiteral("problem"), QString()},
                {QStringLiteral("free_bytes"), 5.0e11}, {QStringLiteral("bytes"), 0.0},
                {QStringLiteral("storms"), QJsonArray()}});
            return json(this->places.last(), 201);
        }
        for (qsizetype index = 0; index < this->places.size(); ++index)
        {
            if (this->places.at(index).value(QStringLiteral("id")).toString() != id)
                continue;
            if (method == QStringLiteral("DELETE"))
            {
                this->places.removeAt(index);
                return json({{QStringLiteral("deleted"), true}});
            }
            if (body.contains(active))
                for (QJsonObject &place : this->places)
                    place.insert(active, false);
            this->places[index] = merged(this->places.at(index), body);
            return json(this->places.at(index));
        }
        return error(404, QStringLiteral("Unknown storage place"));
    }

    // Goes on until somebody changes its state.
    Answer storageMove(const QString &method, const QJsonObject &body)
    {
        if (method == QStringLiteral("POST"))
            this->move = {{QStringLiteral("state"), QStringLiteral("running")},
                          {QStringLiteral("stage"), QStringLiteral("copying")},
                          {QStringLiteral("to"), body.value(QStringLiteral("to"))},
                          {QStringLiteral("storm"), QStringLiteral("Summer storm")},
                          {QStringLiteral("error"), QString()},
                          {QStringLiteral("storms_total"), 2}, {QStringLiteral("storms_moved"), 1},
                          {QStringLiteral("progress"), 0.25}, {QStringLiteral("remaining_seconds"), 120.0}};
        else if (method == QStringLiteral("DELETE"))
            this->move.insert(QStringLiteral("state"), QStringLiteral("canceled"));
        return json(this->move, method == QStringLiteral("POST") ? 202 : 200);
    }

public:
    static QJsonObject merged(QJsonObject object, const QJsonObject &changes)
    {
        for (QJsonObject::const_iterator field = changes.begin(); field != changes.end(); ++field)
            object.insert(field.key(), field.value());
        return object;
    }

    static QJsonObject feasibleEstimate()
    {
        return {{QStringLiteral("cells"), 168000482.0}, {QStringLiteral("cell_size_m"), 30.9},
                {QStringLiteral("seconds"), 154.0}, {QStringLiteral("measured"), true},
                {QStringLiteral("memory_bytes"), 4.4e9}, {QStringLiteral("memory_available_bytes"), 16.4e9},
                {QStringLiteral("disk_bytes"), 9.4e9}, {QStringLiteral("disk_available_bytes"), 61.0e9},
                {QStringLiteral("maximum_cells"), 6.0e8}, {QStringLiteral("feasible"), true},
                {QStringLiteral("obstacle"), QString()},
                {QStringLiteral("suggested_grid_coarsening"), QJsonValue::Null}};
    }

    // Too large for the memory, but not in chunks.
    static QJsonObject chunksEstimate()
    {
        return {{QStringLiteral("feasible"), false}, {QStringLiteral("obstacle"), QStringLiteral("memory")},
                {QStringLiteral("memory_bytes"), 40.0e9},
                {QStringLiteral("suggested_grid_coarsening"), 3},
                {QStringLiteral("chunks"), QJsonObject{
                    {QStringLiteral("seconds"), 7200.0}, {QStringLiteral("terrain_seconds"), 6000.0},
                    {QStringLiteral("measured"), false}, {QStringLiteral("disk_bytes"), 50.0e9},
                    {QStringLiteral("feasible"), true}}}};
    }

private:
    // The settings that decide whether a result is outdated.
    static QJsonObject settings(const QJsonObject &storm)
    {
        QJsonObject settings;
        for (const char *field : {"geometry", "depth_mm", "duration_seconds", "effective_runoff_fraction", "grid_coarsening"})
            settings.insert(QLatin1String(field), storm.value(QLatin1String(field)));
        return settings;
    }

    QJsonObject finished(QJsonObject storm)
    {
        if (storm.value(QStringLiteral("state")) != QStringLiteral("calculating") || !this->finish_calculations)
            return storm;
        storm.insert(QStringLiteral("calculation"), QJsonValue::Null);
        if (!this->calculation_error.isEmpty())
        {
            storm.insert(QStringLiteral("state"), QStringLiteral("failed"));
            storm.insert(QStringLiteral("error"), this->calculation_error);
            return storm;
        }
        storm.insert(QStringLiteral("result"), QJsonObject{
            {QStringLiteral("job_id"), newId()}, {QStringLiteral("scenario_id"), newId()},
            {QStringLiteral("calculated_at"), QStringLiteral("2026-12-28T00:30:40.000Z")},
            {QStringLiteral("artifact_verification"), QStringLiteral("verified")},
            {QStringLiteral("depth_available"), this->depth_available},
            {QStringLiteral("allocation_assumed"), false},
            {QStringLiteral("settings"), storm.value(QStringLiteral("running")).toObject()}});
        return judged(storm);
    }

    // Sets the state that follows from settings and result.
    static QJsonObject judged(QJsonObject storm)
    {
        const QJsonObject result = storm.value(QStringLiteral("result")).toObject();
        storm.insert(QStringLiteral("state"), result.isEmpty() ? QStringLiteral("not_calculated")
            : result.value(QStringLiteral("settings")).toObject() == settings(storm)
                ? QStringLiteral("ready") : QStringLiteral("outdated"));
        storm.insert(QStringLiteral("error"), QString());
        storm.insert(QStringLiteral("calculation"), QJsonValue::Null);
        return storm;
    }

    static QJsonObject shown(QJsonObject storm, bool summary)
    {
        storm.remove(QStringLiteral("running"));
        const QJsonArray ring = storm.value(QStringLiteral("geometry")).toObject()
            .value(QStringLiteral("coordinates")).toArray().at(0).toArray();
        QJsonValue bounds = QJsonValue::Null;
        if (!ring.isEmpty())
        {
            // Good enough for rectangles.
            const QJsonArray a = ring.at(0).toArray(), b = ring.at(2).toArray();
            bounds = QJsonObject{{QStringLiteral("west"), a.at(0)}, {QStringLiteral("south"), a.at(1)},
                                 {QStringLiteral("east"), b.at(0)}, {QStringLiteral("north"), b.at(1)}};
        }
        storm.insert(QStringLiteral("bounds"), bounds);
        if (!summary)
            return storm;
        storm.remove(QStringLiteral("geometry"));
        if (storm.value(QStringLiteral("result")).isObject())
        {
            QJsonObject result = storm.value(QStringLiteral("result")).toObject();
            result.remove(QStringLiteral("settings"));
            storm.insert(QStringLiteral("result"), result);
        }
        return storm;
    }

    Answer storm(const QString &method, const QStringList &path, const QJsonObject &body)
    {
        for (QJsonObject &storm : this->storms)
            storm = finished(storm);
        if (path.isEmpty() && method == QStringLiteral("GET"))
        {
            QJsonArray list;
            for (const QJsonObject &storm : std::as_const(this->storms))
                list.append(shown(storm, true));
            return json({{QStringLiteral("storms"), list}});
        }
        const bool create = path.isEmpty() || path.value(1) == QStringLiteral("duplicate");
        if (!path.isEmpty() && !this->storms.contains(path.first()))
            return error(404, QStringLiteral("Unknown storm"));
        QJsonObject storm = path.isEmpty()
            ? QJsonObject{{QStringLiteral("geometry"), QJsonValue::Null},
                          {QStringLiteral("result"), QJsonValue::Null}}
            : this->storms.value(path.first());
        const QString id = create ? newId() : path.first();
        if (path.size() == 1 && method == QStringLiteral("DELETE"))
        {
            this->storms.remove(id);
            return json({{QStringLiteral("id"), id}, {QStringLiteral("deleted"), true}});
        }
        if (path.value(1) == QStringLiteral("estimate"))
            return this->estimate ? json(merged(feasibleEstimate(), *this->estimate))
                                  : error(404, QStringLiteral("Unknown route"));
        if (path.value(1) == QStringLiteral("calculation"))
        {
            if (method == QStringLiteral("DELETE"))
            {
                if (storm.value(QStringLiteral("state")) != QStringLiteral("calculating"))
                    return error(409, QStringLiteral("No active storm calculation"));
                storm = judged(storm);
            }
            else if (this->needs_chunks && !body.value(QStringLiteral("allow_chunks")).toBool())
                return error(409, QStringLiteral("Storm needs chunks: 40 GB of memory"));
            else if (storm.value(QStringLiteral("state")) != QStringLiteral("ready"))
            {
                storm.insert(QStringLiteral("state"), QStringLiteral("calculating"));
                storm.insert(QStringLiteral("running"), settings(storm));
                storm.insert(QStringLiteral("calculation"), merged({
                    {QStringLiteral("stage"), QStringLiteral("terrain")},
                    {QStringLiteral("detail"), QStringLiteral("analyzing")}}, this->progress));
            }
        }
        else if (method != QStringLiteral("GET"))
        {
            for (QJsonObject::const_iterator field = body.begin(); field != body.end(); ++field)
                storm.insert(field.key(), field.value());
            storm.insert(QStringLiteral("id"), id);
            if (create || storm.value(QStringLiteral("state")) != QStringLiteral("calculating"))
                storm = judged(storm);
        }
        this->storms.insert(id, storm);
        return json(shown(storm, false), create ? 201 : 200);
    }

    // A river from west to east through the middle of the terrain, and a brook
    // from the north that ends in it.
    Answer streams(const QString &path) const
    {
        const QUrlQuery query(path.section(QLatin1Char('?'), 1));
        const double minimum = query.queryItemValue(QStringLiteral("min_upstream_area_km2")).toDouble();
        const auto line = [](const std::vector<QJsonArray> &points)
        {
            QJsonArray line;
            for (const QJsonArray &point : points)
                line.append(point);
            return line;
        };
        QJsonArray lines{
            line({{8.0, 50.6, minimum * 100.0}, {8.4, 50.6, minimum * 110.0}, {8.8, 50.6, minimum * 120.0}}),
            line({{8.4, 51.0, minimum}, {8.4, 50.6, minimum * 2.0}})};
        for (double area = 32.0 * minimum; this->brook_points > 0 && area >= minimum; area /= 2.0)
        {
            std::vector<QJsonArray> points;
            for (int i = 0; i < this->brook_points; ++i)
                points.push_back({8.2 + 0.2 * i / this->brook_points, 50.7, area});
            lines.append(line(points));
        }
        Answer answer = json({{QStringLiteral("min_upstream_area_km2"), minimum}, {QStringLiteral("lines"), lines}});
        answer.delay_ms = this->waterways_delay_ms;
        answer.pause_ms = this->waterways_pause_ms;
        return answer;
    }

    // A square of 4 x 4 cells around the middle of the terrain.
    Answer basin(const QString &method, const QString &path) const
    {
        if (path.endsWith(QStringLiteral("/outline")))
        {
            const auto corner = [](double x, double y) { return QJsonArray{7.9 + x, 51.1 - y}; };
            return json({{QStringLiteral("type"), QStringLiteral("Feature")},
                {QStringLiteral("geometry"), QJsonObject{
                    {QStringLiteral("type"), QStringLiteral("Polygon")},
                    {QStringLiteral("coordinates"), QJsonArray{QJsonArray{
                        corner(0.3, 0.3), corner(0.7, 0.3), corner(0.7, 0.7), corner(0.3, 0.7), corner(0.3, 0.3)}}}}},
                {QStringLiteral("properties"), QJsonObject{
                    {QStringLiteral("contributing_cells"), 16},
                    {QStringLiteral("contributing_area_m2"), 1234567890.0},
                    {QStringLiteral("touches_domain_boundary"), this->basin_cut_off},
                    {QStringLiteral("tolerance_cells"), 0}}}});
        }
        const bool finished = method == QStringLiteral("GET") && this->finish_outlines;
        return json({{QStringLiteral("task_id"), QStringLiteral("20000000-0000-4000-8000-000000000001")},
                     {QStringLiteral("state"), finished ? QStringLiteral("completed") : QStringLiteral("running")},
                     {QStringLiteral("error"), QString()}}, method == QStringLiteral("GET") ? 200 : 202);
    }

    QJsonObject terrain(const QString &id) const
    {
        return {{QStringLiteral("id"), id}, {QStringLiteral("state"), QStringLiteral("completed")},
                {QStringLiteral("grid_mode"), QStringLiteral("native")},
                {QStringLiteral("grid_topology"), QStringLiteral("dem-sample-centres")},
                {QStringLiteral("grid_ready"), true},
                {QStringLiteral("columns"), this->grid_side}, {QStringLiteral("rows"), this->grid_side},
                {QStringLiteral("west"), 7.9}, {QStringLiteral("north"), 51.1},
                {QStringLiteral("step_lon_deg"), 1.0 / this->grid_side},
                {QStringLiteral("step_lat_deg"), 1.0 / this->grid_side},
                {QStringLiteral("vertical_datum"), QStringLiteral("egm2008")},
                {QStringLiteral("horizontal_crs"), QStringLiteral("EPSG:4326")}};
    }

    Answer raster(const QString &path) const
    {
        const QUrlQuery query(path.section(QLatin1Char('?'), 1));
        const auto number = [&query](const char *name) { return query.queryItemValue(QLatin1String(name)).toInt(); };
        const int stride = std::max(1, number("stride"));
        const int samples = ((number("width") + stride - 1) / stride) * ((number("height") + stride - 1) / stride);
        const int first = (number("y") + stride / 2) * this->grid_side + number("x") + stride / 2;
        const bool downstream = path.contains(QStringLiteral("/raster/downstream"));
        const bool depth = path.contains(QStringLiteral("/inundation/depth"));
        const bool area = path.contains(QStringLiteral("upstream-area"));
        const bool original = path.contains(QStringLiteral("/raster/elevation"));
        const bool conditioned = path.contains(QStringLiteral("/raster/conditioned"));
        const bool volume = path.contains(QStringLiteral("/flow/volume"));
        const bool speed = path.contains(QStringLiteral("/flow/speed"));
        const bool narrow = depth || original || conditioned || volume || speed;
        const int sample_bytes = narrow ? 4 : 8;
        // The first node of every window drains east, the others nowhere (-1).
        const std::uint64_t bits = downstream ? std::uint64_t(first + 1)
            : narrow ? std::bit_cast<std::uint32_t>(depth ? 2.5f : original ? -12.5f
                : conditioned ? -10.0f : volume ? 4321.0f : 1.23f)
                     : std::bit_cast<std::uint64_t>(area ? 9000000.0 : 125.25);
        QByteArray bytes(samples * sample_bytes, char(downstream ? 255 : 0));
        for (int index = 0; index < sample_bytes; ++index)
            bytes[index] = char((bits >> (8 * index)) & 255);
        if (area && this->stream_column >= 0)
            for (int sample = 0; sample < samples; ++sample)
            {
                const bool stream = number("x") + sample % number("width") == this->stream_column;
                const std::uint64_t value = std::bit_cast<std::uint64_t>(stream ? 5.0e6 : 1000.0);
                for (int index = 0; index < 8; ++index)
                    bytes[sample * 8 + index] = char((value >> (8 * index)) & 255);
            }
        if (area && this->numbered_nodes)
        {
            const int columns = (number("width") + stride - 1) / stride;
            for (int sample = 0; sample < samples; ++sample)
            {
                // The largest of a block is in its last corner.
                const int column = number("x") + std::min(number("width"), (sample % columns + 1) * stride) - 1;
                const int row = number("y") + std::min(number("height"), (sample / columns + 1) * stride) - 1;
                const std::uint64_t value = std::bit_cast<std::uint64_t>(double(row) * this->grid_side + column + 1.0);
                for (int index = 0; index < 8; ++index)
                    bytes[sample * 8 + index] = char((value >> (8 * index)) & 255);
            }
        }
        if (this->truncate_rasters)
            bytes.chop(1);
        const bool wide_type = narrow == this->wrong_raster_type;
        return {200, bytes, downstream ? "application/vnd.aowis.raster-i64le"
            : wide_type ? "application/vnd.aowis.raster-f64le" : "application/vnd.aowis.raster-f32le",
            this->raster_delay_ms};
    }
};
}
