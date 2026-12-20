#pragma once

#include "crowdpath/Vec2.h"

#include <cstdint>
#include <string_view>
#include <vector>

namespace crowdpath {

// Integer cell coordinate.
struct Cell {
    int x{};
    int y{};
    constexpr bool operator==(const Cell&) const = default;
};

// The world: a 2D grid of traversal costs, split into square sectors.
//
// A cell's cost is 1 for open ground, 2..254 for rough terrain (more expensive
// to walk through) and kWall for impassable cells. One cell is one world unit,
// so world position (3.5, 7.5) is the centre of cell (3, 7).
class Grid {
public:
    static constexpr std::uint8_t kOpen = 1;
    static constexpr std::uint8_t kWall = 255;

    Grid(int width, int height, int sectorSize = 10);

    // Builds a grid from rows of text: '#' wall, '.' open, '1'..'9' rough terrain
    // with that cost. Handy for tests and small examples.
    static Grid FromAscii(std::string_view rows, int sectorSize = 10);

    int Width() const { return m_Width; }
    int Height() const { return m_Height; }
    int SectorSize() const { return m_SectorSize; }
    int SectorsX() const { return m_SectorsX; }
    int SectorsY() const { return m_SectorsY; }
    int SectorCount() const { return m_SectorsX * m_SectorsY; }

    bool InBounds(Cell c) const { return c.x >= 0 && c.y >= 0 && c.x < m_Width && c.y < m_Height; }
    int Index(Cell c) const { return c.y * m_Width + c.x; }
    Cell CellAt(int index) const { return {index % m_Width, index / m_Width}; }
    static Cell CellAt(Vec2 world) { return {static_cast<int>(std::floor(world.x)), static_cast<int>(std::floor(world.y))}; }
    static Vec2 CellCenter(Cell c) { return {c.x + 0.5f, c.y + 0.5f}; }

    std::uint8_t Cost(Cell c) const { return m_Costs[Index(c)]; }
    bool IsWalkable(Cell c) const { return InBounds(c) && m_Costs[Index(c)] != kWall; }

    // Changes a cell and marks its sector dirty. Returns true if anything changed.
    bool SetCost(Cell c, std::uint8_t cost);
    void Fill(std::uint8_t cost);

    int SectorOf(Cell c) const { return (c.y / m_SectorSize) * m_SectorsX + c.x / m_SectorSize; }
    // Inclusive-exclusive cell bounds of a sector (the last row/column may be smaller).
    void SectorBounds(int sector, Cell& min, Cell& max) const;

    // Bumped on every change; other systems compare it to know when to rebuild.
    std::uint64_t Revision() const { return m_Revision; }

    const std::vector<std::uint8_t>& Costs() const { return m_Costs; }

private:
    int m_Width;
    int m_Height;
    int m_SectorSize;
    int m_SectorsX;
    int m_SectorsY;
    std::vector<std::uint8_t> m_Costs;
    std::uint64_t m_Revision{1};
};

} // namespace crowdpath
