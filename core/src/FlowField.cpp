#include "crowdpath/FlowField.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <iterator>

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
    m_Open.assign(n, 0);
    m_Built.assign(m_Grid.SectorCount(), 0);
    m_Order.clear();
    m_MaxIntegration = 0.f;
    m_ExtraCost = nullptr;
    ++m_Revision;
}

void FlowField::Build(Cell goal, const std::vector<std::uint8_t>& activeSectors,
                      const std::vector<float>* extraCost)
{
    Clear();
    m_Goal = goal;
    m_ExtraCost = extraCost;
    if (!m_Grid.IsWalkable(goal))
        return;

    OpenSectors(activeSectors);
    const int goalIndex = m_Grid.Index(goal);
    m_Integration[goalIndex] = 0.f;
    m_Heap.clear();
    m_Heap.push_back({0.f, goalIndex});
    Propagate();
}

bool FlowField::Extend(const std::vector<std::uint8_t>& activeSectors)
{
    if (m_Order.empty())
        return false;
    for (int s = 0; s < m_Grid.SectorCount(); ++s)
        if (m_Built[s] && !activeSectors[s])
            return false; // a sector was dropped: only a full build can shrink the field
    const std::vector<int> added = OpenSectors(activeSectors);
    if (added.empty())
        return true;

    // Seed the wave with every new cell that touches the field. From there it
    // spreads into the new sectors, and back into the old ones wherever the
    // new sectors turn out to be a shortcut.
    const int w = m_Grid.Width();
    m_Heap.clear();
    for (int index : added) {
        const int x = index % w;
        const int y = index / w;
        const float nd = Solve(x, y, CostOf(index));
        if (nd < m_Integration[index]) {
            m_Integration[index] = nd;
            m_Heap.push_back({nd, index});
        }
    }
    std::make_heap(m_Heap.begin(), m_Heap.end(), std::greater<>{});
    Propagate();
    return true;
}

std::vector<int> FlowField::OpenSectors(const std::vector<std::uint8_t>& activeSectors)
{
    std::vector<int> added;
    for (int s = 0; s < m_Grid.SectorCount(); ++s) {
        if (!activeSectors[s] || m_Built[s])
            continue;
        m_Built[s] = 1;
        Cell min, max;
        m_Grid.SectorBounds(s, min, max);
        for (int y = min.y; y < max.y; ++y)
            for (int x = min.x; x < max.x; ++x)
                if (m_Grid.IsWalkable({x, y})) {
                    const int index = m_Grid.Index({x, y});
                    m_Open[index] = 1;
                    added.push_back(index);
                }
    }
    return added;
}

float FlowField::CostOf(int index) const
{
    // Walking through a cell costs its terrain cost (plus congestion).
    return m_Grid.Costs()[index] + (m_ExtraCost ? (*m_ExtraCost)[index] : 0.f);
}

float FlowField::Value(int x, int y) const
{
    const int w = m_Grid.Width();
    if (x < 0 || y < 0 || x >= w || y >= m_Grid.Height() || !m_Open[y * w + x])
        return kUnreached;
    return m_Integration[y * w + x];
}

float FlowField::Solve(int x, int y, float cost) const
{
    // Solves (T - a)^2 + (T - b)^2 = cost^2 for T, where a and b are the
    // smallest neighbour values along each axis (one-axis update if only one
    // is usable).
    const float a = std::min(Value(x - 1, y), Value(x + 1, y));
    const float b = std::min(Value(x, y - 1), Value(x, y + 1));
    const float lo = std::min(a, b);
    const float hi = std::max(a, b);
    if (lo >= kUnreached)
        return kUnreached;
    if (hi >= kUnreached || hi - lo >= cost)
        return lo + cost;
    const float d = hi - lo;
    return 0.5f * (lo + hi + std::sqrt(2.f * cost * cost - d * d));
}

