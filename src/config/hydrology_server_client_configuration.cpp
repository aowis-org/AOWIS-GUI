#include "config/hydrology_server_client_configuration.h"

#include <QDebug>
#include <QList>
#include <QPair>
#include <QPointer>

#include <utility>

#ifdef __EMSCRIPTEN__
#include <emscripten.h>

#include <cstdlib>
#else
#include "config/gui_config_store.h"

#include <aowis/config/object_store.h>

#include <QJsonDocument>
#include <QJsonObject>

#include <optional>
#include <string>
#endif

#ifdef __EMSCRIPTEN__
EM_JS(char *, aowisHydrologyServerBaseUrl, (),
{
    const configuration = globalThis.aowisHydrologyServerConfiguration || {};
    const value = typeof configuration.baseUrl === "string" ? configuration.baseUrl : "";
    return stringToNewUTF8(value);
});

#endif

namespace
{
#ifdef __EMSCRIPTEN__

QString takeWasmString(char *value)
{
    if (value == nullptr)
        return QString();

    const QString result = QString::fromUtf8(value);
    std::free(value);
    return result;
}

HydrologyServerClientConfiguration loadConfiguration()
{
    HydrologyServerClientConfiguration configuration;
    configuration.base_url = takeWasmString(aowisHydrologyServerBaseUrl()).trimmed();

    if (configuration.base_url.isEmpty())
        qInfo() << "No Hydrology server configured by the hosting page";
    else
        qInfo() << "Loaded hydrology server client configuration from webroot/aowis-server-gui.ini:"
                << configuration.base_url;
    return configuration;
}
#else
// Record payload (connection_version 1): base_url, name,
// position, service_type "hydrology-server", transport {"type":"direct"} or
// {"type":"wireguard","profile_id":...}.
const char *const connections_collection = "connections";
constexpr int connection_version = 1;
QString defaultBaseUrl()
{
    return QStringLiteral("http://127.0.0.1:8123");
}

QString errorText(const aowis::config::Error &error)
{
    return QString::fromStdString(error.message);
}

bool hydrologyServerRecord(const QJsonObject &record)
{
    return record.value(QStringLiteral("connection_version")).toInt(0) == connection_version
        && record.value(QStringLiteral("service_type")).toString() == QStringLiteral("hydrology-server");
}

QJsonObject payloadObject(const aowis::config::StoredObject &stored)
{
    return QJsonDocument::fromJson(QByteArray::fromStdString(stored.json)).object();
}

// The GUI uses one hydrology server: the hydrology-server record with the lowest
// position (then creation order, as readAll() returns it). Further
// hydrology-server records, e.g. written by a newer build, are left alone.
const aowis::config::StoredObject *selectedRecord(const aowis::config::ObjectSnapshot &snapshot)
{
    const aowis::config::StoredObject *selected = nullptr;
    int selected_position = 0;
    for (const aowis::config::StoredObject &stored : snapshot.objects)
    {
        const QJsonObject record = payloadObject(stored);
        if (!hydrologyServerRecord(record)) continue;
        const int position = record.value(QStringLiteral("position")).toInt(0);
        if (selected == nullptr || position < selected_position)
        {
            selected = &stored;
            selected_position = position;
        }
    }
    return selected;
}

std::string serializeConfiguration(const HydrologyServerClientConfiguration &configuration)
{
    const QJsonObject record{
        {QStringLiteral("connection_version"), connection_version},
        {QStringLiteral("service_type"), QStringLiteral("hydrology-server")},
        {QStringLiteral("position"), 0},
        {QStringLiteral("name"), QStringLiteral("Hydrology server")},
        {QStringLiteral("base_url"), configuration.base_url.trimmed()},
        {QStringLiteral("transport"), configuration.wireguard_profile_id.trimmed().isEmpty()
            ? QJsonObject{{QStringLiteral("type"), QStringLiteral("direct")}}
            : QJsonObject{{QStringLiteral("type"), QStringLiteral("wireguard")},
                          {QStringLiteral("profile_id"), configuration.wireguard_profile_id.trimmed()}}}};
    return QJsonDocument(record).toJson(QJsonDocument::Compact).toStdString();
}

std::optional<aowis::config::ObjectCollection> openConnections(QString *error)
{
    const aowis::config::OwnerStore *store = guiConfigStore(error);
    if (store == nullptr) return std::nullopt;
    aowis::config::Result<aowis::config::ObjectCollection> opened = store->collection(connections_collection);
    if (!opened)
    {
        if (error != nullptr) *error = errorText(opened.error());
        return std::nullopt;
    }
    return std::move(opened.value());
}

HydrologyServerClientConfiguration loadConfiguration()
{
    HydrologyServerClientConfiguration configuration;
    configuration.base_url = defaultBaseUrl();

    QString error;
    const std::optional<aowis::config::ObjectCollection> collection = openConnections(&error);
    if (!collection.has_value())
    {
        qWarning() << "Unable to load the hydrology server connection:" << error;
        configuration.base_url.clear();
        return configuration;
    }
    const aowis::config::Result<aowis::config::ObjectSnapshot> snapshot = collection->readAll();
    if (!snapshot)
    {
        qWarning() << "Unable to load the hydrology server connection:" << errorText(snapshot.error());
        configuration.base_url.clear();
        return configuration;
    }
    const aowis::config::StoredObject *stored = selectedRecord(snapshot.value());
    if (stored == nullptr)
    {
        if (!snapshot.value().unreadable.empty())
        {
            configuration.base_url.clear();
            return configuration;
        }
        qInfo() << "No stored hydrology server connection; using" << configuration.base_url;
        return configuration;
    }
    const QJsonObject record = payloadObject(*stored);
    configuration.base_url = record.value(QStringLiteral("base_url")).toString().trimmed();
    const QJsonObject transport_object = record.value(QStringLiteral("transport")).toObject();
    const QString transport = transport_object.value(QStringLiteral("type")).toString();
    if (transport == QStringLiteral("wireguard"))
        configuration.wireguard_profile_id = transport_object.value(QStringLiteral("profile_id")).toString().trimmed();
    if ((transport != QStringLiteral("direct") && transport != QStringLiteral("wireguard"))
        || (transport == QStringLiteral("wireguard") && configuration.wireguard_profile_id.isEmpty()))
    {
        // Never fall back to a direct connection for a record that asks for
        // something else (e.g. a transport of a newer build).
        qCritical() << "Hydrology server connection uses an unsupported transport; the hydrology server is disabled";
        configuration.base_url.clear();
        configuration.wireguard_profile_id.clear();
        return configuration;
    }
    if (configuration.base_url.isEmpty())
        qCritical() << "Stored hydrology server connection has no base URL";
    else
        qInfo() << "Loaded hydrology server connection:" << configuration.base_url;
    return configuration;
}

bool storeConfiguration(const HydrologyServerClientConfiguration &configuration)
{
    QString error;
    const std::optional<aowis::config::ObjectCollection> collection = openConnections(&error);
    if (!collection.has_value())
    {
        qWarning() << "Unable to save the hydrology server connection:" << error;
        return false;
    }
    // One owner session: another GUI instance cannot create a second record
    // between the lookup and the write.
    aowis::config::Result<aowis::config::OwnerSession> session = collection->store().lock();
    if (!session)
    {
        qWarning() << "Unable to save the hydrology server connection:" << errorText(session.error());
        return false;
    }
    const aowis::config::Result<aowis::config::ObjectSnapshot> snapshot = collection->readAll(session.value());
    if (!snapshot)
    {
        qWarning() << "Unable to save the hydrology server connection:" << errorText(snapshot.error());
        return false;
    }
    if (!snapshot.value().unreadable.empty()) return false;
    const std::string payload = serializeConfiguration(configuration);
    const aowis::config::StoredObject *stored = selectedRecord(snapshot.value());
    if (stored != nullptr)
    {
        if (stored->json == payload) return true;
        const aowis::config::Result<aowis::config::StoredObject> updated =
            collection->update(session.value(), stored->info.id, payload, stored->info.revision);
        if (!updated)
        {
            qWarning() << "Unable to save the hydrology server connection:" << errorText(updated.error());
            return false;
        }
        return true;
    }
    const aowis::config::Result<aowis::config::StoredObject> created = collection->create(session.value(), payload);
    if (!created)
    {
        qWarning() << "Unable to save the hydrology server connection:" << errorText(created.error());
        return false;
    }
    return true;
}
#endif
}

