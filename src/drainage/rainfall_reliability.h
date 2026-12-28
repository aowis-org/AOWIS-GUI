#pragma once

#include "drainage/rainfall_raster_metric.h"

#include <QCoreApplication>
#include <QString>

// How far the shown quantities can be trusted, in words for people who have not
// read how they are calculated. Legend, drop-down, sidebar and inspector all take
// them from here.
namespace Rainfall
{
enum class Reliability
{
    // Measured, or follows from the elevation model alone.
    TerrainData,
    // Calculated with simplifications; the way in which it errs is known.
    SimplifiedModel,
    // Rests on assumed values that nobody measured.
    RoughEstimate
};

// How far the estimated speed typically is off, up or down.
inline constexpr double SpeedUncertaintyFactor = 2.0;

inline constexpr Reliability reliability(RasterMetric metric)
{
    switch (metric)
    {
    case RasterMetric::FlowSpeed:
        return Reliability::RoughEstimate;
    case RasterMetric::StandingDepth:
    case RasterMetric::GeneratedRunoff:
    case RasterMetric::StormVolume:
        return Reliability::SimplifiedModel;
    default:
        return Reliability::TerrainData;
    }
}

inline QString reliabilityName(Reliability reliability)
{
    switch (reliability)
    {
    case Reliability::TerrainData:
        return QCoreApplication::translate("RainfallReliability", "from terrain data");
    case Reliability::SimplifiedModel:
        return QCoreApplication::translate("RainfallReliability", "simplified model");
    case Reliability::RoughEstimate:
        return QCoreApplication::translate("RainfallReliability", "rough estimate");
    }
    return QString();
}

// Heading of a group of values.
inline QString reliabilityTitle(Reliability reliability)
{
    switch (reliability)
    {
    case Reliability::TerrainData:
        return QCoreApplication::translate("RainfallReliability", "From terrain data (fairly reliable)");
    case Reliability::SimplifiedModel:
        return QCoreApplication::translate("RainfallReliability", "Simplified model (use with care)");
    case Reliability::RoughEstimate:
        return QCoreApplication::translate("RainfallReliability", "Rough estimate (partly guessed)");
    }
    return QString();
}

// One line on how far a quantity can be off.
inline QString reliabilityNote(RasterMetric metric)
{
    switch (metric)
    {
    case RasterMetric::ContributingArea:
        return QCoreApplication::translate("RainfallReliability",
            "Good for valleys and rivers, weak on flat land and in towns.");
    case RasterMetric::StormVolume:
        return QCoreApplication::translate("RainfallReliability",
            "Upper limit: ponds, seepage and sewers hold nothing back.");
    case RasterMetric::FlowSpeed:
        return QCoreApplication::translate("RainfallReliability",
            "Easily twice as fast or half as fast in reality.");
    case RasterMetric::StandingDepth:
        return QCoreApplication::translate("RainfallReliability",
            "Shallow water is uncertain: terrain heights can be off by a metre or more.");
    case RasterMetric::GeneratedRunoff:
        return QCoreApplication::translate("RainfallReliability",
            "As good as the rainfall and runoff share you entered.");
    default:
        return QString();
    }
}

// Where a quantity comes from and what it leaves out.
inline QString reliabilityDetails(RasterMetric metric)
{
    switch (metric)
    {
    case RasterMetric::ContributingArea:
        return QCoreApplication::translate("RainfallReliability",
            "Counts the land that drains to each cell, using satellite heights that include trees and buildings. Culverts, ditches and sewers are not known.");
    case RasterMetric::StormVolume:
        return QCoreApplication::translate("RainfallReliability",
            "All runoff of the storm that passes a cell, added up along the terrain. It is a total, not a flow per second. Water from beyond the calculated terrain is missing.");
    case RasterMetric::FlowSpeed:
        return QCoreApplication::translate("RainfallReliability",
            "The terrain data does not show stream beds, so width, depth and roughness are assumed. Use it to compare places within this storm, not for design or safety decisions. 0 means no estimate.");
    case RasterMetric::StandingDepth:
        return QCoreApplication::translate("RainfallReliability",
            "Water that would stay in hollows after the storm. Drains, seepage and time are not considered.");
    case RasterMetric::GeneratedRunoff:
        return QCoreApplication::translate("RainfallReliability",
            "Rainfall times runoff share, the same share everywhere. Real soils and surfaces differ from place to place.");
    default:
        return QString();
    }
}
} // namespace Rainfall
