#include "drainage/storage_places.h"

#include "drainage/storm.h"

#include <QCoreApplication>
#include <QJsonArray>
#include <QPointer>
#include <QRegularExpression>

#include <algorithm>
#include <array>
#include <utility>

namespace
{
constexpr int MoveIntervalMs = 500;
// A drive that comes or goes is noticed within this time.
constexpr int WatchIntervalMs = 4000;

const QString PlacesPath = QStringLiteral("/v1/storage-places");
const QString MovePath = QStringLiteral("/v1/storage-move");

QString placePath(const QString &id)
{
    return PlacesPath + QLatin1Char('/') + id;
}

std::optional<double> numberFromJson(const QJsonObject &json, const QString &name)
{
    const QJsonValue value = json.value(name);
    return value.isDouble() ? std::optional<double>(value.toDouble()) : std::nullopt;
}

StoragePlace::Problem problemFromJson(const QString &problem)
{
    if (problem == QStringLiteral("missing")) return StoragePlace::Problem::Missing;
    if (problem == QStringLiteral("in_use")) return StoragePlace::Problem::InUse;
    if (problem == QStringLiteral("not_writable")) return StoragePlace::Problem::NotWritable;
    return StoragePlace::Problem::None;
}

StorageMove::State moveStateFromJson(const QString &state)
{
    if (state == QStringLiteral("running")) return StorageMove::State::Running;
    if (state == QStringLiteral("completed")) return StorageMove::State::Completed;
    if (state == QStringLiteral("failed")) return StorageMove::State::Failed;
    if (state == QStringLiteral("canceled")) return StorageMove::State::Canceled;
    return StorageMove::State::Idle;
}
}

StoragePlace StoragePlace::fromJson(const QJsonObject &json)
{
    StoragePlace place;
    place.id = json.value(QStringLiteral("id")).toString();
    place.name = json.value(QStringLiteral("name")).toString();
    if (place.name.isEmpty())
        place.name = QCoreApplication::translate("StoragePlaces", "Default folder");
    place.directory = json.value(QStringLiteral("directory")).toString();
    place.home = json.value(QStringLiteral("home")).toBool();
    place.active = json.value(QStringLiteral("active")).toBool();
    place.available = json.value(QStringLiteral("available")).toBool();
    place.problem = problemFromJson(json.value(QStringLiteral("problem")).toString());
    place.free_bytes = numberFromJson(json, QStringLiteral("free_bytes"));
    place.bytes = json.value(QStringLiteral("bytes")).toDouble();
    place.skipped_storms = json.value(QStringLiteral("skipped_storms")).toInt();
    for (const QJsonValue &value : json.value(QStringLiteral("storms")).toArray())
    {
        const QJsonObject storm = value.toObject();
        StoredStorm stored{storm.value(QStringLiteral("id")).toString(),
                           storm.value(QStringLiteral("name")).toString(),
                           storm.value(QStringLiteral("bytes")).toDouble(), {}};
        for (const QJsonValue &other : storm.value(QStringLiteral("moves_with")).toArray())
            stored.moves_with.append(other.toString());
        place.storms.append(stored);
    }
    return place;
}

StorageMove StorageMove::fromJson(const QJsonObject &json)
{
    StorageMove move;
    move.state = moveStateFromJson(json.value(QStringLiteral("state")).toString());
    move.stage = json.value(QStringLiteral("stage")).toString();
    move.to = json.value(QStringLiteral("to")).toString();
    move.storm = json.value(QStringLiteral("storm")).toString();
    move.error = json.value(QStringLiteral("error")).toString();
    move.storms_total = json.value(QStringLiteral("storms_total")).toInt();
    move.storms_moved = json.value(QStringLiteral("storms_moved")).toInt();
    move.progress = numberFromJson(json, QStringLiteral("progress"));
    move.remaining_seconds = numberFromJson(json, QStringLiteral("remaining_seconds"));
    return move;
}

StoragePlaces::StoragePlaces(HydrologyServerClient *client, QObject *parent)
    : QObject(parent), client(client)
{
    this->poll_timer.setSingleShot(true);
    connect(&this->poll_timer, &QTimer::timeout, this, &StoragePlaces::refresh);
    connect(client, &HydrologyServerClient::connectionReset, this, [this]
    {
        // Hydrology goes on moving; the next connection tells how far it is.
        this->requests.clear();
        this->request_running = false;
        this->refreshing = false;
        this->refresh_again = false;
        this->poll_timer.stop();
    });
    connect(client, &HydrologyServerClient::statusChanged, this, [this]
    {
        refresh();
        emit changed();
    });
}

bool StoragePlaces::supported() const
{
    return this->client->state() == HydrologyServerClient::State::Healthy
        && this->client->capabilities().value(QStringLiteral("storage_places")).toBool();
}

