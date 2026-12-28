#include "drainage/storm_waterways.h"

#include "drainage/storm_store.h"

#include <QJsonArray>
#include <QPointer>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace
{
constexpr int ReadDelayMilliseconds = 150;
constexpr int FirstRetryMilliseconds = 3000;
constexpr int SlowestRetryMilliseconds = 60000;
constexpr int FirstPollMilliseconds = 100;
constexpr int SlowestPollMilliseconds = 500;
constexpr int StillVerifying = 503;
// Streams about this far apart leave room for arrows. That is the usual detail.
constexpr double SpacingPixels = 60.0;
// Below this the terrain data shows no real streams.
constexpr double SmallestAreaKm2 = 0.05;
constexpr double SmallestAreaCells = 30.0;
constexpr double TolerancePixels = 1.0;
// Read again when the scale has changed by more than this.
constexpr double ScaleChange = 1.6;
constexpr double Margin = 0.3;
constexpr double MetresPerDegree = 111195.08;

// The part of a view that lies on the terrain; empty beside it.
std::optional<StormWaterways::View> onTerrain(StormWaterways::View view, const Rainfall::DepthGeometry &grid)
{
    view.west = std::max(view.west, grid.west);
    view.east = std::min(view.east, grid.east());
    view.south = std::max(view.south, grid.south());
    view.north = std::min(view.north, grid.north);
    if (!(view.west < view.east) || !(view.south < view.north))
        return std::nullopt;
    return view;
}
}

StormWaterways::StormWaterways(HydrologyServerClient *client, StormStore *storms, QObject *parent)
    : QObject(parent), client(client), storms(storms), pause(ReadDelayMilliseconds)
{
    this->delay.setSingleShot(true);
    connect(&this->delay, &QTimer::timeout, this, &StormWaterways::read);
    this->preparation_poll.setSingleShot(true);
    connect(&this->preparation_poll, &QTimer::timeout, this, [this] { prepare(false); });
    connect(client, &HydrologyServerClient::connectionReset, this, [this]
    {
        // Another server can have other rivers.
        this->prepared_job.clear();
        clear();
        this->remembered.clear();
    });
}

bool StormWaterways::supported() const
{
    return this->client->capabilities().value(QStringLiteral("waterways")).toBool();
}

void StormWaterways::setTerrain(const QString &job_id, const Rainfall::DepthGeometry &grid)
{
    clear();
    this->job_id = job_id;
    this->grid = grid;
}

void StormWaterways::clear()
{
    ++this->generation;
    this->delay.stop();
    this->preparation_poll.stop();
    this->prepared_percent.reset();
    this->reading = false;
    this->job_id.clear();
    this->showing = false;
    this->nothing.revision = ++this->last_revision;
    this->wanted.reset();
    this->failure.clear();
    this->pause = ReadDelayMilliseconds;
    emit changed();
}

const StormWaterways::Loaded &StormWaterways::shown() const
{
    return this->showing ? this->remembered.front() : this->nothing;
}

double StormWaterways::smallestArea() const
{
    const double middle = (this->grid.north + this->grid.south()) * 0.5;
    const double cell_km2 = this->grid.step_lon * std::cos(middle * std::numbers::pi / 180.0)
        * this->grid.step_lat * std::pow(MetresPerDegree / 1000.0, 2);
    return std::max(SmallestAreaKm2, SmallestAreaCells * cell_km2);
}

double StormWaterways::wantedArea(double metres_per_pixel, int detail) const
{
    return std::max(smallestArea(), std::pow(SpacingPixels * metres_per_pixel / 1000.0, 2)
                                        * DrainageStyle::waterwayAreaFactor(detail));
}

bool StormWaterways::covers(const Loaded &loaded, const View &view) const
{
    const View &area = loaded.area;
    return loaded.job_id == this->job_id && loaded.asked_area == wantedArea(area.metres_per_pixel, this->detail)
        && (!loaded.limited || area.additional_points >= view.additional_points)
        && area.west <= view.west && area.east >= view.east
        && area.south <= view.south && area.north >= view.north
        && view.metres_per_pixel < area.metres_per_pixel * ScaleChange
        && view.metres_per_pixel * ScaleChange > area.metres_per_pixel;
}

void StormWaterways::follow(const View &view)
{
    if (this->job_id.isEmpty() || !(view.metres_per_pixel > 0.0) || !supported())
        return;
    this->wanted = onTerrain(view, this->grid);
    if (this->wanted && !upToDate() && !recall() && !this->reading && !this->delay.isActive())
        this->delay.start(this->pause);
}

