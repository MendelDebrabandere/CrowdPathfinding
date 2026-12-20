#pragma once

#include "crowdpath/FlowField.h"
#include "crowdpath/SectorGraph.h"

#include <cstdint>
#include <unordered_set>
#include <vector>

namespace crowdpath {

// Congestion-aware routing (the idea behind "continuum crowds"): cells with
// more agents than they comfortably hold cost more to walk through, so a
// narrow shortcut that is jammed looks longer than a free detour and the crowd
// spreads over both. Only agents that are held up count (a dense crowd that
// flows freely is fine), and the density is blurred over neighbouring cells
// and smoothed over time so routes don't flicker.
struct CongestionSettings {
    bool enabled = true;
    float comfortableDensity = 1.0f; // agents per cell before a cell counts as crowded
    float freeSpeed = 4.f;           // agents at least this fast (cells/s) don't count as jammed
    float costPerAgent = 3.f;        // extra walking cost per agent above that
    float maxCost = 24.f;            // cap on the extra cost of one cell
    float goalClearRadius = 3.f;     // no penalty this close to the goal (agents gather there)
    float smoothing = 0.5f;          // weight of the newest density sample (0..1)
    int refreshFrames = 10;          // density sampled into costs every N frames
    float rebuildThreshold = 1.f;    // flow field rebuilt only if a cell's cost changed this much
    double fieldBudgetMsPerFrame = 0.5; // average time per frame those rebuilds may take
    int rerouteFrames = 60;          // sector routes re-planned every N frames
};

struct NavigatorStats {
    int activeSectors{};
    int pathQueriesLastUpdate{};
    int unreachableCells{};
    double pathMs{};   // time spent in A* during the last update
    double fieldMs{};  // time spent building the flow field during the last update
    double graphMs{};  // time spent rebuilding portals during the last update
    bool lookupsPending{}; // the lookup budget ran out; more routes follow next update
    bool rerouting{};      // routes are being re-planned around congestion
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

    // Call once per frame with all agent positions (before moving them), and
    // their velocities if available (used to tell a jam from a moving crowd).
    void Update(const std::vector<Vec2>& agentPositions, const std::vector<Vec2>& agentVelocities = {});

    // Route lookups stop once this much time was spent in one update and
    // continue in the next, so moving the goal for a huge crowd never causes
    // one long frame. Agents that are not routed yet simply wait a few frames.
    // Zero means no limit.
    void SetLookupBudgetMs(double ms) { m_LookupBudgetMs = ms; }

    CongestionSettings& Congestion() { return m_Congestion; }
    // Smoothed agents per cell, and the extra cost the field uses for it.
    const std::vector<float>& Density() const { return m_Density; }
    const std::vector<float>& CongestionCost() const { return m_CongestionCost; }

    Vec2 SampleFlow(Vec2 world) const { return m_Field.Sample(world); }
    bool CanReachGoal(Vec2 world) const { return m_Field.Covers(Grid::CellAt(world)); }

    const SectorGraph& Graph() const { return m_Graph; }
    const FlowField& Field() const { return m_Field; }
    const std::vector<std::uint8_t>& ActiveSectors() const { return m_Active; }
    const NavigatorStats& Stats() const { return m_Stats; }

private:
    void Reset();
    void UpdateCongestion(const std::vector<Vec2>& agentPositions, const std::vector<Vec2>& agentVelocities);

    const Grid& m_Grid;
    SectorGraph m_Graph;
    FlowField m_Field;
    Vec2 m_Goal{};
    std::vector<std::uint8_t> m_Active;
    std::unordered_set<int> m_Unreachable; // cells we know cannot reach the goal
    bool m_FieldDirty{true};
    bool m_FieldBuilt{false};
    double m_LookupBudgetMs{3.0};
    int m_FramesSinceFieldBuild{0};

    CongestionSettings m_Congestion;
    std::vector<float> m_DensitySum;     // agents counted per cell since the last refresh
    int m_DensityFrames{0};
    std::vector<float> m_Density;
    std::vector<float> m_Sample;         // scratch: this refresh's (blurred) density
    std::vector<float> m_CongestionCost;
    bool m_HasCongestion{false};
    bool m_CongestionChanged{false};
    double m_LastFieldMs{0.0};
    int m_FramesSinceReroute{0};
    bool m_Rerouting{false};
    std::size_t m_RerouteCursor{0};
    std::vector<Cell> m_RerouteCells;       // one agent cell per occupied sector
    std::vector<std::uint8_t> m_NextActive; // sectors of the routes being re-planned

    NavigatorStats m_Stats;
};

} // namespace crowdpath
