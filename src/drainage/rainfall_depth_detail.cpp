#include "drainage/rainfall_depth_detail.h"

#include "services/hydrology_server_client.h"

#include <QPointer>

#include <algorithm>
#include <cmath>
#include <exception>
#include <tuple>
#include <utility>

namespace
{
constexpr int ReadDelayMilliseconds = 80;
constexpr int FirstRetryMilliseconds = 3000;
constexpr int SlowestRetryMilliseconds = 60000;
// Read this much of the view beyond each of its edges, ...
constexpr double Margin = 0.5;
// ... and read again as soon as less than this is left of it, so that a slow
// pan never reaches the edge.
constexpr double Reserve = 0.2;

// The visible cells and margin times as many beyond each edge, within the result.
Rainfall::VisibleGrid withMargin(Rainfall::VisibleGrid cells, const Rainfall::DepthGeometry &grid, double margin)
{
    const double across = (cells.x1 - cells.x0) * margin;
    const double along = (cells.y1 - cells.y0) * margin;
    cells.x0 = std::max(0.0, cells.x0 - across);
    cells.x1 = std::min(double(grid.columns), cells.x1 + across);
    cells.y0 = std::max(0.0, cells.y0 - along);
    cells.y1 = std::min(double(grid.rows), cells.y1 + along);
    return cells;
}
}

bool Rainfall::DetailWindow::contains(const VisibleGrid &cells) const
{
    return cells.x0 >= double(this->blocks.x) * this->stride
        && cells.y0 >= double(this->blocks.y) * this->stride
        && cells.x1 <= double(this->blocks.x + this->blocks.width) * this->stride
        && cells.y1 <= double(this->blocks.y + this->blocks.height) * this->stride;
}

std::optional<Rainfall::DetailWindow> Rainfall::detailWindow(
    const DepthGeometry &result, int overview, const DepthView &view, std::int64_t maximum, double margin)
{
    const VisibleGrid cells = visibleGrid(result, view);
    if (overview <= 1 || maximum < 1 || !cells.valid())
        return std::nullopt;
    const double cell_height = screenY(view, result.north - result.step_lat) - screenY(view, result.north);
    const double cell_pixels = std::max(cells.dx, cell_height);
    DetailWindow window;
    while (window.stride < overview
           && ((cells.x1 - cells.x0) / window.stride * ((cells.y1 - cells.y0) / window.stride) > double(maximum)
               || cell_pixels * window.stride < 1.0))
        window.stride *= 2;
    if (window.stride >= overview)
        return std::nullopt;

    // Whole blocks counted from the corner of the result: they are the same
    // ones after a pan.
    const DepthGeometry all = overviewGeometry(result, window.stride);
    const VisibleGrid wide = withMargin(cells, result, margin);
    const auto range = [&window](double from, double to, int count)
    {
        // Two at least, for a quad between the nodes.
        const int first = std::clamp(int(std::floor(from / window.stride)), 0, std::max(0, count - 2));
        const int last = std::clamp(int(std::ceil(to / window.stride)), std::min(count, first + 2), count);
        return std::pair<int, int>(first, last - first);
    };
    std::tie(window.blocks.x, window.blocks.width) = range(wide.x0, wide.x1, all.columns);
    std::tie(window.blocks.y, window.blocks.height) = range(wide.y0, wide.y1, all.rows);
    return window;
}

RainfallDepthDetail::RainfallDepthDetail(HydrologyServerClient *client, QObject *parent)
    : QObject(parent), client(client), pause(ReadDelayMilliseconds)
{
    this->delay.setSingleShot(true);
    connect(&this->delay, &QTimer::timeout, this, [this]
    {
        this->waited = true;
        emit dueNow();
    });
}

void RainfallDepthDetail::setResult(const StormResult &result, Rainfall::RasterMetric metric,
                                    const Rainfall::DepthGeometry &grid, int overview)
{
    clear();
    this->job_id = result.job_id;
    this->scenario_id = result.scenario_id;
    this->metric = metric;
    this->grid = grid;
    this->overview = overview;
}

void RainfallDepthDetail::clear()
{
    stop();
    this->delay.stop();
    this->waited = false;
    this->pause = ReadDelayMilliseconds;
    this->overview = 1;
    this->wanted.reset();
    this->shown.reset();
    this->failure.clear();
}

// --- What the map shows ---------------------------------------------------------

void RainfallDepthDetail::follow(const Rainfall::DepthView &view, std::int64_t maximum_blocks)
{
    if (this->overview <= 1)
        return;
    const std::optional<Rainfall::DetailWindow> window =
        Rainfall::detailWindow(this->grid, this->overview, view, maximum_blocks, 0.0);
    if (!window)
    {
        // Zoomed out, or the result is out of sight.
        stop();
        this->waited = false;
        this->wanted.reset();
        this->shown.reset();
        return;
    }
    this->wanted = Wanted{view, maximum_blocks,
                          withMargin(Rainfall::visibleGrid(this->grid, view), this->grid, Reserve),
                          window->stride};
    if (missing() && !loading() && !this->delay.isActive())
        this->delay.start(this->pause);
}

