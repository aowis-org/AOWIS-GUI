#include "drainage/storm_waterways.h"

#include "drainage/storm_store.h"
#include "services/hydrology_server_client.h"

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
    connect(client, &HydrologyServerClient::connectionReset, this, &StormWaterways::clear);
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
    this->reading = false;
    this->job_id.clear();
    this->found.clear();
    ++this->found_revision;
    this->minimum_area = 0.0;
    this->usual_area = 0.0;
    this->loaded.reset();
    this->wanted.reset();
    this->failure.clear();
    this->pause = ReadDelayMilliseconds;
    emit changed();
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

bool StormWaterways::covers(const View &view) const
{
    return this->loaded && this->asked_area == wantedArea(this->loaded->metres_per_pixel, this->detail)
        && (!this->limited || this->loaded->additional_points >= view.additional_points)
        && this->loaded->west <= view.west && this->loaded->east >= view.east
        && this->loaded->south <= view.south && this->loaded->north >= view.north
        && view.metres_per_pixel < this->loaded->metres_per_pixel * ScaleChange
        && view.metres_per_pixel * ScaleChange > this->loaded->metres_per_pixel;
}

void StormWaterways::follow(const View &view)
{
    if (this->job_id.isEmpty() || !(view.metres_per_pixel > 0.0) || !supported())
        return;
    this->wanted = onTerrain(view, this->grid);
    if (this->wanted && !covers(*this->wanted) && !this->reading && !this->delay.isActive())
        this->delay.start(this->pause);
}

void StormWaterways::read()
{
    if (!this->wanted || covers(*this->wanted) || this->reading)
        return;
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
            if (reply.ok())
            {
                self->pause = ReadDelayMilliseconds;
                self->asked_area = minimum_km2;
                self->receive(reply.object, area);
            }
            else
            {
                self->failure = reply.error;
                self->pause = std::clamp(self->pause * 2, FirstRetryMilliseconds, SlowestRetryMilliseconds);
            }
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

void StormWaterways::receive(const QJsonObject &answer, const View &asked)
{
    this->failure.clear();
    this->loaded = asked;
    this->minimum_area = answer.value(QStringLiteral("min_upstream_area_km2")).toDouble();
    this->usual_area = wantedArea(asked.metres_per_pixel, DrainageStyle::DefaultWaterwayDetail);
    this->found.clear();
    ++this->found_revision;
    const QJsonArray lines = answer.value(QStringLiteral("lines")).toArray();
    this->found.reserve(std::size_t(lines.size()));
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
            this->found.push_back(std::move(line));
    }
    limitPoints(asked.additional_points);
}

void StormWaterways::limitPoints(std::size_t additional)
{
    // Areas grow downstream: the first point of a line with at least this much.
    const auto firstOf = [](const Line &line, double area)
    {
        return std::lower_bound(line.upstream_area.cbegin(), line.upstream_area.cend(), area)
            - line.upstream_area.cbegin();
    };
    const auto tooMany = [this, &firstOf, additional]
    {
        std::size_t points = 0;
        for (const Line &line : this->found)
            points += std::size_t(std::max<std::ptrdiff_t>(
                0, firstOf(line, this->usual_area) - firstOf(line, this->minimum_area) - 1));
        return points > additional;
    };
    this->limited = false;
    // In steps like those of the slider.
    while (this->minimum_area > 0.0 && this->minimum_area < this->usual_area && tooMany())
    {
        this->minimum_area = std::min(std::numbers::sqrt2 * this->minimum_area, this->usual_area);
        this->limited = true;
    }
    if (!this->limited)
        return;
    for (Line &line : this->found)
    {
        const auto first = firstOf(line, this->minimum_area);
        line.points.erase(line.points.begin(), line.points.begin() + first);
        line.upstream_area.erase(line.upstream_area.begin(), line.upstream_area.begin() + first);
    }
    std::erase_if(this->found, [](const Line &line) { return line.points.size() < 2; });
}
