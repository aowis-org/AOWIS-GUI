#include "drainage/storm_store.h"

#include "drainage/storage_places.h"

#include <QJsonArray>
#include <QPointer>
#include <QUrl>

#include <algorithm>
#include <utility>

namespace
{
constexpr int SaveDelayMs = 400;
constexpr int PollIntervalMs = 1000;
constexpr int RetryIntervalMs = 3000;
// Storage places come and go with their drives, and storms are moved in the
// settings.
constexpr int WatchIntervalMs = 5000;
// Memory and disk space on the server can become free.
constexpr int EstimateRetryIntervalMs = 5000;
constexpr int MaximumNameLength = 128;

const QString Path = QStringLiteral("/v1/storms");
const QString Id = QStringLiteral("id");
const QString Name = QStringLiteral("name");

// What the server's list has of a storm.
QJsonObject listEntry(QJsonObject storm)
{
    storm.remove(QStringLiteral("geometry"));
    if (storm.value(QStringLiteral("result")).isObject())
    {
        QJsonObject result = storm.value(QStringLiteral("result")).toObject();
        result.remove(QStringLiteral("settings"));
        storm.insert(QStringLiteral("result"), result);
    }
    return storm;
}

// Changes whenever the area may have changed.
QJsonValue areaVersion(const QJsonObject &storm)
{
    return QJsonArray{storm.value(QStringLiteral("updated_at")), storm.value(QStringLiteral("bounds"))};
}

// The server's order.
bool sortedBefore(const QJsonObject &a, const QJsonObject &b)
{
    const int order = QString::compare(a.value(Name).toString(), b.value(Name).toString(),
                                       Qt::CaseInsensitive);
    return order != 0 ? order < 0 : a.value(Id).toString() < b.value(Id).toString();
}

// The request may not have reached a working server; sending it again is safe
// for reading and for PATCH.
bool temporary(const HydrologyServerClient::JsonReply &reply)
{
    return reply.status == 0 || (reply.status >= 502 && reply.status <= 504);
}

void merge(QJsonObject *target, const QJsonObject &changes)
{
    for (QJsonObject::const_iterator change = changes.begin(); change != changes.end(); ++change)
        target->insert(change.key(), change.value());
}
}

StormStore::StormStore(HydrologyServerClient *client, QObject *parent)
    : QObject(parent), client(client)
{
    this->poll_timer.setSingleShot(true);
    this->save_timer.setSingleShot(true);
    connect(&this->poll_timer, &QTimer::timeout, this, &StormStore::refresh);
    connect(&this->save_timer, &QTimer::timeout, this, &StormStore::saveEdits);
    this->estimate_timer.setSingleShot(true);
    connect(&this->estimate_timer, &QTimer::timeout, this, [this]
    {
        this->estimate_basis = {};
        updateEstimate();
    });
    connect(client, &HydrologyServerClient::connectionReset, this, &StormStore::onConnectionReset);
    connect(client, &HydrologyServerClient::statusChanged, this, [this]
    {
        if (ready())
        {
            refresh();
            saveEdits();
        }
        emit changed();
    });
}

void StormStore::activate()
{
    if (this->started)
    {
        this->estimate_basis = {};
        updateEstimate();
        refresh();
        return;
    }
    this->started = true;
    this->client->start();
}

bool StormStore::ready() const
{
    return unavailableText().isEmpty();
}

QString StormStore::unavailableText() const
{
    using State = HydrologyServerClient::State;
    if (this->client->state() == State::Checking || !this->started)
        return tr("Checking Hydrology connection.");
    if (this->client->state() != State::Healthy || this->client->endpoint().isEmpty())
        return tr("Hydrology is unavailable: %1").arg(this->client->error());
    const QJsonObject capabilities = this->client->capabilities();
    if (capabilities.value(QStringLiteral("authentication_required")).toBool())
        return tr("The server requires authentication; this GUI does not support it yet.");
    if (!capabilities.value(QStringLiteral("saved_storms")).toBool())
        return tr("This Hydrology server is too old to save storms. Please update AOWIS-SERVER-HYDROLOGY.");
    return QString();
}

