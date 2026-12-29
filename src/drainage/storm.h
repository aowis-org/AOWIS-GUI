#pragma once

#include "drainage/rainfall_area_selection.h"
#include "drainage/rainfall_parameters.h"

#include <QDateTime>
#include <QJsonObject>
#include <QString>

#include <optional>
#include <vector>

// A storm saved in the Hydrology server: named rainfall settings with their
// latest calculated result (docs/SAVED_STORMS.md of the server).
struct Storm
{
    // Unavailable: its storage place is, for example an unplugged drive.
    enum class State { NotCalculated, Calculating, Ready, Outdated, Failed, Unavailable };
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
        // The settings it was calculated with; missing in a list entry.
        RainfallArea::Ring ring;
        std::optional<Rainfall::Parameters> parameters;
        int grid_coarsening = 1;
    };

    QString id;
    QString name;
    State state = State::NotCalculated;
    // Why the last calculation failed.
    QString error;
    // Of a running calculation, as the server names them.
    QString stage;
    QString stage_detail;
    // From 0 to 1, and how long it still takes; older servers don't tell.
    std::optional<double> progress;
    std::optional<double> remaining_seconds;
    std::optional<Bounds> bounds;
    bool has_area = false;
    // Empty in a list entry, and for an area of several parts or with holes,
    // which other clients can save but the map cannot edit.
    RainfallArea::Ring ring;
    Rainfall::Parameters parameters;
    // The terrain is calculated on blocks of n x n native cells.
    int grid_coarsening = 1;
    // Independent of state: an earlier result stays until it is replaced.
    std::optional<Result> result;
    // Where it is saved; empty with a server, which has one place only. The
    // first place has no name until the user gives it one.
    QString storage_place;
    QString storage_place_name;
    // On its way to another place. It can be edited and shown meanwhile.
    bool moving = false;

    static Storm fromJson(const QJsonObject &json);
};

// What the server expects a calculation of a storm to take.
struct StormEstimate
{
    enum class Obstacle { None, Cells, Memory, Disk };

    double seconds = 0.0;
    // From the speed of earlier calculations on that server.
    bool measured = false;
    double cells = 0.0;
    double cell_size_m = 0.0;
    double maximum_cells = 0.0;
    double memory_bytes = 0.0;
    std::optional<double> memory_available_bytes;
    double disk_bytes = 0.0;
    std::optional<double> disk_available_bytes;
    // Why the server would refuse the calculation in one go.
    Obstacle obstacle = Obstacle::None;
    // Piece by piece instead, when the memory is the obstacle. Older servers cannot.
    struct Chunks
    {
        double seconds = 0.0;
        bool measured = false;
        double disk_bytes = 0.0;
        // The disk has enough space.
        bool feasible = false;
    };
    std::optional<Chunks> chunks;
    // The finest coarser grid that it would accept.
    std::optional<int> suggested_grid_coarsening;

    // The server wants the user to agree first.
    bool needsChunks() const { return this->chunks && this->chunks->feasible; }
    bool feasible() const { return this->obstacle == Obstacle::None || needsChunks(); }

    static StormEstimate fromJson(const QJsonObject &json);
};

// The terrain model's own spacing, to name the choices before an area exists.
inline constexpr int StormNativeCellMetres = 30;

// Every ring of an area, also of several parts or with holes, for drawing.
std::vector<RainfallArea::Ring> stormOutline(const QJsonValue &geometry);

// The server's fields for these settings.
QJsonObject stormAreaChange(const RainfallArea::Ring &ring);
QJsonObject stormRainChange(const Rainfall::Parameters &parameters);
QJsonObject stormRunoffChange(const Rainfall::Parameters &parameters);
QJsonObject stormGridChange(int coarsening);

// "Ready", "Outdated" and so on, in the user's language.
QString stormStateName(Storm::State state);
// What a running calculation is doing.
QString stormStageText(const Storm &storm);
// The time a running calculation still takes; empty when unknown.
QString stormRemainingText(const Storm &storm);
QString stormRemainingText(double seconds);
// The name of its storage place; empty with a server.
QString stormPlaceText(const Storm &storm);
// Why it cannot be calculated or deleted because of its storage place.
QString stormPlaceProblemText(const Storm &storm);
QString stormEstimateText(const StormEstimate &estimate);
// What to ask the user before a calculation in chunks.
QString stormChunksQuestion(const StormEstimate &estimate);
// The server refused or gave up because the user has not agreed to chunks.
bool stormNeedsChunks(const QString &server_error);
// Why the last calculation failed.
QString stormFailureText(const Storm &storm);
