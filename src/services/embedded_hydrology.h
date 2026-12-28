#pragma once

#ifdef AOWIS_STANDALONE_HYDROLOGY_ENABLED
#include <aowis/hydrology/api_message.h>

#include <QByteArray>
#include <QJsonObject>
#include <QLockFile>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QThreadPool>
#include <QUrl>

#include <atomic>
#include <functional>
#include <memory>
#include <vector>

namespace Aowis::Hydrology { class AnalysisService; class Api; }
namespace Aowis::Map { class TerrainData; }

// The Hydrology library inside the Standalone application. Requests are calls
// on worker threads; nothing goes through a socket. GUI thread only.
class EmbeddedHydrology final : public QObject
{
public:
    using Method = Aowis::Hydrology::ApiRequest::Method;
    using Response = Aowis::Hydrology::ApiResponse;
    using Canceled = std::shared_ptr<std::atomic_bool>;

    // There is one, which lives as long as somebody uses it: two must not
    // share the directory with the storms.
    static std::shared_ptr<EmbeddedHydrology> instance();
    ~EmbeddedHydrology() override;

    // Calls back with the answer of /status, or with the reason why Hydrology
    // cannot be used. Not once context is destroyed.
    void whenReady(QObject *context, std::function<void(const QJsonObject &status, const QString &error)> ready);
    // Only when ready. Nothing is called back after canceled was set or context
    // was destroyed.
    void send(Method method, const QUrl &target, const QByteArray &body, QObject *context,
              const Canceled &canceled, std::function<void(const Response &)> answered);

private:
    struct Waiting
    {
        QPointer<QObject> context;
        std::function<void(const QJsonObject &, const QString &)> ready;
    };

    EmbeddedHydrology();
    void open();
    void finishOpening(const QJsonObject &status, const QString &error);

    std::unique_ptr<QLockFile> lock;
    // Each one uses those above it.
    std::unique_ptr<Aowis::Map::TerrainData> terrain;
    std::unique_ptr<Aowis::Hydrology::AnalysisService> service;
    std::unique_ptr<Aowis::Hydrology::Api> api;
    QThreadPool workers;
    std::vector<Waiting> waiting;
    bool opening = false;
    bool opened = false;
};
#endif
