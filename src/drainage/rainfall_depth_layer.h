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
    QString error() const { return failure; }
    QString scenarioId() const { return scenario; }
    const Rainfall::DepthRaster *raster() const {
        return current_state == State::Ready ? data.get() : nullptr;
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
    std::unique_ptr<Rainfall::DepthRaster> data;
    int x = 0, y = 0;
    quint64 received_cells = 0;
    quint64 generation = 0;
};
