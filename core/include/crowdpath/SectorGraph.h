#pragma once

#include "crowdpath/Grid.h"

#include <optional>
#include <vector>

namespace crowdpath {

// A portal is a contiguous opening ("window") on the border between two
// neighbouring sectors. Agents cross from sector A into sector B through it.
struct Portal {
    int sectorA{};
    int sectorB{};
    Cell cellA{}; // middle cell of the window on sector A's side
    Cell cellB{}; // middle cell of the window on sector B's side
    Cell firstA{}; // first and last cell of the window on sector A's side,
    Cell lastA{};  // used for drawing the opening

    Cell CellIn(int sector) const { return sector == sectorA ? cellA : cellB; }
    int Other(int sector) const { return sector == sectorA ? sectorB : sectorA; }
};

// Result of a high-level path query: the sectors an agent walks through, from
// its own sector to the goal sector, plus the estimated path cost.
struct SectorPath {
    std::vector<int> sectors;
    float cost{};
};

// The high-level graph: portals are nodes, and two portals are connected when
// an agent can walk between them inside a shared sector. Edge costs are the
// real walking distance, so A* on this graph finds near-optimal routes and
// never sends agents into a part of a sector that is cut off by walls.
class SectorGraph {
public:
    explicit SectorGraph(const Grid& grid);

    // Rebuilds every portal and edge. Call after the grid changes.
    void Rebuild();
    bool IsStale() const { return m_BuiltRevision != m_Grid.Revision(); }

    // Finds the sectors to walk through from `start` to `goal`.
    // Returns nothing when the goal cannot be reached.
    std::optional<SectorPath> FindPath(Cell start, Cell goal) const;

    // Same result as FindPath, but for many agents sharing one goal: one
    // Dijkstra from the goal over the whole portal graph (BuildGoalTree), after
    // which each agent's route is a cheap lookup. Rebuild the tree whenever
    // the goal or the grid changes.
    void BuildGoalTree(Cell goal);
    std::optional<SectorPath> RouteToGoal(Cell start) const;
    bool HasGoalTree() const { return m_TreeGoal.has_value(); }
    void InvalidateGoalTree() { m_TreeGoal.reset(); }

    // Extra cost for crossing each portal (one value per portal, e.g. how
    // crowded it is). Used by FindPath and by the next BuildGoalTree.
    void SetPortalPenalties(std::vector<float> penalties) { m_PortalPenalty = std::move(penalties); }
    float PortalPenalty(int portal) const
    {
        return portal < static_cast<int>(m_PortalPenalty.size()) ? m_PortalPenalty[portal] : 0.f;
    }

    const std::vector<Portal>& Portals() const { return m_Portals; }

    struct Edge {
        int to{};       // portal index
        int sector{};   // sector the edge runs through
        float cost{};
    };
    const std::vector<Edge>& EdgesOf(int portal) const { return m_Edges[portal]; }

private:
    void BuildPortalsBetween(int sectorA, int sectorB, bool horizontalNeighbour);
    void BuildEdgesInSector(int sector);

    // Walking distance from `from` to every cell of `sector` (only cells inside
    // the sector are visited). Unreachable cells get +infinity.
    void SectorDistances(int sector, Cell from, std::vector<float>& out) const;
    int LocalIndex(int sector, Cell c) const;

    // A search state is "just crossed portal p": state 2p enters sectorB,
    // state 2p+1 enters sectorA.
    int SectorAfter(int state) const;
    int SectorBefore(int state) const;
    // Cost of stepping through a portal in the direction of `state`.
    float CrossCost(int state) const;

    const Grid& m_Grid;
    std::vector<Portal> m_Portals;
    std::vector<std::vector<Edge>> m_Edges;
    std::vector<std::vector<int>> m_PortalsInSector;
    std::vector<float> m_PortalPenalty;
    std::uint64_t m_BuiltRevision{0};

    std::optional<Cell> m_TreeGoal;
    std::vector<float> m_TreeCost;  // cost from a state to the goal
    std::vector<int> m_TreeNext;    // next state toward the goal, -1 = goal sector reached
};

} // namespace crowdpath
