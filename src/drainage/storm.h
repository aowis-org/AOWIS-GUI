#pragma once

#include "drainage/rainfall_area_selection.h"
#include "drainage/rainfall_parameters.h"

#include <QDateTime>
#include <QJsonObject>
#include <QString>

#include <optional>

// A storm saved in the Hydrology server: named rainfall settings with their
// latest calculated result (docs/SAVED_STORMS.md of the server).
struct Storm
{
    enum class State { NotCalculated, Calculating, Ready, Outdated, Failed };
    struct Bounds
    {
        double west = 0.0, south = 0.0, east = 0.0, north = 0.0;
    };
    struct Result
    {
        QString job_id;
        QString scenario_id;
        QDateTime calculated_at;
        // The server still checks its files after a restart.
        bool verifying = false;
        bool depth_available = false;
        bool allocation_assumed = false;
        // The area it was calculated for; empty in a list entry.
        RainfallArea::Ring ring;
    };

    QString id;
    QString name;
    State state = State::NotCalculated;
    // Why the last calculation failed.
    QString error;
    // Of a running calculation, as the server names them.
    QString stage;
    QString stage_detail;
    std::optional<Bounds> bounds;
    bool has_area = false;
    // Empty in a list entry, and for an area of several parts or with holes,
    // which other clients can save but the map cannot edit.
    RainfallArea::Ring ring;
    Rainfall::Parameters parameters;
    // Independent of state: an earlier result stays until it is replaced.
    std::optional<Result> result;

    static Storm fromJson(const QJsonObject &json);
};

// The server's fields for these settings.
QJsonObject stormAreaChange(const RainfallArea::Ring &ring);
QJsonObject stormRainChange(const Rainfall::Parameters &parameters);
QJsonObject stormRunoffChange(const Rainfall::Parameters &parameters);

// "Ready", "Outdated" and so on, in the user's language.
QString stormStateName(Storm::State state);
// What a running calculation is doing.
QString stormStageText(const Storm &storm);
// Why the last calculation failed.
QString stormFailureText(const Storm &storm);
