#include "services/hydrology_server_client.h"
#include "config/hydrology_server_client_configuration.h"

#include <QJsonDocument>
#include <QNetworkProxy>
#include <QPointer>
#include <QTimer>
#include <QUrlQuery>
#include <QUuid>
#include <algorithm>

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
    invalidateRequests();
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
    invalidateRequests();
    health.stop();
    manager.clearAccessCache();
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
    api_endpoint = url;
    QString path = url.path();
    path.chop(QStringLiteral("/status").size());
    api_endpoint.setPath(path);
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

void HydrologyServerClient::invalidateRequests()
{
    ++generation;
    api_endpoint = QUrl();
    for (QPointer<QNetworkReply> *reply : {&this->json_reply, &this->raster_reply}) {
        QNetworkReply *old = reply->data();
        reply->clear();
        if (old != nullptr) old->abort();
    }
    emit connectionReset();
}

bool HydrologyServerClient::requestJson(Method method, const QString &path,
                                       const QJsonObject &body, JsonCallback callback,
                                       ProgressCallback progress)
{
    const QString resource = path.section(QLatin1Char('?'), 0, 0);
    if (!active || api_endpoint.isEmpty() || json_reply ||
        !path.startsWith(QStringLiteral("/v1/")) || path.count(QLatin1Char('?')) > 1 ||
        path.contains(QLatin1Char('#')) || path.contains(QStringLiteral("..")))
        return false;
    QUrl url = api_endpoint;
    url.setPath(url.path() + resource);
    if (resource.size() < path.size())
        url.setQuery(path.sliced(resource.size() + 1));
    QNetworkRequest request(url);
    request.setRawHeader("Accept", "application/json");
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                         QNetworkRequest::ManualRedirectPolicy);
    request.setTransferTimeout(60000);
    QNetworkReply *reply = nullptr;
    switch (method) {
    case Method::Get: reply = manager.get(request); break;
    case Method::Post:
        request.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
        reply = manager.post(request, QJsonDocument(body).toJson(QJsonDocument::Compact));
        break;
    case Method::Patch:
        request.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
        reply = manager.sendCustomRequest(request, QByteArrayLiteral("PATCH"),
                                          QJsonDocument(body).toJson(QJsonDocument::Compact));
        break;
    case Method::Delete: reply = manager.deleteResource(request); break;
    }
    json_reply = reply;
    const auto attempt = generation;
    const QPointer<QNetworkReply> guarded(reply);
    QTimer::singleShot(90000, this, [guarded] {
        if (guarded && !guarded->isFinished()) guarded->abort();
    });
    if (progress)
        connect(reply, &QNetworkReply::downloadProgress, this,
                [this, reply, attempt, progress = std::move(progress)](qint64 received, qint64 total) {
            if (json_reply == reply && attempt == generation && !reply->isFinished())
                progress(received, total);
        });
    connect(reply, &QNetworkReply::finished, this,
            [this, reply, attempt, callback = std::move(callback)] {
        if (json_reply != reply || attempt != generation) {
            reply->deleteLater();
            return;
        }
        json_reply.clear();
        JsonReply result;
        result.status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        QJsonParseError parse_error;
        const auto document = QJsonDocument::fromJson(reply->readAll(), &parse_error);
        if (document.isObject()) result.object = document.object();
        if (reply->error() != QNetworkReply::NoError || result.status < 200 || result.status >= 300) {
            result.error = result.object.value(QStringLiteral("error")).toString();
            if (result.error.isEmpty()) result.error = reply->errorString();
            if (result.status > 0) result.error = tr("HTTP %1: %2").arg(result.status).arg(result.error);
            if (result.error.isEmpty()) result.error = tr("Hydrology request failed.");
        } else if (parse_error.error != QJsonParseError::NoError || !document.isObject()) {
            result.error = tr("Invalid Hydrology JSON response.");
        }
        reply->deleteLater();
        if (callback) callback(std::move(result));
    });
    return true;
}

