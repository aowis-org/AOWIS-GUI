#include "drainage/storm.h"

#include <QCoreApplication>
#include <QJsonArray>
#include <QLocale>
#include <QStringList>

#include <algorithm>
#include <cmath>
#include <utility>

namespace
{
// A closed GeoJSON ring without its repeated last corner.
RainfallArea::Ring ringFromJson(const QJsonValue &corners)
{
    RainfallArea::Ring ring;
    for (const QJsonValue &corner : corners.toArray())
        ring.push_back({corner.toArray().at(0).toDouble(), corner.toArray().at(1).toDouble()});
    if (ring.size() > 1 && ring.front() == ring.back())
        ring.pop_back();
    return ring;
}

// The one ring of a simple polygon.
RainfallArea::Ring simpleRing(const QJsonValue &geometry)
{
    const QJsonArray rings = geometry.toObject().value(QStringLiteral("coordinates")).toArray();
    if (geometry.toObject().value(QStringLiteral("type")).toString() != QStringLiteral("Polygon")
        || rings.size() != 1)
        return {};
    const RainfallArea::Ring ring = ringFromJson(rings.first());
    return RainfallArea::validate(ring) == RainfallArea::Error::None ? ring : RainfallArea::Ring();
}

Rainfall::Parameters parametersFromJson(const QJsonObject &json)
{
    Rainfall::Parameters parameters;
    const double duration = json.value(QStringLiteral("duration_seconds")).toDouble();
    parameters.rainfall_duration_seconds = duration;
    parameters.intensity_mm_per_hour = duration > 0.0
        ? json.value(QStringLiteral("depth_mm")).toDouble() * 3600.0 / duration : 0.0;
    parameters.effective_runoff_fraction =
        json.value(QStringLiteral("effective_runoff_fraction")).toDouble();
    return parameters;
}

int gridCoarseningFromJson(const QJsonObject &json)
{
    return std::max(1, json.value(QStringLiteral("grid_coarsening")).toInt(1));
}

Storm::State stateFromJson(const QString &state)
{
    if (state == QStringLiteral("calculating")) return Storm::State::Calculating;
    if (state == QStringLiteral("ready")) return Storm::State::Ready;
    if (state == QStringLiteral("outdated")) return Storm::State::Outdated;
    if (state == QStringLiteral("failed")) return Storm::State::Failed;
    if (state == QStringLiteral("unavailable")) return Storm::State::Unavailable;
    return Storm::State::NotCalculated;
}

Storm::Result resultFromJson(const QJsonObject &json)
{
    Storm::Result result;
    result.job_id = json.value(QStringLiteral("job_id")).toString();
    result.scenario_id = json.value(QStringLiteral("scenario_id")).toString();
    result.calculated_at = QDateTime::fromString(
        json.value(QStringLiteral("calculated_at")).toString(), Qt::ISODateWithMs);
    result.verifying = json.value(QStringLiteral("artifact_verification")).toString()
        == QStringLiteral("pending");
    result.depth_available = json.value(QStringLiteral("depth_available")).toBool();
    result.allocation_assumed = json.value(QStringLiteral("allocation_assumed")).toBool();
    const QJsonObject settings = json.value(QStringLiteral("settings")).toObject();
    result.ring = simpleRing(settings.value(QStringLiteral("geometry")));
    if (settings.contains(QStringLiteral("duration_seconds")))
        result.parameters = parametersFromJson(settings);
    result.grid_coarsening = gridCoarseningFromJson(settings);
    return result;
}

// More an older server cannot number, whatever its configuration says.
constexpr double MaximumServerCells = 4294967280.0;

std::optional<double> numberFromJson(const QJsonObject &json, const QString &name)
{
    const QJsonValue value = json.value(name);
    return value.isDouble() ? std::optional<double>(value.toDouble()) : std::nullopt;
}

// Rounded like a person would say it.
QString durationText(double seconds)
{
    if (seconds < 55.0)
    {
        const int step = seconds < 10.0 ? 1 : 5;
        return QCoreApplication::translate("Storm", "%1 s")
            .arg(std::max(1, int(std::ceil(seconds / step))) * step);
    }
    const int minutes = std::max(1, int(std::lround(seconds / 60.0)));
    if (minutes < 60)
        return QCoreApplication::translate("Storm", "%1 min").arg(minutes);
    return QCoreApplication::translate("Storm", "%1 h %2 min").arg(minutes / 60).arg(minutes % 60);
}

QString countText(double cells)
{
    if (cells < 1.0e6)
        return QLocale().toString(cells, 'f', 0);
    return QCoreApplication::translate("Storm", "%1 million")
        .arg(QLocale().toString(cells / 1.0e6, 'f', cells < 1.0e8 ? 1 : 0));
}

QString bytesText(double bytes)
{
    return QCoreApplication::translate("Storm", "%1 GB")
        .arg(QLocale().toString(bytes / 1.0e9, 'f', bytes < 1.0e11 ? 1 : 0));
}

QString needText(double needed, const std::optional<double> &available)
{
    return available ? QCoreApplication::translate("Storm", "%1 of %2 free")
                           .arg(bytesText(needed), bytesText(*available))
                     : bytesText(needed);
}
}

