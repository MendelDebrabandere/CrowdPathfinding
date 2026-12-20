#include "crowdpath/Grid.h"

#include <algorithm>
#include <stdexcept>

namespace crowdpath {

Grid::Grid(int width, int height, int sectorSize)
    : m_Width{width}
    , m_Height{height}
    , m_SectorSize{sectorSize}
    , m_SectorsX{(width + sectorSize - 1) / sectorSize}
    , m_SectorsY{(height + sectorSize - 1) / sectorSize}
    , m_Costs(static_cast<std::size_t>(width) * height, kOpen)
{
    if (width <= 0 || height <= 0 || sectorSize <= 0)
        throw std::invalid_argument("Grid dimensions and sector size must be positive");
}

Grid Grid::FromAscii(std::string_view rows, int sectorSize)
{
    std::vector<std::string_view> lines;
    std::size_t start = 0;
    while (start < rows.size()) {
        std::size_t end = rows.find('\n', start);
        if (end == std::string_view::npos)
            end = rows.size();
        std::string_view line = rows.substr(start, end - start);
        if (!line.empty())
            lines.push_back(line);
        start = end + 1;
    }
    if (lines.empty())
        throw std::invalid_argument("Empty ASCII map");

    const int width = static_cast<int>(lines.front().size());
    Grid grid(width, static_cast<int>(lines.size()), sectorSize);
    for (int y = 0; y < grid.Height(); ++y) {
        if (static_cast<int>(lines[y].size()) != width)
            throw std::invalid_argument("ASCII map rows must all have the same length");
        for (int x = 0; x < width; ++x) {
            const char ch = lines[y][x];
            std::uint8_t cost = kOpen;
            if (ch == '#')
                cost = kWall;
            else if (ch >= '1' && ch <= '9')
                cost = static_cast<std::uint8_t>(ch - '0');
            grid.m_Costs[grid.Index({x, y})] = cost;
        }
    }
    return grid;
}

bool Grid::SetCost(Cell c, std::uint8_t cost)
{
    if (!InBounds(c))
        return false;
    std::uint8_t& current = m_Costs[Index(c)];
    if (current == cost)
        return false;
    current = cost;
    ++m_Revision;
    return true;
}

void Grid::Fill(std::uint8_t cost)
{
    std::fill(m_Costs.begin(), m_Costs.end(), cost);
    ++m_Revision;
}

void Grid::SectorBounds(int sector, Cell& min, Cell& max) const
{
    const int sx = sector % m_SectorsX;
    const int sy = sector / m_SectorsX;
    min = {sx * m_SectorSize, sy * m_SectorSize};
    max = {std::min(min.x + m_SectorSize, m_Width), std::min(min.y + m_SectorSize, m_Height)};
}

} // namespace crowdpath
