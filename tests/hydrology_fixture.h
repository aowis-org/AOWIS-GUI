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

#include <bit>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <utility>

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
    // Of results calculated from now on.
    bool depth_available = true;
    bool truncate_rasters = false;
    bool wrong_raster_type = false;
    int raster_delay_ms = 0;
    // A calculation ends when it is asked for again; otherwise it goes on.
    bool finish_calculations = true;
    // Not empty: calculations fail with this.
    QString calculation_error;
    // Answers the next request of this method with this status instead.
    QString refuse_method;
    int refuse_status = 0;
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
        QTimer::singleShot(answer.delay_ms, socket, [socket, response]
        {
            socket->write(response);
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
            return json(status);
        }
        this->calls.append(call);
        if (call.method == this->refuse_method)
        {
            this->refuse_method.clear();
            return error(this->refuse_status, QStringLiteral("refused by the fixture"));
        }
        if (path.contains(QStringLiteral("?x=")))
            return raster(path);
        if (path.startsWith(QStringLiteral("/v1/jobs/")))
            return json(terrain(path.mid(9)));
        return storm(call.method, path.split(QLatin1Char('/')).mid(3), call.body);
    }

    // The settings that decide whether a result is outdated.
    static QJsonObject settings(const QJsonObject &storm)
    {
        QJsonObject settings;
        for (const char *field : {"geometry", "depth_mm", "duration_seconds", "effective_runoff_fraction"})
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
        if (path.value(1) == QStringLiteral("calculation"))
        {
            if (method == QStringLiteral("DELETE"))
            {
                if (storm.value(QStringLiteral("state")) != QStringLiteral("calculating"))
                    return error(409, QStringLiteral("No active storm calculation"));
                storm = judged(storm);
            }
            else if (storm.value(QStringLiteral("state")) != QStringLiteral("ready"))
            {
                storm.insert(QStringLiteral("state"), QStringLiteral("calculating"));
                storm.insert(QStringLiteral("running"), settings(storm));
                storm.insert(QStringLiteral("calculation"), QJsonObject{
                    {QStringLiteral("stage"), QStringLiteral("terrain")},
                    {QStringLiteral("detail"), QStringLiteral("analyzing")}});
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

    static QJsonObject terrain(const QString &id)
    {
        return {{QStringLiteral("id"), id}, {QStringLiteral("state"), QStringLiteral("completed")},
                {QStringLiteral("grid_mode"), QStringLiteral("native")},
                {QStringLiteral("grid_topology"), QStringLiteral("dem-sample-centres")},
                {QStringLiteral("grid_ready"), true},
                {QStringLiteral("columns"), 10}, {QStringLiteral("rows"), 10},
                {QStringLiteral("west"), 7.9}, {QStringLiteral("north"), 51.1},
                {QStringLiteral("step_lon_deg"), 0.1}, {QStringLiteral("step_lat_deg"), 0.1},
                {QStringLiteral("vertical_datum"), QStringLiteral("egm2008")},
                {QStringLiteral("horizontal_crs"), QStringLiteral("EPSG:4326")}};
    }

    Answer raster(const QString &path) const
    {
        const bool single = path.contains(QStringLiteral("width=1&"));
        const bool downstream = path.contains(QStringLiteral("/raster/downstream"));
        const bool depth = path.contains(QStringLiteral("/inundation/depth"));
        const bool area = path.contains(QStringLiteral("upstream-area"));
        const bool original = path.contains(QStringLiteral("/raster/elevation"));
        const bool conditioned = path.contains(QStringLiteral("/raster/conditioned"));
        const bool narrow = depth || original || conditioned;
        const int sample_bytes = narrow ? 4 : 8;
        // The first node drains east, the others nowhere (-1).
        const std::uint64_t bits = downstream ? 1
            : narrow ? std::bit_cast<std::uint32_t>(depth ? 2.5f : original ? -12.5f : -10.0f)
                     : std::bit_cast<std::uint64_t>(area ? 9000000.0 : 125.25);
        QByteArray bytes((single ? 1 : 100) * sample_bytes, char(downstream ? 255 : 0));
        for (int index = 0; index < sample_bytes; ++index)
            bytes[index] = char((bits >> (8 * index)) & 255);
        if (this->truncate_rasters)
            bytes.chop(1);
        const bool wide_type = narrow == this->wrong_raster_type;
        return {200, bytes, downstream ? "application/vnd.aowis.raster-i64le"
            : wide_type ? "application/vnd.aowis.raster-f64le" : "application/vnd.aowis.raster-f32le",
            this->raster_delay_ms};
    }
};
}
