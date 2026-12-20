#include "crowdpath/SectorGraph.h"

#include "Neighbours.h"

#include <algorithm>
#include <limits>
#include <queue>

namespace crowdpath {

namespace {

constexpr float kInf = std::numeric_limits<float>::infinity();

// Octile distance: an admissible A* heuristic for 8-way movement with costs >= 1.
float Octile(Cell a, Cell b)
{
    const float dx = static_cast<float>(std::abs(a.x - b.x));
    const float dy = static_cast<float>(std::abs(a.y - b.y));
    return std::max(dx, dy) + (kSqrt2 - 1.f) * std::min(dx, dy);
}

} // namespace

SectorGraph::SectorGraph(const Grid& grid)
    : m_Grid{grid}
{
    Rebuild();
}

void SectorGraph::Rebuild()
{
    m_Portals.clear();
    m_PortalsInSector.assign(m_Grid.SectorCount(), {});

    for (int sy = 0; sy < m_Grid.SectorsY(); ++sy) {
        for (int sx = 0; sx < m_Grid.SectorsX(); ++sx) {
            const int sector = sy * m_Grid.SectorsX() + sx;
            if (sx + 1 < m_Grid.SectorsX())
                BuildPortalsBetween(sector, sector + 1, true);
            if (sy + 1 < m_Grid.SectorsY())
                BuildPortalsBetween(sector, sector + m_Grid.SectorsX(), false);
        }
    }

    m_Edges.assign(m_Portals.size(), {});
    for (int sector = 0; sector < m_Grid.SectorCount(); ++sector)
        BuildEdgesInSector(sector);

    m_BuiltRevision = m_Grid.Revision();
    m_TreeGoal.reset();
    m_PortalPenalty.clear(); // portal indices changed
}

int SectorGraph::SectorAfter(int state) const
{
    const Portal& p = m_Portals[state / 2];
    return state % 2 == 0 ? p.sectorB : p.sectorA;
}

int SectorGraph::SectorBefore(int state) const
{
    const Portal& p = m_Portals[state / 2];
    return state % 2 == 0 ? p.sectorA : p.sectorB;
}

float SectorGraph::CrossCost(int state) const
{
    return m_Grid.Cost(m_Portals[state / 2].CellIn(SectorAfter(state))) + PortalPenalty(state / 2);
}

void SectorGraph::BuildPortalsBetween(int sectorA, int sectorB, bool horizontalNeighbour)
{
    Cell minA, maxA;
    m_Grid.SectorBounds(sectorA, minA, maxA);

    // Walk along the shared border. For a horizontal neighbour (B is to the
    // right of A) the border is a column; otherwise (B is below A) a row.
    const int length = horizontalNeighbour ? maxA.y - minA.y : maxA.x - minA.x;
    auto cellOnA = [&](int i) {
        return horizontalNeighbour ? Cell{maxA.x - 1, minA.y + i} : Cell{minA.x + i, maxA.y - 1};
    };
    auto cellOnB = [&](int i) {
        return horizontalNeighbour ? Cell{maxA.x, minA.y + i} : Cell{minA.x + i, maxA.y};
    };

    int runStart = -1;
    for (int i = 0; i <= length; ++i) {
        const bool open = i < length && m_Grid.IsWalkable(cellOnA(i)) && m_Grid.IsWalkable(cellOnB(i));
        if (open && runStart < 0) {
            runStart = i;
        } else if (!open && runStart >= 0) {
            const int mid = (runStart + i - 1) / 2;
            Portal portal;
            portal.sectorA = sectorA;
            portal.sectorB = sectorB;
            portal.cellA = cellOnA(mid);
            portal.cellB = cellOnB(mid);
            portal.firstA = cellOnA(runStart);
            portal.lastA = cellOnA(i - 1);
            const int index = static_cast<int>(m_Portals.size());
            m_Portals.push_back(portal);
            m_PortalsInSector[sectorA].push_back(index);
            m_PortalsInSector[sectorB].push_back(index);
            runStart = -1;
        }
    }
}

int SectorGraph::LocalIndex(int sector, Cell c) const
{
    Cell min, max;
    m_Grid.SectorBounds(sector, min, max);
    return (c.y - min.y) * (max.x - min.x) + (c.x - min.x);
}

void SectorGraph::SectorDistances(int sector, Cell from, std::vector<float>& out) const
{
    Cell min, max;
    m_Grid.SectorBounds(sector, min, max);
    const int w = max.x - min.x;
    const int h = max.y - min.y;
    out.assign(static_cast<std::size_t>(w) * h, kInf);
    if (!m_Grid.IsWalkable(from))
        return;

    using Item = std::pair<float, int>; // distance, local index
    std::priority_queue<Item, std::vector<Item>, std::greater<>> open;
    out[LocalIndex(sector, from)] = 0.f;
    open.push({0.f, LocalIndex(sector, from)});

    while (!open.empty()) {
        const auto [dist, local] = open.top();
        open.pop();
        if (dist > out[local])
            continue;
        const Cell c{min.x + local % w, min.y + local / w};
        ForEachNeighbour(m_Grid, c, [&](Cell n, float stepLength) {
            if (n.x < min.x || n.y < min.y || n.x >= max.x || n.y >= max.y)
                return;
            const float nd = dist + stepLength * m_Grid.Cost(n);
            const int nl = LocalIndex(sector, n);
            if (nd < out[nl]) {
                out[nl] = nd;
                open.push({nd, nl});
            }
        });
    }
}

void SectorGraph::BuildEdgesInSector(int sector)
{
    const std::vector<int>& portals = m_PortalsInSector[sector];
    std::vector<float> dist;
    for (std::size_t i = 0; i < portals.size(); ++i) {
        const Portal& from = m_Portals[portals[i]];
        SectorDistances(sector, from.CellIn(sector), dist);
        for (std::size_t j = 0; j < portals.size(); ++j) {
            if (i == j)
                continue;
            const Portal& to = m_Portals[portals[j]];
            const float d = dist[LocalIndex(sector, to.CellIn(sector))];
            if (d < kInf)
                m_Edges[portals[i]].push_back({portals[j], sector, d});
        }
    }
}

std::optional<SectorPath> SectorGraph::FindPath(Cell start, Cell goal) const
{
    if (!m_Grid.IsWalkable(start) || !m_Grid.IsWalkable(goal))
        return std::nullopt;

    const int startSector = m_Grid.SectorOf(start);
    const int goalSector = m_Grid.SectorOf(goal);

    // Distances inside the start and goal sectors connect the two real cells
    // to the portal graph.
    std::vector<float> fromStart;
    std::vector<float> fromGoal;
    SectorDistances(startSector, start, fromStart);
    SectorDistances(goalSector, goal, fromGoal);

    float bestCost = kInf;
    if (startSector == goalSector)
        bestCost = fromStart[LocalIndex(startSector, goal)];

    // A* over portal crossings. A search state is "just crossed portal p,
    // moving from one of its sectors into the other", so the same portal can be
    // used in both directions. g = cost to stand on the far side of the portal.
    const int stateCount = static_cast<int>(m_Portals.size()) * 2;
    auto stateOf = [](int portal, bool intoB) { return portal * 2 + (intoB ? 0 : 1); };

    std::vector<float> g(stateCount, kInf);
    std::vector<int> parent(stateCount, -1);
    using Item = std::pair<float, int>; // f, state
    std::priority_queue<Item, std::vector<Item>, std::greater<>> open;

    auto push = [&](int state, float cost, int from) {
        if (cost >= g[state])
            return;
        g[state] = cost;
        parent[state] = from;
        const Portal& p = m_Portals[state / 2];
        open.push({cost + Octile(p.CellIn(SectorAfter(state)), goal), state});
    };

    for (int pi : m_PortalsInSector[startSector]) {
        const Portal& p = m_Portals[pi];
        const float d = fromStart[LocalIndex(startSector, p.CellIn(startSector))];
        if (d == kInf)
            continue;
        const int state = stateOf(pi, p.sectorA == startSector);
        push(state, d + CrossCost(state), -1);
    }

    int bestState = -1;
    while (!open.empty()) {
        const auto [f, state] = open.top();
        open.pop();
        if (f >= bestCost)
            break; // nothing left in the queue can beat the best complete path
        const Portal& p = m_Portals[state / 2];
        const int here = SectorAfter(state);
        const Cell hereCell = p.CellIn(here);
        if (f > g[state] + Octile(hereCell, goal) + 1e-3f)
            continue; // stale queue entry

        if (here == goalSector) {
            const float total = g[state] + fromGoal[LocalIndex(goalSector, hereCell)];
            if (total < bestCost) {
                bestCost = total;
                bestState = state;
            }
        }

        for (const Edge& e : m_Edges[state / 2]) {
            if (e.sector != here)
                continue; // that edge runs through the sector we just left
            const Portal& next = m_Portals[e.to];
            const int nextState = stateOf(e.to, next.sectorA == here);
            push(nextState, g[state] + e.cost + CrossCost(nextState), state);
        }
    }

    if (bestCost == kInf)
        return std::nullopt;

    SectorPath path;
    path.cost = bestCost;
    if (bestState < 0) {
        path.sectors.push_back(startSector); // start and goal share a sector
        return path;
    }
    for (int s = bestState; s >= 0; s = parent[s])
        path.sectors.push_back(SectorAfter(s));
    path.sectors.push_back(startSector);
    std::reverse(path.sectors.begin(), path.sectors.end());
    return path;
}

void SectorGraph::BuildGoalTree(Cell goal)
{
    m_TreeGoal = goal;
    const int stateCount = static_cast<int>(m_Portals.size()) * 2;
    m_TreeCost.assign(stateCount, kInf);
    m_TreeNext.assign(stateCount, -1);
    if (!m_Grid.IsWalkable(goal))
        return;

    const int goalSector = m_Grid.SectorOf(goal);
    std::vector<float> fromGoal;
    SectorDistances(goalSector, goal, fromGoal);

    // Backwards Dijkstra: seed with every crossing that ends in the goal sector.
    using Item = std::pair<float, int>;
    std::priority_queue<Item, std::vector<Item>, std::greater<>> open;
    for (int pi : m_PortalsInSector[goalSector]) {
        const Portal& p = m_Portals[pi];
        const int state = pi * 2 + (p.sectorB == goalSector ? 0 : 1);
        const float d = fromGoal[LocalIndex(goalSector, p.CellIn(goalSector))];
        if (d < m_TreeCost[state]) {
            m_TreeCost[state] = d;
            open.push({d, state});
        }
    }

    while (!open.empty()) {
        const auto [cost, state] = open.top();
        open.pop();
        if (cost > m_TreeCost[state])
            continue;
        // Any crossing that lands in the sector this state leaves from, and
        // then walks to this state's portal, is a predecessor.
        const int q = state / 2;
        const int via = SectorBefore(state);
        const float crossCost = CrossCost(state);
        for (const Edge& e : m_Edges[q]) {
            if (e.sector != via)
                continue;
            const Portal& p = m_Portals[e.to];
            const int prev = e.to * 2 + (p.sectorB == via ? 0 : 1);
            const float c = cost + crossCost + e.cost;
            if (c < m_TreeCost[prev]) {
                m_TreeCost[prev] = c;
                m_TreeNext[prev] = state;
                open.push({c, prev});
            }
        }
    }
}

std::optional<SectorPath> SectorGraph::RouteToGoal(Cell start) const
{
    if (!m_TreeGoal || !m_Grid.IsWalkable(start) || !m_Grid.IsWalkable(*m_TreeGoal))
        return std::nullopt;

    const Cell goal = *m_TreeGoal;
    const int startSector = m_Grid.SectorOf(start);
    std::vector<float> fromStart;
    SectorDistances(startSector, start, fromStart);

    float best = kInf;
    int bestState = -1;
    if (startSector == m_Grid.SectorOf(goal))
        best = fromStart[LocalIndex(startSector, goal)];

    for (int pi : m_PortalsInSector[startSector]) {
        const Portal& p = m_Portals[pi];
        const float d = fromStart[LocalIndex(startSector, p.CellIn(startSector))];
        if (d == kInf)
            continue;
        const int state = pi * 2 + (p.sectorA == startSector ? 0 : 1);
        const float total = d + CrossCost(state) + m_TreeCost[state];
        if (total < best) {
            best = total;
            bestState = state;
        }
    }
    if (best == kInf)
        return std::nullopt;

    SectorPath path;
    path.cost = best;
    path.sectors.push_back(startSector);
    for (int s = bestState; s >= 0; s = m_TreeNext[s])
        path.sectors.push_back(SectorAfter(s));
    return path;
}

} // namespace crowdpath
