#pragma once

#include "drainage/rainfall_area_selection.h"
#include "drainage/rainfall_result_cells.h"

#include <QJsonObject>
#include <QObject>
#include <QString>
#include <QTimer>

#include <optional>
#include <vector>

class HydrologyServerClient;
class StormStore;

// Everything that drains to one cell of a calculated terrain, as an outline.
// The server works it out on the full grid in the background; this asks for
// it, waits and keeps the answer. One basin at a time.
class DrainageBasin final : public QObject
{
    Q_OBJECT
public:
    enum class State { None, Running, Shown, Failed };

    DrainageBasin(HydrologyServerClient *client, StormStore *storms, QObject *parent = nullptr);

    // Older servers cannot outline a basin.
    bool supported() const;
    void outline(const QString &job_id, const Rainfall::Cell &outlet);
    // Also stops the server's work on it.
    void clear();

    State state() const { return this->current; }
    // Where the water of the basin arrives.
    std::optional<Rainfall::Cell> outlet() const { return this->cell; }
    bool isOutlet(const Rainfall::Cell &cell) const;
    const QString &error() const { return this->failure; }
    // The outline, then holes in it. Empty unless it is shown.
    const std::vector<RainfallArea::Ring> &rings() const { return this->outlines; }
    double areaSquareMetres() const { return this->area_m2; }
    // The basin touches the edge of the calculated terrain, so more may drain
    // to it from outside.
    bool cutOff() const { return this->cut_off; }

signals:
    void changed();

private:
    QString tasksPath(const QString &suffix = QString()) const;
    void reset();
    void follow(const QJsonObject &task);
    void poll();
    void readOutline();
    void receiveOutline(const QJsonObject &feature);
    void fail(const QString &message);

    HydrologyServerClient *client;
    StormStore *storms;
    State current = State::None;
    QString job_id;
    QString task_id;
    std::optional<Rainfall::Cell> cell;
    QString failure;
    std::vector<RainfallArea::Ring> outlines;
    double area_m2 = 0.0;
    bool cut_off = false;
    QTimer poll_timer;
    // Answers to an abandoned question are ignored.
    quint64 generation = 0;
};
