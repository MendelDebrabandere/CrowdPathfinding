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

// Average time per frame that rebuilds for newly activated sectors may take.
constexpr double kNewSectorsMsPerFrame = 2.0;

} // namespace

Navigator::Navigator(const Grid& grid)
    : m_Grid{grid}
    , m_Graph{grid}
    , m_Field{grid}
{
    const std::size_t cells = static_cast<std::size_t>(grid.Width()) * grid.Height();
    m_DensitySum.assign(cells, 0.f);
    m_Density.assign(cells, 0.f);
    m_CongestionCost.assign(cells, 0.f);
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
}

void Navigator::UpdateCongestion(const std::vector<Vec2>& agentPositions, const std::vector<Vec2>& agentVelocities)
{
    const CongestionSettings& cs = m_Congestion;
    if (!cs.enabled) {
        if (m_HasCongestion) {
            std::fill(m_CongestionCost.begin(), m_CongestionCost.end(), 0.f);
            std::fill(m_Density.begin(), m_Density.end(), 0.f);
            m_Graph.SetPortalPenalties({});
            m_HasCongestion = false;
            m_FieldDirty = true;
        }
        return;
    }

    // Counting is cheap; the expensive part (rebuilding the field with the new
    // costs) only happens every refreshFrames frames.
    const bool haveVelocities = agentVelocities.size() == agentPositions.size();
    const float invFreeSpeed = cs.freeSpeed > 0.f ? 1.f / cs.freeSpeed : 0.f;
    for (std::size_t i = 0; i < agentPositions.size(); ++i) {
        const Cell c = Grid::CellAt(agentPositions[i]);
        if (!m_Grid.InBounds(c))
            continue;
        // A held-up agent counts fully, one walking at free speed not at all.
        const float weight = haveVelocities ? std::clamp(1.f - agentVelocities[i].Length() * invFreeSpeed, 0.f, 1.f) : 1.f;
        m_DensitySum[m_Grid.Index(c)] += weight;
    }
    if (++m_DensityFrames < std::max(1, cs.refreshFrames))
        return;

    const float invFrames = 1.f / static_cast<float>(m_DensityFrames);
    const float blend = std::clamp(cs.smoothing, 0.f, 1.f);
    const float clearSq = cs.goalClearRadius * cs.goalClearRadius;
    const int w = m_Grid.Width();
    const int h = m_Grid.Height();
    // Blur over the 3x3 neighbourhood: one agent more or less in a cell
    // shouldn't flip a route, and the cost rises smoothly toward a jam.
    m_Sample.assign(m_Density.size(), 0.f);
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const int i = y * w + x;
            if (!m_Grid.IsWalkable({x, y}))
                continue;
            float sum = 0.f;
            int cells = 0;
            for (int ny = std::max(0, y - 1); ny <= std::min(h - 1, y + 1); ++ny)
                for (int nx = std::max(0, x - 1); nx <= std::min(w - 1, x + 1); ++nx)
                    if (m_Grid.IsWalkable({nx, ny})) {
                        sum += m_DensitySum[ny * w + nx];
                        ++cells;
                    }
            m_Sample[i] = sum / static_cast<float>(cells) * invFrames;
        }
    }
    std::fill(m_DensitySum.begin(), m_DensitySum.end(), 0.f);

    bool any = false;
    float biggestChange = 0.f;
    for (std::size_t i = 0; i < m_Density.size(); ++i) {
        m_Density[i] += (m_Sample[i] - m_Density[i]) * blend;
        float cost = 0.f;
        if (m_Density[i] > cs.comfortableDensity) {
            const Vec2 centre = Grid::CellCenter({static_cast<int>(i) % w, static_cast<int>(i) / w});
            if ((centre - m_Goal).LengthSq() > clearSq)
                cost = std::min(cs.maxCost, cs.costPerAgent * (m_Density[i] - cs.comfortableDensity));
        }
        biggestChange = std::max(biggestChange, std::abs(cost - m_CongestionCost[i]));
        m_CongestionCost[i] = cost;
        any = any || cost > 0.f;
    }
    m_DensityFrames = 0;
    m_HasCongestion = any;
    // A rebuild is only worth it when the costs changed noticeably; a steady
    // jam settles and then costs nothing.
    if (biggestChange >= cs.rebuildThreshold)
        m_CongestionChanged = true;

    // Portal penalties for the high-level search: the average congestion of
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
                sum += m_CongestionCost[m_Grid.Index(a)] + m_CongestionCost[m_Grid.Index({a.x + ox, a.y + oy})];
                count += 2;
                if (a == portal.lastA)
                    break;
            }
            penalties[p] = sum / static_cast<float>(count) * depth;
        }
    }
    m_Graph.SetPortalPenalties(std::move(penalties));
}

void Navigator::Update(const std::vector<Vec2>& agentPositions, const std::vector<Vec2>& agentVelocities)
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

    UpdateCongestion(agentPositions, agentVelocities);
    ++m_FramesSinceFieldBuild;

    // Every so often, re-plan all routes with the current portal penalties, so
    // agents can switch to another corridor when theirs is jammed. The new
    // routes are collected over a few frames (within the lookup budget) while
    // the agents keep following the old field, then swapped in at once.
    ++m_FramesSinceReroute;
    if (m_HasCongestion && !m_Rerouting && m_FramesSinceReroute >= m_Congestion.rerouteFrames) {
        m_Graph.BuildGoalTree(goal);
        m_Rerouting = true;
        m_RerouteCursor = 0;
        m_NextActive.assign(m_Grid.SectorCount(), 0);
        m_NextActive[m_Grid.SectorOf(goal)] = 1;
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
        return m_LookupBudgetMs > 0.0 && m_Stats.pathQueriesLastUpdate % 8 == 7 &&
               MsSince(pathStart) > m_LookupBudgetMs;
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
            if (m_NextActive[m_Grid.SectorOf(c)] || m_Unreachable.count(m_Grid.Index(c)))
                continue;
            if (outOfBudget())
                break;
            route(c, m_NextActive, nullptr);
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

    // Rebuilding a big field takes a while, so rebuilds are spaced out to keep
    // their average cost per frame within a budget: a few agents wandering
    // into a new sector, or a crowd shifting a little, never cause a rebuild
    // every frame. When a real part of the crowd has no field to follow (the
    // goal just moved, or new agents were added), there is no waiting.
    const bool manyWaiting = waiting * 50 > agentPositions.size();
    const auto rebuildDue = [&](double msPerFrame) {
        return !m_FieldBuilt || m_FramesSinceFieldBuild * msPerFrame >= m_LastFieldMs;
    };
    const bool waitForMoreRoutes = m_Stats.lookupsPending && m_FramesSinceFieldBuild < 10;
    const bool build = (m_FieldDirty && !waitForMoreRoutes && (manyWaiting || rebuildDue(kNewSectorsMsPerFrame))) ||
                       (m_CongestionChanged && rebuildDue(m_Congestion.fieldBudgetMsPerFrame));
    if (build) {
        const auto fieldStart = Clock::now();
        m_Field.Build(goal, m_Active, m_HasCongestion ? &m_CongestionCost : nullptr);
        m_Stats.fieldMs = MsSince(fieldStart);
        m_LastFieldMs = m_Stats.fieldMs;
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
