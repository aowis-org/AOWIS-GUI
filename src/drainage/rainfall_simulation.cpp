#include "drainage/rainfall_simulation.h"
#include "drainage/rainfall_result_geometry.h"
#include <QJsonArray>
#include <QUuid>

namespace
{
QJsonObject terrainRequest(const RainfallArea::Ring &ring)
{
    const auto b = Rainfall::terrainBounds(ring);
    // The server selects its configured DEM dataset. Map rendering tiles are
    // deliberately not used for hydrology.
    return {{QStringLiteral("west"), b.west}, {QStringLiteral("south"), b.south},
            {QStringLiteral("east"), b.east}, {QStringLiteral("north"), b.north},
            {QStringLiteral("grid_mode"), QStringLiteral("native")},
            {QStringLiteral("fill_depressions"), true}};
}

QJsonObject scenarioRequest(const RainfallArea::Ring &ring, const Rainfall::Parameters &p)
{
    QJsonArray vertices;
    for (auto point : ring) vertices.append(QJsonArray{point.longitude, point.latitude});
    vertices.append(vertices.first());
    return {{QStringLiteral("geometry"), QJsonObject{
                {QStringLiteral("type"), QStringLiteral("Polygon")},
                {QStringLiteral("coordinates"), QJsonArray{QJsonValue(vertices)}}}},
            {QStringLiteral("depth_mm"), p.depthMm()},
            {QStringLiteral("duration_seconds"), p.rainfall_duration_seconds},
            {QStringLiteral("effective_runoff_fraction"), p.effective_runoff_fraction}};
}
}

RainfallSimulation::RainfallSimulation(HydrologyServerClient *client, QObject *parent)
    : QObject(parent), client(client), timer(this)
{
    timer.setSingleShot(true);
    timer.setInterval(1000);
    connect(&timer, &QTimer::timeout, this, &RainfallSimulation::poll);
    connect(client, &HydrologyServerClient::connectionReset, this, [this] {
        if (running()) fail(tr("Hydrology connection changed. Server work may still be running."));
    });
}

bool RainfallSimulation::running() const
{
    return current_phase == Phase::Terrain || current_phase == Phase::Rainfall ||
           current_phase == Phase::Redistribution || current_phase == Phase::Inundation;
}

bool RainfallSimulation::start(const RainfallArea::Ring &ring, const Rainfall::Parameters &p)
{
    if (running() || client->state() != HydrologyServerClient::State::Healthy ||
        client->endpoint().isEmpty() ||
        client->capabilities().value(QStringLiteral("authentication_required")).toBool() ||
        RainfallArea::validate(ring) != RainfallArea::Error::None ||
        Rainfall::validate(p) != Rainfall::ParameterError::None)
        return false;
    run = {};
    run.endpoint = client->endpoint();
    run.ring = ring;
    run.parameters = p;
    failure.clear();
    cancel_requested = false;
    cancel_sent = false;
    poll_failures = 0;
    submit(Phase::Terrain, terrainRequest(ring));
    return true;
}

QString RainfallSimulation::uuid(const QJsonValue &value)
{
    const QUuid id(value.toString());
    return id.isNull() ? QString() : id.toString(QUuid::WithoutBraces);
}

QString RainfallSimulation::basePath() const
{
    const QString job = QStringLiteral("/v1/jobs/") + run.job_id;
    switch (current_phase) {
    case Phase::Terrain: return QStringLiteral("/v1/jobs");
    case Phase::Rainfall: return job + QStringLiteral("/rainfall-scenario-tasks");
    case Phase::Redistribution: return job + QStringLiteral("/rainfall-scenarios/") +
        run.scenario_id + QStringLiteral("/redistribution");
    case Phase::Inundation: return job + QStringLiteral("/rainfall-scenarios/") +
        run.scenario_id + QStringLiteral("/inundation");
    default: return {};
    }
}

