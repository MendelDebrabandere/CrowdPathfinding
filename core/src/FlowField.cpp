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

void FlowField::Build(Cell goal, const std::vector<std::uint8_t>& activeSectors,
                      const std::vector<float>* extraCost)
{
    Clear();
    m_Goal = goal;
    if (!m_Grid.IsWalkable(goal))
        return;

    const int w = m_Grid.Width();
    const int h = m_Grid.Height();

    // Cells the search may enter: walkable and inside an active sector.
    // Precomputing this keeps the inner loop to plain array lookups.
    std::vector<std::uint8_t> open(static_cast<std::size_t>(w) * h, 0);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
            open[y * w + x] = m_Grid.IsWalkable({x, y}) && activeSectors[m_Grid.SectorOf({x, y})];
    auto isOpen = [&](int x, int y) { return x >= 0 && y >= 0 && x < w && y < h && open[y * w + x]; };

    // 1. Integration field: Dijkstra from the goal through the active sectors.
    // Diagonal steps need both side cells open, so paths never cut wall corners.
    std::vector<int> visited;
    using Item = std::pair<float, int>;
    std::vector<Item> heapStorage;
    heapStorage.reserve(4096);
    std::priority_queue<Item, std::vector<Item>, std::greater<>> heap(std::greater<>{}, std::move(heapStorage));
    m_Integration[m_Grid.Index(goal)] = 0.f;
    heap.push({0.f, m_Grid.Index(goal)});
    while (!heap.empty()) {
        const auto [dist, index] = heap.top();
        heap.pop();
        if (dist > m_Integration[index])
            continue;
        visited.push_back(index);
        const int x = index % w;
        const int y = index / w;
        // Walking from a neighbour into this cell costs this cell's terrain cost
        // (the search runs backwards from the goal).
        const float enterCost = m_Grid.Costs()[index] + (extraCost ? (*extraCost)[index] : 0.f);
        auto relax = [&](int nx, int ny, float stepLength) {
            const int ni = ny * w + nx;
            const float nd = dist + stepLength * enterCost;
            if (nd < m_Integration[ni]) {
                m_Integration[ni] = nd;
                heap.push({nd, ni});
            }
        };
        const bool l = isOpen(x - 1, y), r = isOpen(x + 1, y), u = isOpen(x, y - 1), d = isOpen(x, y + 1);
        if (l) relax(x - 1, y, 1.f);
        if (r) relax(x + 1, y, 1.f);
        if (u) relax(x, y - 1, 1.f);
        if (d) relax(x, y + 1, 1.f);
        if (l && u && isOpen(x - 1, y - 1)) relax(x - 1, y - 1, kSqrt2);
        if (r && u && isOpen(x + 1, y - 1)) relax(x + 1, y - 1, kSqrt2);
        if (l && d && isOpen(x - 1, y + 1)) relax(x - 1, y + 1, kSqrt2);
        if (r && d && isOpen(x + 1, y + 1)) relax(x + 1, y + 1, kSqrt2);
    }

    // 2. Line of sight. A cell can only see the goal if its walking cost equals
    // the obstacle-free octile distance, so the (expensive) ray test is skipped
    // for every cell that had to walk around something (a wall, rough terrain
    // or a crowd).
    for (int index : visited) {
        const Cell c = m_Grid.CellAt(index);
        const float dx = static_cast<float>(std::abs(c.x - goal.x));
        const float dy = static_cast<float>(std::abs(c.y - goal.y));
        const float octile = std::max(dx, dy) + (kSqrt2 - 1.f) * std::min(dx, dy);
        if (m_Integration[index] <= octile + 1e-3f && LineOfSight(c, goal))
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