bool StormWaterways::recall()
{
    // The one whose scale fits best.
    std::vector<Loaded>::iterator best = this->remembered.end();
    const auto difference = [this](const Loaded &loaded)
    { return std::abs(std::log(loaded.area.metres_per_pixel / this->wanted->metres_per_pixel)); };
    for (std::vector<Loaded>::iterator loaded = this->remembered.begin(); loaded != this->remembered.end(); ++loaded)
        if (covers(*loaded, *this->wanted)
            && (best == this->remembered.end() || difference(*loaded) < difference(*best)))
            best = loaded;
    if (best == this->remembered.end())
        return false;
    std::rotate(this->remembered.begin(), best, best + 1);
    this->showing = true;
    this->failure.clear();
    this->pause = ReadDelayMilliseconds;
    // Not from within the drawing of a frame.
    QTimer::singleShot(0, this, &StormWaterways::changed);
    return true;
}

void StormWaterways::remember(Loaded loaded)
{
    // The map can have gone back to a remembered view while this one was read.
    const bool behind = this->wanted && upToDate() && !covers(loaded, *this->wanted);
    this->remembered.insert(this->remembered.begin() + (behind ? 1 : 0), std::move(loaded));
    this->showing = true;
    std::size_t points = 0;
    std::size_t kept = 0;
    for (const Loaded &each : this->remembered)
    {
        points += each.points;
        if (kept > 0 && (kept == RememberedViews || points > RememberedPoints))
            break;
        ++kept;
    }
    this->remembered.erase(this->remembered.begin() + std::ptrdiff_t(kept), this->remembered.end());
}

void StormWaterways::read()
{
    if (!this->wanted || upToDate() || this->reading)
        return;
    if (this->prepared_job != this->job_id
        && this->client->capabilities().value(QStringLiteral("waterway_index")).toBool())
        prepare(true);
    else
        readLines();
}

void StormWaterways::prepare(bool start)
{
    this->reading = true;
    this->answering = false;
    this->loaded_percent.reset();
    if (start)
        this->preparation_poll.setInterval(FirstPollMilliseconds);
    const QPointer<StormWaterways> self(this);
    this->storms->send(start ? StormStore::Method::Post : StormStore::Method::Get,
        QStringLiteral("/v1/jobs/%1/waterways/index").arg(this->job_id), {},
        [self, asked = this->generation](const StormStore::Reply &reply)
        {
            if (self && self->generation == asked)
                self->followPreparation(reply);
        });
    if (start && this->reading)
        emit progressChanged();
}

void StormWaterways::followPreparation(const HydrologyServerClient::JsonReply &reply)
{
    const QString state = reply.object.value(QStringLiteral("state")).toString();
    if (reply.ok() && (state == QStringLiteral("queued") || state == QStringLiteral("running")))
    {
        this->prepared_percent = int(std::clamp(
            reply.object.value(QStringLiteral("progress")).toDouble() * 100.0, 0.0, 100.0));
        this->preparation_poll.start();
        this->preparation_poll.setInterval(std::min(this->preparation_poll.interval() * 2, SlowestPollMilliseconds));
        emit progressChanged();
        return;
    }
    this->prepared_percent.reset();
    this->reading = false;
    if (reply.status == 0 || reply.status == StillVerifying)
    {
        // Reading would fail as well.
        fail(reply.error);
        return;
    }
    // If the server could not do it, it still finds the rivers, only slower.
    this->prepared_job = this->job_id;
    if (this->wanted && !upToDate())
        readLines();
    else
        emit progressChanged();
}

void StormWaterways::fail(const QString &message)
{
    this->failure = message;
    this->pause = std::clamp(this->pause * 2, FirstRetryMilliseconds, SlowestRetryMilliseconds);
    // The next frame asks again if that is needed.
    emit changed();
}

