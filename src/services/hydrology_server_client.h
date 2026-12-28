#pragma once

#include "services/http_health_monitor.h"
#include "drainage/rainfall_raster_metric.h"
#include <QJsonObject>
#ifdef AOWIS_STANDALONE_HYDROLOGY_ENABLED
#include <atomic>
#include <memory>
#else
#include <QNetworkAccessManager>
#ifdef AOWIS_GUI_WIREGUARD_PROBE
#include "network/wireguard_tunnel_pool.h"
#endif
#endif

class EmbeddedHydrology;

// GUI-thread client for Hydrology. Requests go to the configured server, with
// the same endpoint and direct/WireGuard transport as the probe. In Standalone
// Hydrology is part of the application and the requests are calls of its library.
class HydrologyServerClient final : public QObject
{
    Q_OBJECT
public:
    using State = HttpHealthMonitor::State;
    explicit HydrologyServerClient(QObject *parent = nullptr);
    ~HydrologyServerClient() override;

    static QUrl statusUrl(const QString &base_url);
    struct JsonReply {
        int status = 0;
        QJsonObject object;
        QString error;
        bool ok() const { return error.isEmpty() && status >= 200 && status < 300; }
    };
    using JsonCallback = std::function<void(JsonReply)>;
    // How much of the answer has arrived from a server. The total is negative while unknown.
    using ProgressCallback = std::function<void(qint64 received, qint64 total)>;
    enum class Method { Get, Post, Patch, Delete };
    // One JSON request and, independently, one raster window at a time.
    // Relative API paths begin with /v1/ and can have a query. Never follows redirects or retries.
    // Reset invalidates callbacks.
    bool requestJson(Method method, const QString &path, const QJsonObject &body,
                     JsonCallback callback, ProgressCallback progress = {});
    struct RasterReply {
        QByteArray bytes;
        QString error;
        bool ok() const { return error.isEmpty(); }
    };
    using RasterCallback = std::function<void(RasterReply)>;
    // With a stride the window is read as blocks of stride x stride cells:
    // their maximum, or the link of the middle cell for Downstream.
    bool requestRasterWindow(Rainfall::RasterMetric metric, const QString &job, const QString &scenario,
                            int x, int y, int width, int height, RasterCallback callback, int stride = 1);
    void cancelRasterWindow();
    // Which Hydrology this is, to notice a change; empty without a connection.
    QUrl endpoint() const { return api_endpoint; }
    void start();
    void stop();
    State state() const { return current_state; }
    QString error() const { return current_error; }
    QJsonObject capabilities() const { return current_capabilities; }

signals:
    void statusChanged();
    void connectionReset();

private:
    void reconnect();
    void invalidateRequests();
    void report(State state, const QString &error);
#ifdef AOWIS_STANDALONE_HYDROLOGY_ENABLED
    // Kept from the first start on: opening it again would take a while.
    std::shared_ptr<EmbeddedHydrology> hydrology;
    // Set to cancel; null without a request.
    std::shared_ptr<std::atomic_bool> json_canceled;
    std::shared_ptr<std::atomic_bool> raster_canceled;
#else
    void beginProbe(const QUrl &url);
    QNetworkAccessManager manager;
    HttpHealthMonitor health;
#ifdef AOWIS_GUI_WIREGUARD_PROBE
    WireGuardTunnelLease lease;
#endif
    QPointer<QNetworkReply> json_reply;
    QPointer<QNetworkReply> raster_reply;
#endif
    QUrl api_endpoint;
    QJsonObject current_capabilities;
    State current_state = State::Checking;
    QString current_error;
    quint64 generation = 0;
    bool active = false;
};
