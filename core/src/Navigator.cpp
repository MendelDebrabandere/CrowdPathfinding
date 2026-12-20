#include "crowdpath/Navigator.h"

#include <algorithm>
#include <chrono>
#include <cmath>

namespace crowdpath {

namespace {

using Clock = std::chrono::steady_clock;

double MsSince(Clock::time_point start)
{
    return std::chrono::duration<double, std::milli>(Clock::now() - start).count();
}

// Average number of cells per update that full field rebuilds for changed
// sectors may cost (about 2 ms on a desktop core).
constexpr int kNewSectorsCellsPerUpdate = 16000;

} // namespace

Navigator::Navigator(const Grid& grid)
    : m_Grid{grid}
    , m_Graph{grid}
    , m_Field{grid}
{
    const std::size_t cells = static_cast<std::size_t>(grid.Width()) * grid.Height();
    m_QueueCost.assign(cells, 0.f);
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
    m_FieldBuilt = false;
    m_Rerouting = false;
    m_FramesSinceReroute = 0;
    m_ReplanRequested = false;
    // Queues belong to the old goal (or the old walls); they are counted
    // again within a few frames.
    std::fill(m_QueueCost.begin(), m_QueueCost.end(), 0.f);
    m_HasCongestion = false;
    m_Graph.SetPortalPenalties({});
}

void Navigator::OnGridChanged()
{
    // Walls were drawn or erased. The portal graph is new, but the crowd is
    // the same: keep the active sectors and the queues (they are re-counted
    // on the new field within a few frames) and rebuild the field right away
    // instead of starting over. Routes are re-planned in the background, so
    // agents find a shortcut that was just opened.
    m_Unreachable.clear(); // a wall may have been erased
    m_FieldDirty = true;
    m_Rerouting = false;
    m_ReplanRequested = true;
    m_FramesSinceQueues = std::max(0, m_Congestion.refreshFrames - 1); // portal penalties are recomputed next frame
}

bool Navigator::MoveGoalOutOfWall()
{
    // A wall was drawn over the goal: move it to the nearest open cell.
    const Cell c = GoalCell();
    for (int ring = 1; ring <= std::max(m_Grid.Width(), m_Grid.Height()); ++ring) {
        Cell best{};
        float bestSq = -1.f;
        for (int y = c.y - ring; y <= c.y + ring; ++y)
            for (int x = c.x - ring; x <= c.x + ring; ++x) {
                if (std::max(std::abs(x - c.x), std::abs(y - c.y)) != ring || !m_Grid.IsWalkable({x, y}))
                    continue;
                const float dSq = (Grid::CellCenter({x, y}) - m_Goal).LengthSq();
                if (bestSq < 0.f || dSq < bestSq) {
                    bestSq = dSq;
                    best = {x, y};
                }
            }
        if (bestSq >= 0.f) {
            SetGoal(Grid::CellCenter(best));
            return true;
        }
    }
    return false;
}

void Navigator::UpdateCongestion(const std::vector<Vec2>& agentPositions)
{
    const CongestionSettings& cs = m_Congestion;
    if (!cs.enabled) {
        if (m_HasCongestion) {
            std::fill(m_QueueCost.begin(), m_QueueCost.end(), 0.f);
            m_Graph.SetPortalPenalties({});
            m_HasCongestion = false;
            m_FieldDirty = true;
        }
        return;
    }
    // The queues are re-counted every refreshFrames frames; the expensive
    // part (rebuilding the field with the new costs) only when they changed.
    if (++m_FramesSinceQueues < std::max(1, cs.refreshFrames))
        return;
    m_FramesSinceQueues = 0;

    if (UpdateQueues(agentPositions) >= cs.rebuildThreshold)
        m_CongestionChanged = true;
    const bool any = std::any_of(m_QueueCost.begin(), m_QueueCost.end(), [](float c) { return c > 0.f; });
    m_HasCongestion = any;

    // Portal penalties for the high-level search: the average queue cost of
    // the window on both sides, times half a sector (roughly how far a queue
    // in front of a jammed portal reaches into the sector).
    const auto& portals = m_Graph.Portals();
    std::vector<float> penalties(portals.size(), 0.f);
    if (any) {
        const float depth = 0.5f * static_cast<float>(m_Grid.SectorSize());
        for (std::size_t p = 0; p < portals.size(); ++p) {
            const Portal& portal = portals[p];
            const int ox = portal.cellB.x - portal.cellA.x;
            const int oy = portal.cellB.y - portal.cellA.y;
            const int sx = portal.lastA.x > portal.firstA.x ? 1 : 0;
            const int sy = portal.lastA.y > portal.firstA.y ? 1 : 0;
            float sum = 0.f;
            int count = 0;
            for (Cell a = portal.firstA;; a.x += sx, a.y += sy) {
                sum += m_QueueCost[m_Grid.Index(a)] + m_QueueCost[m_Grid.Index({a.x + ox, a.y + oy})];
                count += 2;
                if (a == portal.lastA)
                    break;
            }
            penalties[p] = sum / static_cast<float>(count) * depth;
        }
    }
    m_Graph.SetPortalPenalties(std::move(penalties));
}

int Navigator::LowestNeighbour(int index) const
{
    // The neighbour (of four) a path from this cell steps to: the lowest one.
    const std::vector<float>& value = m_Field.Integrations();
    const int w = m_Grid.Width();
    const int x = index % w;
    const int y = index / w;
    int down = -1;
    float lowest = value[index];
    auto consider = [&](int n) {
        if (value[n] < lowest) {
            lowest = value[n];
            down = n;
        }
    };
    if (x > 0)
        consider(index - 1);
    if (x + 1 < w)
        consider(index + 1);
    if (y > 0)
        consider(index - w);
    if (y + 1 < m_Grid.Height())
        consider(index + w);
    return down;
}

void Navigator::MarkUsedSectors(const std::vector<Vec2>& agentPositions, std::vector<std::uint8_t>& sectors) const
{
    if (!m_FieldBuilt)
        return;
    // Follow every agent's path down the field (all at once: farthest cells
    // first, each passing its mark on to its lowest neighbour).
    std::vector<std::uint8_t> used(static_cast<std::size_t>(m_Grid.Width()) * m_Grid.Height(), 0);
    for (const Vec2& pos : agentPositions) {
        const Cell c = Grid::CellAt(pos);
        if (m_Field.Covers(c))
            used[m_Grid.Index(c)] = 1;
    }
    const auto& order = m_Field.Order();
    for (auto it = order.rbegin(); it != order.rend(); ++it) {
        if (!used[*it])
            continue;
        const Cell c = m_Grid.CellAt(*it);
        sectors[m_Grid.SectorOf(c)] = 1;
        const int down = LowestNeighbour(*it);
        if (down >= 0)
            used[down] = 1;
    }
}

void Navigator::MeasureOpenings()
{
    // How wide the open space around each cell is, along its row and its
    // column. Across the walking direction, that is the width of the opening
    // a crowd has to squeeze through there.
    const int w = m_Grid.Width();
    const int h = m_Grid.Height();
    const int cap = std::clamp(m_Congestion.wideOpening, 1, 255);
    m_RunX.assign(static_cast<std::size_t>(w) * h, 0);
    m_RunY.assign(static_cast<std::size_t>(w) * h, 0);
    m_RunXStart.assign(static_cast<std::size_t>(w) * h, -1);
    m_RunYStart.assign(static_cast<std::size_t>(w) * h, -1);
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w;) {
            if (!m_Grid.IsWalkable({x, y})) {
                ++x;
                continue;
            }
            int end = x;
            while (end < w && m_Grid.IsWalkable({end, y}))
                ++end;
            for (int i = x; i < end; ++i) {
                m_RunX[y * w + i] = static_cast<std::uint8_t>(std::min(end - x, cap));
                m_RunXStart[y * w + i] = y * w + x;
            }
            x = end;
        }
    }
    for (int x = 0; x < w; ++x) {
        for (int y = 0; y < h;) {
            if (!m_Grid.IsWalkable({x, y})) {
                ++y;
                continue;
            }
            int end = y;
            while (end < h && m_Grid.IsWalkable({x, end}))
                ++end;
            for (int i = y; i < end; ++i) {
                m_RunY[i * w + x] = static_cast<std::uint8_t>(std::min(end - y, cap));
                m_RunYStart[i * w + x] = y * w + x;
            }
            y = end;
        }
    }
    m_OpeningsRevision = m_Grid.Revision();
}

