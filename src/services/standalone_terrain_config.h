#ifndef STANDALONE_TERRAIN_CONFIG_H
#define STANDALONE_TERRAIN_CONFIG_H

#include "services/standalone_map_provider_catalog.h"

#include <aowis/map/terrain_data.h>
#ifdef Q_OS_WIN
#include <QStandardPaths>
#endif

// How the Standalone application reads terrain: every reader uses the same
// cache directory and the current cascade. GUI thread only.
inline Aowis::Map::TerrainData::Config standaloneTerrainConfig()
{
    Aowis::Map::TerrainData::Config config;
    config.enabled = true;
    config.remote_fetch_enabled = true;
    config.cascade = StandaloneMapProviderCatalog::instance().cascade();
#ifdef Q_OS_WIN
    // Terrain is disposable cache data. Do not put large Copernicus source and
    // normalized tile caches into Windows Roaming AppData. Qt's CacheLocation
    // resolves below AppData/Local and is the correct per-user storage class.
    config.cache_base_directory =
        QStandardPaths::writableLocation(QStandardPaths::CacheLocation);
#endif
    return config;
}

#endif // STANDALONE_TERRAIN_CONFIG_H
