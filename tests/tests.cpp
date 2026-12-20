// Small self-contained test runner: no external test framework needed.
#include "crowdpath/Crowd.h"
#include "crowdpath/FixedTimestep.h"
#include "crowdpath/FlowField.h"
#include "crowdpath/Grid.h"
#include "crowdpath/Navigator.h"
#include "crowdpath/SectorGraph.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <functional>
#include <string>
#include <vector>

using namespace crowdpath;

namespace {

struct TestCase {
    const char* name;
    std::function<void()> fn;
};
std::vector<TestCase>& Registry()
{
    static std::vector<TestCase> tests;
    return tests;
}
int g_Failures = 0;

struct Register {
    Register(const char* name, std::function<void()> fn) { Registry().push_back({name, std::move(fn)}); }
};

#define TEST(name) \
    static void name(); \
    static Register reg_##name{#name, name}; \
    static void name()

#define CHECK(cond) \
    do { \
        if (!(cond)) { \
            std::printf("  FAILED %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++g_Failures; \
        } \
    } while (0)

#define CHECK_NEAR(a, b, eps) CHECK(std::fabs((a) - (b)) <= (eps))

} // namespace

// ---------------------------------------------------------------------------

TEST(grid_from_ascii)
{
    const Grid g = Grid::FromAscii(
        "..#\n"
        ".3.\n", 2);
    CHECK(g.Width() == 3);
    CHECK(g.Height() == 2);
    CHECK(g.SectorsX() == 2);
    CHECK(g.SectorsY() == 1);
    CHECK(!g.IsWalkable({2, 0}));
    CHECK(g.Cost({1, 1}) == 3);
    CHECK(!g.IsWalkable({-1, 0}));
    CHECK(g.SectorOf({2, 1}) == 1);
}

TEST(portals_split_by_walls)
{
    // Two 4x4 sectors side by side; the shared border has one wall in the middle,
    // so there must be two separate portals.
    const Grid g = Grid::FromAscii(
        "........\n"
        "........\n"
        "...##...\n"
        "........\n", 4);
    const SectorGraph graph(g);
    CHECK(graph.Portals().size() == 2);
}

TEST(path_in_open_field_is_straight)
{
    Grid g(40, 10, 10);
    const SectorGraph graph(g);
    const auto path = graph.FindPath({1, 5}, {38, 5});
    CHECK(path.has_value());
    if (path) {
        CHECK(path->sectors.size() == 4);
        CHECK(path->sectors.front() == 0);
        CHECK(path->sectors.back() == 3);
        // Portals are entered at their middle cell, so the estimate may be a
        // little longer than the true straight-line distance of 37.
        CHECK(path->cost >= 37.f - 1e-3f);
        CHECK(path->cost <= 37.f * 1.05f);
    }
}

TEST(path_goes_around_wall)
{
    // A wall splits the map except for a gap at the bottom.
    Grid g = Grid::FromAscii(
        "..........#.........\n"
        "..........#.........\n"
        "..........#.........\n"
        "..........#.........\n"
        "..........#.........\n"
        "..........#.........\n"
        "..........#.........\n"
        "..........#.........\n"
        "..........#.........\n"
        "....................\n", 5);
    const SectorGraph graph(g);
    const auto path = graph.FindPath({8, 0}, {12, 0});
    CHECK(path.has_value());
    if (path) {
        // Straight line would be 4; the detour through the gap is much longer.
        CHECK(path->cost > 16.f);
        // The route must dip into the bottom row of sectors, where the gap is.
        bool usesBottomRow = false;
        for (int s : path->sectors)
            usesBottomRow = usesBottomRow || s / g.SectorsX() == 1;
        CHECK(usesBottomRow);
    }
}

TEST(unreachable_goal_returns_nothing)
{
    const Grid g = Grid::FromAscii(
        ".....#....\n"
        ".....#....\n"
        ".....#....\n", 5);
    const SectorGraph graph(g);
    CHECK(!graph.FindPath({0, 0}, {9, 0}).has_value());
    CHECK(!graph.FindPath({0, 0}, {5, 0}).has_value()); // goal inside a wall
}

TEST(disconnected_pocket_in_sector_is_not_used)
{
    // Sector 0 (left 5 columns) holds a walled-off pocket. A route that tries to
    // go through the pocket would be invalid; A* must not report one.
    const Grid g = Grid::FromAscii(
        "..#..\n"
        "..#..\n"
        "###..\n"
        ".....\n"
        ".....\n", 5);
    const SectorGraph graph(g);
    CHECK(!graph.FindPath({0, 0}, {4, 4}).has_value());
    CHECK(graph.FindPath({3, 0}, {0, 4}).has_value());
}

TEST(goal_tree_matches_astar)
{
    // Random maps: the one-Dijkstra-for-everyone route must cost the same as a
    // separate A* query for every start cell.
    std::uint32_t seed = 12345;
    auto next = [&] { seed = seed * 1664525u + 1013904223u; return seed >> 8; };
    for (int map = 0; map < 5; ++map) {
        Grid g(40, 40, 8);
        for (int i = 0; i < 400; ++i)
            g.SetCost({static_cast<int>(next() % 40), static_cast<int>(next() % 40)}, Grid::kWall);
        SectorGraph graph(g);
        const Cell goal{static_cast<int>(next() % 40), static_cast<int>(next() % 40)};
        g.SetCost(goal, Grid::kOpen);
        graph.Rebuild();
        graph.BuildGoalTree(goal);
        for (int y = 0; y < 40; y += 3) {
            for (int x = 0; x < 40; x += 3) {
                const auto a = graph.FindPath({x, y}, goal);
                const auto b = graph.RouteToGoal({x, y});
                CHECK(a.has_value() == b.has_value());
                if (a && b) {
                    CHECK_NEAR(a->cost, b->cost, 1e-2f);
                    CHECK(b->sectors.front() == g.SectorOf({x, y}));
                    CHECK(b->sectors.back() == g.SectorOf(goal));
                }
            }
        }
    }
}

TEST(integration_field_is_straight_line_distance_in_open_field)
{
    // Fast marching approximates the true distance in every direction (the
    // first-order scheme runs a little high on diagonals, most near the goal).
    Grid g(40, 40, 10);
    FlowField field(g);
    field.Build({0, 0}, std::vector<std::uint8_t>(g.SectorCount(), 1));
    CHECK_NEAR(field.Integration({0, 0}), 0.f, 1e-4f);
    CHECK_NEAR(field.Integration({5, 0}), 5.f, 1e-4f);
    for (Cell c : {Cell{3, 3}, Cell{19, 10}, Cell{39, 39}, Cell{39, 13}}) {
        const float straight = std::sqrt(float(c.x * c.x + c.y * c.y));
        CHECK(field.Integration(c) >= straight - 1e-3f);
        CHECK(field.Integration(c) <= straight * 1.03f + 0.6f);
    }
}

TEST(rough_terrain_costs_more)
{
    const Grid g = Grid::FromAscii(
        "..........\n"
        "..99999...\n"
        "..........\n", 10);
    FlowField field(g);
    field.Build({9, 1}, {1});
    // Walking straight through cost-9 cells is worse than stepping around them.
    CHECK(field.Integration({0, 1}) < 9.f + 9.f * 5.f);
}

TEST(flow_points_toward_goal_and_around_walls)
{
    const Grid g = Grid::FromAscii(
        "..........\n"
        "..........\n"
        "....#.....\n"
        "....#.....\n"
        "..........\n", 10);
    FlowField field(g);
    const Cell goal{8, 3};
    field.Build(goal, {1});
    // In the open, straight above the goal: points straight down at it.
    CHECK(field.Direction({8, 0}).y > 0.99f);
    // Behind the wall: following the flow must go around it and arrive.
    Vec2 p = Grid::CellCenter({2, 3});
    for (int i = 0; i < 200 && Grid::CellAt(p) != goal; ++i) {
        p += field.Sample(p) * 0.25f;
        if (!g.IsWalkable(Grid::CellAt(p)))
            break;
    }
    CHECK(Grid::CellAt(p) == goal);
}

TEST(extending_the_field_matches_a_full_build)
{
    // Build over the left half, then extend to the whole map: the result must
    // be the same as building the whole map at once, including the shortcut
    // through the right half for cells on the left.
    Grid g = Grid::FromAscii(
        "........................................\n"
        "........................................\n"
        "...............#########################\n"
        "...............#........................\n"
        "...............#........................\n"
        "...............#........................\n"
        "...............#######..................\n"
        "........................................\n"
        "........................................\n"
        "........................................\n", 10);
    std::vector<std::uint8_t> left(g.SectorCount(), 0), all(g.SectorCount(), 1);
    left[0] = left[1] = 1;
    FlowField grown(g), full(g);
    grown.Build({5, 4}, left);
    CHECK(grown.Extend(all));
    full.Build({5, 4}, all);
    bool same = true;
    for (int i = 0; i < g.Width() * g.Height(); ++i)
        same = same && std::fabs(grown.Integrations()[i] - full.Integrations()[i]) < 1e-3f;
    CHECK(same);
    bool sorted = true;
    const auto& order = grown.Order();
    for (std::size_t i = 1; i < order.size(); ++i)
        sorted = sorted && grown.Integrations()[order[i - 1]] <= grown.Integrations()[order[i]];
    CHECK(sorted);
    CHECK(order.size() == full.Order().size());
}

TEST(no_corner_cutting)
{
    const Grid g = Grid::FromAscii(
        "...\n"
        ".#.\n"
        "...\n", 10);
    FlowField field(g);
    field.Build({2, 2}, {1});
    // From (1,0) to (2,1) diagonally would clip the wall's corner, so that
    // step is not allowed: the cost must be 1 + 1 = 2, not sqrt(2).
    CHECK_NEAR(field.Integration({2, 1}), 1.f, 1e-4f);
    CHECK_NEAR(field.Integration({1, 0}), 3.f, 1e-4f);
}

TEST(navigator_only_activates_needed_sectors)
{
    Grid g(100, 100, 10);
    Navigator nav(g);
    nav.SetGoal({95.5f, 5.5f});
    nav.Update({Vec2{5.5f, 5.5f}});
    // A straight route along the top row of sectors: 10 sectors, not 100.
    CHECK(nav.Stats().activeSectors == 10);
    CHECK(nav.CanReachGoal({5.5f, 5.5f}));
    CHECK(!nav.CanReachGoal({5.5f, 95.5f}));
}

TEST(navigator_handles_unreachable_agents_and_wall_edits)
{
    Grid g = Grid::FromAscii(
        "..........#.........\n"
        "..........#.........\n"
        "..........#.........\n", 10);
    Navigator nav(g);
    nav.SetGoal({18.5f, 1.5f});
    nav.Update({Vec2{1.5f, 1.5f}});
    CHECK(!nav.CanReachGoal({1.5f, 1.5f}));
    CHECK(nav.Stats().unreachableCells == 1);
    nav.Update({Vec2{1.5f, 1.5f}});
    CHECK(nav.Stats().pathQueriesLastUpdate == 0); // remembered, no new query

    g.SetCost({10, 2}, Grid::kOpen); // open a door
    nav.Update({Vec2{1.5f, 1.5f}});
    CHECK(nav.CanReachGoal({1.5f, 1.5f}));
}

TEST(crowd_reaches_goal_without_entering_walls)
{
    Grid g = Grid::FromAscii(
        "..............................\n"
        "..............................\n"
        "..........#########...........\n"
        "..........#.......#...........\n"
        "..........#.......#...........\n"
        "..........#.......#...........\n"
        "..........#...................\n"
        "..........#...................\n"
        "..........#########...........\n"
        "..............................\n", 10);
    Navigator nav(g);
    nav.SetGoal({14.5f, 5.5f}); // inside the walled room, entrance on the right
    Crowd crowd(g);
    crowd.AddCluster({3.f, 5.f}, 50, 2.f);
    CHECK(crowd.Size() == 50);

    for (int frame = 0; frame < 60 * 20; ++frame) {
        nav.Update(crowd.Positions());
        crowd.Update(1.f / 60.f, nav);
        bool allOnOpenCells = true;
        for (const Vec2& p : crowd.Positions())
            allOnOpenCells = allOnOpenCells && g.IsWalkable(Grid::CellAt(p));
        CHECK(allOnOpenCells);
        if (!allOnOpenCells)
            return;
    }
    int arrived = 0;
    for (const Vec2& p : crowd.Positions())
        if ((p - nav.Goal()).Length() < 4.f)
            ++arrived;
    CHECK(arrived == crowd.Size());
}

TEST(crowd_settles_at_the_goal)
{
    // 600 agents walk to a goal in an open field. Once there they stop,
    // packed no tighter than a real crowd, instead of pushing into the goal.
    Grid g(60, 60, 10);
    Navigator nav(g);
    nav.SetGoal({45.5f, 30.5f});
    Crowd crowd(g);
    crowd.AddCluster({12.f, 30.f}, 600, 6.f);
    for (int frame = 0; frame < 60 * 30; ++frame) {
        nav.Update(crowd.Positions());
        crowd.Update(1.f / 60.f, nav);
    }
    float speed = 0.f;
    for (const Vec2& v : crowd.Velocities())
        speed += v.Length();
    speed /= static_cast<float>(crowd.Size());
    std::vector<int> perCell(static_cast<std::size_t>(g.Width()) * g.Height(), 0);
    int densest = 0;
    for (const Vec2& p : crowd.Positions())
        densest = std::max(densest, ++perCell[g.Index(Grid::CellAt(p))]);
    const auto arrived = std::count(crowd.Arrived().begin(), crowd.Arrived().end(), std::uint8_t{1});
    std::printf("    %d of 600 arrived, mean speed %.2f cells/s, densest cell %d agents\n",
                static_cast<int>(arrived), speed, densest);
    CHECK(arrived == crowd.Size());
    CHECK(speed < 0.1f);
    CHECK(densest <= 5);
}

TEST(fixed_timestep_ignores_the_frame_rate)
{
    // The same 2 seconds at 30 and at 144 frames per second run the same
    // number of 60 Hz steps.
    for (float fps : {30.f, 144.f}) {
        FixedTimestep timestep;
        int steps = 0;
        for (int frame = 0; frame < static_cast<int>(2.f * fps); ++frame)
            steps += timestep.Advance(1.f / fps);
        CHECK(steps >= 119 && steps <= 120);
    }
    // A long hitch runs at most four steps.
    FixedTimestep timestep;
    CHECK(timestep.Advance(1.f) == 4);
    CHECK(timestep.Advance(1.f / 60.f) == 1);
}

TEST(agents_walk_slower_on_slow_ground)
{
    // One agent walks 30 cells east, once over open ground and once over
    // slow ground (cost 4), which should take about four times as long.
    auto secondsToCross = [](char ground) {
        std::string rows;
        for (int y = 0; y < 3; ++y)
            rows += std::string(40, ground) + "\n";
        Grid g = Grid::FromAscii(rows, 10);
        Navigator nav(g);
        nav.SetGoal({39.5f, 1.5f});
        Crowd crowd(g);
        crowd.Add({2.5f, 1.5f});
        for (int frame = 1; frame < 60 * 60; ++frame) {
            nav.Update(crowd.Positions());
            crowd.Update(1.f / 60.f, nav);
            if (crowd.Positions()[0].x > 32.5f)
                return frame / 60.f;
        }
        return 60.f;
    };
    const float open = secondsToCross('.');
    const float slow = secondsToCross('4');
    std::printf("    open %.1f s, slow %.1f s\n", open, slow);
    CHECK(slow > open * 3.5f && slow < open * 4.5f);
}

TEST(lookup_budget_spreads_work_but_covers_everyone)
{
    Grid g(200, 200, 10);
    std::vector<Vec2> agents;
    for (int y = 0; y < 200; y += 3)
        for (int x = 0; x < 200; x += 3)
            agents.push_back(Grid::CellCenter({x, y}));

    Navigator nav(g);
    nav.SetLookupBudget(4); // tiny budget: forces many updates
    nav.SetGoal({100.5f, 100.5f});
    int updates = 0;
    do {
        nav.Update(agents);
        ++updates;
    } while ((nav.Stats().lookupsPending || nav.Stats().pathQueriesLastUpdate > 0) && updates < 1000);
    CHECK(updates > 1);
    // Field rebuilds are spaced out too, so give it up to a second at 60 fps.
    bool allCovered = false;
    for (int extra = 0; extra < 60 && !allCovered; ++extra) {
        nav.Update(agents);
        allCovered = true;
        for (const Vec2& a : agents)
            allCovered = allCovered && nav.CanReachGoal(a);
    }
    CHECK(allCovered);
}

// ---------------------------------------------------------------------------

TEST(congestion_spreads_crowd_over_both_openings)
{
    // A wall with a narrow gap close to the crowd and a wide opening farther
    // away. Without congestion everyone squeezes through the gap; with it,
    // part of the crowd takes the wide opening and everyone arrives sooner.
    auto run = [](bool congestion, int& usedWide) {
        Grid g(40, 20, 10);
        for (int y = 0; y < 20; ++y)
            if (y != 5 && !(y >= 13 && y <= 17))
                g.SetCost({20, y}, Grid::kWall);
        Navigator nav(g);
        nav.Congestion().enabled = congestion;
        Crowd crowd(g);
        crowd.AddCluster({8.f, 6.f}, 400, 5.f);
        nav.SetGoal({35.5f, 5.5f});
        usedWide = 0;
        for (int frame = 0; frame < 60 * 40; ++frame) {
            nav.Update(crowd.Positions());
            crowd.Update(1.f / 60.f, nav);
            int through = 0, wide = 0;
            for (const Vec2& p : crowd.Positions()) {
                through += p.x > 21.f;
                wide += p.x > 21.f && p.y > 10.f;
            }
            usedWide = std::max(usedWide, wide);
            if (through >= crowd.Size() * 9 / 10)
                return frame;
        }
        return 60 * 40;
    };
    int wideWithout = 0, wideWith = 0;
    const int without = run(false, wideWithout);
    const int with = run(true, wideWith);
    std::printf("  90%% through: %.1f s without congestion, %.1f s with (%d vs %d agents took the wide opening)\n",
                without / 60.0, with / 60.0, wideWithout, wideWith);
    CHECK(wideWith > 2 * wideWithout);
    CHECK(with < without * 3 / 4);
}

TEST(same_input_same_crowd)
{
    // No wall-clock budgets: two runs of the same scene end in exactly the
    // same place, whatever the machine is doing meanwhile.
    auto run = [] {
        Grid g(120, 60, 10);
        for (int y = 0; y < 60; ++y)
            if (y != 10 && !(y >= 40 && y <= 44))
                g.SetCost({60, y}, Grid::kWall);
        Navigator nav(g);
        nav.SetLookupBudget(3);
        Crowd crowd(g);
        crowd.AddCluster({20.f, 30.f}, 1500, 15.f);
        nav.SetGoal({100.5f, 30.5f});
        for (int frame = 0; frame < 60 * 8; ++frame) {
            if (frame == 200)
                nav.SetGoal({10.5f, 5.5f});
            nav.Update(crowd.Positions());
            crowd.Update(1.f / 60.f, nav);
        }
        return crowd.Positions();
    };
    CHECK(run() == run());
}

TEST(drawing_walls_keeps_the_queues)
{
    // The same gap and wide opening as above, while walls are drawn and
    // erased in a far corner every other frame. Queues must keep working.
    auto run = [](bool congestion) {
        Grid g(40, 20, 10);
        for (int y = 0; y < 20; ++y)
            if (y != 5 && !(y >= 13 && y <= 17))
                g.SetCost({20, y}, Grid::kWall);
        Navigator nav(g);
        nav.Congestion().enabled = congestion;
        Crowd crowd(g);
        crowd.AddCluster({8.f, 6.f}, 400, 5.f);
        nav.SetGoal({35.5f, 5.5f});
        for (int frame = 0; frame < 60 * 40; ++frame) {
            if (frame % 2 == 0) {
                const Cell c{38, 18};
                g.SetCost(c, g.Cost(c) == Grid::kWall ? Grid::kOpen : Grid::kWall);
            }
            nav.Update(crowd.Positions());
            crowd.Update(1.f / 60.f, nav);
            int through = 0;
            for (const Vec2& p : crowd.Positions())
                through += p.x > 21.f;
            if (through >= crowd.Size() * 9 / 10)
                return frame;
        }
        return 60 * 40;
    };
    const int without = run(false);
    const int with = run(true);
    std::printf("    while drawing: 90%% through in %.1f s without queues, %.1f s with\n", without / 60.0, with / 60.0);
    CHECK(with < without * 3 / 4);
}

TEST(goal_drawn_over_moves_to_an_open_cell)
{
    Grid g(30, 10, 10);
    Navigator nav(g);
    nav.SetGoal({15.5f, 5.5f});
    nav.Update({Vec2{2.5f, 5.5f}});
    g.SetCost({15, 5}, Grid::kWall);
    nav.Update({Vec2{2.5f, 5.5f}});
    CHECK(g.IsWalkable(nav.GoalCell()));
    CHECK((nav.Goal() - Vec2{15.5f, 5.5f}).Length() < 1.5f);
    CHECK(nav.CanReachGoal({2.5f, 5.5f}));
}

TEST(queues_route_around_a_gap_inside_a_sector_without_switching_back)
{
    // A long stream heading for a one-cell gap in the middle of a sector,
    // with a wide opening farther away. The queue in front of the gap sends
    // the back of the stream to the wide opening, and once an agent has
    // picked a route it keeps it.
    auto run = [](bool congestion, int& switchedBack) {
        Grid g(80, 30, 10);
        for (int y = 0; y < 30; ++y)
            if (y != 5 && !(y >= 20 && y <= 27))
                g.SetCost({45, y}, Grid::kWall);
        Navigator nav(g);
        nav.Congestion().enabled = congestion;
        Crowd crowd(g);
        for (int x = 4; x <= 40; x += 4)
            crowd.AddCluster({static_cast<float>(x), 5.f}, 80, 3.f, static_cast<std::uint32_t>(x));
        nav.SetGoal({70.5f, 5.5f});
        // Which opening each agent's path leads to, sampled twice a second.
        auto choice = [&](Vec2 p) {
            for (int i = 0; i < 400 && p.x < 45.5f; ++i)
                p += nav.SampleFlow(p) * 0.5f;
            return p.x < 45.5f ? -1 : (p.y < 12.f ? 0 : 1);
        };
        std::vector<int> last(crowd.Size(), -1), switches(crowd.Size(), 0);
        for (int frame = 0; frame < 60 * 40; ++frame) {
            nav.Update(crowd.Positions());
            crowd.Update(1.f / 60.f, nav);
            const auto& pos = crowd.Positions();
            int through = 0;
            for (const Vec2& p : pos)
                through += p.x > 46.f;
            if (frame % 30 == 0)
                for (std::size_t i = 0; i < pos.size(); ++i) {
                    if (pos[i].x > 44.f)
                        continue;
                    const int id = static_cast<int>(crowd.Ids()[i]);
                    const int c = choice(pos[i]);
                    if (c >= 0 && last[id] >= 0 && c != last[id])
                        ++switches[id];
                    if (c >= 0)
                        last[id] = c;
                }
            if (through >= crowd.Size() * 9 / 10) {
                switchedBack = static_cast<int>(std::count_if(switches.begin(), switches.end(), [](int n) { return n >= 2; }));
                return frame;
            }
        }
        return 60 * 40;
    };
    int ignore = 0, switchedBack = 0;
    const int without = run(false, ignore);
    const int with = run(true, switchedBack);
    std::printf("  90%% through: %.1f s without queues, %.1f s with; %d of 800 agents switched route and back\n",
                without / 60.0, with / 60.0, switchedBack);
    CHECK(with < without * 2 / 3);
    CHECK(switchedBack < 800 / 50);
}

TEST(all_lanes_through_an_opening_share_one_queue)
{
    // A three-cell-wide corridor through a thick wall. Agents in front of
    // every lane of it must line up in the same queue (one per lane would
    // undercount the wait), and the crowd in front of it must see a wait.
    Grid g(40, 20, 10);
    for (int x = 20; x <= 23; ++x)
        for (int y = 0; y < 20; ++y)
            if (y < 4 || y > 6)
                g.SetCost({x, y}, Grid::kWall);
    Navigator nav(g);
    Crowd crowd(g);
    crowd.AddCluster({10.f, 5.f}, 600, 6.f);
    nav.SetGoal({35.5f, 5.5f});
    for (int frame = 0; frame < 90; ++frame) {
        nav.Update(crowd.Positions());
        crowd.Update(1.f / 60.f, nav);
    }
    const auto& bottleneck = nav.Bottleneck();
    const int lane0 = bottleneck[g.Index({17, 4})];
    CHECK(lane0 >= 0);
    CHECK(bottleneck[g.Index({17, 5})] == lane0);
    CHECK(bottleneck[g.Index({17, 6})] == lane0);
    CHECK(bottleneck[g.Index({12, 9})] == lane0);
    float wait = 0.f;
    for (float c : nav.QueueCost())
        wait += c;
    CHECK(wait > 0.f);
}

int main()
{
    for (const TestCase& t : Registry()) {
        const int before = g_Failures;
        t.fn();
        std::printf("%s %s\n", g_Failures == before ? "[ ok ]" : "[FAIL]", t.name);
    }
    std::printf("\n%zu tests, %d failed checks\n", Registry().size(), g_Failures);
    return g_Failures == 0 ? 0 : 1;
}