void StormWaterways::readLines()
{
    View area = *this->wanted;
    const double across = (area.east - area.west) * Margin;
    const double along = (area.north - area.south) * Margin;
    area.west -= across;
    area.east += across;
    area.south -= along;
    area.north += along;
    area = onTerrain(area, this->grid).value_or(*this->wanted);

    const double minimum_km2 = wantedArea(area.metres_per_pixel, this->detail);
    const auto number = [](double value) { return QString::number(value, 'g', 12); };
    const QString path = QStringLiteral("/v1/jobs/%1/waterways?west=%2&south=%3&east=%4&north=%5"
                                        "&min_upstream_area_km2=%6&tolerance_m=%7")
        .arg(this->job_id, number(area.west), number(area.south), number(area.east), number(area.north),
             number(minimum_km2), number(TolerancePixels * area.metres_per_pixel));
    this->reading = true;
    this->answering = false;
    this->loaded_percent.reset();
    const QPointer<StormWaterways> self(this);
    this->storms->send(StormStore::Method::Get, path, {},
        [self, area, minimum_km2, asked = this->generation](const StormStore::Reply &reply)
        {
            if (!self || self->generation != asked)
                return;
            self->reading = false;
            if (!reply.ok())
            {
                self->fail(reply.error);
                return;
            }
            self->pause = ReadDelayMilliseconds;
            self->receive(reply.object, area, minimum_km2);
            // The next frame asks again if that is needed.
            emit self->changed();
        },
        [self, asked = this->generation](qint64 received, qint64 total)
        {
            if (self && self->generation == asked)
                self->progress(received, total);
        });
    // Sending can have failed at once.
    if (this->reading)
        emit progressChanged();
}

void StormWaterways::progress(qint64 received, qint64 total)
{
    if (received <= 0)
        return;
    const std::optional<int> percent = total > 0
        ? std::optional<int>(int(std::clamp<qint64>(received * 100 / total, 0, 100))) : std::nullopt;
    if (this->answering && this->loaded_percent == percent)
        return;
    this->answering = true;
    this->loaded_percent = percent;
    emit progressChanged();
}

void StormWaterways::receive(const QJsonObject &answer, const View &asked, double asked_area)
{
    this->failure.clear();
    Loaded loaded;
    loaded.job_id = this->job_id;
    loaded.area = asked;
    loaded.asked_area = asked_area;
    loaded.revision = ++this->last_revision;
    loaded.minimum_area = answer.value(QStringLiteral("min_upstream_area_km2")).toDouble();
    loaded.usual_area = wantedArea(asked.metres_per_pixel, DrainageStyle::DefaultWaterwayDetail);
    const QJsonArray lines = answer.value(QStringLiteral("lines")).toArray();
    loaded.lines.reserve(std::size_t(lines.size()));
    for (const QJsonValue &value : lines)
    {
        const QJsonArray points = value.toArray();
        Line line;
        line.points.reserve(std::size_t(points.size()));
        line.upstream_area.reserve(std::size_t(points.size()));
        for (const QJsonValue &entry : points)
        {
            const QJsonArray point = entry.toArray();
            const RainfallArea::Point position{point.at(0).toDouble(), point.at(1).toDouble()};
            if (point.size() != 3 || !RainfallArea::validPoint(position))
                continue;
            line.points.push_back(position);
            line.upstream_area.push_back(point.at(2).toDouble());
        }
        if (line.points.size() >= 2)
            loaded.lines.push_back(std::move(line));
    }
    limitPoints(loaded, asked.additional_points);
    for (const Line &line : loaded.lines)
        loaded.points += line.points.size();
    remember(std::move(loaded));
}

void StormWaterways::limitPoints(Loaded &loaded, std::size_t additional)
{
    // Areas grow downstream: the first point of a line with at least this much.
    const auto firstOf = [](const Line &line, double area)
    {
        return std::lower_bound(line.upstream_area.cbegin(), line.upstream_area.cend(), area)
            - line.upstream_area.cbegin();
    };
    const auto tooMany = [&loaded, &firstOf, additional]
    {
        std::size_t points = 0;
        for (const Line &line : loaded.lines)
            points += std::size_t(std::max<std::ptrdiff_t>(
                0, firstOf(line, loaded.usual_area) - firstOf(line, loaded.minimum_area) - 1));
        return points > additional;
    };
    // In steps like those of the slider.
    while (loaded.minimum_area > 0.0 && loaded.minimum_area < loaded.usual_area && tooMany())
    {
        loaded.minimum_area = std::min(std::numbers::sqrt2 * loaded.minimum_area, loaded.usual_area);
        loaded.limited = true;
    }
    if (!loaded.limited)
        return;
    for (Line &line : loaded.lines)
    {
        const auto first = firstOf(line, loaded.minimum_area);
        line.points.erase(line.points.begin(), line.points.begin() + first);
        line.upstream_area.erase(line.upstream_area.begin(), line.upstream_area.begin() + first);
    }
    std::erase_if(loaded.lines, [](const Line &line) { return line.points.size() < 2; });
}
