#pragma once

#include <QJsonObject>
#include <QObject>
#include <QString>
#include <QTimer>

class HydrologyServerClient;
class StormStore;

// The server calculates water volume and flow speed of a result only when
// somebody wants to see them, and keeps them with the result. This asks for
// it and waits. An abandoned calculation goes on: the next one to look at
// the storm will need it.
class StormFlowPreparation final : public QObject
{
    Q_OBJECT
public:
    enum class State { None, Running, Ready, Failed };

    StormFlowPreparation(HydrologyServerClient *client, StormStore *storms, QObject *parent = nullptr);

    // Older servers cannot calculate them.
    bool supported() const;
    // Does nothing while it is running, done or failed.
    void prepare(const QString &job_id, const QString &scenario_id);
    // Also needed when the connection is reset.
    void clear();

    State state() const { return this->current; }
    const QString &error() const { return this->failure; }

signals:
    void changed();

private:
    void request(bool start);
    void follow(const QJsonObject &answer);
    void fail(const QString &message);

    HydrologyServerClient *client;
    StormStore *storms;
    State current = State::None;
    QString path;
    QString failure;
    QTimer poll_timer;
    // Answers about another result are ignored.
    quint64 generation = 0;
};
