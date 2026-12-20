#include "crowdpath/Navigator.h"

#include <chrono>

namespace crowdpath {

namespace {

using Clock = std::chrono::steady_clock;

double MsSince(Clock::time_point start)
{
    return std::chrono::duration<double, std::milli>(Clock::now() - start).count();
}

} // namespace

Navigator::Navigator(const Grid& grid)
    : m_Grid{grid}
    , m_Graph{grid}
    , m_Field{grid}
{
    Reset();
}

void Navigator::SetGoal(Vec2 world)
{
    m_Goal = world;
    Reset();
}

void Navigator::Reset()
{
    m_Graph.InvalidateGoalTree();
    m_Active.assign(m_Grid.SectorCount(), 0);
    m_Unreachable.clear();
    m_Field.Clear();
    m_FieldDirty = true;
}

void Navigator::Update(const std::vector<Vec2>& agentPositions)
{
    m_Stats.pathQueriesLastUpdate = 0;
    m_Stats.pathMs = 0.0;
    m_Stats.fieldMs = 0.0;
    m_Stats.graphMs = 0.0;

    if (m_Graph.IsStale()) {
        const auto start = Clock::now();
        m_Graph.Rebuild();
        m_Stats.graphMs = MsSince(start);
        Reset();
    }

    const Cell goal = GoalCell();
    if (!m_Grid.IsWalkable(goal)) {
        m_Stats.activeSectors = 0;
        return;
    }
    if (!m_Active[m_Grid.SectorOf(goal)]) {
        m_Active[m_Grid.SectorOf(goal)] = 1;
        m_FieldDirty = true;
    }

    // Sectors activated during this update: agents standing in them will be
    // covered once the field is rebuilt, so they don't need their own query.
    std::vector<std::uint8_t> addedNow(m_Grid.SectorCount(), 0);
    const auto pathStart = Clock::now();
    m_Stats.lookupsPending = false;
    for (const Vec2& pos : agentPositions) {
        const Cell c = Grid::CellAt(pos);
        if (!m_Grid.IsWalkable(c) || m_Field.Covers(c))
            continue;
        const int sector = m_Grid.SectorOf(c);
        if (addedNow[sector] || (m_FieldDirty && m_Active[sector]))
            continue; // covered as soon as the pending field rebuild runs
        const int index = m_Grid.Index(c);
        if (m_Unreachable.count(index))
            continue;

        if (m_LookupBudgetMs > 0.0 && m_Stats.pathQueriesLastUpdate % 8 == 7 &&
            MsSince(pathStart) > m_LookupBudgetMs) {
            m_Stats.lookupsPending = true;
            break;
        }
        ++m_Stats.pathQueriesLastUpdate;
        if (!m_Graph.HasGoalTree())
            m_Graph.BuildGoalTree(goal);
        const auto path = m_Graph.RouteToGoal(c);
        if (!path) {
            m_Unreachable.insert(index);
            continue;
        }
        for (int s : path->sectors) {
            if (!m_Active[s]) {
                m_Active[s] = 1;
                addedNow[s] = 1;
                m_FieldDirty = true;
            }
        }
        // The agent's own sector may already be active (e.g. a walled-off
        // pocket of an active sector); count it as handled for this frame.
        addedNow[sector] = 1;
    }
    m_Stats.pathMs = MsSince(pathStart);

    // While routes are still coming in, rebuild the field only now and then
    // instead of every frame: each rebuild covers all active sectors.
    ++m_FramesSinceFieldBuild;
    const bool waitForMoreRoutes = m_Stats.lookupsPending && m_FramesSinceFieldBuild < 10;
    if (m_FieldDirty && !waitForMoreRoutes) {
        const auto fieldStart = Clock::now();
        m_Field.Build(goal, m_Active);
        m_Stats.fieldMs = MsSince(fieldStart);
        m_FieldDirty = false;
        m_FramesSinceFieldBuild = 0;
    }

    m_Stats.activeSectors = 0;
    for (std::uint8_t a : m_Active)
        m_Stats.activeSectors += a;
    m_Stats.unreachableCells = static_cast<int>(m_Unreachable.size());
}

} // namespace crowdpath
