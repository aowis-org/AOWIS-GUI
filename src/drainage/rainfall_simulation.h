#pragma once

#include "drainage/rainfall_simulation_request.h"
#include "drainage/rainfall_parameters.h"
#include "services/hydrology_server_client.h"
#include <QTimer>

// One run owns immutable inputs and its IDs/metadata. All work happens on the
// server; the GUI submits one phase at a time and polls without blocking.
class RainfallSimulation final : public QObject
{
    Q_OBJECT
public:
    enum class Phase { Idle, Terrain, Rainfall, Redistribution, Inundation, Completed, Canceled, Failed };
    struct Result {
        QUrl endpoint;
        RainfallArea::Ring ring;
        Rainfall::Parameters parameters;
        QString job_id;
        QString rainfall_task_id;
        QString scenario_id;
        QJsonObject terrain;
        QJsonObject scenario;
        QJsonObject inundation;
        bool depthAvailable() const {
            return inundation.value(QStringLiteral("depth_available")).toBool();
        }
    };
    explicit RainfallSimulation(HydrologyServerClient *client, QObject *parent = nullptr);
    bool start(const RainfallArea::Ring &ring, const Rainfall::Parameters &parameters);
    void cancel();
    bool running() const;
    bool canceling() const { return cancel_requested; }
    Phase phase() const { return current_phase; }
    QString serverState() const { return server_state; }
    QString error() const { return failure; }
    const Result &result() const { return run; }

signals:
    void changed();

private:
    enum class Operation { Submit, Poll, Cancel };
    void submit(Phase next, const QJsonObject &body = {});
    void poll();
    void sendCancel();
    void send(Operation operation, const QString &path, const QJsonObject &body = {});
    void received(Operation operation, const HydrologyServerClient::JsonReply &response);
    void handleStatus(const QJsonObject &object);
    void advance();
    void fail(const QString &message);
    void finish(Phase phase);
    QString basePath() const;
    QString statusPath() const;
    QString cancelPath() const;
    static QString uuid(const QJsonValue &value);
    HydrologyServerClient *client;
    QTimer timer;
    Phase current_phase = Phase::Idle;
    Result run;
    QString server_state;
    QString failure;
    bool in_flight = false;
    bool cancel_requested = false;
    bool cancel_sent = false;
    int poll_failures = 0;
};