void Navigator::FindBottlenecks()
{
    // Walk the field from the goal outward. Every cell steps to its lowest
    // neighbour, and finds the narrowest opening on its way to the goal: its
    // own, if that is narrower than the one the next cell found.
    const CongestionSettings& cs = m_Congestion;
    const std::size_t cells = static_cast<std::size_t>(m_Grid.Width()) * m_Grid.Height();
    const int wide = cs.wideOpening;
    const float clearSq = 4.f * cs.goalClearRadius * cs.goalClearRadius;
    m_BottleneckFieldRevision = m_Field.Revision();
    m_Bottleneck.assign(cells, -1);
    m_BottleneckWidth.assign(cells, wide);
    m_OpeningWidth.assign(cells, wide);
    m_Steps.assign(cells, 0);
    for (int i : m_Field.Order()) {
        const Cell c = m_Grid.CellAt(i);
        if (!m_Grid.IsWalkable(c))
            continue; // a wall was just drawn here; the field catches up this frame
        const int down = LowestNeighbour(i);
        if (down < 0)
            continue; // the goal
        // The opening is measured across the walking direction, from wall to
        // wall. All lanes through one opening share it: it is named by the
        // first cell of that cross-section, so they line up in one queue.
        const Vec2 dir = m_Field.Direction(c);
        const bool acrossColumn = std::abs(dir.x) >= std::abs(dir.y);
        int width = acrossColumn ? m_RunY[i] : m_RunX[i];
        if ((Grid::CellCenter(c) - m_Goal).LengthSq() < clearSq)
            width = wide; // agents gather at the goal; that's no queue
        if (width < m_BottleneckWidth[down]) {
            m_Bottleneck[i] = acrossColumn ? m_RunYStart[i] : m_RunXStart[i];
            m_BottleneckWidth[i] = width;
            m_OpeningWidth[m_Bottleneck[i]] = width;
            m_Steps[i] = 0;
        } else {
            m_Bottleneck[i] = m_Bottleneck[down];
            m_BottleneckWidth[i] = m_BottleneckWidth[down];
            m_Steps[i] = m_Steps[down] + 1;
        }
    }
}

