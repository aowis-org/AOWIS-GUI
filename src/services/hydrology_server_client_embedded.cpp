#include "services/hydrology_server_client.h"

// The part of the client that differs when Hydrology is in this application.
#ifdef AOWIS_STANDALONE_HYDROLOGY_ENABLED
#include "services/embedded_hydrology.h"
#include "services/hydrology_request.h"

#include <QJsonDocument>

#include <utility>

namespace
{
EmbeddedHydrology::Method apiMethod(HydrologyServerClient::Method method)
{
    using Method = HydrologyServerClient::Method;
    switch (method) {
    case Method::Get: break;
    case Method::Post: return EmbeddedHydrology::Method::Post;
    case Method::Patch: return EmbeddedHydrology::Method::Patch;
    case Method::Delete: return EmbeddedHydrology::Method::Delete;
    }
    return EmbeddedHydrology::Method::Get;
}
}

HydrologyServerClient::HydrologyServerClient(QObject *parent) : QObject(parent) {}

void HydrologyServerClient::stop()
{
    this->active = false;
    invalidateRequests();
}

void HydrologyServerClient::reconnect()
{
    invalidateRequests();
    report(State::Checking, {});
    if (!this->hydrology)
        this->hydrology = EmbeddedHydrology::instance();
    this->hydrology->whenReady(this,
        [this, attempt = this->generation](const QJsonObject &status, const QString &error)
        {
            if (!this->active || this->generation != attempt)
                return;
            if (!error.isEmpty())
            {
                report(State::Offline, error);
                return;
            }
            this->api_endpoint = QUrl(QStringLiteral("embedded:hydrology"));
            this->current_capabilities = status;
            report(State::Healthy, {});
        });
}

void HydrologyServerClient::invalidateRequests()
{
    ++this->generation;
    this->api_endpoint = QUrl();
    if (this->json_canceled) this->json_canceled->store(true);
    this->json_canceled.reset();
    cancelRasterWindow();
    emit connectionReset();
}

bool HydrologyServerClient::requestJson(Method method, const QString &path,
                                        const QJsonObject &body, JsonCallback callback,
                                        ProgressCallback)
{
    if (!this->active || this->api_endpoint.isEmpty() || this->json_canceled ||
        !HydrologyRequest::validPath(path))
        return false;
    const bool has_body = method == Method::Post || method == Method::Patch;
    this->json_canceled = std::make_shared<std::atomic_bool>(false);
    this->hydrology->send(apiMethod(method), QUrl(path),
        has_body ? QJsonDocument(body).toJson(QJsonDocument::Compact) : QByteArray(),
        this, this->json_canceled,
        [this, callback = std::move(callback)](const EmbeddedHydrology::Response &response)
        {
            this->json_canceled.reset();
            JsonReply result;
            result.status = response.status();
            result.object = response.json();
            if (result.status < 200 || result.status >= 300)
            {
                result.error = result.object.value(QStringLiteral("error")).toString();
                if (result.error.isEmpty()) result.error = tr("Hydrology request failed.");
            }
            else if (!response.isJson())
                result.error = tr("Invalid Hydrology JSON response.");
            if (callback) callback(std::move(result));
        });
    return true;
}

bool HydrologyServerClient::requestRasterWindow(Rainfall::RasterMetric metric,
    const QString &job, const QString &scenario,
    int x, int y, int width, int height, RasterCallback callback, int stride)
{
    const std::optional<HydrologyRequest::RasterWindow> window =
        HydrologyRequest::rasterWindow(metric, job, scenario, x, y, width, height, stride);
    if (!this->active || this->api_endpoint.isEmpty() || this->raster_canceled || !window)
        return false;
    QUrl target(window->path);
    target.setQuery(window->query);
    this->raster_canceled = std::make_shared<std::atomic_bool>(false);
    this->hydrology->send(EmbeddedHydrology::Method::Get, target, {}, this, this->raster_canceled,
        [this, mime = window->mime, bytes = window->bytes,
         callback = std::move(callback)](const EmbeddedHydrology::Response &response)
        {
            this->raster_canceled.reset();
            RasterReply result;
            if (response.status() != 200)
            {
                result.error = response.json().value(QStringLiteral("error")).toString();
                if (result.error.isEmpty()) result.error = tr("Hydrology request failed.");
            }
            else if (response.mime() != mime || response.bytes().size() != bytes)
                result.error = tr("Invalid Hydrology raster response.");
            else
                result.bytes = response.bytes();
            if (callback) callback(std::move(result));
        });
    return true;
}

void HydrologyServerClient::cancelRasterWindow()
{
    if (this->raster_canceled) this->raster_canceled->store(true);
    this->raster_canceled.reset();
}
#endif
