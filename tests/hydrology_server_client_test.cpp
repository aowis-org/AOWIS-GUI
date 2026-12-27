#include "config/gui_config_store.h"
#include "config/hydrology_server_client_configuration.h"
#include "services/hydrology_server_client.h"

#include <aowis/config/object_store.h>
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QHostAddress>
#include <QJsonDocument>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QThread>

#include <cstdio>
#include <functional>

namespace
{
bool require(bool condition, const char *description)
{
    if (!condition) std::fprintf(stderr, "FAILED: %s\n", description);
    return condition;
}

bool waitFor(const std::function<bool()> &predicate, int timeout_ms = 3000)
{
    QElapsedTimer timer;
    timer.start();
    while (!predicate() && timer.elapsed() < timeout_ms)
    {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
        QThread::msleep(5);
    }
    return predicate();
}
}

int main(int argc, char **argv)
{
    QTemporaryDir root;
    if (!require(root.isValid(), "temporary root")) return 1;
    qputenv("XDG_CONFIG_HOME", root.path().toUtf8());
    QCoreApplication app(argc, argv);
    using State = HydrologyServerClient::State;

    if (!require(hydrologyServerClientConfiguration().base_url == QStringLiteral("http://127.0.0.1:8123"),
                 "default Hydrology address")) return 1;
    if (!require(HydrologyServerClient::statusUrl(QStringLiteral("https://example.invalid/hydrology/")).toString()
                  == QStringLiteral("https://example.invalid/hydrology/status"), "reverse proxy prefix")) return 1;
    for (const auto &bad : {QStringLiteral("file:///tmp"), QStringLiteral("http://user:pass@example.invalid"),
                            QStringLiteral("http://example.invalid/?x=1"), QStringLiteral("http://")})
        if (!require(HydrologyServerClient::statusUrl(bad).isEmpty(), "invalid URL rejected")) return 1;

    QTcpServer server;
    if (!require(server.listen(QHostAddress::LocalHost), "mock HTTP listen")) return 1;
    int requests = 0;
    QByteArray request_line;
    QByteArray response = R"({"service":"aowis-server-hydrology","status":"ok","max_cells":1000000,"authentication_required":false})";
    QObject::connect(&server, &QTcpServer::newConnection, &app, [&] {
        while (server.hasPendingConnections())
        {
            auto *socket = server.nextPendingConnection();
            QObject::connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
            QObject::connect(socket, &QTcpSocket::readyRead, socket, [&, socket] {
                QByteArray request = socket->property("request").toByteArray() + socket->readAll();
                socket->setProperty("request", request);
                if (!request.contains("\r\n\r\n") || socket->property("answered").toBool()) return;
                socket->setProperty("answered", true);
                ++requests;
                request_line = request.left(request.indexOf("\r\n"));
                socket->write("HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nConnection: close\r\nContent-Length: "
                              + QByteArray::number(response.size()) + "\r\n\r\n" + response);
                socket->disconnectFromHost();
            });
        }
    });

    HydrologyServerClientConfiguration config;
    config.base_url = QStringLiteral("http://127.0.0.1:%1/hydrology/").arg(server.serverPort());
    if (!require(saveHydrologyServerClientConfiguration(config), "connection save")) return 1;
    if (!require(readHydrologyServerClientConfiguration().base_url == config.base_url, "configuration round trip")) return 1;
    const auto *store = guiConfigStore();
    if (!require(store != nullptr, "config store")) return 1;
    const auto collection = store->collection("connections");
    if (!require(collection.hasValue(), "connections collection")) return 1;
    auto snapshot = collection.value().readAll();
    if (!require(snapshot.hasValue() && snapshot.value().objects.size() == 1, "one record")) return 1;
    auto record = QJsonDocument::fromJson(QByteArray::fromStdString(snapshot.value().objects.front().json)).object();
    if (!require(record.value(QStringLiteral("service_type")).toString() == QStringLiteral("hydrology-server")
                 && !record.contains(QStringLiteral("api_key")), "Hydrology record without credentials")) return 1;
    const auto original_revision = snapshot.value().objects.front().info.revision;
    if (!require(saveHydrologyServerClientConfiguration(config), "unchanged save")) return 1;
    snapshot = collection.value().readAll();
    if (!require(snapshot.hasValue() && snapshot.value().objects.front().info.revision == original_revision,
                 "unchanged save did not rewrite")) return 1;

    HydrologyServerClient client;
    client.start();
    if (!require(waitFor([&] { return client.state() == State::Healthy; }), "valid status reached")) return 1;
    if (!require(request_line == "GET /hydrology/status HTTP/1.1"
                 && client.capabilities().value(QStringLiteral("max_cells")).toInt() == 1000000,
                 "status path and capabilities")) return 1;

    // An HTTP 200 response from a different service is not a successful check.
    response = R"({"service":"aowis-server-map","status":"ok"})";
    client.start();
    if (!require(waitFor([&] { return client.state() == State::Degraded; })
                 && client.capabilities().isEmpty(), "wrong service rejected")) return 1;

    // The test is deliberately built without a native tunnel engine.
    // Using a configured WireGuard profile must never probe the direct URL.
    const int before = requests;
    config.wireguard_profile_id = QStringLiteral("019a47b1-2040-7af9-8d1c-2670badb6399");
    if (!require(saveHydrologyServerClientConfiguration(config), "WireGuard configuration save")
        || !require(waitFor([&] { return client.state() == State::Offline; }), "unsupported tunnel detected")
        || !require(!waitFor([&] { return requests != before; }, 250), "no direct fallback")) return 1;

    // Live direct configuration change recovers the probe.
    response = R"({"service":"aowis-server-hydrology","status":"ok","max_cells":2000000,"authentication_required":true})";
    config.wireguard_profile_id.clear();
    if (!require(saveHydrologyServerClientConfiguration(config), "switch back to direct")
        || !require(waitFor([&] { return client.state() == State::Healthy; }), "reconnected live")
        || !require(client.capabilities().value(QStringLiteral("authentication_required")).toBool(),
                     "authentication requirement preserved as reported")) return 1;

    client.stop();
    std::puts("Hydrology configuration and HTTP connection checks passed.");
    return 0;
}
