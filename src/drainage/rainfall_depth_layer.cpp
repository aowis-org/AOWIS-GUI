#include "drainage/rainfall_depth_layer.h"
#include <QTimer>
#include <limits>

namespace
{
int dimension(const QJsonObject &object, const QString &name)
{
    const double n = object.value(name).toDouble(-1);
    if (!std::isfinite(n) || n < 1 || n > std::numeric_limits<int>::max() || std::floor(n) != n)
        return 0;
    return int(n);
}
double number(const QJsonObject &object, const QString &name)
{
    return object.value(name).toDouble(std::numeric_limits<double>::quiet_NaN());
}
}

RainfallDepthLayer::RainfallDepthLayer(HydrologyServerClient *client, QObject *parent)
    : QObject(parent), client(client)
{
    connect(client, &HydrologyServerClient::connectionReset, this, [this] {
        if (current_state == State::Loading)
            fail(tr("Hydrology connection changed during raster download."));
    });
}

void RainfallDepthLayer::clear()
{
    if (current_state == State::Empty) return;
    ++generation;
    if (current_state == State::Loading) client->cancelRasterWindow();
    current_state = State::Empty;
    data.reset();
    job.clear();
    scenario.clear();
    failure.clear();
    received_cells = 0;
    emit changed();
}

void RainfallDepthLayer::load(const RainfallSimulation::Result &result, Rainfall::RasterMetric metric)
{
    clear();
    current_metric = metric;
    job = result.job_id;
    scenario = result.scenario_id;
    endpoint = result.endpoint;
    if (metric == Rainfall::RasterMetric::Downstream || job.isEmpty() || scenario.isEmpty() ||
        (metric == Rainfall::RasterMetric::StandingDepth && !result.depthAvailable()) ||
        endpoint.isEmpty() || endpoint != client->endpoint()) {
        fail(tr("Raster result is unavailable on the active Hydrology connection."));
        return;
    }
    const auto &terrain = result.terrain;
    const Rainfall::DepthGeometry geometry{
        dimension(terrain, QStringLiteral("columns")), dimension(terrain, QStringLiteral("rows")),
        number(terrain, QStringLiteral("west")), number(terrain, QStringLiteral("north")),
        number(terrain, QStringLiteral("step_lon_deg")), number(terrain, QStringLiteral("step_lat_deg"))};
    if (!geometry.valid() || terrain.value(QStringLiteral("horizontal_crs")).toString() != QStringLiteral("EPSG:4326") ||
        (metric == Rainfall::RasterMetric::StandingDepth &&
         (dimension(result.inundation, QStringLiteral("columns")) != geometry.columns ||
          dimension(result.inundation, QStringLiteral("rows")) != geometry.rows))) {
        fail(tr("Invalid or inconsistent raster geometry."));
        return;
    }
    try {
        data = std::make_unique<Rainfall::DepthRaster>(geometry);
    } catch (const std::exception &) {
        fail(tr("Not enough memory to display the raster."));
        return;
    }
    x = y = 0;
    received_cells = 0;
    current_state = State::Loading;
    emit changed();
    requestNext();
}

void RainfallDepthLayer::cancel()
{
    if (current_state == State::Loading) fail(tr("Raster download canceled."));
}

void RainfallDepthLayer::fail(const QString &message)
{
    ++generation;
    if (current_state == State::Loading) client->cancelRasterWindow();
    data.reset();
    current_state = State::Failed;
    failure = message;
    emit changed();
}

int RainfallDepthLayer::progressPercent() const
{
    if (!data) return 0;
    const auto &g = data->geometry();
    return int(100.0 * double(received_cells) / (double(g.columns) * g.rows));
}

void RainfallDepthLayer::requestNext()
{
    if (current_state != State::Loading || !data) return;
    if (client->endpoint() != endpoint) {
        fail(tr("Hydrology connection changed during raster download."));
        return;
    }
    const auto w = Rainfall::nextWindow(data->geometry(), x, y);
    const auto attempt = generation;
    const QPointer<RainfallDepthLayer> self(this);
    if (!client->requestRasterWindow(current_metric, job, scenario, w.x, w.y, w.width, w.height,
            [self, attempt, w](HydrologyServerClient::RasterReply reply) {
        if (!self || self->generation != attempt || self->current_state != State::Loading) return;
        if (!reply.ok()) {
            self->fail(reply.error);
            return;
        }
        auto &raster = *self->data;
        if (!raster.write(w, reply.bytes.constData(), std::size_t(reply.bytes.size()), self->current_metric)) {
            self->fail(tr("Invalid raster samples."));
            return;
        }
        self->received_cells += quint64(w.width) * w.height;
        self->x += w.width;
        if (self->x == raster.geometry().columns) {
            self->x = 0;
            self->y += w.height;
        }
        if (self->y == raster.geometry().rows) {
            try {
                if (!raster.seal()) {
                    self->fail(tr("Incomplete raster."));
                    return;
                }
            } catch (const std::exception &) {
                self->fail(tr("Not enough memory to display the raster."));
                return;
            }
            self->current_state = State::Ready;
            emit self->changed();
        } else {
            emit self->changed();
            QTimer::singleShot(0, self.data(), [self, attempt] {
                if (self && self->generation == attempt) self->requestNext();
            });
        }
    })) fail(tr("Could not request the raster."));
}