QString RainfallSimulation::cancelPath() const
{
    if (current_phase == Phase::Terrain) return basePath() + QLatin1Char('/') + run.job_id;
    if (current_phase == Phase::Rainfall) return basePath() + QLatin1Char('/') + run.rainfall_task_id;
    return basePath();
}

QString RainfallSimulation::statusPath() const
{
    const QString path = cancelPath();
    if (current_phase == Phase::Redistribution || current_phase == Phase::Inundation)
        return path + QStringLiteral("/status");
    return path;
}

void RainfallSimulation::submit(Phase next, const QJsonObject &body)
{
    current_phase = next;
    server_state = QStringLiteral("submitting");
    poll_failures = 0;
    send(Operation::Submit, basePath(), body);
    emit changed();
}

void RainfallSimulation::send(Operation operation, const QString &path, const QJsonObject &body)
{
    if (!running() || in_flight) return;
    if (client->endpoint() != run.endpoint) {
        fail(tr("Hydrology connection changed. Server work may still be running."));
        return;
    }
    using Method = HydrologyServerClient::Method;
    const auto method = operation == Operation::Submit ? Method::Post
        : operation == Operation::Cancel ? Method::Delete : Method::Get;
    in_flight = true;
    const QPointer<RainfallSimulation> self(this);
    if (!client->requestJson(method, path, body, [self, operation](auto response) {
            if (self) self->received(operation, response);
        })) {
        in_flight = false;
        fail(tr("Could not send Hydrology request. Server work may still be running."));
    }
}

void RainfallSimulation::poll()
{
    if (!running() || in_flight) return;
    if (cancel_requested && !cancel_sent) {
        sendCancel();
        return;
    }
    send(Operation::Poll, statusPath());
}

void RainfallSimulation::cancel()
{
    if (!running() || cancel_requested) return;
    cancel_requested = true;
    emit changed();
    // In-flight POST must return its ID first; never abandon it and then
    // accidentally cancel a previous job.
    if (!in_flight) {
        timer.stop();
        sendCancel();
    }
}

void RainfallSimulation::sendCancel()
{
    if (!running() || in_flight || cancel_sent) return;
    cancel_sent = true;
    send(Operation::Cancel, cancelPath());
}

void RainfallSimulation::received(Operation operation, const HydrologyServerClient::JsonReply &response)
{
    if (!running()) return;
    in_flight = false;
    if (operation == Operation::Cancel && (response.ok() || response.status == 409)) {
        // Derived cancellation can race successful completion. Only status
        // polling establishes the terminal result, even after HTTP 202.
        timer.start();
        return;
    }
    if (!response.ok()) {
        // GET is safe to retry after temporary failures. Never retry a POST
        // (its response may have been lost after the server accepted the job).
        const bool transient = response.status == 0 || response.status == 502 ||
                               response.status == 503 || response.status == 504;
        if (operation == Operation::Poll && transient && ++poll_failures <= 3) {
            server_state = QStringLiteral("reconnecting");
            emit changed();
            timer.start();
            return;
        }
        const QString message = response.error;
        fail(operation == Operation::Submit && (response.status == 0 || response.status >= 500 ||
                (response.status >= 200 && response.status < 300))
            ? tr("%1. Submission outcome is unknown; server work may still be running.").arg(message)
            : operation != Operation::Submit
                ? tr("%1. Server work may still be running.").arg(message)
                : message);
        return;
    }
    poll_failures = 0;
    handleStatus(response.object);
}