// --- Requests -------------------------------------------------------------------

void StormStore::send(Method method, const QString &path, const QJsonObject &body,
                      HydrologyServerClient::JsonCallback callback,
                      HydrologyServerClient::ProgressCallback progress)
{
    this->requests.enqueue({method, path, body, std::move(callback), std::move(progress)});
    sendNext();
}

void StormStore::sendNext()
{
    if (this->request_running || this->requests.isEmpty() || !ready())
        return;
    const Request request = this->requests.dequeue();
    this->request_running = true;
    const QPointer<StormStore> self(this);
    const bool sent = this->client->requestJson(request.method, request.path, request.body,
        [self, callback = request.callback](Reply reply)
        {
            if (!self)
                return;
            self->request_running = false;
            callback(std::move(reply));
            if (self)
                self->sendNext();
        }, request.progress);
    if (sent)
        return;
    this->request_running = false;
    Reply reply;
    reply.error = tr("Could not send the request to Hydrology.");
    request.callback(reply);
}

void StormStore::onConnectionReset()
{
    // The client drops the replies of the old connection. Edits are kept and
    // sent again: an unknown storm is refused, never mistaken for another.
    this->requests.clear();
    this->request_running = false;
    this->creating = false;
    this->list_requested = false;
    this->list_received = false;
    this->outline_requested = false;
    this->outlines.clear();
    this->poll_timer.stop();
    this->estimate_basis = {};
    this->expected.reset();
    keepUnsavedEdits();
    this->list.clear();
    rebuild();
}

void StormStore::requestTerrain(const QString &job_id, HydrologyServerClient::JsonCallback callback)
{
    send(Method::Get, QStringLiteral("/v1/jobs/") + job_id, {}, std::move(callback));
}

QString StormStore::stormPath(const QString &suffix) const
{
    return Path + QLatin1Char('/') + this->selected_id + suffix;
}

// --- The server's storms ------------------------------------------------------------

void StormStore::refresh()
{
    if (!ready() || this->list_requested)
        return;
    this->list_requested = true;
    send(Method::Get, Path, {}, [this](const Reply &reply)
    {
        this->list_requested = false;
        receiveList(reply);
    });
}

void StormStore::receiveList(const Reply &reply)
{
    if (!reply.ok())
    {
        readFailed(reply);
        return;
    }
    this->read_failure.clear();
    this->list.clear();
    bool selected_listed = false;
    for (const QJsonValue &value : reply.object.value(QStringLiteral("storms")).toArray())
    {
        this->list.append(value.toObject());
        if (this->list.last().value(Id).toString() != this->selected_id)
            continue;
        selected_listed = true;
        if (this->loaded.isEmpty() || listEntry(this->loaded) != this->list.last())
            readSelected();
    }
    this->list_received = true;
    // Deleted by another client.
    if (!selected_listed && !this->selected_id.isEmpty())
        pick(QString());
    rebuild();
}

void StormStore::readSelected()
{
    send(Method::Get, stormPath(), {}, [this, id = this->selected_id](const Reply &reply)
    {
        if (id != this->selected_id)
            return;
        if (reply.ok())
        {
            adopt(reply.object);
        }
        else if (reply.status == 404)
        {
            forget(id);
        }
        else
        {
            readFailed(reply);
        }
    });
}

void StormStore::readFailed(const Reply &reply)
{
    // An unreachable server is reported by the connection check.
    if (!temporary(reply))
        this->read_failure = reply.error;
    this->poll_timer.start(RetryIntervalMs);
    emit changed();
}

void StormStore::adopt(const QJsonObject &json)
{
    const QString id = json.value(Id).toString();
    this->list.removeIf([&id](const QJsonObject &entry) { return entry.value(Id).toString() == id; });
    this->list.append(listEntry(json));
    std::sort(this->list.begin(), this->list.end(), sortedBefore);
    if (id == this->selected_id)
        this->loaded = json;
    keepOutline(json);
    rebuild();
}

