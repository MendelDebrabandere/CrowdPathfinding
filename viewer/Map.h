#pragma once

#include "crowdpath/Grid.h"

#include <optional>
#include <string>

#include <cstdint>
#include <vector>

struct LoadedMap {
    crowdpath::Grid grid;
    // 1 for cells outside the level (blue pixels). They block movement like
    // walls but are drawn as empty background.
    std::vector<std::uint8_t> outside;
};

// Loads a map image: black pixels are walls, blue pixels are outside the level,
// red pixels are rough terrain, everything else is open ground. One pixel is one cell.
std::optional<LoadedMap> LoadMap(const std::string& path, int sectorSize = 10);

// Finds a file shipped in the assets folder, looking next to the executable
// first and then in the working directory, so the viewer runs from anywhere.
std::string FindAsset(const std::string& relativePath);