Storm Storm::fromJson(const QJsonObject &json)
{
    Storm storm;
    storm.id = json.value(QStringLiteral("id")).toString();
    storm.name = json.value(QStringLiteral("name")).toString();
    storm.state = stateFromJson(json.value(QStringLiteral("state")).toString());
    storm.error = json.value(QStringLiteral("error")).toString();
    const QJsonObject calculation = json.value(QStringLiteral("calculation")).toObject();
    storm.stage = calculation.value(QStringLiteral("stage")).toString();
    storm.stage_detail = calculation.value(QStringLiteral("detail")).toString();
    storm.progress = numberFromJson(calculation, QStringLiteral("progress"));
    storm.remaining_seconds = numberFromJson(calculation, QStringLiteral("remaining_seconds"));

    const QJsonObject box = json.value(QStringLiteral("bounds")).toObject();
    if (!box.isEmpty())
        storm.bounds = Bounds{box.value(QStringLiteral("west")).toDouble(),
                              box.value(QStringLiteral("south")).toDouble(),
                              box.value(QStringLiteral("east")).toDouble(),
                              box.value(QStringLiteral("north")).toDouble()};
    const QJsonValue geometry = json.value(QStringLiteral("geometry"));
    storm.has_area = geometry.isUndefined() ? storm.bounds.has_value() : geometry.isObject();
    storm.ring = simpleRing(geometry);

    storm.parameters = parametersFromJson(json);
    storm.grid_coarsening = gridCoarseningFromJson(json);

    if (json.value(QStringLiteral("result")).isObject())
        storm.result = resultFromJson(json.value(QStringLiteral("result")).toObject());
    storm.storage_place = json.value(QStringLiteral("storage_place")).toString();
    storm.storage_place_name = json.value(QStringLiteral("storage_place_name")).toString();
    storm.moving = json.value(QStringLiteral("moving")).toBool();
    return storm;
}

