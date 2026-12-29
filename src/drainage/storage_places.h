#pragma once

#include "services/hydrology_server_client.h"

#include <QJsonObject>
#include <QList>
#include <QObject>
#include <QQueue>
#include <QString>
#include <QStringList>
#include <QTimer>

#include <functional>
#include <optional>

// A folder in which Hydrology keeps storms (docs/STORAGE_PLACES.md there).
struct StoragePlace
{
    enum class Problem { None, Missing, InUse, NotWritable };
    struct StoredStorm
    {
        QString id;
        QString name;
        double bytes = 0.0;
        // Storms with the same terrain can only move together.
        QStringList moves_with;
    };

    QString id;
    // Never empty: the first place has a name here before the user gives it one.
    QString name;
    QString directory;
    // Where Hydrology keeps its own files, too; it stays in the list.
    bool home = false;
    // New storms are saved here.
    bool active = false;
    bool available = true;
    Problem problem = Problem::None;
    std::optional<double> free_bytes;
    // Of the storms, as far as they can be read.
    double bytes = 0.0;
    // Storms in the folder that are in another place already.
    int skipped_storms = 0;
    QList<StoredStorm> storms;

    static StoragePlace fromJson(const QJsonObject &json);
};

struct StorageMove
{
    enum class State { Idle, Running, Completed, Failed, Canceled };

    State state = State::Idle;
    QString stage;
    // The place, and the name of the storm that is moved right now.
    QString to;
    QString storm;
    QString error;
    int storms_total = 0;
    int storms_moved = 0;
    std::optional<double> progress;
    std::optional<double> remaining_seconds;

    static StorageMove fromJson(const QJsonObject &json);
};

// The storage places of a Hydrology that has them, which is the one inside
// Standalone. A separate server decides itself where it saves.
class StoragePlaces final : public QObject
{
    Q_OBJECT
public:
    // The client must not be used for other JSON requests.
    explicit StoragePlaces(HydrologyServerClient *client, QObject *parent = nullptr);

    bool supported() const;
    bool listed() const { return this->list_received; }
    const QList<StoragePlace> &places() const { return this->list; }
    const StoragePlace *place(const QString &id) const;
    const StorageMove &move() const { return this->current_move; }
    bool moving() const { return this->current_move.state == StorageMove::State::Running; }
    // Why the last request was refused; empty after the next success.
    QString error() const { return this->failure; }

    void refresh();
    void add(const QString &directory);
    void rename(const QString &id, const QString &name);
    void activate(const QString &id);
    // Only takes it off the list.
    void remove(const QString &id);
    void moveAll(const QString &from, const QString &to);
    void moveStorms(const QStringList &storms, const QString &to);
    void cancelMove();

signals:
    void changed();
    // Another place has become the active one.
    void activated(const QString &former, const QString &current);

private:
    using Method = HydrologyServerClient::Method;
    using Reply = HydrologyServerClient::JsonReply;
    struct Request
    {
        Method method;
        QString path;
        QJsonObject body;
        HydrologyServerClient::JsonCallback callback;
    };

    void send(Method method, const QString &path, const QJsonObject &body,
              HydrologyServerClient::JsonCallback callback);
    void sendNext();
    // For requests that change something: reads everything again afterwards.
    void change(Method method, const QString &path, const QJsonObject &body,
                const std::function<void()> &succeeded = {});

    HydrologyServerClient *client;
    QQueue<Request> requests;
    bool request_running = false;
    bool refreshing = false;
    bool refresh_again = false;
    bool list_received = false;
    QTimer poll_timer;
    QList<StoragePlace> list;
    StorageMove current_move;
    QString failure;
};

// Hydrology's messages about storage places in the user's language, others
// unchanged.
QString storageProblemText(const QString &error);
// Why a place cannot be used; empty when it can.
QString storagePlaceProblemText(const StoragePlace &place);
QString storageMoveText(const StorageMove &move, const QString &place_name);
