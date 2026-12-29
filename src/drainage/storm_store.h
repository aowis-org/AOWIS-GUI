#pragma once

#include "drainage/storm.h"
#include "services/hydrology_server_client.h"

#include <QHash>
#include <QJsonObject>
#include <QList>
#include <QObject>
#include <QQueue>
#include <QString>
#include <QTimer>

#include <vector>

// The storms saved in the Hydrology server and the one picked storm, shared by
// Drainage Editor and Drainage Monitor. The server owns and calculates storms;
// this keeps a copy, sends edits shortly after they were made and follows
// running calculations. Requests go out one after another, so that an edit is
// always saved before the calculation that needs it.
class StormStore final : public QObject
{
    Q_OBJECT
public:
    explicit StormStore(HydrologyServerClient *client, QObject *parent = nullptr);

    // Connects on the first call, later ones read the storms again.
    void activate();
    void refresh();

    // Why storms cannot be used right now; empty when they can.
    QString unavailableText() const;
    // What went wrong last; empty after the next success.
    QString error() const { return this->failure.isEmpty() ? this->read_failure : this->failure; }
    // The server's list has arrived.
    bool listed() const { return this->list_received; }

    // Sorted by name, without areas; see storm.h.
    const QList<Storm> &storms() const { return this->entries; }
    QString selectedId() const { return this->selected_id; }
    // The picked storm including edits on their way to the server, or null
    // when none is picked or it has not arrived yet.
    const Storm *selected() const { return this->current ? &*this->current : nullptr; }

    // Time, memory and disk space for calculating the picked storm as it is
    // now. Null while it is being read, when there is nothing to calculate
    // and with a server that cannot tell.
    const StormEstimate *estimate() const { return this->expected ? &*this->expected : nullptr; }

    // The areas of all storms, for drawing them. They are read one by one after
    // the list, and only while they are wanted.
    void setOutlinesWanted(bool wanted);
    bool outlinesWanted() const { return this->outlines_wanted; }
    // Null until it has been read.
    const std::vector<RainfallArea::Ring> *outline(const QString &id) const;

    void select(const QString &id);
    void create();
    void duplicate();
    void removeSelected();
    // Fields of the server's storm object; see stormAreaChange() and others.
    void edit(const QJsonObject &changes);
    // Without allow_chunks the server refuses a storm that needs them.
    void calculate(bool allow_chunks = false);
    void cancelCalculation();

    using Method = HydrologyServerClient::Method;
    using Reply = HydrologyServerClient::JsonReply;
    // Any other request, in turn with those of the storms. The callback is
    // dropped when the connection is reset.
    void send(Method method, const QString &path, const QJsonObject &body,
              HydrologyServerClient::JsonCallback callback,
              HydrologyServerClient::ProgressCallback progress = {});
    // Reads a terrain job for the result view.
    void requestTerrain(const QString &job_id, HydrologyServerClient::JsonCallback callback);

signals:
    void changed();
    void outlinesChanged();
    // The memory was enough when the calculation was requested, but no longer is.
    // The estimate has the new numbers.
    void chunksNeeded();
    // The new storm is picked and wants a name.
    void created();

private:
    struct Request
    {
        Method method;
        QString path;
        QJsonObject body;
        HydrologyServerClient::JsonCallback callback;
        HydrologyServerClient::ProgressCallback progress;
    };

    struct Outline
    {
        // Of the list entry it belongs to, to notice another area.
        QJsonValue version;
        std::vector<RainfallArea::Ring> rings;
    };

    bool ready() const;
    void sendNext();
    void onConnectionReset();

    void receiveList(const Reply &reply);
    void readSelected();
    void readFailed(const Reply &reply);
    // Takes over a storm object of the server.
    void adopt(const QJsonObject &json);
    void adoptNew(const Reply &reply);
    void adoptOrFail(const Reply &reply);
    void forget(const QString &id);
    void pick(const QString &id);
    void saveEdits();
    // Makes edits that were sent wait again, except for what changed since.
    void keepUnsavedEdits();
    // Rebuilds entries and current from the server's objects and the edits.
    void rebuild();
    void schedulePoll();
    void readNextOutline();
    void keepOutline(const QJsonObject &json);
    // Reads the estimate again once it no longer describes the storm.
    void updateEstimate();
    void receiveEstimate(const Reply &reply, const QJsonObject &basis);
    QString stormPath(const QString &suffix = QString()) const;
    QString unusedName() const;

    HydrologyServerClient *client;
    QQueue<Request> requests;
    bool request_running = false;
    bool started = false;
    bool creating = false;
    bool list_requested = false;
    bool list_received = false;
    QTimer poll_timer;
    QTimer save_timer;
    QTimer estimate_timer;

    QList<QJsonObject> list;
    QString selected_id;
    // The server's full object of the picked storm; empty until it arrives.
    QJsonObject loaded;
    // Edits of the picked storm that the server has not confirmed: those sent,
    // oldest first, and those waiting to be sent.
    QList<QJsonObject> saving_changes;
    QJsonObject pending_changes;
    QString failure;
    QString read_failure;

    QList<Storm> entries;
    std::optional<Storm> current;

    bool outlines_wanted = false;
    bool outline_requested = false;
    QHash<QString, Outline> outlines;

    // The settings that were last asked about, and the answer.
    QJsonObject estimate_basis;
    std::optional<StormEstimate> expected;
    // The next estimate decides about chunksNeeded().
    bool chunks_refused = false;
};