StormEstimate StormEstimate::fromJson(const QJsonObject &json)
{
    const auto number = [&json](const char *name) { return json.value(QLatin1String(name)).toDouble(); };
    StormEstimate estimate;
    estimate.seconds = number("seconds");
    estimate.measured = json.value(QStringLiteral("measured")).toBool();
    estimate.cells = number("cells");
    estimate.cell_size_m = number("cell_size_m");
    estimate.maximum_cells = number("maximum_cells");
    estimate.memory_bytes = number("memory_bytes");
    estimate.memory_available_bytes = numberFromJson(json, QStringLiteral("memory_available_bytes"));
    estimate.disk_bytes = number("disk_bytes");
    estimate.disk_available_bytes = numberFromJson(json, QStringLiteral("disk_available_bytes"));
    const QString obstacle = json.value(QStringLiteral("obstacle")).toString();
    if (obstacle == QStringLiteral("cells"))
        estimate.obstacle = Obstacle::Cells;
    else if (obstacle == QStringLiteral("memory"))
        estimate.obstacle = Obstacle::Memory;
    else if (obstacle == QStringLiteral("disk"))
        estimate.obstacle = Obstacle::Disk;
    if (const QJsonValue value = json.value(QStringLiteral("chunks")); value.isObject())
    {
        const QJsonObject chunks = value.toObject();
        estimate.chunks = Chunks{chunks.value(QStringLiteral("seconds")).toDouble(),
                                 chunks.value(QStringLiteral("measured")).toBool(),
                                 chunks.value(QStringLiteral("disk_bytes")).toDouble(),
                                 chunks.value(QStringLiteral("feasible")).toBool()};
    }
    if (json.value(QStringLiteral("suggested_grid_coarsening")).isDouble())
        estimate.suggested_grid_coarsening =
            json.value(QStringLiteral("suggested_grid_coarsening")).toInt();
    return estimate;
}

std::vector<RainfallArea::Ring> stormOutline(const QJsonValue &geometry)
{
    const QJsonArray coordinates = geometry.toObject().value(QStringLiteral("coordinates")).toArray();
    const bool several = geometry.toObject().value(QStringLiteral("type")).toString()
        == QStringLiteral("MultiPolygon");
    std::vector<RainfallArea::Ring> outline;
    for (const QJsonValue &polygon : several ? coordinates : QJsonArray{QJsonValue(coordinates)})
        for (const QJsonValue &corners : polygon.toArray())
            if (RainfallArea::Ring ring = ringFromJson(corners); ring.size() >= 3)
                outline.push_back(std::move(ring));
    return outline;
}

QJsonObject stormAreaChange(const RainfallArea::Ring &ring)
{
    if (ring.empty())
        return {{QStringLiteral("geometry"), QJsonValue::Null}};
    QJsonArray corners;
    for (const RainfallArea::Point &point : ring)
        corners.append(QJsonArray{point.longitude, point.latitude});
    corners.append(corners.first());
    return {{QStringLiteral("geometry"), QJsonObject{
        {QStringLiteral("type"), QStringLiteral("Polygon")},
        {QStringLiteral("coordinates"), QJsonArray{QJsonValue(corners)}}}}};
}

QJsonObject stormRainChange(const Rainfall::Parameters &parameters)
{
    // Without the noise of converting intensities: the server compares
    // settings exactly to tell whether a result still fits.
    const double depth_mm = std::round(parameters.depthMm() * 1e6) / 1e6;
    return {{QStringLiteral("depth_mm"), depth_mm},
            {QStringLiteral("duration_seconds"), parameters.rainfall_duration_seconds}};
}

QJsonObject stormRunoffChange(const Rainfall::Parameters &parameters)
{
    return {{QStringLiteral("effective_runoff_fraction"), parameters.effective_runoff_fraction}};
}

QJsonObject stormGridChange(int coarsening)
{
    return {{QStringLiteral("grid_coarsening"), coarsening}};
}

QString stormStateName(Storm::State state)
{
    switch (state)
    {
    case Storm::State::Calculating: return QCoreApplication::translate("Storm", "Calculating");
    case Storm::State::Ready: return QCoreApplication::translate("Storm", "Ready");
    case Storm::State::Outdated: return QCoreApplication::translate("Storm", "Outdated");
    case Storm::State::Failed: return QCoreApplication::translate("Storm", "Failed");
    case Storm::State::Unavailable: return QCoreApplication::translate("Storm", "Not available");
    case Storm::State::NotCalculated: break;
    }
    return QCoreApplication::translate("Storm", "Not calculated");
}

