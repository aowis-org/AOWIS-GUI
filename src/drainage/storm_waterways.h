#pragma once

#include "drainage/drainage_style.h"
#include "drainage/rainfall_area_selection.h"
#include "drainage/rainfall_depth_raster.h"

#include <QJsonObject>
#include <QObject>
#include <QString>
#include <QTimer>

#include <cstddef>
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
    // How many points of lines more detail can add to a view, those around the
    // screen included. The graphics card draws them; this limits its memory and
    // the time until the globe knows the heights of new lines.
    static constexpr std::size_t AdditionalPoints = 200000;
    struct View
    {
        double west = 0.0;
        double south = 0.0;
        double east = 0.0;
        double north = 0.0;
        double metres_per_pixel = 0.0;
        std::size_t additional_points = AdditionalPoints;
    };

    StormWaterways(HydrologyServerClient *client, StormStore *storms, QObject *parent = nullptr);

    // Older servers cannot find them.
    bool supported() const;
    // The terrain whose waterways are wanted.
    void setTerrain(const QString &job_id, const Rainfall::DepthGeometry &grid);
    void clear();
    // One of DrainageStyle's steps. The next follow() reads again if other
    // streams follow from that.
    void setDetail(int detail) { this->detail = detail; }
    // Called for every frame: cheap unless something has to be read, which
    // happens shortly after the map stops moving.
    void follow(const View &view);

    // Largest first. Those of the previous view stay until the next arrive.
    const std::vector<Line> &lines() const { return this->found; }
    // Another one whenever the lines are.
    quint64 revision() const { return this->found_revision; }
    // Streams with less upstream area are not among them, in km². 0 before
    // the first ones have arrived.
    double minimumArea() const { return this->minimum_area; }
    // What minimumArea() usually is at this scale. The size of the drawn lines
    // refers to this, so that a river looks the same with every detail.
    double usualArea() const { return this->usual_area; }
    // Smaller streams would not be real, whatever the detail is.
    bool smallest() const { return this->minimum_area > 0.0 && this->minimum_area < 1.001 * smallestArea(); }
    // The last attempt failed; it is repeated.
    const QString &error() const { return this->failure; }
    // An answer of the server is awaited or arriving.
    bool loading() const { return this->reading; }
    // How much of it has arrived. Empty while the server is still looking for
    // the streams, and when it does not say how much there will be.
    std::optional<int> loadedPercent() const { return this->loaded_percent; }
    // Some of the answer has arrived.
    bool receiving() const { return this->reading && this->answering; }
    // The lines are those for the map as it was last told to follow().
    bool upToDate() const { return this->loaded && (!this->wanted || covers(*this->wanted)); }

signals:
    void changed();
    // Only loading() and what is known about it, not the lines.
    void progressChanged();

private:
    // What the terrain data can show, in km².
    double smallestArea() const;
    // To be asked for at this scale, in km².
    double wantedArea(double metres_per_pixel, int detail) const;
    bool covers(const View &view) const;
    void read();
    void progress(qint64 received, qint64 total);
    void receive(const QJsonObject &answer, const View &asked);
    // Leaves out the smallest streams until those that the usual detail does
    // not show have no more points than this.
    void limitPoints(std::size_t additional);

    HydrologyServerClient *client;
    StormStore *storms;
    QString job_id;
    Rainfall::DepthGeometry grid;
    std::vector<Line> found;
    quint64 found_revision = 0;
    double minimum_area = 0.0;
    double usual_area = 0.0;
    int detail = DrainageStyle::DefaultWaterwayDetail;
    // The area that the lines were asked for with, in km².
    double asked_area = 0.0;
    // limitPoints() has left out some.
    bool limited = false;
    // What the lines were read for, with a margin around the map.
    std::optional<View> loaded;
    std::optional<View> wanted;
    QString failure;
    bool reading = false;
    bool answering = false;
    std::optional<int> loaded_percent;
    QTimer delay;
    // Before the next request, in milliseconds. Grows after failures.
    int pause = 0;
    quint64 generation = 0;
};
