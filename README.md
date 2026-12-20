# Crowd Pathfinding

Flow-field pathfinding for large crowds, in modern C++ with no engine dependencies.
Thousands of agents share one goal, split over the available routes, and re-route live when the
goal moves or walls are drawn.

<p align="center"><img src="docs/hero.gif" width="480" alt="3,000 agents walking to a goal, then re-routing when the goal moves"></p>

The idea comes from Elijah Emerson's chapter
[Crowd Pathfinding and Steering Using Flow Field Tiles](http://www.gameaipro.com/GameAIPro/GameAIPro_Chapter23_Crowd_Pathfinding_and_Steering_Using_Flow_Field_Tiles.pdf)
(Game AI Pro, 2013), the technique behind the crowds in *Supreme Commander 2*. This README explains
every step of it. [Building and running](#build-and-run) is at the bottom.

## Contents

1. [Why flow fields?](#why-flow-fields)
2. [The world: cells and sectors](#the-world-cells-and-sectors)
3. [Portals](#portals)
4. [Routing over portals](#routing-over-portals)
5. [The heat field](#the-heat-field)
6. [The flow field](#the-flow-field)
7. [Line of sight](#line-of-sight)
8. [Moving the agents](#moving-the-agents)
9. [Avoiding traffic jams](#avoiding-traffic-jams)
10. [Changing the world](#changing-the-world)

## Why flow fields?

The usual way to move a unit is to run A* from the unit to its goal and follow the path. That works
for a handful of units. For 20,000 units it means 20,000 searches every time the goal moves, and
20,000 paths that all squeeze into the same corridor.

Flow fields flip the question around. Instead of asking *"how does this agent get to the goal?"*,
they answer, once, *"from every cell, which way is the goal?"*. Every agent then just reads the
arrow under its feet. Ten agents or ten thousand cost the same to plan for.

The catch is that a field over the whole map is expensive. Most of this algorithm is about only
computing the parts of the field that agents actually need.

## The world: cells and sectors

The world is a grid of **cells**. Each cell has a cost: 1 for open ground, more for rough terrain
that is slower to cross, or *wall*. The grid is cut into square **sectors** of 10×10 cells.

<p align="center"><img src="docs/sectors.png" width="420" alt="The demo map with its 10 by 10 sector grid"></p>

Sectors are the unit of work. Routes are planned sector by sector, and the flow field is only
built inside the sectors that are part of a route.

## Portals

Where two neighbouring sectors share an open stretch of border, agents can cross from one into the
other. Each such stretch is a **window**, and each window becomes a **portal**. A wall touching the
border splits it into several windows, so two sectors can be connected by more than one portal.

<p align="center"><img src="docs/portals.png" width="600" alt="Close-up of sector borders: open windows are highlighted, each with a portal at its centre"></p>

*Close-up of six sectors. White lines are sector borders, highlighted cells are the windows on both
sides of a border, and the dot in each window is its portal.*

Inside every sector, a small Dijkstra search measures the real walking distance from each portal to
every other portal of that sector. Those distances become the edges of the **portal graph**. If a
wall cuts a sector in two, portals on opposite sides simply get no edge between them, so routes
never pass through a part of a sector that can't be reached.

## Routing over portals

To find which sectors an agent walks through, A* runs on the portal graph instead of on the cells.
The graph is tiny compared with the grid (the 100×100 demo map has about 120 portals), so the
search is very cheap.

<p align="center"><img src="docs/portal-graph.png" width="520" alt="The portal graph: dots are portals, thin lines are walking distances inside sectors, and one agent's route is highlighted"></p>

*Dots are portals and thin lines are the edges inside sectors. The route of the orange agent to
the green goal crosses six portals, and the sectors it passes through (shaded) are all the field it
needs.*

With a whole crowd heading for the same goal there's an even better trick: one Dijkstra search runs
**backwards from the goal** over the entire portal graph. That gives every portal its cost to the
goal and the next portal to take, so the route from any agent's sector becomes a simple lookup.
Agents in the same sector share the result, which is why 20,000 scattered agents need about a
thousand cheap lookups instead of 20,000 searches. Lookups are also spread over a few frames, so
moving the goal never causes one long frame.

The sectors on the routes of all agents are marked **active**.

## The heat field

Inside the active sectors only, the algorithm now works out how far every cell is from the goal.
This is the **heat field** (also called the integration field).

It's a Dijkstra search that starts at the goal and spreads outwards. Each step to a neighbour costs
1, a diagonal step costs √2 ≈ 1.4, and rough terrain multiplies those costs. Diagonal steps are only
allowed when both cells beside the diagonal are open, so paths never cut through the corner of a
wall.

<p align="center"><img src="docs/integration.png" width="600" alt="A small grid where each cell shows its walking distance to the goal, coloured from light (near) to dark (far)"></p>

*Each number is the walking distance to the goal (circled). Notice how the cells below the wall
have to count the way around it.*

On the demo map, the heat field for the single agent above only covers its corridor. For a crowd
scattered all over the map, it grows to cover everything the crowd needs:

<p align="center">
  <img src="docs/corridor.png" width="380" alt="The heat field of one agent: only the sectors on its route are computed">
  <img src="docs/heatmap.png" width="380" alt="The heat field for a crowd spread over the whole map">
</p>

*Left: one agent, only its sectors are computed. Right: a crowd all over the map. Light is close to
the goal, dark is far.*

## The flow field

From the heat field, each cell gets an arrow: it points at the **neighbour with the lowest
distance**, the next step downhill toward the goal. Together the arrows form the flow field.

<p align="center"><img src="docs/kernel.png" width="600" alt="Arrows on the small grid; one cell is highlighted with its eight neighbour distances, and its arrow points to the lowest one"></p>

*The highlighted cell (9.0) looks at its eight neighbours and points at the cheapest one (8.0).
Every agent standing in that cell walks that way.*

Here is part of the real field around the goal of the demo map:

<p align="center"><img src="docs/flowfield.png" width="600" alt="The flow field around the goal on the demo map"></p>

## Line of sight

Arrows that can only point in eight directions make agents walk in 45° zig-zags. So before the
arrows are picked, every cell checks whether it can **see the goal**: whether a straight line from
every corner of the cell reaches the goal without touching a wall. Cells that can see it point
straight at the goal instead.

<p align="center"><img src="docs/line-of-sight.png" width="800" alt="Left: an agent following eight-direction arrows walks a 45 degree zig-zag. Right: with line of sight, cells that see the goal point straight at it and the path is direct"></p>

*Left: eight-direction arrows only. Right: with line of sight (lighter cells see the goal). The
orange line is the path an agent follows.*

Checking line of sight for every cell would be slow, so there's a shortcut: a cell can only see the
goal if its walking distance equals the straight-line distance on an open grid. Any cell that had
to walk around something is skipped without testing.

Agents also blend the arrows of the four cells nearest to them, so they turn smoothly instead of
snapping between directions at cell borders.

## Moving the agents

Each frame, every agent:

1. reads the flow direction at its position and turns its velocity toward it,
2. slows down as it gets close to the goal,
3. moves, and is then pushed apart from agents it overlaps,
4. slides along walls instead of walking into them.

Finding overlapping agents uses a grid of buckets, one per cell. Every frame the agents are sorted
by cell with a counting sort, so agents in the same area sit next to each other in memory and each
agent only has to check its own and neighbouring cells. Overlaps are resolved by moving agents apart
directly (no springs), which keeps the movement smooth and stable.

## Avoiding traffic jams

The shortest route isn't always the fastest one. When a crowd heads for a narrow gap, everyone
squeezes into it and the agents at the back wait, even if a wider opening a little farther away is
completely free.

So the navigator also keeps track of **congestion**. Every frame it counts, per cell, the agents
that are being held up (agents walking at full speed don't count, so a crowd that flows freely is
fine). That count is blurred over neighbouring cells and averaged over time. Cells with more
held-up agents than they comfortably fit get an extra cost in the heat field, as if they were a
little farther from the goal. The portals in A* get the same penalty, and routes are re-planned
about once a second, so the crowd can switch to a different corridor when its own is jammed.

<p align="center"><img src="docs/congestion.gif" width="560" alt="Top: 400 agents all squeeze through a narrow gap. Bottom: with congestion, part of the crowd takes the wider opening and everyone arrives much sooner"></p>

*Top: shortest path only, everyone squeezes through the gap. Bottom: congestion-aware, part of the
crowd takes the wide opening. In this test, 90% of the crowd is through after about 7 seconds
instead of 12.*

This is the idea behind *continuum crowds* (Treuille, Cooper and Popović, 2006), applied on top of
the same sector, portal and flow field structure.

## Changing the world

Drawing or erasing a wall changes the grid, which bumps its revision number. The navigator notices,
rebuilds the portals and edges, and agents get new routes on the next frame. On the demo map that
takes well under a millisecond.

## Performance

`bench` builds a random 400×400 map (1,600 sectors, about 4,200 portals), drops 20,000 agents on
it, and moves the goal every 3 seconds. On one CPU core of a desktop PC:

| | Time per frame |
| --- | --- |
| Pathfinding (routes, heat and flow fields, congestion) | about 2.3 ms on average |
| Crowd movement and collisions (20,000 agents) | about 2.2 ms |

The slowest frames, about 30 ms, are when the goal has just moved and the field for most of the map
is rebuilt.

## Build and run

You need a C++20 compiler and CMake 3.21 or newer. [raylib](https://www.raylib.com/) (for the
viewer) is downloaded automatically the first time you configure.

**CLion or Rider:** open the folder, pick a Release profile and run the `viewer` target.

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

### Controls

| Input | Action |
| --- | --- |
| Left mouse | Draw walls |
| Right mouse | Erase walls |
| `G` | Move the goal to the cursor |
| `A` | Add agents at the cursor (hold for more) |
| `C` | Clear all agents |
| `Tab` | Switch view: agents, heat map, flow field, sectors and portals |
| Mouse wheel / middle mouse | Zoom / pan |

Maps are PNG images, one pixel per cell: black is a wall, blue is outside the level, red is rough
terrain (four times as expensive to cross) and anything else is open ground. Pass your own map as
the first argument: `viewer mymap.png`.

### Project layout

```
core/       the library: Grid, SectorGraph, FlowField, Navigator, Crowd (no dependencies)
viewer/     interactive raylib demo
tests/      unit tests (no test framework needed)
bench/      headless benchmark
assets/     the demo map
docs/       the images in this README
```

## History

The first version of this project (January 2023) was a research assignment for the Gameplay
Programming course at DAE (Digital Arts and Entertainment, Howest), built inside the course's
framework. Version 2 is a standalone rewrite that fixes its pathfinding bugs and adds proper
routing over portals, line of sight, smooth steering, congestion-aware routing, live wall editing,
tests and a benchmark. The original code is still in the git history.

Sources:
[Game AI Pro, chapter 23](http://www.gameaipro.com/GameAIPro/GameAIPro_Chapter23_Crowd_Pathfinding_and_Steering_Using_Flow_Field_Tiles.pdf),
Continuum Crowds (Treuille, Cooper and Popović, SIGGRAPH 2006),
and [this talk on flow fields](https://www.youtube.com/watch?v=ZJZu3zLMYAc).
