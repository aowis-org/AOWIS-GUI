#pragma once

#include "drainage/rainfall_depth_view.h"
#include "drainage/storm_result.h"

#include <QObject>
#include <QString>
#include <QTimer>

#include <memory>
#include <optional>

class HydrologyServerClient;

namespace Rainfall
{
// The part of a large result that is read more finely than its overview.
struct DetailWindow
{
    // Cells of the result per block, a power of two.
    int stride = 1;
    // In blocks of that size, from the north-west corner of the result.
    DepthWindow blocks;

    // Contains these cells of the result.
    bool contains(const VisibleGrid &cells) const;
};

// What to read for a view: the finest blocks of which at most maximum are in
// sight, but none smaller than a pixel, and margin times the view beyond each
// of its edges. Empty when the overview, in blocks of overview x overview
// cells, is as good.
std::optional<DetailWindow> detailWindow(const DepthGeometry &result, int overview,
                                         const DepthView &view, std::int64_t maximum, double margin);
}

// A result with more cells than fit into memory is shown as an overview. Where
// the map has been zoomed in further than that, this reads the visible part
// and its surroundings again in finer blocks, down to the single cell. The
// overview stays below it, for panning faster than the server answers.
//
// It shares the client's one raster request with the other readers. Therefore
// it only tells when it is due(), and StormResultView starts it.
class RainfallDepthDetail final : public QObject
{
    Q_OBJECT
public:
    explicit RainfallDepthDetail(HydrologyServerClient *client, QObject *parent = nullptr);

    // The quantity whose overview has been read, in blocks of overview x
    // overview cells of grid.
    void setResult(const StormResult &result, Rainfall::RasterMetric metric,
                   const Rainfall::DepthGeometry &grid, int overview);
    void clear();
    // Called for every frame: cheap unless something has to be read. That is
    // due shortly afterwards. About maximum_blocks are drawn at most.
    void follow(const Rainfall::DepthView &view, std::int64_t maximum_blocks);
    bool due() const;
    void load();
    bool loading() const { return this->reading != nullptr; }
    // Gives way to another reader; it becomes due again.
    void stop();

    // The finer part, or null. The previous one stays until the next has been
    // read. Its maximum is not that of the result.
    const Rainfall::DepthRaster *raster() const { return this->shown.get(); }
    // For other threads: stays as it is when another part is read.
    std::shared_ptr<const Rainfall::DepthRaster> sharedRaster() const { return this->shown; }
    // Cells of the result per cell of the raster, in each direction.
    int stride() const { return this->shown ? this->shown_window.stride : 0; }
    // The last attempt failed; it is repeated.
    const QString &error() const { return this->failure; }

signals:
    // Time to call load(), if nobody else is reading.
    void dueNow();
    // The raster or the error is a different one, or reading has ended.
    void changed();

private:
    // The blocks of that window reach as far as the cells, within the result.
    bool covers(const Rainfall::DetailWindow &window, const Rainfall::VisibleGrid &cells) const;
    // Another window would show the wanted view better.
    bool missing() const;
    void readNext();
    void receive(const Rainfall::DepthWindow &part, const QByteArray &bytes);
    void fail(const QString &message);

    HydrologyServerClient *client;
    QString job_id;
    QString scenario_id;
    Rainfall::RasterMetric metric = Rainfall::RasterMetric::StandingDepth;
    Rainfall::DepthGeometry grid;
    // 1: the overview has every cell.
    int overview = 1;

    struct Wanted
    {
        Rainfall::DepthView view;
        std::int64_t maximum_blocks = 0;
        // Must be in the window, a little more than the view itself.
        Rainfall::VisibleGrid cells;
        int stride = 1;
    };
    std::optional<Wanted> wanted;

    std::shared_ptr<const Rainfall::DepthRaster> shown;
    Rainfall::DetailWindow shown_window;
    std::unique_ptr<Rainfall::DepthRaster> reading;
    Rainfall::DetailWindow reading_window;
    // The next part of the raster being read.
    int x = 0;
    int y = 0;

    QTimer delay;
    // Before the next attempt, in milliseconds. Grows after failures.
    int pause;
    bool waited = false;
    QString failure;
    quint64 generation = 0;
};