bool HydrologyServerClient::requestRasterWindow(Rainfall::RasterMetric metric,
    const QString &job, const QString &scenario,
    int x, int y, int width, int height, RasterCallback callback, int stride)
{
    if (stride < 1) return false;
    const qint64 columns = (qint64(width) + stride - 1) / stride;
    const qint64 rows = (qint64(height) + stride - 1) / stride;
    const QUuid job_uuid(job), scenario_uuid(scenario);
    if (!active || api_endpoint.isEmpty() || raster_reply || job_uuid.isNull() ||
        (metric != Rainfall::RasterMetric::ContributingArea && metric != Rainfall::RasterMetric::Downstream &&
         !Rainfall::isElevationMetric(metric) && scenario_uuid.isNull()) ||
        x < 0 || y < 0 || width <= 0 || height <= 0 || columns > 512 || rows > 512)
        return false;

    QUrl url = api_endpoint;
    QString path = url.path() + QStringLiteral("/v1/jobs/") + job_uuid.toString(QUuid::WithoutBraces);
    using Metric = Rainfall::RasterMetric;
    if (metric == Metric::ContributingArea) {
        path += QStringLiteral("/raster/upstream-area");
    } else if (metric == Metric::Downstream) {
        path += QStringLiteral("/raster/downstream");
    } else if (Rainfall::isElevationMetric(metric)) {
        path += metric == Metric::OriginalElevation
            ? QStringLiteral("/raster/elevation") : QStringLiteral("/raster/conditioned");
    } else {
        path += QStringLiteral("/rainfall-scenarios/") + scenario_uuid.toString(QUuid::WithoutBraces)
            + (metric == Metric::StandingDepth ? QStringLiteral("/inundation/depth")
               : metric == Metric::StormVolume ? QStringLiteral("/flow/volume")
               : metric == Metric::FlowSpeed ? QStringLiteral("/flow/speed")
                                             : QStringLiteral("/runoff"));
    }
    const QByteArray mime = Rainfall::sampleBytes(metric) == 4
        ? QByteArrayLiteral("application/vnd.aowis.raster-f32le")
        : metric == Metric::Downstream ? QByteArrayLiteral("application/vnd.aowis.raster-i64le")
                                       : QByteArrayLiteral("application/vnd.aowis.raster-f64le");
    url.setPath(path);
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("x"), QString::number(x));
    query.addQueryItem(QStringLiteral("y"), QString::number(y));
    query.addQueryItem(QStringLiteral("width"), QString::number(width));
    query.addQueryItem(QStringLiteral("height"), QString::number(height));
    if (stride > 1)
        query.addQueryItem(QStringLiteral("stride"), QString::number(stride));
    url.setQuery(query);
    QNetworkRequest request(url);
    request.setRawHeader("Accept", mime);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    request.setTransferTimeout(60000);
    auto *reply = manager.get(request);
    raster_reply = reply;
    const auto attempt = generation;
    const qint64 expected = columns * rows * Rainfall::sampleBytes(metric);
    // Allow a small JSON error body too. Do not accumulate an unbounded reply.
    const qint64 buffer_limit = std::max<qint64>(expected, 65536) + 1;
    reply->setReadBufferSize(buffer_limit);
    connect(reply, &QNetworkReply::readyRead, this, [reply, buffer_limit] {
        if (reply->bytesAvailable() >= buffer_limit) reply->abort();
    });
    const QPointer<QNetworkReply> guarded(reply);
    QTimer::singleShot(90000, this, [guarded] {
        if (guarded && !guarded->isFinished()) guarded->abort();
    });
    connect(reply, &QNetworkReply::finished, this,
            [this, reply, attempt, expected, mime, callback = std::move(callback)] {
        if (raster_reply != reply || attempt != generation) {
            reply->deleteLater();
            return;
        }
        raster_reply.clear();
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const auto type = reply->rawHeader("Content-Type").split(';').first().trimmed().toLower();
        RasterReply result;
        const QByteArray bytes = reply->readAll();
        if (reply->error() != QNetworkReply::NoError || status != 200) {
            result.error = QJsonDocument::fromJson(bytes).object().value(QStringLiteral("error")).toString();
            if (result.error.isEmpty()) result.error = reply->errorString();
            if (status > 0) result.error = tr("HTTP %1: %2").arg(status).arg(result.error);
            if (result.error.isEmpty()) result.error = tr("Hydrology request failed.");
        } else if (type != mime || bytes.size() != expected) {
            result.error = tr("Invalid Hydrology raster response.");
        } else {
            result.bytes = bytes;
        }
        reply->deleteLater();
        if (callback) callback(std::move(result));
    });
    return true;
}

void HydrologyServerClient::cancelRasterWindow()
{
    QNetworkReply *reply = this->raster_reply.data();
    if (reply == nullptr) return;
    this->raster_reply.clear();
    reply->abort();
}
