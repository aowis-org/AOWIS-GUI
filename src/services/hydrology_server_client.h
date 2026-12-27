#pragma once

#include "services/http_health_monitor.h"
#include <QJsonObject>
#include <QNetworkAccessManager>
#ifdef AOWIS_GUI_WIREGUARD_PROBE
#include "network/wireguard_tunnel_pool.h"
#endif

// GUI-thread client for the independent Hydrology service. For now it exposes
// reachability and server capabilities; simulation endpoints will use the same
// connection and transport in the next stage.
class HydrologyServerClient final : public QObject
{
    Q_OBJECT
public:
    using State = HttpHealthMonitor::State;
    explicit HydrologyServerClient(QObject *parent = nullptr);
    ~HydrologyServerClient() override;

    static QUrl statusUrl(const QString &base_url);
    void start();
    void stop();
    State state() const { return current_state; }
    QString error() const { return current_error; }
    QJsonObject capabilities() const { return current_capabilities; }

signals:
    void statusChanged();

private:
    void reconnect();
    void beginProbe(const QUrl &url);
    void report(State state, const QString &error);
    QNetworkAccessManager manager;
    HttpHealthMonitor health;
#ifdef AOWIS_GUI_WIREGUARD_PROBE
    WireGuardTunnelLease lease;
#endif
    QJsonObject current_capabilities;
    State current_state = State::Checking;
    QString current_error;
    quint64 generation = 0;
    bool active = false;
};
