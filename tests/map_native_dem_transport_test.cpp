#include "config/map_server_client_configuration.h"
#include "services/interface_server_map.h"
#include "services/map_server_transport_factory.h"

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QHostAddress>
#include <QNetworkProxy>
#include <QTcpServer>
#include <QTcpSocket>
#include <QThread>

#include <cstdio>
#include <functional>
#include <memory>

namespace
{
MapServerClientConfiguration configuration;

bool require(bool condition, const char *description)
{
    if (!condition) std::fprintf(stderr, "FAILED: %s\n", description);
    return condition;
}

bool waitFor(const std::function<bool()> &done)
{
    QElapsedTimer clock;
    clock.start();
    while (!done() && clock.elapsed() < 5000)
    {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
        QThread::msleep(1);
    }
    return done();
}
}

// Supply an isolated direct configuration to the real GUI transport factory.
// No persisted settings, real WireGuard profiles or external server needed.
const MapServerClientConfiguration &mapServerClientConfiguration()
{
    return configuration;
}
void onMapServerClientConfigurationChanged(QObject *, std::function<void()>)
{
}

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    QNetworkProxy::setApplicationProxy(QNetworkProxy(QNetworkProxy::NoProxy));
    QTcpServer server;
    if (!require(server.listen(QHostAddress::LocalHost), "mock MAP server listen")) return 1;

    const QString endpoint = QStringLiteral(
        "/terrain/v1/native/grid?dataset=copernicus-glo30&west=18&south=12&east=18.01&north=12.01");
    const QByteArray payload = QByteArray::fromHex("040000007b7d0000803f000080bf");
    int requests = 0;
    bool correct_endpoint = true;
    bool correct_accept = true;
    bool fail_http = false;
    QObject::connect(&server, &QTcpServer::newConnection, &app, [&] {
        while (server.hasPendingConnections())
        {
            QTcpSocket *socket = server.nextPendingConnection();
            QObject::connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
            QObject::connect(socket, &QTcpSocket::readyRead, socket,
                [&, socket, incoming = QByteArray(), answered = false]() mutable {
                if (answered) return;
                incoming += socket->readAll();
                const qsizetype end = incoming.indexOf("\r\n\r\n");
                if (end < 0) return;
                answered = true;
                ++requests;
                const QByteArray header = incoming.left(end);
                correct_endpoint = correct_endpoint
                    && header.startsWith("GET " + endpoint.toUtf8() + " HTTP/1.1\r\n");
                correct_accept = correct_accept
                    && header.toLower().contains("accept: application/vnd.aowis.native-dem-v1");
                const QByteArray body = fail_http ? QByteArrayLiteral("native data unavailable") : payload;
                const QByteArray status = fail_http ? QByteArrayLiteral("503 Service Unavailable")
                                                    : QByteArrayLiteral("200 OK");
                socket->write("HTTP/1.1 " + status
                    + "\r\nContent-Type: application/vnd.aowis.native-dem-v1"
                      "\r\nConnection: close\r\nContent-Length: "
                    + QByteArray::number(body.size()) + "\r\n\r\n" + body);
                socket->disconnectFromHost();
            });
        }
    });

    configuration.base_url = QStringLiteral("http://127.0.0.1:%1").arg(server.serverPort());
    const MapServerTransport factory = guiMapServerTransport();
    std::unique_ptr<InterfaceServerMap> transport(factory.create(nullptr));
    if (!require(transport && transport->supportsNativeDemGrid(),
                 "remote transport advertises native DEM before connecting")) return 1;

    int successes = 0, failures = 0;
    QString last_id, last_error;
    QByteArray last_data;
    QObject::connect(transport.get(), &InterfaceServerMap::signalNativeDemGridDataReceived,
        &app, [&](const QString &id, const QByteArray &data) {
            ++successes;
            last_id = id;
            last_data = data;
        });
    QObject::connect(transport.get(), &InterfaceServerMap::signalNativeDemGridFailed,
        &app, [&](const QString &id, const QString &error) {
            ++failures;
            last_id = id;
            last_error = error;
        });

    // First request must traverse the connection queue; the second uses the
    // already-connected REST client. Both preserve request IDs and raw bytes.
    for (int attempt = 1; attempt <= 2; ++attempt)
    {
        const QString id = QStringLiteral("native-dem-request/%1").arg(attempt);
        transport->requestNativeDemGrid(endpoint, id);
        if (!require(waitFor([&] { return successes >= attempt || failures != 0; }),
                     "native DEM reply received")) return 1;
        if (!require(successes == attempt && failures == 0 && last_id == id
                     && last_data == payload, "native response ID and payload preserved")) return 1;
    }

    fail_http = true;
    const QString failed_id = QStringLiteral("native-dem-request/3");
    transport->requestNativeDemGrid(endpoint, failed_id);
    if (!require(waitFor([&] { return failures != 0; }), "native HTTP error forwarded")) return 1;
    if (!require(failures == 1 && successes == 2 && last_id == failed_id && !last_error.isEmpty(),
                 "native error ID and message preserved")) return 1;
    if (!require(requests == 3 && correct_endpoint && correct_accept,
                 "native HTTP endpoint, query and Accept header forwarded")) return 1;

    std::puts("PASS: native DEM requests and replies through GUI remote MAP transport");
    return 0;
}
