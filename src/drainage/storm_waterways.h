#pragma once

#include "drainage/rainfall_area_selection.h"
#include "drainage/rainfall_depth_raster.h"

#include <QJsonObject>
#include <QObject>
#include <QString>
#include <QTimer>

#include <optional>
#include <vector>

class HydrologyServerClient;
class StormStore;

// The streams of a calculated terrain that matter at the shown scale, for
// drawing where they flow. Zoomed out only large rivers are read, zoomed in
// also small ones. The server finds them; this asks again when the map has
// moved out of what was read or its scale has changed.
class StormWaterways final : public QObject
{
    Q_OBJECT
public:
    struct Line
    {
        // Downstream.
        std::vector<RainfallArea::Point> points;
        // At each point, in km².
        std::vector<double> upstream_area;
    };
    struct View
    {
        double west = 0.0;
        double south = 0.0;
        double east = 0.0;
        double north = 0.0;
        double metres_per_pixel = 0.0;
    };

    StormWaterways(HydrologyServerClient *client, StormStore *storms, QObject *parent = nullptr);

    // Older servers cannot find them.
    bool supported() const;
    // The terrain whose waterways are wanted.
    void setTerrain(const QString &job_id, const Rainfall::DepthGeometry &grid);
    void clear();
    // Called for every frame: cheap unless something has to be read, which
    // happens shortly after the map stops moving.
    void follow(const View &view);

    // Largest first. Those of the previous view stay until the next arrive.
    const std::vector<Line> &lines() const { return this->found; }
    // Another one whenever the lines are.
    quint64 revision() const { return this->found_revision; }
    // Streams with less upstream area are not among them, in km².
    double minimumArea() const { return this->minimum_area; }
    // The last attempt failed; it is repeated.
    const QString &error() const { return this->failure; }

signals:
    void changed();

private:
    bool covers(const View &view) const;
    void read();
    void receive(const QJsonObject &answer, const View &asked);

    HydrologyServerClient *client;
    StormStore *storms;
    QString job_id;
    Rainfall::DepthGeometry grid;
    std::vector<Line> found;
    quint64 found_revision = 0;
    double minimum_area = 0.0;
    // What the lines were read for, with a margin around the map.
    std::optional<View> loaded;
    std::optional<View> wanted;
    QString failure;
    bool reading = false;
    QTimer delay;
    // Before the next request, in milliseconds. Grows after failures.
    int pause = 0;
    quint64 generation = 0;
};