void StormStore::adoptOrFail(const Reply &reply)
{
    this->failure = reply.ok() ? QString() : storageProblemText(reply.error);
    if (reply.ok())
    {
        adopt(reply.object);
        return;
    }
    refresh();
    emit changed();
}

void StormStore::rebuild()
{
    this->entries.clear();
    for (const QJsonObject &entry : std::as_const(this->list))
        this->entries.append(Storm::fromJson(entry));
    this->current.reset();
    if (!this->loaded.isEmpty())
    {
        QJsonObject edited = this->loaded;
        for (const QJsonObject &changes : std::as_const(this->saving_changes))
            merge(&edited, changes);
        merge(&edited, this->pending_changes);
        this->current = Storm::fromJson(edited);
        // The server says so once it has the edit; Calculate need not wait.
        edited.insert(Name, this->loaded.value(Name));
        if (edited != this->loaded && this->current->state == Storm::State::Ready)
            this->current->state = Storm::State::Outdated;
    }
    schedulePoll();
    updateEstimate();
    readNextOutline();
    emit changed();
}

// --- Outlines ---------------------------------------------------------------------------

void StormStore::setOutlinesWanted(bool wanted)
{
    this->outlines_wanted = wanted;
    readNextOutline();
}

const std::vector<RainfallArea::Ring> *StormStore::outline(const QString &id) const
{
    const QHash<QString, Outline>::const_iterator found = this->outlines.constFind(id);
    return found != this->outlines.cend() ? &found->rings : nullptr;
}

void StormStore::keepOutline(const QJsonObject &json)
{
    this->outlines.insert(json.value(Id).toString(),
                          {areaVersion(json), stormOutline(json.value(QStringLiteral("geometry")))});
    emit outlinesChanged();
}

void StormStore::readNextOutline()
{
    if (!this->outlines_wanted || this->outline_requested || !ready())
        return;
    const auto missing = std::find_if(this->list.cbegin(), this->list.cend(), [this](const QJsonObject &entry)
    {
        const QString id = entry.value(Id).toString();
        // The picked storm is read anyway.
        return id != this->selected_id && entry.value(QStringLiteral("bounds")).isObject()
            && this->outlines.value(id).version != areaVersion(entry);
    });
    if (missing == this->list.cend())
        return;
    this->outline_requested = true;
    const QString id = missing->value(Id).toString();
    send(Method::Get, Path + QLatin1Char('/') + id, {},
         [this, id, version = areaVersion(*missing)](const Reply &reply)
    {
        this->outline_requested = false;
        // One that cannot be read stays invisible until it changes.
        if (reply.ok())
            keepOutline(reply.object);
        this->outlines[id].version = version;
        readNextOutline();
    });
}

// --- Estimate ---------------------------------------------------------------------------

void StormStore::updateEstimate()
{
    const bool wanted = ready() && this->current && this->current->has_area
        && this->current->state != Storm::State::Calculating
        && this->current->state != Storm::State::Ready
        && this->current->state != Storm::State::Unavailable
        && this->client->capabilities().value(QStringLiteral("storm_estimates")).toBool();
    QJsonObject basis;
    if (wanted)
    {
        // Rain and runoff make no difference, area and grid do. After a
        // calculation the terrain may be there already.
        QJsonObject edited = this->loaded;
        for (const QJsonObject &changes : std::as_const(this->saving_changes))
            merge(&edited, changes);
        merge(&edited, this->pending_changes);
        const auto same = [this, &edited](const QString &field)
        {
            return edited.value(field) == this->loaded.value(field);
        };
        const QString geometry = QStringLiteral("geometry");
        const bool saved = same(geometry)
            && this->current->grid_coarsening == Storm::fromJson(this->loaded).grid_coarsening;
        if (saved)
            basis = {{Id, this->selected_id}, {geometry, this->loaded.value(geometry)},
                     {QStringLiteral("grid_coarsening"), this->current->grid_coarsening},
                     {QStringLiteral("state"), this->loaded.value(QStringLiteral("state"))},
                     // Disk space, and the terrain that is there.
                     {QStringLiteral("storage_place"), this->current->storage_place}};
    }
    if (basis.isEmpty())
    {
        this->estimate_timer.stop();
        this->estimate_basis = {};
        this->expected.reset();
        this->chunks_refused = false;
        return;
    }
    if (basis == this->estimate_basis)
        return;
    // Asked again about the same storm, the old answer stays meanwhile.
    if (!this->estimate_basis.isEmpty())
        this->expected.reset();
    this->estimate_timer.stop();
    this->estimate_basis = basis;
    send(Method::Get, stormPath(QStringLiteral("/estimate")), {},
         [this, basis](const Reply &reply) { receiveEstimate(reply, basis); });
}