const StoragePlace *StoragePlaces::place(const QString &id) const
{
    const QList<StoragePlace>::const_iterator found = std::find_if(this->list.cbegin(), this->list.cend(),
        [&id](const StoragePlace &place) { return place.id == id; });
    return found != this->list.cend() ? &*found : nullptr;
}

// --- Requests -------------------------------------------------------------------------

void StoragePlaces::send(Method method, const QString &path, const QJsonObject &body,
                         HydrologyServerClient::JsonCallback callback)
{
    this->requests.enqueue({method, path, body, std::move(callback)});
    sendNext();
}

void StoragePlaces::sendNext()
{
    if (this->request_running || this->requests.isEmpty() || !supported())
        return;
    const Request request = this->requests.dequeue();
    this->request_running = true;
    const QPointer<StoragePlaces> self(this);
    const bool sent = this->client->requestJson(request.method, request.path, request.body,
        [self, callback = request.callback](Reply reply)
        {
            if (!self)
                return;
            self->request_running = false;
            callback(std::move(reply));
            if (self)
                self->sendNext();
        });
    if (sent)
        return;
    this->request_running = false;
    Reply reply;
    reply.error = tr("Could not send the request to Hydrology.");
    request.callback(reply);
}

void StoragePlaces::refresh()
{
    if (!supported() || this->refreshing)
        return;
    this->refreshing = true;
    this->poll_timer.stop();
    // The move first: when it has ended, the list shows what it has done.
    send(Method::Get, MovePath, {}, [this](const Reply &reply)
    {
        if (reply.ok())
            this->current_move = StorageMove::fromJson(reply.object);
    });
    send(Method::Get, PlacesPath, {}, [this](const Reply &reply)
    {
        this->refreshing = false;
        if (reply.ok())
        {
            this->list.clear();
            for (const QJsonValue &value : reply.object.value(QStringLiteral("places")).toArray())
                this->list.append(StoragePlace::fromJson(value.toObject()));
            this->list_received = true;
        }
        if (std::exchange(this->refresh_again, false))
            refresh();
        else
            this->poll_timer.start(moving() ? MoveIntervalMs : WatchIntervalMs);
        emit changed();
    });
}

void StoragePlaces::change(Method method, const QString &path, const QJsonObject &body,
                           const std::function<void()> &succeeded)
{
    send(method, path, body, [this, succeeded](const Reply &reply)
    {
        this->failure = reply.ok() ? QString() : storageProblemText(reply.error);
        if (reply.ok() && reply.object.contains(QStringLiteral("storms_total")))
            this->current_move = StorageMove::fromJson(reply.object);
        // A refresh under way may have read what was there before the change.
        this->refresh_again = this->refreshing;
        refresh();
        emit changed();
        if (reply.ok() && succeeded)
            succeeded();
    });
}

void StoragePlaces::add(const QString &directory)
{
    change(Method::Post, PlacesPath, {{QStringLiteral("directory"), directory}});
}

void StoragePlaces::rename(const QString &id, const QString &name)
{
    change(Method::Patch, placePath(id), {{QStringLiteral("name"), name}});
}

void StoragePlaces::activate(const QString &id)
{
    const QList<StoragePlace>::const_iterator former = std::find_if(this->list.cbegin(), this->list.cend(),
        [](const StoragePlace &place) { return place.active; });
    if (former == this->list.cend() || former->id == id)
        return;
    change(Method::Patch, placePath(id), {{QStringLiteral("active"), true}},
           [this, id, former = former->id] { emit activated(former, id); });
}

void StoragePlaces::remove(const QString &id)
{
    change(Method::Delete, placePath(id), {});
}

void StoragePlaces::moveAll(const QString &from, const QString &to)
{
    change(Method::Post, MovePath, {{QStringLiteral("from"), from}, {QStringLiteral("to"), to}});
}

void StoragePlaces::moveStorms(const QStringList &storms, const QString &to)
{
    change(Method::Post, MovePath, {{QStringLiteral("storms"), QJsonArray::fromStringList(storms)},
                                    {QStringLiteral("to"), to}});
}

void StoragePlaces::cancelMove()
{
    send(Method::Delete, MovePath, {}, [this](const Reply &)
    {
        // Refused only if it has just ended.
        refresh();
    });
}

// --- Texts ------------------------------------------------------------------------------

