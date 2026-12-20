// Headless benchmark: a large procedurally generated map, a big crowd, and the
// goal moving every few seconds so paths are recomputed regularly.
//
//   bench [mapSize=400] [agents=20000] [frames=600]
#include "crowdpath/Crowd.h"
#include "crowdpath/Navigator.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <random>

using namespace crowdpath;
using Clock = std::chrono::steady_clock;

namespace {

Grid MakeMap(int size, std::uint32_t seed)
{
    Grid grid(size, size, 10);
    std::mt19937 rng{seed};
    std::uniform_int_distribution<int> pos{0, size - 1};
    std::uniform_int_distribution<int> len{4, 30};
    // Random wall segments, some rough-terrain patches.
    for (int i = 0; i < size * size / 120; ++i) {
        const int x = pos(rng), y = pos(rng), l = len(rng);
        const bool horizontal = rng() & 1;
        for (int k = 0; k < l; ++k)
            grid.SetCost(horizontal ? Cell{x + k, y} : Cell{x, y + k}, Grid::kWall);
    }
    for (int i = 0; i < size * size / 2000; ++i) {
        const int x = pos(rng), y = pos(rng);
        for (int dy = 0; dy < 6; ++dy)
            for (int dx = 0; dx < 6; ++dx)
                if (grid.IsWalkable({x + dx, y + dy}))
                    grid.SetCost({x + dx, y + dy}, 4);
    }
    return grid;
}

double Ms(Clock::duration d) { return std::chrono::duration<double, std::milli>(d).count(); }

} // namespace

int main(int argc, char** argv)
{
    const int size = argc > 1 ? std::atoi(argv[1]) : 400;
    const int agents = argc > 2 ? std::atoi(argv[2]) : 20000;
    const int frames = argc > 3 ? std::atoi(argv[3]) : 600;

    Grid grid = MakeMap(size, 42);
    Navigator nav(grid);
    Crowd crowd(grid);
    std::mt19937 rng{7};
    std::uniform_real_distribution<float> coord{1.f, size - 1.f};
    while (crowd.Size() < agents) {
        const Vec2 p{coord(rng), coord(rng)};
        if (grid.IsWalkable(Grid::CellAt(p)))
            crowd.Add(p);
    }

    auto randomGoal = [&] {
        for (;;) {
            const Vec2 p{coord(rng), coord(rng)};
            if (grid.IsWalkable(Grid::CellAt(p)))
                return Grid::CellCenter(Grid::CellAt(p));
        }
    };

    double navMs = 0, crowdMs = 0, worstNavMs = 0, pathMs = 0, fieldMs = 0;
    int queries = 0;
    for (int frame = 0; frame < frames; ++frame) {
        if (frame % 180 == 0)
            nav.SetGoal(randomGoal());
        const auto t0 = Clock::now();
        nav.Update(crowd.Positions(), crowd.Velocities());
        const auto t1 = Clock::now();
        crowd.Update(1.f / 60.f, nav);
        const auto t2 = Clock::now();
        navMs += Ms(t1 - t0);
        crowdMs += Ms(t2 - t1);
        worstNavMs = std::max(worstNavMs, Ms(t1 - t0));
        pathMs += nav.Stats().pathMs;
        fieldMs += nav.Stats().fieldMs;
        queries += nav.Stats().pathQueriesLastUpdate;
    }

    std::printf("map %dx%d (%d sectors, %zu portals), %d agents, %d frames\n", size, size,
                grid.SectorCount(), nav.Graph().Portals().size(), crowd.Size(), frames);
    std::printf("navigation : %.3f ms/frame avg, %.2f ms worst frame\n", navMs / frames, worstNavMs);
    std::printf("  A*       : %d queries total (%.2f ms)\n", queries, pathMs);
    std::printf("  fields   : %.2f ms total\n", fieldMs);
    std::printf("crowd sim  : %.3f ms/frame avg\n", crowdMs / frames);
    std::printf("active sectors at end: %d of %d\n", nav.Stats().activeSectors, grid.SectorCount());
    return 0;
}