void StormStore::receiveEstimate(const Reply &reply, const QJsonObject &basis)
{
    if (basis != this->estimate_basis)
        return;
    // Without an estimate the storm can still be calculated: the server
    // refuses what does not fit.
    this->expected.reset();
    if (reply.ok())
        this->expected = StormEstimate::fromJson(reply.object);
    if (reply.ok() ? this->expected->obstacle != StormEstimate::Obstacle::None : temporary(reply))
        this->estimate_timer.start(EstimateRetryIntervalMs);
    const bool ask = std::exchange(this->chunks_refused, false) && this->expected && this->expected->needsChunks();
    if (ask)
        this->failure.clear();
    emit changed();
    if (ask)
        emit chunksNeeded();
}

void StormStore::schedulePoll()
{
    const bool unread = !this->list_received || (!this->selected_id.isEmpty() && this->loaded.isEmpty());
    const bool waiting = unread || std::any_of(this->entries.cbegin(), this->entries.cend(),
        [this](const Storm &storm)
        {
            return storm.state == Storm::State::Calculating || storm.moving
                || (storm.id == this->selected_id && storm.result && storm.result->verifying);
        });
    if (!waiting && !this->client->capabilities().value(QStringLiteral("storage_places")).toBool())
    {
        this->poll_timer.stop();
        return;
    }
    const int interval = waiting ? PollIntervalMs : WatchIntervalMs;
    if (!this->poll_timer.isActive() || this->poll_timer.remainingTime() > interval)
        this->poll_timer.start(interval);
}

// --- Picking, creating and deleting ----------------------------------------------------

void StormStore::pick(const QString &id)
{
    this->save_timer.stop();
    this->selected_id = id;
    this->loaded = {};
    this->saving_changes.clear();
    this->pending_changes = {};
}

void StormStore::select(const QString &id)
{
    if (id == this->selected_id)
        return;
    saveEdits();
    this->failure.clear();
    pick(id);
    if (!id.isEmpty())
        readSelected();
    rebuild();
}

QString StormStore::unusedName() const
{
    for (int number = 1; ; ++number)
    {
        const QString name = tr("Storm %1").arg(number);
        if (std::none_of(this->entries.cbegin(), this->entries.cend(),
                         [&name](const Storm &storm) { return storm.name == name; }))
            return name;
    }
}

void StormStore::adoptNew(const Reply &reply)
{
    this->creating = false;
    if (!reply.ok())
    {
        adoptOrFail(reply);
        return;
    }
    this->failure.clear();
    saveEdits();
    pick(reply.object.value(Id).toString());
    adopt(reply.object);
    emit created();
}

void StormStore::create()
{
    if (this->creating)
        return;
    this->creating = true;
    QJsonObject storm{{Name, unusedName()}};
    const Rainfall::Parameters defaults;
    merge(&storm, stormRainChange(defaults));
    merge(&storm, stormRunoffChange(defaults));
    send(Method::Post, Path, storm, [this](const Reply &reply) { adoptNew(reply); });
}

