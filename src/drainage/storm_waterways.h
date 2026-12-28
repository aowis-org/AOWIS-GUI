#pragma once

#include "drainage/drainage_style.h"
#include "drainage/rainfall_area_selection.h"
#include "drainage/rainfall_depth_raster.h"
#include "services/hydrology_server_client.h"

#include <QJsonObject>
#include <QObject>
#include <QString>
#include <QTimer>

#include <cstddef>
#include <optional>
#include <vector>

class StormStore;

// The streams of a calculated terrain that matter at the shown scale, for
// drawing where they flow. Zoomed out only large rivers are read, zoomed in
// also small ones. The server finds them; this asks again when the map has
// moved out of what was read or its scale has changed. It remembers what was
// read last, so that going back to a view needs no server.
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
    // How much is remembered: views, and points of all their lines together,
    // which take 24 bytes each.
    static constexpr std::size_t RememberedViews = 12;
    static constexpr std::size_t RememberedPoints = 1500000;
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
    const std::vector<Line> &lines() const { return shown().lines; }
    // Another one whenever the lines are.
    quint64 revision() const { return shown().revision; }
    // Streams with less upstream area are not among them, in km². 0 before
    // the first ones have arrived.
    double minimumArea() const { return shown().minimum_area; }
    // What minimumArea() usually is at this scale. The size of the drawn lines
    // refers to this, so that a river looks the same with every detail.
    double usualArea() const { return shown().usual_area; }
    // Smaller streams would not be real, whatever the detail is.
    bool smallest() const { return minimumArea() > 0.0 && minimumArea() < 1.001 * smallestArea(); }
    // The last attempt failed; it is repeated.
    const QString &error() const { return this->failure; }
    // An answer of the server is awaited or arriving.
    bool loading() const { return this->reading; }
    // Once for each terrain from before servers had an index of its streams, the
    // server has to make that first. In percent; empty when it does not.
    std::optional<int> preparedPercent() const { return this->prepared_percent; }
    // How much of it has arrived. Empty while the server is still looking for
    // the streams, and when it does not say how much there will be.
    std::optional<int> loadedPercent() const { return this->loaded_percent; }
    // Some of the answer has arrived.
    bool receiving() const { return this->reading && this->answering; }
    // The lines are those for the map as it was last told to follow().
    bool upToDate() const
    {
        return this->showing && (!this->wanted || covers(this->remembered.front(), *this->wanted));
    }

signals:
    void changed();
    // Only loading() and what is known about it, not the lines.
    void progressChanged();

private:
    // What was read for one view.
    struct Loaded
    {
        QString job_id;
        // With a margin around the map.
        View area;
        // The upstream area that was asked for, in km².
        double asked_area = 0.0;
        std::vector<Line> lines;
        std::size_t points = 0;
        quint64 revision = 0;
        double minimum_area = 0.0;
        double usual_area = 0.0;
        // limitPoints() has left out some.
        bool limited = false;
    };

    const Loaded &shown() const;
    // What the terrain data can show, in km².
    double smallestArea() const;
    // To be asked for at this scale, in km².
    double wantedArea(double metres_per_pixel, int detail) const;
    bool covers(const Loaded &loaded, const View &view) const;
    // Shows what is remembered for the wanted view.
    bool recall();
    void remember(Loaded loaded);
    void read();
    void readLines();
    // Lets the server make its index of the streams, or asks how far it is.
    void prepare(bool start);
    void followPreparation(const HydrologyServerClient::JsonReply &reply);
    void fail(const QString &message);
    void progress(qint64 received, qint64 total);
    void receive(const QJsonObject &answer, const View &asked, double asked_area);
    // Leaves out the smallest streams until those that the usual detail does
    // not show have no more points than this.
    static void limitPoints(Loaded &loaded, std::size_t additional);

    HydrologyServerClient *client;
    StormStore *storms;
    QString job_id;
    Rainfall::DepthGeometry grid;
    // The last one used first, also those of other terrains. While showing, the
    // first one is shown.
    std::vector<Loaded> remembered;
    bool showing = false;
    // Without lines, for when nothing is shown.
    Loaded nothing;
    quint64 last_revision = 0;
    int detail = DrainageStyle::DefaultWaterwayDetail;
    std::optional<View> wanted;
    // The terrain that needs no preparation any more.
    QString prepared_job;
    std::optional<int> prepared_percent;
    QTimer preparation_poll;
    QString failure;
    bool reading = false;
    bool answering = false;
    std::optional<int> loaded_percent;
    QTimer delay;
    // Before the next request, in milliseconds. Grows after failures.
    int pause = 0;
    quint64 generation = 0;
};
