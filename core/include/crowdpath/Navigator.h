#pragma once

#include "crowdpath/FlowField.h"
#include "crowdpath/SectorGraph.h"

#include <cstdint>
#include <unordered_set>
#include <vector>

namespace crowdpath {

struct NavigatorStats {
    int activeSectors{};
    int pathQueriesLastUpdate{};
    int unreachableCells{};
    double pathMs{};   // time spent in A* during the last update
    double fieldMs{};  // time spent building the flow field during the last update
    double graphMs{};  // time spent rebuilding portals during the last update
};

// Ties the pieces together for one shared goal:
//  1. For every agent whose cell is not yet covered by the flow field, A* over
//     the portal graph finds the sectors it has to walk through.
//  2. Those sectors become active and the flow field is rebuilt over them.
// Agents that share a route reuse each other's sectors, so thousands of
// agents cost only a handful of A* queries.
class Navigator {
public:
    explicit Navigator(const Grid& grid);

    void SetGoal(Vec2 world);
    Vec2 Goal() const { return m_Goal; }
    Cell GoalCell() const { return Grid::CellAt(m_Goal); }

    // Call once per frame with all agent positions (before moving them).
    void Update(const std::vector<Vec2>& agentPositions);

    Vec2 SampleFlow(Vec2 world) const { return m_Field.Sample(world); }
    bool CanReachGoal(Vec2 world) const { return m_Field.Covers(Grid::CellAt(world)); }

    const SectorGraph& Graph() const { return m_Graph; }
    const FlowField& Field() const { return m_Field; }
    const std::vector<std::uint8_t>& ActiveSectors() const { return m_Active; }
    const NavigatorStats& Stats() const { return m_Stats; }

private:
    void Reset();

    const Grid& m_Grid;
    SectorGraph m_Graph;
    FlowField m_Field;
    Vec2 m_Goal{};
    std::vector<std::uint8_t> m_Active;
    std::unordered_set<int> m_Unreachable; // cells we know cannot reach the goal
    bool m_FieldDirty{true};
    NavigatorStats m_Stats;
};

} // namespace crowdpath
