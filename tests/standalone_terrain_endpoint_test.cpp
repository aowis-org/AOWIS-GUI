#include "services/interface_server_map_standalone.h"
#include "map/data/map_terrain_tile.h"
#include "unit_test_check.h"

#include <aowis/map/settings_repository.h>
#include <aowis/map/terrain_tile.h>

#include <QCoreApplication>
#include <QDebug>
#include <QDir>
#include <QEventLoop>
#include <QFileInfo>
#include <QSaveFile>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTimer>

#include <memory>

namespace
{
struct TerrainReply
{
    bool completed = false;
    QString key;
    QByteArray data;
    QString error;
};

TerrainReply requestTile(InterfaceServerMapStandalone &server,
                         const QString &endpoint, const QString &key)
{
    QEventLoop loop;
    TerrainReply reply;
    QObject::connect(&server, &InterfaceServerMap::signalTerrainTileDataReceived, &loop,
                     [&reply, &loop](const QString &received_key, const QByteArray &data)
    {
        reply = {true, received_key, data, {}};
        loop.quit();
    });
    QObject::connect(&server, &InterfaceServerMap::signalTerrainTileFailed, &loop,
                     [&reply, &loop](const QString &received_key, const QString &error)
    {
        reply = {true, received_key, {}, error};
        loop.quit();
    });

    server.requestTerrainTile(endpoint, key);
    if (!reply.completed)
    {
        QTimer::singleShot(5000, &loop, &QEventLoop::quit);
        loop.exec();
    }
    return reply;
}
}

int main(int argc, char **argv)
{
    QTemporaryDir root;
    CHECK(root.isValid());
    qputenv("XDG_CONFIG_HOME", root.filePath(QStringLiteral("config")).toUtf8());
    qputenv("XDG_DATA_HOME", root.filePath(QStringLiteral("data")).toUtf8());
    qputenv("XDG_CACHE_HOME", root.filePath(QStringLiteral("cache")).toUtf8());
    QCoreApplication application(argc, argv);

    // Keep the entire test offline, including on failure.
    QString error;
    std::unique_ptr<Aowis::Map::SettingsRepository> repository =
        Aowis::Map::SettingsRepository::openStandaloneForCurrentUser(&error);
    CHECK(repository != nullptr);
    Aowis::Map::MapCascadeConfig cascade;
    cascade.allow_direct_fetch = false;
    CHECK(repository->saveCascade(cascade, {}, nullptr, &error));

    // Seed a real MAP v2 normalized cache entry using MAP's encoder and path
    // helper. Then request it with the same endpoint builder Render uses.
    Aowis::Map::TerrainTile tile;
    tile.dataset = QStringLiteral("copernicus-glo30");
    tile.address = {14, 9020, 7643};
    tile.nominal_resolution_m = 30.0;
    tile.vertical_datum = Aowis::Map::TerrainVerticalDatum::Egm2008;
    tile.elevations_m.fill(123.0f, Aowis::Map::TerrainTileSampleCount);

    const QByteArray encoded = Aowis::Map::encodeTerrainTile(tile, &error);
    CHECK(!encoded.isEmpty());

    const QDir base(QStandardPaths::writableLocation(QStandardPaths::AppDataLocation));
    const QString path = base.filePath(QStringLiteral("terrain/normalized/") +
        Aowis::Map::normalizedTerrainTileRelativePath(tile.dataset, tile.address));
    CHECK(QDir().mkpath(QFileInfo(path).absolutePath()));
    QSaveFile file(path);
    CHECK(file.open(QIODevice::WriteOnly));
    CHECK(file.write(encoded) == encoded.size());
    CHECK(file.commit());

    InterfaceServerMapStandalone server;
    const MapTerrainTileAddress address{tile.address.zoom, tile.address.x, tile.address.y};
    const QString endpoint = mapTerrainTileEndpoint(tile.dataset, address);
    const QString key = mapTerrainTileKey(tile.dataset, address);
    const TerrainReply reply = requestTile(server, endpoint, key);
    if (!reply.error.isEmpty())
        qCritical().noquote() << reply.error;
    CHECK(reply.completed);
    CHECK(reply.key == key);
    CHECK(reply.error.isEmpty());
    CHECK(reply.data == encoded);
    const std::optional<MapTerrainTile> decoded = decodeMapTerrainTile(reply.data, &error);
    CHECK(decoded.has_value());
    CHECK(decoded->dataset == tile.dataset);
    CHECK(decoded->address.zoom == address.zoom);
    CHECK(decoded->address.x == address.x);
    CHECK(decoded->address.y == address.y);

    // The obsolete v1 URL cannot promise a v1 payload from the v2 library.
    const TerrainReply obsolete = requestTile(server,
        QStringLiteral("/terrain/v1/copernicus-glo30/14/9020/7643.aowterrain"), key);
    CHECK(obsolete.completed && obsolete.key == key && obsolete.data.isEmpty());
    CHECK(obsolete.error.startsWith(QStringLiteral("Invalid standalone terrain tile endpoint:")));

    // The version fix must not weaken XYZ validation.
    const TerrainReply invalid = requestTile(server,
        QStringLiteral("/terrain/v2/copernicus-glo30/14/16384/7643.aowterrain"), key);
    CHECK(invalid.completed && invalid.key == key && invalid.data.isEmpty());
    CHECK(invalid.error.startsWith(QStringLiteral("Invalid standalone terrain dataset or XYZ address:")));
    return 0;
}
