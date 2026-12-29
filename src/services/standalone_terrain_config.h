#ifndef STANDALONE_TERRAIN_CONFIG_H
#define STANDALONE_TERRAIN_CONFIG_H

#include "services/standalone_map_provider_catalog.h"
#include "services/standalone_map_storage.h"

#include <aowis/map/terrain_data.h>

// How the Standalone application reads terrain: every reader uses the same
// folder, which can change, and the current cascade. GUI thread only.
inline Aowis::Map::TerrainData::Config standaloneTerrainConfig()
{
    Aowis::Map::TerrainData::Config config;
    config.enabled = true;
    config.remote_fetch_enabled = true;
    config.cascade = StandaloneMapProviderCatalog::instance().cascade();
    config.cache_location = StandaloneMapStorage::instance().location(Aowis::Map::CacheLocationKind::Terrain);
    return config;
}

#endif // STANDALONE_TERRAIN_CONFIG_H