void RainfallSimulation::handleStatus(const QJsonObject &object)
{
    if (current_phase == Phase::Terrain) {
        const QString id = uuid(object.value(QStringLiteral("id")));
        if (id.isEmpty() || (!run.job_id.isEmpty() && id != run.job_id)) {
            fail(tr("Invalid terrain job response; server work may still be running."));
            return;
        }
        run.job_id = id;
        run.terrain = object;
    } else {
        if (uuid(object.value(QStringLiteral("job_id"))) != run.job_id) {
            fail(tr("Hydrology response refers to a different job."));
            return;
        }
        if (current_phase == Phase::Rainfall) {
            const QString id = uuid(object.value(QStringLiteral("task_id")));
            if (id.isEmpty() || (!run.rainfall_task_id.isEmpty() && id != run.rainfall_task_id)) {
                fail(tr("Invalid rainfall task response; server work may still be running."));
                return;
            }
            run.rainfall_task_id = id;
        } else if (uuid(object.value(QStringLiteral("scenario_id"))) != run.scenario_id) {
            fail(tr("Hydrology response refers to a different rainfall scenario."));
            return;
        }
    }

    server_state = object.value(QStringLiteral("state")).toString();
    if (server_state == QStringLiteral("failed") || server_state == QStringLiteral("interrupted")) {
        const QString message = object.value(QStringLiteral("error")).toString();
        fail(message.isEmpty() ? tr("Hydrology computation failed.") : message);
        return;
    }
    if (server_state == QStringLiteral("canceled")) {
        finish(Phase::Canceled);
        return;
    }
    if (server_state == QStringLiteral("completed")) {
        if (current_phase == Phase::Terrain &&
            object.value(QStringLiteral("artifact_verification")).toString() == QStringLiteral("pending")) {
            timer.start();
            emit changed();
            return;
        }
        if (current_phase == Phase::Terrain && !cancel_requested &&
            !Rainfall::nativeResultGeometry(object)) {
            fail(tr("Hydrology did not return a ready native DEM grid. Update the Hydrology server."));
            return;
        }
        if (current_phase == Phase::Rainfall) {
            run.scenario = object.value(QStringLiteral("scenario")).toObject();
            run.scenario_id = uuid(run.scenario.value(QStringLiteral("id")));
            if (run.scenario_id.isEmpty() ||
                uuid(run.scenario.value(QStringLiteral("job_id"))) != run.job_id) {
                fail(tr("Completed rainfall task has no valid scenario."));
                return;
            }
        }
        if ((current_phase == Phase::Redistribution || current_phase == Phase::Inundation) &&
            !object.value(QStringLiteral("cache_ready")).toBool()) {
            fail(tr("Hydrology completed without a ready result cache."));
            return;
        }
        if (current_phase == Phase::Inundation) {
            run.inundation = object;
            // Completion without a depth raster is a legitimate model outcome.
            finish(Phase::Completed);
        } else if (cancel_requested) {
            // Previous phase completed before cancellation; no new phase is started.
            finish(Phase::Canceled);
        } else {
            advance();
        }
        return;
    }
    const bool active = server_state == QStringLiteral("queued") ||
        server_state == QStringLiteral("running") || server_state == QStringLiteral("cancel_requested") ||
        (current_phase == Phase::Terrain && (server_state == QStringLiteral("fetching-terrain") ||
            server_state == QStringLiteral("analyzing") || server_state == QStringLiteral("analyzing-basins") ||
            server_state == QStringLiteral("saving")));
    if (!active) {
        fail(tr("Unexpected Hydrology task state: %1. Server work may still be running.").arg(server_state));
        return;
    }
    emit changed();
    if (cancel_requested && !cancel_sent) sendCancel();
    else timer.start();
}

void RainfallSimulation::advance()
{
    switch (current_phase) {
    case Phase::Terrain: submit(Phase::Rainfall, scenarioRequest(run.ring, run.parameters)); break;
    case Phase::Rainfall: submit(Phase::Redistribution); break;
    case Phase::Redistribution: submit(Phase::Inundation); break;
    default: break;
    }
}

void RainfallSimulation::fail(const QString &message)
{
    failure = message;
    finish(Phase::Failed);
}

void RainfallSimulation::finish(Phase phase)
{
    timer.stop();
    in_flight = false;
    cancel_requested = false;
    cancel_sent = false;
    current_phase = phase;
    emit changed();
}