float Navigator::UpdateQueues(const std::vector<Vec2>& agentPositions)
{
    const CongestionSettings& cs = m_Congestion;
    const std::size_t cells = static_cast<std::size_t>(m_Grid.Width()) * m_Grid.Height();
    if (!m_FieldBuilt)
        return 0.f;
    if (m_OpeningsRevision != m_Grid.Revision()) {
        MeasureOpenings();
        m_BottleneckFieldRevision = 0;
    }

    if (m_BottleneckFieldRevision != m_Field.Revision())
        FindBottlenecks();

    // 1. Line up each bottleneck's agents by distance: line[d] is how many
    // are d steps away from it.
    m_LineStart.resize(cells, -1);
    m_LineLength.resize(cells, 0);
    for (const auto& line : m_LineList)
        m_LineStart[line.first] = -1;
    m_LineList.clear();
    m_Lines.clear();
    auto& lines = m_LineList;
    for (int pass = 0; pass < 2; ++pass) {
        // First pass: which bottlenecks have agents, and how long each line
        // is. Second pass: count the agents into their lines.
        for (const Vec2& pos : agentPositions) {
            const Cell c = Grid::CellAt(pos);
            if (!m_Field.Covers(c))
                continue;
            const int i = m_Grid.Index(c);
            const int b = m_Bottleneck[i];
            if (b < 0)
                continue;
            if (pass == 1) {
                m_Lines[m_LineStart[b] + m_Steps[i]] += 1.f;
            } else if (m_LineStart[b] == -1) {
                m_LineStart[b] = -2;
                m_LineLength[b] = m_Steps[i] + 2;
                lines.push_back({b, 0});
            } else {
                m_LineLength[b] = std::max(m_LineLength[b], m_Steps[i] + 2);
            }
        }
        if (pass == 0)
            for (auto& [b, length] : lines) {
                length = m_LineLength[b];
                m_LineStart[b] = static_cast<int>(m_Lines.size());
                m_Lines.resize(m_Lines.size() + length, 0.f);
            }
    }

    // 2. While an agent walks one step, throughput * width agents pass the
    // opening ahead of it. If more than that stand at one distance, the rest
    // wait: each extra agent costs 1 / (throughput * width) steps. That wait
    // goes on the cells at that distance, so walking from the back of the
    // line to the opening adds up the whole wait ahead. (The counts are
    // averaged over three neighbouring distances: a crowd never lines up
    // exactly.)
    std::vector<float> wait;
    for (const auto& [b, length] : lines) {
        float* line = &m_Lines[m_LineStart[b]];
        const float perStep = cs.throughput * static_cast<float>(std::max(1, m_OpeningWidth[b]));
        wait.assign(length, 0.f);
        for (int d = 0; d < length; ++d) {
            const float before = d > 0 ? line[d - 1] : 0.f;
            const float after = d + 1 < length ? line[d + 1] : 0.f;
            wait[d] = std::max(0.f, (before + line[d] + after) / 3.f / perStep - 1.f);
        }
        std::copy(wait.begin(), wait.end(), line);
    }

    const float blend = std::clamp(cs.smoothing, 0.f, 1.f);
    float biggestChange = 0.f;
    for (std::size_t i = 0; i < cells; ++i) {
        float target = 0.f;
        const int b = m_Bottleneck[i];
        if (b >= 0 && m_LineStart[b] >= 0) {
            const std::size_t at = static_cast<std::size_t>(m_LineStart[b]) + m_Steps[i];
            if (m_Steps[i] < m_LineLength[b])
                target = std::min(cs.maxCost, m_Lines[at]);
        }
        // Small changes are ignored, so a route stays put until the other one
        // is clearly better; then the cost moves toward the new value.
        const float current = m_QueueCost[i];
        const float diff = std::abs(target - current);
        if (diff > cs.switchMargin * std::max(target, current)) {
            float next = current + (target - current) * blend;
            if (target == 0.f && next < 0.1f)
                next = 0.f; // a queue that is gone, is gone
            m_QueueCost[i] = next;
            biggestChange = std::max(biggestChange, std::abs(next - current));
        }
    }
    return biggestChange;
}

