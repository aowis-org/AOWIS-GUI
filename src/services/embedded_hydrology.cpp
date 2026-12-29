#include "services/embedded_hydrology.h"

#ifdef AOWIS_STANDALONE_HYDROLOGY_ENABLED
#include "services/standalone_terrain_config.h"

#include <aowis/hydrology/api.h>
#include <aowis/hydrology/service.h>
#include <aowis/map/terrain_data.h>

#include <QCoreApplication>
#include <QDir>
#include <QStandardPaths>
#include <QThread>

#include <algorithm>
#include <utility>

namespace
{
// Enough for a slow request besides the drawing of the map.
constexpr int WorkerCount = 4;

QString text(const char *source)
{
    return QCoreApplication::translate("EmbeddedHydrology", source);
}

QString storageDirectory()
{
    const QString data = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation);
    return data.isEmpty() ? QString() : QDir(data).filePath(QStringLiteral("aowis-standalone-hydrology"));
}
}

std::shared_ptr<EmbeddedHydrology> EmbeddedHydrology::instance()
{
    static std::weak_ptr<EmbeddedHydrology> current;
    std::shared_ptr<EmbeddedHydrology> hydrology = current.lock();
    if (!hydrology)
    {
        hydrology.reset(new EmbeddedHydrology);
        current = hydrology;
    }
    return hydrology;
}

EmbeddedHydrology::EmbeddedHydrology()
{
    this->workers.setMaxThreadCount(WorkerCount);
    connect(&StandaloneMapProviderCatalog::instance(), &StandaloneMapProviderCatalog::cascadeChanged,
            this, [this]
    {
        if (this->terrain)
            this->terrain->setCascadeConfig(StandaloneMapProviderCatalog::instance().cascade());
    });
}

EmbeddedHydrology::~EmbeddedHydrology()
{
    this->workers.clear();
    this->workers.waitForDone();
    this->api.reset();
    // Cancels and waits for what is being calculated.
    this->service.reset();
}

void EmbeddedHydrology::whenReady(QObject *context,
    std::function<void(const QJsonObject &, const QString &)> ready)
{
    this->waiting.push_back({context, std::move(ready)});
    if (!this->opening)
        open();
}

void EmbeddedHydrology::open()
{
    this->opening = true;
    const auto finishLater = [this](const QJsonObject &status, const QString &error)
    {
        QMetaObject::invokeMethod(this, [this, status, error] { finishOpening(status, error); },
                                  Qt::QueuedConnection);
    };
    if (!this->opened)
    {
        const QString directory = storageDirectory();
        if (directory.isEmpty() || !QDir().mkpath(directory))
        {
            finishLater({}, text(QT_TRANSLATE_NOOP("EmbeddedHydrology",
                "Cannot create the folder for storms: %1")).arg(directory));
            return;
        }
        if (!this->lock)
        {
            this->lock = std::make_unique<QLockFile>(QDir(directory).filePath(QStringLiteral("in-use.lock")));
            // Only a lock whose application is gone may be taken over.
            this->lock->setStaleLockTime(0);
        }
        if (!this->lock->isLocked() && !this->lock->tryLock(0))
        {
            finishLater({}, this->lock->error() == QLockFile::LockFailedError
                ? text(QT_TRANSLATE_NOOP("EmbeddedHydrology",
                    "The storms are in use by another AOWIS application on this computer."))
                : text(QT_TRANSLATE_NOOP("EmbeddedHydrology",
                    "Cannot write to the folder for storms: %1")).arg(directory));
            return;
        }
        if (!this->terrain)
        {
            std::unique_ptr<Aowis::Map::TerrainData> reader =
                std::make_unique<Aowis::Map::TerrainData>(standaloneTerrainConfig());
            QString error;
            if (!reader->initialize(&error))
            {
                finishLater({}, error);
                return;
            }
            this->terrain = std::move(reader);
        }
        if (!this->service)
        {
            Aowis::Hydrology::ServiceConfig config;
            config.output_directory = directory;
            // The user of this computer may choose further folders.
            config.storage_places = true;
            config.source.local_map = this->terrain.get();
            config.source.max_concurrent_requests = std::clamp(QThread::idealThreadCount() / 2, 1, 4);
            this->service = std::make_unique<Aowis::Hydrology::AnalysisService>(config);
            this->api = std::make_unique<Aowis::Hydrology::Api>(*this->service, config,
                QJsonObject{{QStringLiteral("storage_directory"), directory}});
        }
    }
    this->workers.start([this, finishLater, open_service = !this->opened]
    {
        QString error;
        if (open_service && !this->service->initialize(&error))
        {
            finishLater({}, error);
            return;
        }
        finishLater(this->api->handle(Method::Get,
            Aowis::Hydrology::ApiRequest(QUrl(QStringLiteral("/status")))).json(), {});
    });
}

void EmbeddedHydrology::finishOpening(const QJsonObject &status, const QString &error)
{
    this->opening = false;
    this->opened = this->opened || error.isEmpty();
    const std::vector<Waiting> informed = std::exchange(this->waiting, {});
    // This object can be gone after the last one.
    for (const Waiting &entry : informed)
        if (entry.context) entry.ready(status, error);
}

void EmbeddedHydrology::send(Method method, const QUrl &target, const QByteArray &body, QObject *context,
                             const Canceled &canceled, std::function<void(const Response &)> answered)
{
    this->workers.start([this, method, request = Aowis::Hydrology::ApiRequest(target, body),
                         context = QPointer<QObject>(context), canceled, answered = std::move(answered)]
    {
        if (canceled->load())
            return;
        const Response response = this->api->handle(method, request);
        QMetaObject::invokeMethod(this, [context, canceled, answered, response]
        {
            if (context && !canceled->load())
                answered(response);
        }, Qt::QueuedConnection);
    });
}
#endif
