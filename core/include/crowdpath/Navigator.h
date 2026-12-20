#pragma once

#include "crowdpath/FlowField.h"
#include "crowdpath/SectorGraph.h"

#include <cstdint>
#include <unordered_set>
#include <vector>

namespace crowdpath {

// Congestion-aware routing with queues. Every bottleneck (the narrowest
// opening on a path) keeps a queue: the agents whose path runs through it,
// lined up by how far they still have to walk. While an agent walks one step,
// `throughput * width` agents get through the opening ahead of it; if more
// than that stand at that distance, the rest have to wait. That wait is added
// to the cells they stand in, so the walking cost from the back of a long
// stream includes the whole wait ahead of it, and a detour that is a few
// seconds longer wins when the queue is longer than that.
// Because the queue counts the agents that are *going* through an opening
// (not only the ones jammed in front of it), a group that switches to a
// detour takes its share of the wait along, and the route it left doesn't
// suddenly look free again.
struct CongestionSettings {
    bool enabled = true;
    float throughput = 5.f;          // agents that pass one cell of opening width while walking one cell
    int wideOpening = 32;            // openings at least this wide are never a bottleneck
    float maxCost = 24.f;            // cap on the extra cost of one cell
    float goalClearRadius = 3.f;     // agents gather at the goal: openings this close don't queue
    float switchMargin = 0.2f;       // a cell's wait only changes once it is this much (share) off,
                                     // so routes stay put until another one is clearly better
    float smoothing = 0.5f;          // how far a changed wait moves toward its new value (0..1)
    int refreshFrames = 10;          // queues are re-counted every N frames
    float rebuildThreshold = 1.f;    // flow field rebuilt only if a cell's cost changed this much
    int fieldBudgetCellsPerUpdate = 4000; // average cells per update those rebuilds may cost
                                          // (all budgets count work, not time, so the result is
                                          // the same on every machine)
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

    // A goal inside a wall is moved to the nearest open cell.
    void SetGoal(Vec2 world);
    Vec2 Goal() const { return m_Goal; }
    Cell GoalCell() const { return Grid::CellAt(m_Goal); }

    // Call once per frame with all agent positions (before moving them).
    void Update(const std::vector<Vec2>& agentPositions);

    // Route lookups stop after this many in one update and continue in the
    // next, so moving the goal for a huge crowd never causes one long frame.
    // Agents that are not routed yet simply wait a few frames. It counts
    // lookups, not milliseconds, so the crowd behaves the same on every
    // machine (and in the browser). Zero means no limit.
    void SetLookupBudget(int lookups) { m_LookupBudget = lookups; }

    CongestionSettings& Congestion() { return m_Congestion; }
    // Per cell: the wait (in cells of walking) that its place in the queue
    // of the narrowest opening ahead adds. Summed along a path, it is the wait.
    const std::vector<float>& QueueCost() const { return m_QueueCost; }
    // Per cell: the narrowest opening on its path (-1 = none), named by the
    // first cell of the opening's cross-section.
    const std::vector<int>& Bottleneck() const { return m_Bottleneck; }

    Vec2 SampleFlow(Vec2 world) const { return m_Field.Sample(world); }
    bool CanReachGoal(Vec2 world) const { return m_Field.Covers(Grid::CellAt(world)); }

    const SectorGraph& Graph() const { return m_Graph; }
    const FlowField& Field() const { return m_Field; }
    const std::vector<std::uint8_t>& ActiveSectors() const { return m_Active; }
    const NavigatorStats& Stats() const { return m_Stats; }

private:
    void Reset();
    void OnGridChanged();
    bool MoveGoalOutOfWall();
    void UpdateCongestion(const std::vector<Vec2>& agentPositions);
    void MeasureOpenings();
    void FindBottlenecks();
    int LowestNeighbour(int index) const;
    void MarkUsedSectors(const std::vector<Vec2>& agentPositions, std::vector<std::uint8_t>& sectors) const;
    float UpdateQueues(const std::vector<Vec2>& agentPositions); // returns the biggest cost change

    const Grid& m_Grid;
    SectorGraph m_Graph;
    FlowField m_Field;
    Vec2 m_Goal{};
    std::vector<std::uint8_t> m_Active;
    std::unordered_set<int> m_Unreachable; // cells we know cannot reach the goal
    bool m_FieldDirty{true};
    bool m_FieldBuilt{false};
    int m_LookupBudget{200};
    int m_FramesSinceFieldBuild{0};

    CongestionSettings m_Congestion;
    int m_FramesSinceQueues{0};
    std::vector<std::uint8_t> m_RunX;    // per cell: open cells in its row between walls (capped)
    std::vector<std::uint8_t> m_RunY;    // same for its column
    std::vector<int> m_RunXStart;        // first cell of that row run (names the opening)
    std::vector<int> m_RunYStart;        // first cell of that column run
    std::uint64_t m_OpeningsRevision{0};
    std::vector<int> m_Bottleneck;       // per cell: narrowest opening ahead (cell index)
    std::uint64_t m_BottleneckFieldRevision{0};
    std::vector<int> m_BottleneckWidth;  // per cell: width of that opening
    std::vector<int> m_OpeningWidth;     // per opening (by name): its width
    std::vector<int> m_Steps;            // per cell: steps to that opening
    std::vector<int> m_LineStart;        // per bottleneck cell: where its line starts in m_Lines
    std::vector<int> m_LineLength;
    std::vector<std::pair<int, int>> m_LineList; // (bottleneck cell, line length)
    std::vector<float> m_Lines;          // all queues: agents (then wait) per step of distance
    std::vector<float> m_QueueCost;      // what the field adds per cell
    bool m_HasCongestion{false};
    bool m_CongestionChanged{false};
    long long m_LastFieldCells{0};
    int m_FramesSinceReroute{0};
    bool m_Rerouting{false};
    bool m_ReplanRequested{false};
    std::size_t m_RerouteCursor{0};
    std::vector<Cell> m_RerouteCells;       // one agent cell per occupied sector
    std::vector<std::uint8_t> m_NextActive; // sectors of the routes being re-planned
    std::vector<std::uint8_t> m_Rerouted;   // sectors on a route found in this re-plan

    NavigatorStats m_Stats;
};

} // namespace crowdpath
