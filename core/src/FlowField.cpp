#include "crowdpath/FlowField.h"

#include "Neighbours.h"

#include <algorithm>
#include <cmath>
#include <queue>

namespace crowdpath {

FlowField::FlowField(const Grid& grid)
    : m_Grid{grid}
{
    Clear();
}

void FlowField::Clear()
{
    const std::size_t n = static_cast<std::size_t>(m_Grid.Width()) * m_Grid.Height();
    m_Integration.assign(n, kUnreached);
    m_Direction.assign(n, Vec2{});
    m_LineOfSight.assign(n, 0);
    m_MaxIntegration = 0.f;
    ++m_Revision;
}

void FlowField::Build(Cell goal, const std::vector<std::uint8_t>& activeSectors)
{
    Clear();
    m_Goal = goal;
    if (!m_Grid.IsWalkable(goal))
        return;

    auto active = [&](Cell c) { return activeSectors[m_Grid.SectorOf(c)] != 0; };

    // 1. Integration field: Dijkstra from the goal through the active sectors.
    std::vector<int> visited;
    using Item = std::pair<float, int>;
    std::priority_queue<Item, std::vector<Item>, std::greater<>> open;
    m_Integration[m_Grid.Index(goal)] = 0.f;
    open.push({0.f, m_Grid.Index(goal)});
    while (!open.empty()) {
        const auto [dist, index] = open.top();
        open.pop();
        if (dist > m_Integration[index])
            continue;
        visited.push_back(index);
        const Cell c = m_Grid.CellAt(index);
        // Walking from n into c costs c's terrain cost (we search backwards).
        const float enterCost = m_Grid.Cost(c);
        ForEachNeighbour(m_Grid, c, [&](Cell n, float stepLength) {
            if (!active(n))
                return;
            const int ni = m_Grid.Index(n);
            const float nd = dist + stepLength * enterCost;
            if (nd < m_Integration[ni]) {
                m_Integration[ni] = nd;
                open.push({nd, ni});
            }
        });
    }

    // 2. Line of sight. A cell sees the goal when the straight segment between
    // the two cell centres stays on open cells.
    for (int index : visited) {
        const Cell c = m_Grid.CellAt(index);
        if (LineOfSight(c, goal))
            m_LineOfSight[index] = 1;
    }

    // 3. Flow field: point at the goal if visible, otherwise at the cheapest neighbour.
    for (int index : visited) {
        m_MaxIntegration = std::max(m_MaxIntegration, m_Integration[index]);
        const Cell c = m_Grid.CellAt(index);
        if (c == goal)
            continue;
        if (m_LineOfSight[index]) {
            m_Direction[index] = (Grid::CellCenter(goal) - Grid::CellCenter(c)).Normalized();
            continue;
        }
        float best = m_Integration[index];
        Vec2 dir{};
        ForEachNeighbour(m_Grid, c, [&](Cell n, float) {
            const float v = m_Integration[m_Grid.Index(n)];
            if (v < best) {
                best = v;
                dir = Vec2{static_cast<float>(n.x - c.x), static_cast<float>(n.y - c.y)}.Normalized();
            }
        });
        m_Direction[index] = dir;
    }
}

bool FlowField::SegmentClear(Vec2 a, Vec2 b) const
{
    // Exact grid traversal of the segment (Amanatides & Woo): every cell it
    // touches must be open. When it passes exactly through a cell corner, both
    // side cells must be open, so it never squeezes diagonally between walls.
    Cell c = Grid::CellAt(a);
    const Cell end = Grid::CellAt(b);
    const Vec2 d = b - a;
    const int sx = d.x > 0.f ? 1 : -1;
    const int sy = d.y > 0.f ? 1 : -1;
    constexpr float kFar = 1e30f;
    const float deltaX = d.x != 0.f ? std::abs(1.f / d.x) : kFar;
    const float deltaY = d.y != 0.f ? std::abs(1.f / d.y) : kFar;
    float tMaxX = d.x != 0.f ? ((sx > 0 ? c.x + 1 - a.x : a.x - c.x) * deltaX) : kFar;
    float tMaxY = d.y != 0.f ? ((sy > 0 ? c.y + 1 - a.y : a.y - c.y) * deltaY) : kFar;

    if (!m_Grid.IsWalkable(c))
        return false;
    const int steps = std::abs(end.x - c.x) + std::abs(end.y - c.y);
    for (int i = 0; i < steps && !(c == end); ++i) {
        if (std::abs(tMaxX - tMaxY) < 1e-6f) {
            if (!m_Grid.IsWalkable({c.x + sx, c.y}) || !m_Grid.IsWalkable({c.x, c.y + sy}))
                return false;
            c.x += sx;
            c.y += sy;
            tMaxX += deltaX;
            tMaxY += deltaY;
            ++i;
        } else if (tMaxX < tMaxY) {
            c.x += sx;
            tMaxX += deltaX;
        } else {
            c.y += sy;
            tMaxY += deltaY;
        }
        if (!m_Grid.IsWalkable(c))
            return false;
    }
    return true;
}

bool FlowField::LineOfSight(Cell from, Cell to) const
{
    // A cell "sees" the goal only if every point in it does, so an agent
    // anywhere in the cell can walk straight to the goal. Testing the segments
    // from the cell's (slightly inset) corners is enough for that.
    constexpr float kInset = 0.02f;
    const Vec2 target = Grid::CellCenter(to);
    const float x0 = from.x + kInset;
    const float x1 = from.x + 1.f - kInset;
    const float y0 = from.y + kInset;
    const float y1 = from.y + 1.f - kInset;
    return SegmentClear({x0, y0}, target) && SegmentClear({x1, y0}, target) &&
           SegmentClear({x0, y1}, target) && SegmentClear({x1, y1}, target);
}

Vec2 FlowField::Sample(Vec2 world) const
{
    const Cell c = Grid::CellAt(world);
    if (!Covers(c))
        return {};
    if (c == m_Goal)
        return {};
    if (HasLineOfSight(c))
        return (Grid::CellCenter(m_Goal) - world).Normalized();

    // Bilinear blend of the four nearest cell directions. Cells outside the
    // field (walls, inactive sectors) are skipped and the weights renormalised.
    const float fx = world.x - 0.5f;
    const float fy = world.y - 0.5f;
    const int x0 = static_cast<int>(std::floor(fx));
    const int y0 = static_cast<int>(std::floor(fy));
    const float tx = fx - x0;
    const float ty = fy - y0;
    Vec2 sum{};
    float weight = 0.f;
    for (int j = 0; j <= 1; ++j) {
        for (int i = 0; i <= 1; ++i) {
            const Cell n{x0 + i, y0 + j};
            if (!Covers(n) || n == m_Goal)
                continue;
            const float w = (i ? tx : 1.f - tx) * (j ? ty : 1.f - ty);
            sum += Direction(n) * w;
            weight += w;
        }
    }
    const Vec2 blended = weight > 0.f ? (sum / weight).Normalized() : Vec2{};
    // Never let blending cancel out the cell's own direction entirely.
    return blended.LengthSq() > 0.f ? blended : Direction(c);
}

} // namespace crowdpath
