#pragma once

#include "drainage/rainfall_depth_raster.h"
#include "drainage/storm_result.h"
#include "services/hydrology_server_client.h"
#include <memory>

// Retrieves an immutable depth raster using the existing server route.
// A partially retrieved or invalid raster is never published as a result.
class RainfallDepthLayer final : public QObject
{
    Q_OBJECT
public:
    enum class State { Empty, Loading, Ready, Failed };
    explicit RainfallDepthLayer(HydrologyServerClient *client, QObject *parent = nullptr);
    void load(const StormResult &result,
              Rainfall::RasterMetric metric = Rainfall::RasterMetric::StandingDepth);
    Rainfall::RasterMetric metric() const { return current_metric; }
    void clear();
    void cancel();
    State state() const { return current_state; }
    int progressPercent() const;
    // Cells of the result per cell of the raster, in each direction.
    int stride() const { return this->block; }
    // Of the result itself.
    const Rainfall::DepthGeometry &resultGrid() const { return this->source; }
    QString error() const { return failure; }
    QString scenarioId() const { return scenario; }
    const Rainfall::DepthRaster *raster() const {
        return current_state == State::Ready ? data.get() : nullptr;
    }
    // For other threads: stays as it is after the next load().
    std::shared_ptr<const Rainfall::DepthRaster> sharedRaster() const {
        return current_state == State::Ready ? data : nullptr;
    }
signals:
    void changed();
private:
    void requestNext();
    void fail(const QString &message);
    HydrologyServerClient *client;
    State current_state = State::Empty;
    Rainfall::RasterMetric current_metric = Rainfall::RasterMetric::StandingDepth;
    QUrl endpoint;
    QString job, scenario, failure;
    std::shared_ptr<Rainfall::DepthRaster> data;
    // The grid of the result; the raster can be an overview of it.
    Rainfall::DepthGeometry source;
    int block = 1;
    int x = 0, y = 0;
    quint64 received_cells = 0;
    quint64 generation = 0;
};
