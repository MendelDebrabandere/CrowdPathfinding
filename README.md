# Crowd Pathfinding

Flow-field pathfinding for large crowds, in modern C++ with no engine dependencies.
Paint walls, drop a goal anywhere, and thousands of agents reroute live.

![Crowd pathfinding viewer](docs/screenshot.png)

The idea comes from Elijah Emerson's chapter
[Crowd Pathfinding and Steering Using Flow Field Tiles](http://www.gameaipro.com/GameAIPro/GameAIPro_Chapter23_Crowd_Pathfinding_and_Steering_Using_Flow_Field_Tiles.pdf)
(Game AI Pro, 2013), the approach used for the crowds in *Supreme Commander 2*.

## Build and run

You need a C++20 compiler and CMake 3.21 or newer. [raylib](https://www.raylib.com/)
(for the viewer) is downloaded automatically the first time you configure.

**CLion / Rider:** open the folder. Pick the `Release` profile and run the `viewer` target.

**Visual Studio 2022 or newer:** *File → Open → Folder*, choose the `Release` configuration and
start `viewer.exe`.

**Command line:**

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
build/bin/viewer          # the interactive demo
build/bin/tests           # unit tests
build/bin/bench           # headless benchmark
```

On Linux, install raylib's dependencies first:
`sudo apt install libxrandr-dev libxinerama-dev libxcursor-dev libxi-dev libgl1-mesa-dev`.

## Controls

| Input | Action |
| --- | --- |
| Left mouse | Paint with the brush (wall, rough terrain or erase, `B` to switch) |
| Right mouse | Erase |
| `G` or Ctrl + left mouse | Move the goal |
| `A` / Shift + `A` | Spawn 100 / 1000 agents at the cursor |
| `S` | Scatter 1000 agents over the map |
| `C` | Clear all agents |
| `1`–`5` | Overlays: sector grid, portals, active sectors, heat map, flow field |
| Middle mouse or Space + left mouse | Pan |
| Mouse wheel | Zoom |
| `F` / `P` / `R` | Fit view / pause / reload map |

Maps are PNG images, one pixel per cell: black is a wall, blue is outside the level,
red is rough terrain (four times as expensive to cross) and anything else is open ground.
Pass your own map as the first argument: `viewer mymap.png`.

## How it works

Computing one A* path per agent doesn't scale to thousands of agents. Flow fields flip the problem
around: compute, once, *for every cell*, which way to walk to reach the goal. Then every agent just
reads the direction under its feet. The trick is to avoid computing that field for the whole map.

### 1. Sectors and portals

The map is split into 10×10 sectors. Wherever two neighbouring sectors share an open stretch of
border, that stretch is a **portal**. Inside each sector, a small Dijkstra search finds the walking
distance between every pair of its portals. Together this forms a small graph: portals are the
nodes, and the edges are real walking distances.

Because edges are only created where an agent can actually walk between two portals, a sector that
is split in two by a wall is handled correctly: the graph never routes agents through a part of a
sector they cannot reach.

### 2. Routing on the portal graph

For a single query, `SectorGraph::FindPath` runs A* over the portal graph with an octile-distance
heuristic. With a crowd all heading for one goal, `SectorGraph::BuildGoalTree` runs one Dijkstra
backwards from the goal over the whole portal graph instead. After that, the route from any agent's
sector is a lookup that follows the tree. Both give the same answer, and the tests check that on
random maps.

The sectors along the routes of all agents become **active**. Agents in the same sector share the
work, so when the goal moves, 20,000 scattered agents need about a thousand cheap route lookups, not 20,000 A* searches.

### 3. Integration and flow fields

Over the active sectors only, a Dijkstra search from the goal fills in the **integration field**:
the cost of walking from each cell to the goal. It allows 8-directional movement (no cutting
through wall corners) and includes the terrain cost of every cell.

The **flow field** is then the direction to walk in from each cell:

* if the whole cell has an unobstructed straight line to the goal, point straight at the goal;
* otherwise point at the cheapest neighbouring cell.

The line-of-sight pass removes the 45-degree zig-zag paths typical of grid pathfinding. Agents also
blend the directions of the four nearest cells, so they move smoothly instead of snapping between
eight directions.

### 4. Crowd simulation

Each agent steers its velocity toward the flow direction, slows down near the goal, is pushed apart
from overlapping neighbours (found with a spatial hash rebuilt every frame with a counting sort),
and slides along walls. Agents are stored as flat arrays to keep the update cache friendly.

### Editing the map

Changing a cell bumps the grid's revision number. The navigator notices and rebuilds the portal graph,
and agents get new routes on the next frame. On the included 100×100 map that takes well under a
millisecond.

## Performance

`bench` builds a random 400×400 map (1,600 sectors, about 4,200 portals) with 20,000 agents and moves
the goal every 3 seconds. Single-threaded, on one CPU core:

| | Time per frame |
| --- | --- |
| Navigation (routing and fields) | ~2.5 ms on average, ~30 ms in the frame where the goal moves |
| Crowd simulation (20,000 agents) | ~4 ms |

## Project layout

```
core/       the library: Grid, SectorGraph, FlowField, Navigator, Crowd (no dependencies)
viewer/     interactive raylib demo
tests/      unit tests (no test framework needed)
bench/      headless benchmark
assets/     the default map
```

## History

The first version of this project (January 2023) was a research assignment for the Gameplay
Programming course at DAE (Digital Arts and Entertainment, Howest), built inside the course's
framework. Version 2 is a standalone rewrite that fixes its pathfinding bugs and adds line of sight,
smooth steering, collision avoidance, live wall editing, tests and a benchmark. The original code is
still in the git history.