QString stormStageText(const Storm &storm)
{
    if (storm.stage == QStringLiteral("rainfall"))
        return QCoreApplication::translate("Storm", "2/4: Rainfall runoff");
    if (storm.stage == QStringLiteral("redistribution"))
        return QCoreApplication::translate("Storm", "3/4: Runoff redistribution");
    if (storm.stage == QStringLiteral("inundation"))
        return QCoreApplication::translate("Storm", "4/4: Standing-water reconstruction");
    if (storm.stage != QStringLiteral("terrain"))
        return QCoreApplication::translate("Storm", "Waiting for another calculation");
    const QString terrain = QCoreApplication::translate("Storm", "1/4: Terrain analysis");
    QString detail;
    if (storm.stage_detail == QStringLiteral("fetching-terrain"))
        detail = QCoreApplication::translate("Storm", "Fetching terrain");
    else if (storm.stage_detail == QStringLiteral("analyzing"))
        detail = QCoreApplication::translate("Storm", "Analyzing terrain");
    else if (storm.stage_detail == QStringLiteral("analyzing-basins"))
        detail = QCoreApplication::translate("Storm", "Analyzing basins");
    else if (storm.stage_detail == QStringLiteral("saving"))
        detail = QCoreApplication::translate("Storm", "Saving");
    return detail.isEmpty() ? terrain : terrain + QLatin1Char('\n') + detail;
}

QString stormRemainingText(const Storm &storm)
{
    return storm.remaining_seconds ? stormRemainingText(*storm.remaining_seconds) : QString();
}

QString stormRemainingText(double seconds)
{
    return QCoreApplication::translate("Storm", "About %1 left").arg(durationText(seconds));
}

QString stormPlaceText(const Storm &storm)
{
    if (storm.storage_place.isEmpty())
        return QString();
    return storm.storage_place_name.isEmpty()
        ? QCoreApplication::translate("StoragePlaces", "Default folder") : storm.storage_place_name;
}

QString stormPlaceProblemText(const Storm &storm)
{
    if (storm.state == Storm::State::Unavailable)
        return QCoreApplication::translate("Storm",
            "The storage place “%1” is not available. The storm comes back once its drive is connected.")
            .arg(stormPlaceText(storm));
    return storm.moving
        ? QCoreApplication::translate("Storm", "This storm is being moved to another storage place.") : QString();
}

namespace
{
QStringList timeLines(double seconds, bool measured)
{
    QStringList lines{QCoreApplication::translate("Storm", "Estimated time: %1").arg(durationText(seconds))};
    if (!measured)
        lines << QCoreApplication::translate(
            "Storm", "This is a rough guess until a first calculation has finished.");
    return lines;
}

// The way to do without chunks, if there is one.
QStringList wholeStormLines(const StormEstimate &estimate)
{
    if (!estimate.suggested_grid_coarsening)
        return {};
    return {QCoreApplication::translate(
        "Storm", "From a cell size of %1 m it fits into the memory. That is faster, but less detailed.")
        .arg(*estimate.suggested_grid_coarsening * StormNativeCellMetres)};
}
} // namespace

bool stormNeedsChunks(const QString &server_error)
{
    return server_error.contains(QStringLiteral("Storm needs chunks"));
}

QString stormChunksQuestion(const StormEstimate &estimate)
{
    if (!estimate.chunks)
        return QString();
    QStringList paragraphs{QCoreApplication::translate(
        "Storm", "This storm is too large to be calculated in one go. It can be calculated in chunks: "
                 "the result is the same, but it takes longer and needs disk space meanwhile.")};
    paragraphs << (QStringList{QCoreApplication::translate("Storm", "Memory in one go: %1")
                       .arg(needText(estimate.memory_bytes, estimate.memory_available_bytes)),
                   QCoreApplication::translate("Storm", "Disk in chunks: %1")
                       .arg(needText(estimate.chunks->disk_bytes, estimate.disk_available_bytes))}
                   + timeLines(estimate.chunks->seconds, estimate.chunks->measured))
                      .join(QLatin1Char('\n'));
    paragraphs << wholeStormLines(estimate);
    return paragraphs.join(QStringLiteral("\n\n"));
}

