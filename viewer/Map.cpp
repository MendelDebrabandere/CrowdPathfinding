#include "Map.h"

#include <raylib.h>

#include <algorithm>
#include <cctype>

namespace {

// "assets/maps/3-bottleneck.png" -> "Bottleneck", "open-field" -> "Open field".
std::string NiceName(const std::string& path)
{
    std::string name = GetFileNameWithoutExt(path.c_str());
    const std::size_t dash = name.find('-');
    if (dash != std::string::npos && dash > 0 && std::all_of(name.begin(), name.begin() + dash, ::isdigit))
        name = name.substr(dash + 1);
    std::replace(name.begin(), name.end(), '-', ' ');
    if (!name.empty())
        name[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(name[0])));
    return name;
}

} // namespace

std::optional<LoadedMap> LoadMap(const std::string& path, int sectorSize)
{
    Image image = LoadImage(path.c_str());
    if (image.data == nullptr)
        return std::nullopt;

    LoadedMap map{NiceName(path), crowdpath::Grid(image.width, image.height, sectorSize), std::nullopt};
    Color* pixels = LoadImageColors(image);
    for (int y = 0; y < image.height; ++y) {
        for (int x = 0; x < image.width; ++x) {
            const Color c = pixels[y * image.width + x];
            std::uint8_t cost = crowdpath::Grid::kOpen;
            if (c.r < 64 && c.g < 64 && c.b < 64) // black
                cost = crowdpath::Grid::kWall;
            else if (c.r > 192 && c.g < 64 && c.b < 64) // red
                cost = 4;
            else if (c.g > 192 && c.r < 64 && c.b < 64) // green
                map.goal = crowdpath::Cell{x, y};
            map.grid.SetCost({x, y}, cost);
        }
    }
    UnloadImageColors(pixels);
    UnloadImage(image);
    return map;
}

std::vector<std::string> FindStarterMaps()
{
    std::vector<std::string> maps;
    const std::string dir = FindAsset("assets/maps");
    if (!DirectoryExists(dir.c_str()))
        return maps;
    FilePathList files = LoadDirectoryFilesEx(dir.c_str(), ".png", false);
    for (unsigned int i = 0; i < files.count; ++i)
        maps.emplace_back(files.paths[i]);
    UnloadDirectoryFiles(files);
    std::sort(maps.begin(), maps.end());
    return maps;
}

std::string FindAsset(const std::string& relativePath)
{
#ifdef CROWDPATH_SOURCE_DIR
    const std::string inSource = std::string(CROWDPATH_SOURCE_DIR) + relativePath;
    if (FileExists(inSource.c_str()) || DirectoryExists(inSource.c_str()))
        return inSource;
#endif
    const std::string nextToExe = std::string(GetApplicationDirectory()) + relativePath;
    if (FileExists(nextToExe.c_str()) || DirectoryExists(nextToExe.c_str()))
        return nextToExe;
    return relativePath;
}