bool RainfallDepthDetail::covers(const Rainfall::DetailWindow &window, const Rainfall::VisibleGrid &cells) const
{
    // Blocks reaching beyond the end of the map do not exist.
    const Rainfall::DepthGeometry all = Rainfall::overviewGeometry(this->grid, window.stride);
    Rainfall::VisibleGrid existing = cells;
    existing.x1 = std::min(existing.x1, double(all.columns) * window.stride);
    existing.y1 = std::min(existing.y1, double(all.rows) * window.stride);
    return window.contains(existing);
}

bool RainfallDepthDetail::missing() const
{
    // Finer than needed is fine too: the raster has its own overviews.
    return this->wanted
        && !(this->shown && this->shown_window.stride <= this->wanted->stride
             && covers(this->shown_window, this->wanted->cells));
}

bool RainfallDepthDetail::due() const
{
    return this->waited && !loading() && missing();
}

// --- Reading --------------------------------------------------------------------

void RainfallDepthDetail::load()
{
    if (!due())
        return;
    this->waited = false;
    const std::optional<Rainfall::DetailWindow> window = Rainfall::detailWindow(
        this->grid, this->overview, this->wanted->view, this->wanted->maximum_blocks, Margin);
    if (!window)
        return;
    Rainfall::DepthGeometry part = Rainfall::overviewGeometry(this->grid, window->stride);
    part.west += window->blocks.x * part.step_lon;
    part.north -= window->blocks.y * part.step_lat;
    part.columns = window->blocks.width;
    part.rows = window->blocks.height;
    try
    {
        this->reading = std::make_unique<Rainfall::DepthRaster>(part);
    }
    catch (const std::exception &)
    {
        fail(tr("Not enough memory."));
        return;
    }
    this->reading_window = *window;
    this->x = 0;
    this->y = 0;
    readNext();
}

void RainfallDepthDetail::stop()
{
    if (!loading())
        return;
    ++this->generation;
    this->client->cancelRasterWindow();
    this->reading.reset();
    this->waited = true;
}

void RainfallDepthDetail::readNext()
{
    const Rainfall::DepthWindow part = Rainfall::nextWindow(
        Rainfall::DepthGeometry{this->reading_window.blocks.width, this->reading_window.blocks.height},
        this->x, this->y);
    Rainfall::DepthWindow blocks = part;
    blocks.x += this->reading_window.blocks.x;
    blocks.y += this->reading_window.blocks.y;
    const Rainfall::DepthWindow cells = Rainfall::sourceWindow(this->grid, blocks, this->reading_window.stride);
    const QPointer<RainfallDepthDetail> self(this);
    const bool asked = this->client->requestRasterWindow(
        this->metric, this->job_id, this->scenario_id, cells.x, cells.y, cells.width, cells.height,
        [self, part, attempt = this->generation](HydrologyServerClient::RasterReply reply)
        {
            if (!self || self->generation != attempt)
                return;
            if (reply.ok())
                self->receive(part, reply.bytes);
            else
                self->fail(reply.error);
        }, this->reading_window.stride);
    if (!asked)
        fail(tr("Could not request the raster."));
}

void RainfallDepthDetail::receive(const Rainfall::DepthWindow &part, const QByteArray &bytes)
{
    if (!this->reading->write(part, bytes.constData(), std::size_t(bytes.size()), this->metric))
    {
        fail(tr("Invalid raster samples."));
        return;
    }
    this->x += part.width;
    if (this->x == this->reading_window.blocks.width)
    {
        this->x = 0;
        this->y += part.height;
    }
    if (this->y < this->reading_window.blocks.height)
    {
        // The map may have moved on to where this is of no use.
        if (this->wanted && this->reading_window.stride <= this->wanted->stride
            && covers(this->reading_window, Rainfall::visibleGrid(this->grid, this->wanted->view)))
        {
            readNext();
            return;
        }
        this->reading.reset();
        this->waited = true;
        emit changed();
        return;
    }
    try
    {
        if (!this->reading->seal(this->metric))
        {
            fail(tr("Invalid raster samples."));
            return;
        }
    }
    catch (const std::exception &)
    {
        fail(tr("Not enough memory."));
        return;
    }
    this->shown = std::move(this->reading);
    this->shown_window = this->reading_window;
    this->pause = ReadDelayMilliseconds;
    this->failure.clear();
    emit changed();
}

void RainfallDepthDetail::fail(const QString &message)
{
    ++this->generation;
    this->reading.reset();
    this->waited = false;
    this->failure = message;
    this->pause = std::clamp(this->pause * 2, FirstRetryMilliseconds, SlowestRetryMilliseconds);
    // The next frame asks again if that is needed.
    emit changed();
}
