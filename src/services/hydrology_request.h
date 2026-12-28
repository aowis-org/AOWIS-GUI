#pragma once

#include "drainage/rainfall_raster_metric.h"

#include <QByteArray>
#include <QString>
#include <QUrlQuery>
#include <QUuid>

#include <optional>

// What HydrologyServerClient asks for, whether Hydrology is a server or part
// of this application.
namespace HydrologyRequest
{
inline bool validPath(const QString &path)
{
    return path.startsWith(QStringLiteral("/v1/")) && path.count(QLatin1Char('?')) <= 1 &&
        !path.contains(QLatin1Char('#')) && !path.contains(QStringLiteral(".."));
}

struct RasterWindow
{
    QString path;
    QUrlQuery query;
    QByteArray mime;
    qint64 bytes = 0; // of the answer
};

// Nothing if the window or an id is invalid.
inline std::optional<RasterWindow> rasterWindow(Rainfall::RasterMetric metric,
    const QString &job, const QString &scenario, int x, int y, int width, int height, int stride)
{
    using Metric = Rainfall::RasterMetric;
    if (stride < 1) return std::nullopt;
    const qint64 columns = (qint64(width) + stride - 1) / stride;
    const qint64 rows = (qint64(height) + stride - 1) / stride;
    const QUuid job_uuid(job), scenario_uuid(scenario);
    const bool of_terrain = metric == Metric::ContributingArea || metric == Metric::Downstream ||
        Rainfall::isElevationMetric(metric);
    if (job_uuid.isNull() || (!of_terrain && scenario_uuid.isNull()) ||
        x < 0 || y < 0 || width <= 0 || height <= 0 || columns > 512 || rows > 512)
        return std::nullopt;

    RasterWindow window;
    window.path = QStringLiteral("/v1/jobs/") + job_uuid.toString(QUuid::WithoutBraces);
    if (metric == Metric::ContributingArea) {
        window.path += QStringLiteral("/raster/upstream-area");
    } else if (metric == Metric::Downstream) {
        window.path += QStringLiteral("/raster/downstream");
    } else if (Rainfall::isElevationMetric(metric)) {
        window.path += metric == Metric::OriginalElevation
            ? QStringLiteral("/raster/elevation") : QStringLiteral("/raster/conditioned");
    } else {
        window.path += QStringLiteral("/rainfall-scenarios/") + scenario_uuid.toString(QUuid::WithoutBraces)
            + (metric == Metric::StandingDepth ? QStringLiteral("/inundation/depth")
               : metric == Metric::StormVolume ? QStringLiteral("/flow/volume")
               : metric == Metric::FlowSpeed ? QStringLiteral("/flow/speed")
                                             : QStringLiteral("/runoff"));
    }
    window.mime = Rainfall::sampleBytes(metric) == 4
        ? QByteArrayLiteral("application/vnd.aowis.raster-f32le")
        : metric == Metric::Downstream ? QByteArrayLiteral("application/vnd.aowis.raster-i64le")
                                       : QByteArrayLiteral("application/vnd.aowis.raster-f64le");
    window.query.addQueryItem(QStringLiteral("x"), QString::number(x));
    window.query.addQueryItem(QStringLiteral("y"), QString::number(y));
    window.query.addQueryItem(QStringLiteral("width"), QString::number(width));
    window.query.addQueryItem(QStringLiteral("height"), QString::number(height));
    if (stride > 1)
        window.query.addQueryItem(QStringLiteral("stride"), QString::number(stride));
    window.bytes = columns * rows * Rainfall::sampleBytes(metric);
    return window;
}
}
