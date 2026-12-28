#include "drainage/storm_flow_preparation.h"

#include "drainage/storm_store.h"
#include "services/hydrology_server_client.h"

#include <QPointer>

#include <algorithm>

namespace
{
constexpr int FirstPollMilliseconds = 150;
constexpr int SlowestPollMilliseconds = 2000;
}

StormFlowPreparation::StormFlowPreparation(HydrologyServerClient *client, StormStore *storms, QObject *parent)
    : QObject(parent), client(client), storms(storms)
{
    this->poll_timer.setSingleShot(true);
    connect(&this->poll_timer, &QTimer::timeout, this, [this] { request(false); });
}

bool StormFlowPreparation::supported() const
{
    return this->client->capabilities().value(QStringLiteral("storm_flow")).toBool();
}

void StormFlowPreparation::clear()
{
    if (this->current == State::None)
        return;
    ++this->generation;
    this->poll_timer.stop();
    this->current = State::None;
    this->failure.clear();
    emit changed();
}

void StormFlowPreparation::prepare(const QString &job_id, const QString &scenario_id)
{
    if (this->current != State::None || !supported())
        return;
    this->current = State::Running;
    this->path = QStringLiteral("/v1/jobs/%1/rainfall-scenarios/%2/flow").arg(job_id, scenario_id);
    this->poll_timer.setInterval(FirstPollMilliseconds);
    request(true);
    emit changed();
}

void StormFlowPreparation::request(bool start)
{
    const QPointer<StormFlowPreparation> self(this);
    this->storms->send(start ? StormStore::Method::Post : StormStore::Method::Get, this->path, {},
        [self, asked = this->generation](const StormStore::Reply &reply)
        {
            if (!self || self->generation != asked)
                return;
            if (reply.ok())
                self->follow(reply.object);
            else
                self->fail(reply.error);
        });
}

void StormFlowPreparation::follow(const QJsonObject &answer)
{
    const QString state = answer.value(QStringLiteral("state")).toString();
    if (state == QStringLiteral("completed"))
    {
        this->current = State::Ready;
        emit changed();
    }
    else if (state == QStringLiteral("queued") || state == QStringLiteral("running"))
    {
        this->poll_timer.start();
        this->poll_timer.setInterval(std::min(this->poll_timer.interval() * 2, SlowestPollMilliseconds));
    }
    else
    {
        const QString reason = answer.value(QStringLiteral("error")).toString();
        fail(reason.isEmpty() ? tr("The server stopped the calculation.") : reason);
    }
}

void StormFlowPreparation::fail(const QString &message)
{
    this->poll_timer.stop();
    this->failure = message;
    this->current = State::Failed;
    emit changed();
}