namespace
{
// The current configuration and its observers. GUI thread only.
HydrologyServerClientConfiguration &currentConfiguration()
{
    static HydrologyServerClientConfiguration configuration = loadConfiguration();
    return configuration;
}

QList<QPair<QPointer<QObject>, std::function<void()>>> &observers()
{
    static QList<QPair<QPointer<QObject>, std::function<void()>>> list;
    return list;
}

#ifndef __EMSCRIPTEN__
bool sameConfiguration(const HydrologyServerClientConfiguration &left,
                       const HydrologyServerClientConfiguration &right)
{
    return left.base_url == right.base_url &&
           left.wireguard_profile_id == right.wireguard_profile_id;
}
#endif
}

const HydrologyServerClientConfiguration &hydrologyServerClientConfiguration()
{
    return currentConfiguration();
}

HydrologyServerClientConfiguration readHydrologyServerClientConfiguration()
{
    return loadConfiguration();
}

void onHydrologyServerClientConfigurationChanged(QObject *context, std::function<void()> changed)
{
    QList<QPair<QPointer<QObject>, std::function<void()>>> &list = observers();
    for (qsizetype index = list.size() - 1; index >= 0; --index)
        if (list.at(index).first.isNull()) list.removeAt(index);
    list.append(QPair<QPointer<QObject>, std::function<void()>>(QPointer<QObject>(context),
                                                                 std::move(changed)));
}

namespace
{
void notifyObservers()
{
    // Copy: an observer may register further observers while notified.
    const QList<QPair<QPointer<QObject>, std::function<void()>>> notified = observers();
    for (const QPair<QPointer<QObject>, std::function<void()>> &observer : notified)
        if (!observer.first.isNull()) observer.second();
}
}

void reconnectHydrologyServerClients()
{
    notifyObservers();
}

bool saveHydrologyServerClientConfiguration(const HydrologyServerClientConfiguration &configuration)
{
#ifdef __EMSCRIPTEN__
    Q_UNUSED(configuration);
    // In WASM builds this configuration comes from
    // globalThis.aowisHydrologyServerConfiguration, set by the hosting page
    // before the app loads -- it is not something the in-app settings UI can
    // meaningfully override.
    qWarning() << "Hydrology server configuration cannot be changed from within "
                  "the WASM build; it is set by the hosting page.";
    return false;
#else
    if (!storeConfiguration(configuration))
        return false;
    // Apply exactly what was stored (and validated: an unusable transport
    // fails closed in loadConfiguration as at startup), then notify.
    const HydrologyServerClientConfiguration stored = loadConfiguration();
    if (sameConfiguration(stored, currentConfiguration()))
        return true;
    currentConfiguration() = stored;
    notifyObservers();
    return true;
#endif
}