void StormStore::duplicate()
{
    if (this->creating || !this->current)
        return;
    this->creating = true;
    saveEdits();
    const QString suffix = tr("(copy)");
    const QString name = this->current->name.left(MaximumNameLength - 1 - int(suffix.size()))
        + QLatin1Char(' ') + suffix;
    send(Method::Post, stormPath(QStringLiteral("/duplicate")), {{Name, name}},
         [this](const Reply &reply) { adoptNew(reply); });
}

void StormStore::forget(const QString &id)
{
    this->list.removeIf([&id](const QJsonObject &entry) { return entry.value(Id).toString() == id; });
    if (id == this->selected_id)
        pick(QString());
    rebuild();
}

void StormStore::removeSelected()
{
    if (this->selected_id.isEmpty())
        return;
    this->save_timer.stop();
    this->pending_changes = {};
    send(Method::Delete, stormPath(), {}, [this, id = this->selected_id](const Reply &reply)
    {
        if (!reply.ok() && reply.status != 404)
        {
            adoptOrFail(reply);
            return;
        }
        this->failure.clear();
        forget(id);
    });
}

// --- Editing and calculating -------------------------------------------------------------

void StormStore::edit(const QJsonObject &changes)
{
    if (!this->current)
        return;
    if (this->current->state == Storm::State::Unavailable)
    {
        // Takes back what was moved on the map.
        emit changed();
        return;
    }
    merge(&this->pending_changes, changes);
    this->save_timer.start(SaveDelayMs);
    rebuild();
}

void StormStore::keepUnsavedEdits()
{
    QJsonObject unsaved;
    for (const QJsonObject &changes : std::as_const(this->saving_changes))
        merge(&unsaved, changes);
    merge(&unsaved, this->pending_changes);
    this->saving_changes.clear();
    this->pending_changes = unsaved;
}

void StormStore::saveEdits()
{
    this->save_timer.stop();
    if (this->pending_changes.isEmpty() || !ready())
        return;
    const QJsonObject changes = std::exchange(this->pending_changes, QJsonObject());
    this->saving_changes.append(changes);
    send(Method::Patch, stormPath(), changes, [this, id = this->selected_id](const Reply &reply)
    {
        if (id != this->selected_id)
        {
            if (reply.ok())
                adopt(reply.object);
            else
                adoptOrFail(reply);
            return;
        }
        if (temporary(reply))
        {
            keepUnsavedEdits();
            this->failure = tr("Not saved yet, trying again: %1").arg(reply.error);
            this->save_timer.start(RetryIntervalMs);
            emit changed();
            return;
        }
        if (!this->saving_changes.isEmpty())
            this->saving_changes.removeFirst();
        if (!reply.ok())
        {
            // Refused: show what the server has.
            this->failure = tr("Change not saved: %1").arg(storageProblemText(reply.error));
            this->pending_changes = {};
            readSelected();
            rebuild();
            return;
        }
        this->failure.clear();
        adopt(reply.object);
    });
}

void StormStore::calculate(bool allow_chunks)
{
    if (!this->current)
        return;
    saveEdits();
    const QJsonObject body = allow_chunks
        ? QJsonObject{{QStringLiteral("allow_chunks"), true}} : QJsonObject();
    send(Method::Post, stormPath(QStringLiteral("/calculation")), body, [this](const Reply &reply)
    {
        if (!reply.ok() && stormNeedsChunks(reply.error))
        {
            // Asked for again below, for the question to the user.
            this->chunks_refused = true;
            this->estimate_basis = {};
            Storm refused;
            refused.error = reply.error;
            Reply explained = reply;
            explained.error = stormFailureText(refused);
            adoptOrFail(explained);
            updateEstimate();
            return;
        }
        adoptOrFail(reply);
    });
}

void StormStore::cancelCalculation()
{
    if (!this->current)
        return;
    send(Method::Delete, stormPath(QStringLiteral("/calculation")), {}, [this](const Reply &reply)
    {
        // 409: it has just finished.
        if (reply.status == 409)
            refresh();
        else
            adoptOrFail(reply);
    });
}
