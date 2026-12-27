#include "services/hydrology_server_client.h"
#include "config/hydrology_server_client_configuration.h"

#include <QJsonDocument>
#include <QNetworkProxy>
#include <QPointer>
#include <QTimer>

HydrologyServerClient::HydrologyServerClient(QObject *parent)
    : QObject(parent), health(nullptr, [this](const QNetworkRequest &request) {
          return manager.get(request);
      })
{
    onHydrologyServerClientConfigurationChanged(this, [this] {
        if (active) reconnect();
    });
#ifdef AOWIS_GUI_WIREGUARD_PROBE
    onWireGuardTunnelRestart(this, [this](const QString &profile_id) {
        if (active && profile_id == hydrologyServerClientConfiguration().wireguard_profile_id)
            reconnect();
    });
#endif
}

HydrologyServerClient::~HydrologyServerClient()
{
    stop();
}

QUrl HydrologyServerClient::statusUrl(const QString &base_url)
{
    QUrl url(base_url.trimmed(), QUrl::StrictMode);
    if (!url.isValid() || url.host().isEmpty() ||
        (url.scheme() != QStringLiteral("http") && url.scheme() != QStringLiteral("https")) ||
        url.hasQuery() || url.hasFragment() || !url.userInfo().isEmpty())
        return {};
    QString path = url.path();
    while (path.endsWith(QLatin1Char('/'))) path.chop(1);
    url.setPath(path + QStringLiteral("/status"));
    return url;
}

void HydrologyServerClient::start()
{
    active = true;
    reconnect();
}

void HydrologyServerClient::stop()
{
    active = false;
    ++generation;
    health.stop();
    manager.clearAccessCache();
#ifdef AOWIS_GUI_WIREGUARD_PROBE
    lease = {};
    WireGuardRuntimeStatus::instance().stopped(this);
#endif
}

void HydrologyServerClient::report(State state, const QString &error)
{
    current_state = state;
    current_error = error;
    if (state != State::Healthy) current_capabilities = {};
    emit statusChanged();
}

void HydrologyServerClient::reconnect()
{
    health.stop();
    manager.clearAccessCache();
    ++generation;
#ifdef AOWIS_GUI_WIREGUARD_PROBE
    // Drop the previous route before acquiring the selected profile.
    lease = {};
    WireGuardRuntimeStatus::instance().stopped(this);
#endif
    const auto configuration = hydrologyServerClientConfiguration();
    const QUrl url = statusUrl(configuration.base_url);
    if (url.isEmpty())
    {
        report(State::Offline, tr("No valid Hydrology server URL configured."));
        return;
    }
    report(State::Checking, {});
    if (configuration.wireguard_profile_id.isEmpty())
    {
        manager.setProxy(QNetworkProxy(QNetworkProxy::NoProxy));
        beginProbe(url);
        return;
    }
#ifdef AOWIS_GUI_WIREGUARD_PROBE
    const quint64 attempt = generation;
    const QPointer<HydrologyServerClient> self(this);
    WireGuardRuntimeStatus::instance().starting(configuration.wireguard_profile_id, this,
                                                tr("Hydrology server (%1)").arg(configuration.base_url));
    acquireWireGuardTunnel(configuration.wireguard_profile_id,
        [self, attempt, url](const WireGuardTunnelLease &result) {
            if (!self || !self->active || self->generation != attempt) return;
            if (!result.tunnel)
            {
                const QString error = result.error.isEmpty()
                    ? tr("WireGuard tunnel failed to start.") : result.error;
                WireGuardRuntimeStatus::instance().failed(self, error);
                self->report(State::Offline, error);
                QTimer::singleShot(5000, self.data(), [self, attempt] {
                    if (self && self->active && self->generation == attempt) self->reconnect();
                });
                return;
            }
            self->lease = result;
            self->manager.setProxy(wireGuardQtProxy(*result.tunnel));
            WireGuardRuntimeStatus::instance().running(self, wireGuardTelemetrySampler(result.tunnel));
            self->beginProbe(url);
        });
#else
    report(State::Offline, tr("WireGuard is unavailable in this build."));
#endif
}

void HydrologyServerClient::beginProbe(const QUrl &url)
{
    health.start(url, [this](const QByteArray &body) {
        QJsonParseError error;
        const QJsonObject object = QJsonDocument::fromJson(body, &error).object();
        if (error.error != QJsonParseError::NoError ||
            object.value(QStringLiteral("service")).toString() != QStringLiteral("aowis-server-hydrology") ||
            object.value(QStringLiteral("status")).toString() != QStringLiteral("ok"))
            return false;
        const bool changed = current_capabilities != object;
        current_capabilities = object;
        if (changed && current_state == State::Healthy) emit statusChanged();
        return true;
    }, [this](State state, const QString &error) {
#ifdef AOWIS_GUI_WIREGUARD_PROBE
        if (state == State::Healthy && lease.tunnel)
            WireGuardRuntimeStatus::instance().httpReachable(this);
#endif
        report(state, error);
    });
}
