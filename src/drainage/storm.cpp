#include "drainage/storm.h"

#include <QCoreApplication>
#include <QJsonArray>

#include <cmath>

namespace
{
// The one closed ring of a simple polygon, without its repeated last corner.
RainfallArea::Ring simpleRing(const QJsonValue &geometry)
{
    const QJsonArray rings = geometry.toObject().value(QStringLiteral("coordinates")).toArray();
    if (geometry.toObject().value(QStringLiteral("type")).toString() != QStringLiteral("Polygon")
        || rings.size() != 1)
        return {};
    RainfallArea::Ring ring;
    for (const QJsonValue &corner : rings.first().toArray())
        ring.push_back({corner.toArray().at(0).toDouble(), corner.toArray().at(1).toDouble()});
    if (ring.size() > 1 && ring.front() == ring.back())
        ring.pop_back();
    return RainfallArea::validate(ring) == RainfallArea::Error::None ? ring : RainfallArea::Ring();
}

Storm::State stateFromJson(const QString &state)
{
    if (state == QStringLiteral("calculating")) return Storm::State::Calculating;
    if (state == QStringLiteral("ready")) return Storm::State::Ready;
    if (state == QStringLiteral("outdated")) return Storm::State::Outdated;
    if (state == QStringLiteral("failed")) return Storm::State::Failed;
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
    result.ring = simpleRing(json.value(QStringLiteral("settings")).toObject()
                                 .value(QStringLiteral("geometry")));
    return result;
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

    const QJsonObject box = json.value(QStringLiteral("bounds")).toObject();
    if (!box.isEmpty())
        storm.bounds = Bounds{box.value(QStringLiteral("west")).toDouble(),
                              box.value(QStringLiteral("south")).toDouble(),
                              box.value(QStringLiteral("east")).toDouble(),
                              box.value(QStringLiteral("north")).toDouble()};
    const QJsonValue geometry = json.value(QStringLiteral("geometry"));
    storm.has_area = geometry.isUndefined() ? storm.bounds.has_value() : geometry.isObject();
    storm.ring = simpleRing(geometry);

    const double duration = json.value(QStringLiteral("duration_seconds")).toDouble();
    storm.parameters.rainfall_duration_seconds = duration;
    storm.parameters.intensity_mm_per_hour = duration > 0.0
        ? json.value(QStringLiteral("depth_mm")).toDouble() * 3600.0 / duration : 0.0;
    storm.parameters.effective_runoff_fraction =
        json.value(QStringLiteral("effective_runoff_fraction")).toDouble();

    if (json.value(QStringLiteral("result")).isObject())
        storm.result = resultFromJson(json.value(QStringLiteral("result")).toObject());
    return storm;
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

QString stormStateName(Storm::State state)
{
    switch (state)
    {
    case Storm::State::Calculating: return QCoreApplication::translate("Storm", "Calculating");
    case Storm::State::Ready: return QCoreApplication::translate("Storm", "Ready");
    case Storm::State::Outdated: return QCoreApplication::translate("Storm", "Outdated");
    case Storm::State::Failed: return QCoreApplication::translate("Storm", "Failed");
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

QString stormFailureText(const Storm &storm)
{
    // The server's messages are English; the ones about size need an action.
    if (storm.error.startsWith(QStringLiteral("Too many DEM cells"))
        || storm.error.startsWith(QStringLiteral("Native analysis exceeds configured cell limit")))
        return QCoreApplication::translate(
            "Storm", "The rainfall area is too large for one calculation. Please make it smaller.");
    return QCoreApplication::translate("Storm", "Calculation failed: %1").arg(storm.error);
}
