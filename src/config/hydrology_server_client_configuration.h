#pragma once

#include <QString>
#include <functional>

class QObject;

struct HydrologyServerClientConfiguration
{
    QString base_url;
    QString wireguard_profile_id; // empty means explicitly direct
};

// Private AOWIS-CONFIG connections record, service_type "hydrology-server".
// WASM instead reads the optional hosting-page configuration.
const HydrologyServerClientConfiguration &hydrologyServerClientConfiguration();
HydrologyServerClientConfiguration readHydrologyServerClientConfiguration();
bool saveHydrologyServerClientConfiguration(const HydrologyServerClientConfiguration &configuration);
void onHydrologyServerClientConfigurationChanged(QObject *context, std::function<void()> changed);
void reconnectHydrologyServerClients();
