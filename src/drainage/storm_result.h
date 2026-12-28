#pragma once

#include <QJsonObject>
#include <QString>
#include <QUrl>

// Where the rasters of a storm's calculated result are read from.
struct StormResult
{
    QUrl endpoint;
    QString job_id;
    QString scenario_id;
    // The terrain job: grid geometry and vertical datum.
    QJsonObject terrain;
    // False when the model has no water depths for this result. That is not
    // the same as a depth of zero.
    bool depth_available = false;
};
