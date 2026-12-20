#include "Map.h"

#include <raylib.h>

std::optional<LoadedMap> LoadMap(const std::string& path, int sectorSize)
{
    Image image = LoadImage(path.c_str());
    if (image.data == nullptr)
        return std::nullopt;

    LoadedMap map{crowdpath::Grid(image.width, image.height, sectorSize), {}};
    map.outside.assign(static_cast<std::size_t>(image.width) * image.height, 0);
    Color* pixels = LoadImageColors(image);
    for (int y = 0; y < image.height; ++y) {
        for (int x = 0; x < image.width; ++x) {
            const Color c = pixels[y * image.width + x];
            std::uint8_t cost = crowdpath::Grid::kOpen;
            if (c.r < 64 && c.g < 64 && c.b < 64) {
                cost = crowdpath::Grid::kWall; // black
            } else if (c.r < 64 && c.g < 64) {
                cost = crowdpath::Grid::kWall; // blue
                map.outside[y * image.width + x] = 1;
            }
            else if (c.r > 192 && c.g < 64 && c.b < 64) // red
                cost = 4;
            map.grid.SetCost({x, y}, cost);
        }
    }
    UnloadImageColors(pixels);
    UnloadImage(image);
    return map;
}

std::string FindAsset(const std::string& relativePath)
{
    const std::string nextToExe = std::string(GetApplicationDirectory()) + relativePath;
    if (FileExists(nextToExe.c_str()))
        return nextToExe;
    return relativePath;
}