QString stormEstimateText(const StormEstimate &estimate)
{
    using Obstacle = StormEstimate::Obstacle;
    QStringList lines;
    const QString cells = QCoreApplication::translate("Storm", "Grid cells: %1 (≈ %2 m)")
        .arg(countText(estimate.cells), QLocale().toString(estimate.cell_size_m, 'f', 0));
    const QString memory = QCoreApplication::translate("Storm", "Memory: %1")
        .arg(needText(estimate.memory_bytes, estimate.memory_available_bytes));
    const QString disk = QCoreApplication::translate("Storm", "Disk: %1")
        .arg(needText(estimate.chunks ? estimate.chunks->disk_bytes : estimate.disk_bytes,
                      estimate.disk_available_bytes));
    if (estimate.obstacle == Obstacle::None)
    {
        lines << timeLines(estimate.seconds, estimate.measured) << cells << memory << disk;
        return lines.join(QLatin1Char('\n'));
    }
    if (estimate.needsChunks())
    {
        lines << QCoreApplication::translate("Storm", "Too large for one go, but possible in chunks.")
              << timeLines(estimate.chunks->seconds, estimate.chunks->measured)
              << cells << memory << disk << wholeStormLines(estimate);
        return lines.join(QLatin1Char('\n'));
    }
    if (estimate.chunks)
        lines << QCoreApplication::translate(
                     "Storm", "Too large for the server's free memory, and in chunks for its free disk space.")
              << cells << memory << disk;
    else if (estimate.obstacle == Obstacle::Memory)
        lines << QCoreApplication::translate("Storm", "Too large for the server's free memory.") << cells << memory;
    else if (estimate.obstacle == Obstacle::Disk)
        lines << QCoreApplication::translate("Storm", "Too large for the server's free disk space.") << cells << disk;
    else if (estimate.maximum_cells >= MaximumServerCells)
        lines << QCoreApplication::translate("Storm", "Too large: at most %1 cells can be calculated at once.")
                     .arg(countText(estimate.maximum_cells))
              << cells;
    else
        lines << QCoreApplication::translate(
                     "Storm", "Too large: max_cells in the server's configuration allows %1 cells.")
                     .arg(countText(estimate.maximum_cells))
              << cells;
    lines << (estimate.suggested_grid_coarsening
        ? QCoreApplication::translate("Storm", "Choose a cell size of %1 m or more, or a smaller area.")
              .arg(*estimate.suggested_grid_coarsening * StormNativeCellMetres)
        : QCoreApplication::translate("Storm", "Please make the area smaller."));
    return lines.join(QLatin1Char('\n'));
}

QString stormFailureText(const Storm &storm)
{
    // The server's messages are English; the ones about size need an action.
    if (stormNeedsChunks(storm.error))
        return QCoreApplication::translate(
            "Storm", "Too little memory was free when the calculation began. Calculate again to do it in chunks.");
    if (storm.error.startsWith(QStringLiteral("Too many DEM cells"))
        || storm.error.startsWith(QStringLiteral("Native analysis exceeds configured cell limit"))
        || storm.error.startsWith(QStringLiteral("Storm too large")))
        return QCoreApplication::translate(
            "Storm", "The rainfall area is too large for one calculation. Choose a larger cell size or a smaller area.");
    // Standalone with its terrain on a drive that is away (standalone_map_storage.cpp).
    const QString folder_missing = QStringLiteral("Terrain folder not available: ");
    if (const qsizetype found = storm.error.indexOf(folder_missing); found >= 0)
        return QCoreApplication::translate("Storm",
            "The terrain folder is not available: %1\nConnect its drive and calculate again, or choose another folder in the Map Settings.")
            .arg(storm.error.mid(found + folder_missing.size()));
    return QCoreApplication::translate("Storm", "Calculation failed: %1").arg(storm.error);
}
