#include "drainage/drainage_basin.h"

#include "drainage/storm.h"
#include "drainage/storm_store.h"
#include "services/hydrology_server_client.h"

#include <QPointer>

#include <algorithm>
#include <utility>

namespace
{
using Method = HydrologyServerClient::Method;
using Reply = HydrologyServerClient::JsonReply;

// Most basins take well under a second, very large ones some seconds.
constexpr int FirstPollMilliseconds = 100;
constexpr int SlowestPollMilliseconds = 1000;
}

DrainageBasin::DrainageBasin(HydrologyServerClient *client, StormStore *storms, QObject *parent)
    : QObject(parent), client(client), storms(storms)
{
    this->poll_timer.setSingleShot(true);
    connect(&this->poll_timer, &QTimer::timeout, this, &DrainageBasin::poll);
    // The task belongs to the previous connection.
    connect(client, &HydrologyServerClient::connectionReset, this, [this]
    {
        reset();
        emit changed();
    });
}

bool DrainageBasin::supported() const
{
    return this->client->capabilities().value(QStringLiteral("catchment_outlines")).toBool();
}

bool DrainageBasin::isOutlet(const Rainfall::Cell &cell) const
{
    return this->cell && this->cell->x == cell.x && this->cell->y == cell.y;
}

QString DrainageBasin::tasksPath(const QString &suffix) const
{
    return QStringLiteral("/v1/jobs/") + this->job_id + QStringLiteral("/catchment-tasks") + suffix;
}

void DrainageBasin::reset()
{
    ++this->generation;
    this->poll_timer.stop();
    this->current = State::None;
    this->job_id.clear();
    this->task_id.clear();
    this->cell.reset();
    this->failure.clear();
    this->outlines.clear();
    this->area_m2 = 0.0;
    this->cut_off = false;
}

void DrainageBasin::clear()
{
    if (this->current == State::None)
        return;
    if (this->current == State::Running && !this->task_id.isEmpty())
        this->storms->send(Method::Delete, tasksPath(QLatin1Char('/') + this->task_id), {}, [](const Reply &) {});
    reset();
    emit changed();
}

void DrainageBasin::outline(const QString &job_id, const Rainfall::Cell &outlet)
{
    clear();
    this->current = State::Running;
    this->job_id = job_id;
    this->cell = outlet;
    this->poll_timer.setInterval(FirstPollMilliseconds);
    const QPointer<DrainageBasin> self(this);
    const QString path = tasksPath();
    this->storms->send(Method::Post, path,
        {{QStringLiteral("x"), outlet.x}, {QStringLiteral("y"), outlet.y}, {QStringLiteral("outline"), true}},
        [self, path, asked = this->generation](const Reply &reply)
        {
            if (!self)
                return;
            if (self->generation == asked)
            {
                if (reply.ok())
                    self->follow(reply.object);
                else
                    self->fail(reply.error);
                return;
            }
            // Given up before the server had named the task.
            const QString task = reply.object.value(QStringLiteral("task_id")).toString();
            if (reply.ok() && !task.isEmpty())
                self->storms->send(Method::Delete, path + QLatin1Char('/') + task, {}, [](const Reply &) {});
        });
    emit changed();
}

void DrainageBasin::follow(const QJsonObject &task)
{
    this->task_id = task.value(QStringLiteral("task_id")).toString();
    const QString state = task.value(QStringLiteral("state")).toString();
    if (this->task_id.isEmpty() || state == QStringLiteral("failed") || state == QStringLiteral("canceled"))
    {
        const QString reason = task.value(QStringLiteral("error")).toString();
        fail(reason.isEmpty() ? tr("The server stopped the calculation.") : reason);
    }
    else if (state == QStringLiteral("completed"))
        readOutline();
    else
    {
        this->poll_timer.start();
        this->poll_timer.setInterval(std::min(this->poll_timer.interval() * 2, SlowestPollMilliseconds));
    }
}

void DrainageBasin::poll()
{
    const QPointer<DrainageBasin> self(this);
    this->storms->send(Method::Get, tasksPath(QLatin1Char('/') + this->task_id), {},
        [self, asked = this->generation](const Reply &reply)
        {
            if (!self || self->generation != asked)
                return;
            if (reply.ok())
                self->follow(reply.object);
            else
                self->fail(reply.error);
        });
}

void DrainageBasin::readOutline()
{
    const QPointer<DrainageBasin> self(this);
    this->storms->send(Method::Get, tasksPath(QLatin1Char('/') + this->task_id + QStringLiteral("/outline")), {},
        [self, asked = this->generation](const Reply &reply)
        {
            if (!self || self->generation != asked)
                return;
            if (reply.ok())
                self->receiveOutline(reply.object);
            else
                self->fail(reply.error);
        });
}

void DrainageBasin::receiveOutline(const QJsonObject &feature)
{
    std::vector<RainfallArea::Ring> received = stormOutline(feature.value(QStringLiteral("geometry")));
    if (received.empty())
    {
        fail(tr("The server sent no outline."));
        return;
    }
    const QJsonObject properties = feature.value(QStringLiteral("properties")).toObject();
    this->outlines = std::move(received);
    this->area_m2 = properties.value(QStringLiteral("contributing_area_m2")).toDouble();
    // Better one warning too many than a missing one.
    this->cut_off = properties.value(QStringLiteral("touches_domain_boundary")).toBool(true);
    this->current = State::Shown;
    emit changed();
}

void DrainageBasin::fail(const QString &message)
{
    this->poll_timer.stop();
    this->failure = message;
    this->current = State::Failed;
    emit changed();
    // Another client may have replaced the result meanwhile.
    this->storms->refresh();
}
