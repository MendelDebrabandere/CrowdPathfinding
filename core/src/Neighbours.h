#pragma once

#include "crowdpath/Grid.h"

namespace crowdpath {

inline constexpr float kSqrt2 = 1.41421356f;

// Calls fn(neighbour, stepLength) for each of the 8 neighbours an agent can
// step to. Diagonal steps are only allowed when both adjacent straight cells
// are open, so paths never cut through the corner of a wall.
template <typename Fn>
void ForEachNeighbour(const Grid& grid, Cell c, Fn&& fn)
{
    const bool left = grid.IsWalkable({c.x - 1, c.y});
    const bool right = grid.IsWalkable({c.x + 1, c.y});
    const bool up = grid.IsWalkable({c.x, c.y - 1});
    const bool down = grid.IsWalkable({c.x, c.y + 1});

    if (left) fn(Cell{c.x - 1, c.y}, 1.f);
    if (right) fn(Cell{c.x + 1, c.y}, 1.f);
    if (up) fn(Cell{c.x, c.y - 1}, 1.f);
    if (down) fn(Cell{c.x, c.y + 1}, 1.f);
    if (left && up && grid.IsWalkable({c.x - 1, c.y - 1})) fn(Cell{c.x - 1, c.y - 1}, kSqrt2);
    if (right && up && grid.IsWalkable({c.x + 1, c.y - 1})) fn(Cell{c.x + 1, c.y - 1}, kSqrt2);
    if (left && down && grid.IsWalkable({c.x - 1, c.y + 1})) fn(Cell{c.x - 1, c.y + 1}, kSqrt2);
    if (right && down && grid.IsWalkable({c.x + 1, c.y + 1})) fn(Cell{c.x + 1, c.y + 1}, kSqrt2);
}

} // namespace crowdpath
