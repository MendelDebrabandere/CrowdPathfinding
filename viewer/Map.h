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
};

// Loads a map image, one pixel per cell: black pixels are walls, red pixels
// slow ground, a green pixel marks the starting goal, and everything else is
// open ground.
std::optional<LoadedMap> LoadMap(const std::string& path, int sectorSize = 10);

// The starter maps in assets/maps, sorted by file name.
std::vector<std::string> FindStarterMaps();

// Finds a file in the assets folder: in the source tree when the viewer was
// built from it, else next to the executable (an installed copy), else in the
// working directory.
std::string FindAsset(const std::string& relativePath);