void Navigator::Update(const std::vector<Vec2>& agentPositions)
{
    m_Stats.pathQueriesLastUpdate = 0;
    m_Stats.pathMs = 0.0;
    m_Stats.fieldMs = 0.0;
    m_Stats.graphMs = 0.0;

    bool gridChanged = false;
    if (m_Graph.IsStale()) {
        const auto start = Clock::now();
        m_Graph.Rebuild();
        m_Stats.graphMs = MsSince(start);
        OnGridChanged();
        gridChanged = true;
    }

    if (!m_Grid.IsWalkable(GoalCell()) && !MoveGoalOutOfWall()) {
        m_Stats.activeSectors = 0;
        return;
    }
    const Cell goal = GoalCell();
    if (!m_Active[m_Grid.SectorOf(goal)]) {
        m_Active[m_Grid.SectorOf(goal)] = 1;
        m_FieldDirty = true;
    }

    UpdateCongestion(agentPositions);
    ++m_FramesSinceFieldBuild;

    // Every so often, re-plan all routes with the current portal penalties, so
    // agents can switch to another corridor when theirs is jammed. The new
    // routes are collected over a few frames (within the lookup budget) while
    // the agents keep following the old field, then swapped in at once.
    ++m_FramesSinceReroute;
    const bool replanDue = m_ReplanRequested || (m_HasCongestion && m_FramesSinceReroute >= m_Congestion.rerouteFrames);
    if (replanDue && !m_Rerouting) {
        m_ReplanRequested = false;
        m_Graph.BuildGoalTree(goal);
        m_Rerouting = true;
        m_RerouteCursor = 0;
        m_Rerouted.assign(m_Grid.SectorCount(), 0);
        m_NextActive.assign(m_Grid.SectorCount(), 0);
        m_NextActive[m_Grid.SectorOf(goal)] = 1;
        // Routes that agents are walking keep their sectors: a detour stays
        // open for as long as someone is on it, even when the queue it avoids
        // looks short now (because everyone took the detour).
        MarkUsedSectors(agentPositions, m_NextActive);
        m_FramesSinceReroute = 0;
        // One cell per occupied sector is enough: everyone in a sector shares
        // the route from there. (The agents themselves get re-ordered every
        // frame, so they can't be walked through over several frames.)
        std::vector<std::uint8_t> seen(m_Grid.SectorCount(), 0);
        m_RerouteCells.clear();
        for (const Vec2& pos : agentPositions) {
            const Cell c = Grid::CellAt(pos);
            if (!m_Grid.IsWalkable(c) || seen[m_Grid.SectorOf(c)])
                continue;
            seen[m_Grid.SectorOf(c)] = 1;
            m_RerouteCells.push_back(c);
        }
    }

    const auto pathStart = Clock::now();
    m_Stats.lookupsPending = false;
    auto outOfBudget = [&] {
        return m_LookupBudget > 0 && m_Stats.pathQueriesLastUpdate >= m_LookupBudget;
    };
    // Looks up the route of one agent cell and marks its sectors in `active`
    // (and in `alsoMark`, when given).
    auto route = [&](Cell c, std::vector<std::uint8_t>& active, std::vector<std::uint8_t>* alsoMark) {
        ++m_Stats.pathQueriesLastUpdate;
        if (!m_Graph.HasGoalTree())
            m_Graph.BuildGoalTree(goal);
        const auto path = m_Graph.RouteToGoal(c);
        if (!path) {
            m_Unreachable.insert(m_Grid.Index(c));
            return;
        }
        for (int s : path->sectors) {
            if (!active[s]) {
                active[s] = 1;
                if (&active == &m_Active)
                    m_FieldDirty = true;
            }
            if (alsoMark)
                (*alsoMark)[s] = 1;
        }
    };

    // Agents outside the field come first: they have nowhere to go yet.
    // Sectors activated during this update: agents standing in them will be
    // covered once the field is rebuilt, so they don't need their own query.
    std::vector<std::uint8_t> addedNow(m_Grid.SectorCount(), 0);
    std::size_t waiting = 0; // agents without a field to follow
    for (const Vec2& pos : agentPositions) {
        const Cell c = Grid::CellAt(pos);
        if (!m_Grid.IsWalkable(c) || m_Field.Covers(c))
            continue;
        if (m_Unreachable.count(m_Grid.Index(c)))
            continue;
        ++waiting;
        const int sector = m_Grid.SectorOf(c);
        if (addedNow[sector] || (m_FieldDirty && m_Active[sector]))
            continue; // covered as soon as the pending field rebuild runs
        if (outOfBudget()) {
            m_Stats.lookupsPending = true;
            break;
        }
        route(c, m_Active, m_Rerouting ? &m_NextActive : nullptr);
        // The agent's own sector may already be active (e.g. a walled-off
        // pocket of an active sector); count it as handled for this frame.
        addedNow[sector] = 1;
    }

    // Then the re-plan, with whatever budget is left.
    if (m_Rerouting && !m_Stats.lookupsPending) {
        for (; m_RerouteCursor < m_RerouteCells.size(); ++m_RerouteCursor) {
            const Cell c = m_RerouteCells[m_RerouteCursor];
            // Agents in a sector that an earlier route of this re-plan runs
            // through follow that route from there.
            if (m_Rerouted[m_Grid.SectorOf(c)] || m_Unreachable.count(m_Grid.Index(c)))
                continue;
            if (outOfBudget())
                break;
            route(c, m_NextActive, &m_Rerouted);
        }
        if (m_RerouteCursor >= m_RerouteCells.size()) {
            if (m_NextActive != m_Active) {
                m_Active.swap(m_NextActive);
                m_FieldDirty = true;
            }
            m_Rerouting = false;
        }
    }
    m_Stats.pathMs = MsSince(pathStart);
    m_Stats.rerouting = m_Rerouting;

    // New sectors only: grow the field into them, no rebuild needed. This is
    // cheap (it only touches the new cells, and old ones a new sector is a
    // shortcut for), so it happens right away.
    if (m_FieldDirty && m_FieldBuilt && !gridChanged && !m_CongestionChanged) {
        const auto fieldStart = Clock::now();
        if (m_Field.Extend(m_Active)) {
            m_FieldDirty = false;
            m_Stats.fieldMs = MsSince(fieldStart);
        }
    }

    // A full rebuild (walls or queues changed, or sectors were dropped) takes
    // a while on a big map, so rebuilds are spaced out to keep
    // their average cost per frame within a budget: a few agents wandering
    // into a new sector, or a crowd shifting a little, never cause a rebuild
    // every frame. When a real part of the crowd has no field to follow (the
    // goal just moved, or new agents were added), there is no waiting.
    const bool manyWaiting = waiting * 50 > agentPositions.size();
    const auto rebuildDue = [&](int cellsPerUpdate) {
        return !m_FieldBuilt || static_cast<long long>(m_FramesSinceFieldBuild) * cellsPerUpdate >= m_LastFieldCells;
    };
    const bool waitForMoreRoutes = m_Stats.lookupsPending && m_FramesSinceFieldBuild < 10;
    const bool build = gridChanged ||
                       (m_FieldDirty && !waitForMoreRoutes && (manyWaiting || rebuildDue(kNewSectorsCellsPerUpdate))) ||
                       (m_CongestionChanged && rebuildDue(m_Congestion.fieldBudgetCellsPerUpdate));
    if (build) {
        const auto fieldStart = Clock::now();
        m_Field.Build(goal, m_Active, m_HasCongestion ? &m_QueueCost : nullptr);
        m_Stats.fieldMs = MsSince(fieldStart);
        m_LastFieldCells = static_cast<long long>(m_Field.Order().size());
        m_FieldDirty = false;
        m_FieldBuilt = true;
        m_CongestionChanged = false;
        m_FramesSinceFieldBuild = 0;
    }

    m_Stats.activeSectors = 0;
    for (std::uint8_t a : m_Active)
        m_Stats.activeSectors += a;
    m_Stats.unreachableCells = static_cast<int>(m_Unreachable.size());
}

} // namespace crowdpath