QString storageProblemText(const QString &error)
{
    struct Known { const char *begin; const char *text; };
    // The rest of the message, after the colon, is a name or a folder.
    static const std::array<Known, 10> known{{
        {"Storage place not available: ", QT_TRANSLATE_NOOP("StoragePlaces",
            "The storage place “%1” is not available. Connect its drive, or make another place active in the Hydrology Settings.")},
        {"Storage place is in the list already: ", QT_TRANSLATE_NOOP("StoragePlaces",
            "This folder is in the list already: %1")},
        {"Storage place would share a folder with another one: ", QT_TRANSLATE_NOOP("StoragePlaces",
            "A storage place cannot be inside another one: %1")},
        {"Storage place is a copy of another one: ", QT_TRANSLATE_NOOP("StoragePlaces",
            "This folder is a copy of a storage place in the list: %1")},
        {"Storage place is busy", QT_TRANSLATE_NOOP("StoragePlaces",
            "Please wait until nothing is calculated or moved in this storage place.")},
        {"Storage move is running already", QT_TRANSLATE_NOOP("StoragePlaces",
            "Storms are being moved already.")},
        {"Storage move not possible while a storm is being calculated: ", QT_TRANSLATE_NOOP("StoragePlaces",
            "“%1” is being calculated. Move it when that has finished.")},
        {"Storm is being moved", QT_TRANSLATE_NOOP("StoragePlaces",
            "This storm is being moved to another storage place. Please wait.")},
        {"Cannot write to the folder: ", QT_TRANSLATE_NOOP("StoragePlaces",
            "Cannot write to this folder: %1")},
        {"Invalid storage place folder", QT_TRANSLATE_NOOP("StoragePlaces",
            "This folder does not exist.")},
    }};
    for (const Known &entry : known)
    {
        const QLatin1String begin(entry.begin);
        if (!error.startsWith(begin))
            continue;
        const QString text = QCoreApplication::translate("StoragePlaces", entry.text);
        return text.contains(QStringLiteral("%1")) ? text.arg(error.mid(begin.size())) : text;
    }
    static const QRegularExpression space(
        QStringLiteral("^Storage place has too little space: (\\S+) GB needed, (\\S+) GB free"));
    if (const QRegularExpressionMatch match = space.match(error); match.hasMatch())
        return QCoreApplication::translate("StoragePlaces", "Too little space there: %1 GB needed, %2 GB free.")
            .arg(match.captured(1), match.captured(2));
    static const QRegularExpression in_use(
        QStringLiteral("^Storage place is in use by AOWIS on (.*)\\. If it is not, delete the file (.*)$"));
    if (const QRegularExpressionMatch match = in_use.match(error); match.hasMatch())
        return QCoreApplication::translate("StoragePlaces",
            "AOWIS on %1 is using this folder. If that is not so, delete the file %2")
            .arg(match.captured(1), match.captured(2));
    return error;
}

QString storagePlaceProblemText(const StoragePlace &place)
{
    using Problem = StoragePlace::Problem;
    switch (place.problem)
    {
    case Problem::Missing:
        return QCoreApplication::translate("StoragePlaces",
            "“%1” is not available. Its storms come back once the drive is connected.").arg(place.name);
    case Problem::InUse:
        return QCoreApplication::translate("StoragePlaces",
            "“%1” is in use by another AOWIS application.").arg(place.name);
    case Problem::NotWritable:
        return QCoreApplication::translate("StoragePlaces",
            "AOWIS cannot write to “%1”.").arg(place.name);
    case Problem::None: break;
    }
    return place.available ? QString()
        : QCoreApplication::translate("StoragePlaces", "“%1” is not available.").arg(place.name);
}

QString storageMoveText(const StorageMove &move, const QString &place_name)
{
    using State = StorageMove::State;
    const auto text = [](const char *source) { return QCoreApplication::translate("StoragePlaces", source); };
    switch (move.state)
    {
    case State::Idle: return QString();
    case State::Completed:
        return text(QT_TRANSLATE_NOOP("StoragePlaces", "Moving finished. Storms moved to “%1”: %2"))
            .arg(place_name).arg(move.storms_moved);
    case State::Canceled:
        return text(QT_TRANSLATE_NOOP("StoragePlaces",
            "Move aborted after %1 of %2 storms. The others are where they were."))
            .arg(move.storms_moved).arg(move.storms_total);
    case State::Failed:
        return text(QT_TRANSLATE_NOOP("StoragePlaces",
            "Move stopped after %1 of %2 storms. The others are where they were."))
            .arg(move.storms_moved).arg(move.storms_total) + QLatin1Char('\n') + storageProblemText(move.error);
    case State::Running: break;
    }
    QStringList lines{text(QT_TRANSLATE_NOOP("StoragePlaces", "Moving to “%1”: %2 of %3 storms done"))
        .arg(place_name).arg(move.storms_moved).arg(move.storms_total)};
    const QString stage = move.stage == QStringLiteral("copying")
            ? text(QT_TRANSLATE_NOOP("StoragePlaces", "Copying “%1”"))
        : move.stage == QStringLiteral("verifying")
            ? text(QT_TRANSLATE_NOOP("StoragePlaces", "Checking the copy of “%1”"))
        : move.stage == QStringLiteral("finishing")
            ? text(QT_TRANSLATE_NOOP("StoragePlaces", "Finishing “%1”"))
            : text(QT_TRANSLATE_NOOP("StoragePlaces", "Waiting until “%1” is not in use"));
    if (!move.storm.isEmpty())
        lines << stage.arg(move.storm);
    if (move.remaining_seconds)
        lines << stormRemainingText(*move.remaining_seconds);
    return lines.join(QLatin1Char('\n'));
}