void FlowField::Propagate()
{
    // 1. Integration field: the walking cost from every cell to the goal,
    // found with the fast marching method (Sethian, 1996). It grows outward
    // from the goal like Dijkstra, but a cell's value is solved from both its
    // horizontal and its vertical neighbour at once, as if a wave front were
    // passing over the grid. The result approximates real straight-line
    // distances in every direction, not just the eight grid directions, so
    // the walking directions below come out smooth and don't tie.
    //
    // The heap holds the cells whose value just dropped. A cell is taken out
    // in order of its value and passes the change on to its neighbours; a
    // neighbour that was already settled is only touched again if its value
    // really goes down (an extension that opened a shortcut).
    const int w = m_Grid.Width();
    const int h = m_Grid.Height();
    std::vector<int> changed;
    auto cmp = std::greater<>{};
    while (!m_Heap.empty()) {
        std::pop_heap(m_Heap.begin(), m_Heap.end(), cmp);
        const auto [dist, index] = m_Heap.back();
        m_Heap.pop_back();
        if (dist > m_Integration[index])
            continue; // stale entry
        changed.push_back(index);
        const int x = index % w;
        const int y = index / w;
        const int next[4][2] = {{x - 1, y}, {x + 1, y}, {x, y - 1}, {x, y + 1}};
        for (const auto& n : next) {
            if (n[0] < 0 || n[1] < 0 || n[0] >= w || n[1] >= h)
                continue;
            const int ni = n[1] * w + n[0];
            // A new value is never below the one just taken out, so cells at
            // or below it are final.
            if (!m_Open[ni] || m_Integration[ni] <= dist)
                continue;
            const float nd = Solve(n[0], n[1], CostOf(ni));
            if (nd < m_Integration[ni] - 1e-4f) {
                m_Integration[ni] = nd;
                m_Heap.push_back({nd, ni});
                std::push_heap(m_Heap.begin(), m_Heap.end(), cmp);
            }
        }
    }
    if (changed.empty())
        return;

    // Keep the covered cells ordered by value. Cells come out of the heap in
    // order of value and each one only once (a value never drops below the
    // one being taken out), so `changed` is already sorted; merge it into the
    // cells that kept their value (still sorted too).
    std::vector<std::uint8_t>& isChanged = m_Scratch;
    isChanged.assign(m_Integration.size(), 0);
    for (int index : changed)
        isChanged[index] = 1;
    auto byValue = [&](int a, int b) {
        return m_Integration[a] < m_Integration[b] || (m_Integration[a] == m_Integration[b] && a < b);
    };
    std::vector<int> kept;
    kept.reserve(m_Order.size());
    for (int index : m_Order)
        if (!isChanged[index])
            kept.push_back(index);
    m_Order.clear();
    m_Order.reserve(kept.size() + changed.size());
    std::merge(kept.begin(), kept.end(), changed.begin(), changed.end(), std::back_inserter(m_Order), byValue);

    // 2. Flow field: the changed cells and their neighbours (whose slope
    // changed with them) point down the slope of the integration field.
    for (int index : changed) {
        m_MaxIntegration = std::max(m_MaxIntegration, m_Integration[index]);
        UpdateDirection(index);
        const int x = index % w;
        const int y = index / w;
        if (x > 0 && !isChanged[index - 1]) UpdateDirection(index - 1);
        if (x + 1 < w && !isChanged[index + 1]) UpdateDirection(index + 1);
        if (y > 0 && !isChanged[index - w]) UpdateDirection(index - w);
        if (y + 1 < h && !isChanged[index + w]) UpdateDirection(index + w);
    }
    ++m_Revision;
}

void FlowField::UpdateDirection(int index)
{
    if (m_Integration[index] >= kUnreached)
        return;
    const Cell c = m_Grid.CellAt(index);
    if (c == m_Goal) {
        m_Direction[index] = {};
        return;
    }
    // Along each axis take the steeper downhill side (one-sided differences,
    // so walls and unreached cells are never used).
    const int x = c.x;
    const int y = c.y;
    const float here = m_Integration[index];
    auto downhill = [&](float minus, float plus) {
        if (plus < minus && plus < here)
            return here - plus;
        if (minus < here)
            return -(here - minus);
        return 0.f;
    };
    Vec2 dir{downhill(Value(x - 1, y), Value(x + 1, y)), downhill(Value(x, y - 1), Value(x, y + 1))};
    // Don't aim diagonally into the corner of a wall: keep the main axis.
    if (dir.x != 0.f && dir.y != 0.f && Value(x + (dir.x > 0.f ? 1 : -1), y + (dir.y > 0.f ? 1 : -1)) >= kUnreached) {
        if (std::abs(dir.x) >= std::abs(dir.y))
            dir.y = 0.f;
        else
            dir.x = 0.f;
    }
    m_Direction[index] = dir.Normalized();
}

Vec2 FlowField::Sample(Vec2 world) const
{
    const Cell c = Grid::CellAt(world);
    if (!Covers(c))
        return {};
    if (c == m_Goal)
        return {};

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
