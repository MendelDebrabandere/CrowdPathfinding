#pragma once

#include "crowdpath/Grid.h"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

struct LoadedMap {
    std::string name; // from the file name, e.g. "3-bottleneck.png" -> "Bottleneck"
    crowdpath::Grid grid;
    std::optional<crowdpath::Cell> goal; // the green pixel, if there is one
    std::vector<std::uint8_t> water;     // per cell: 1 for walls drawn as water (blue pixels)
};

// Loads a map image, one pixel per cell: dark pixels are rock and blue pixels
// water (both are walls), red pixels are rough terrain, a green pixel marks the starting goal, and
// everything else is open ground.
std::optional<LoadedMap> LoadMap(const std::string& path, int sectorSize = 10);

// The starter maps in assets/maps, sorted by file name.
std::vector<std::string> FindStarterMaps();

// Finds a file shipped in the assets folder, looking next to the executable
// first and then in the working directory, so the viewer runs from anywhere.
std::string FindAsset(const std::string& relativePath);
