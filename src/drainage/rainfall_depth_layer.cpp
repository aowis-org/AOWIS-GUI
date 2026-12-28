#include "drainage/rainfall_depth_layer.h"
#include "drainage/rainfall_result_geometry.h"
#include <QTimer>
#include <limits>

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
    this->block = 1;
    emit changed();
}

void RainfallDepthLayer::load(const StormResult &result, Rainfall::RasterMetric metric)
{
    clear();
    current_metric = metric;
    job = result.job_id;
    scenario = result.scenario_id;
    endpoint = result.endpoint;
    if (metric == Rainfall::RasterMetric::Downstream || Rainfall::isElevationMetric(metric) || job.isEmpty() || scenario.isEmpty() ||
        (metric == Rainfall::RasterMetric::StandingDepth && !result.depth_available) ||
        endpoint.isEmpty() || endpoint != client->endpoint()) {
        fail(tr("Raster result is unavailable on the active Hydrology connection."));
        return;
    }
    const auto geometry = Rainfall::nativeResultGeometry(result.terrain);
    if (!geometry) {
        fail(tr("Invalid or inconsistent raster geometry."));
        return;
    }
    try {
        this->source = *geometry;
        this->block = Rainfall::overviewStride(this->source);
        data = std::make_shared<Rainfall::DepthRaster>(
            Rainfall::overviewGeometry(this->source, this->block));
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
    if (current_state == State::Ready) return 100;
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
    const Rainfall::DepthWindow cells = Rainfall::sourceWindow(this->source, w, this->block);
    const auto attempt = generation;
    const QPointer<RainfallDepthLayer> self(this);
    if (!client->requestRasterWindow(current_metric, job, scenario, cells.x, cells.y, cells.width, cells.height,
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
                if (!raster.seal(self->current_metric)) {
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
    }, this->block)) fail(tr("Could not request the raster."));
}
