# Crowd Pathfinding

Flow-field pathfinding for large crowds, in modern C++ with no engine dependencies.
Thousands of agents share one goal, split over the available routes, and re-route live when the
goal moves or walls are drawn.

<p align="center"><img src="docs/hero.gif" width="480" alt="3,000 agents crossing a river valley to a goal over bridges and a ford, re-routing each time the goal moves"></p>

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
7. [Moving the agents](#moving-the-agents)
8. [Avoiding traffic jams](#avoiding-traffic-jams)
9. [Changing the world](#changing-the-world)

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

The obvious way to do that is a Dijkstra search from the goal over the eight neighbours of each
cell. But then every path is made of straight and 45° steps, and many different paths come out
exactly as long. The arrows built from such a field have to pick one of those ties, so agents walk
diagonally until they hit a wall and then slide along it, and a crowd in a wide lane crowds onto one
side or swings from side to side.

So the heat field is built with the **fast marching method** instead. It grows outward from the
goal just like Dijkstra, cheapest cell first, but each new cell's value is solved from its
horizontal *and* vertical neighbour together, as if a circular wave front were passing over the
grid. The values come out close to the real straight-line walking distance in every direction, not
just the eight grid directions. Rough terrain makes cells slower to cross, and walls stop the wave.

<p align="center"><img src="docs/integration.png" width="600" alt="A small grid where each cell shows its walking distance to the goal, coloured from light (near) to dark (far)"></p>

*Each number is the walking distance to the goal (circled). The cells below the wall have to count
the way around it.*

On the demo map, the heat field for the single agent above only covers its corridor. For a crowd
scattered all over the map, it grows to cover everything the crowd needs:

<p align="center">
  <img src="docs/corridor.png" width="380" alt="The heat field of one agent: only the sectors on its route are computed">
  <img src="docs/heatmap.png" width="380" alt="The heat field for a crowd spread over the whole map">
</p>

*Left: one agent, only its sectors are computed. Right: a crowd all over the map. Light is close to
the goal, dark is far.*

## The flow field

From the heat field, each cell gets an arrow that points **downhill**: toward lower distances,
which is toward the goal. The arrow combines the drop to the left or right neighbour (whichever is
lower) with the drop to the neighbour above or below, so it can point in any direction, not just
eight. Together the arrows form the flow field.

<p align="center"><img src="docs/slope.png" width="600" alt="Arrows on the small grid; one cell is highlighted with its four neighbour distances, and its arrow points down the slope"></p>

*The highlighted cell (10.0) drops 0.8 toward the right (9.2) and 0.7 upward (9.3), so its arrow
points up and to the right. Every agent standing in that cell walks that way.*

The difference with eight-direction arrows is easiest to see around a corner:

<p align="center"><img src="docs/compare.png" width="800" alt="Left: with eight-direction arrows, agents walk diagonally to the wall and then slide along it. Right: with the fast marching field, agents head straight for the corner"></p>

*Left: Dijkstra with eight-direction arrows. Agents walk diagonally to the top wall and slide along
it. Right: fast marching. Every agent heads straight for the corner, which is the shortest way.*

Here is part of the real field around the goal of the demo map:

<p align="center"><img src="docs/flowfield.png" width="600" alt="The flow field around the goal on the demo map"></p>

Two finishing touches:

* **Line of sight.** Cells that can see the goal (a straight line from every corner of the cell
  reaches it without touching a wall) point exactly at the goal. Testing that for every cell would
  be slow, so only cells whose distance is about the straight-line distance are tested. Any cell
  that had to go around something is skipped.
* **Blending.** Agents blend the arrows of the four cells nearest to them, so they turn smoothly
  instead of changing direction at cell borders.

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

The shortest route isn't always the fastest. If everyone heads for a one-cell gap, the agents at
the back wait a long time, while a wider opening a little farther away is free.

<p align="center"><img src="docs/queues.gif" width="640" alt="Top: 800 agents all queue for a one-cell gap. Bottom: with queues, the back of the crowd takes the wide opening and everyone is through about twice as fast"></p>

*800 agents in front of a one-cell gap. Top: shortest path only, 90% are through after 20 seconds.
Bottom: with queues, the back of the crowd takes the detour and 90% are through after 10 seconds.*

### Queues at bottlenecks

The navigator estimates how long each agent would wait, and adds that wait to the heat field as if
it were extra distance. Three steps, repeated every few frames:

1. **Find the bottleneck.** Each cell measures how wide the open space is across the walking
   direction, from wall to wall. Following its path down the field, each cell remembers the
   narrowest opening ahead of it. All lanes through the same opening share one queue, and openings
   32 cells or wider never count.

<p align="center"><img src="docs/opening-width.png" width="440" alt="A wall with a one-cell gap and a four-cell opening; the width of the open space across the walking direction is outlined for three cells"></p>

2. **Line the agents up.** The agents heading for the same bottleneck are counted by how many
   steps they still have to walk to it.
3. **Turn the line into a wait.** While an agent walks one step, about 5 agents per cell of opening
   width get through. Every agent beyond that at the same distance has to wait, 1/5 of a step
   each. That wait goes on the cells at that distance, so the heat field at the back of the line
   adds up the whole wait ahead.

<p align="center"><img src="docs/queue.png" width="760" alt="Top: agents lined up in front of a one-cell gap, shaded by steps to the gap. Bottom: agents per distance as bars, with the part above the gap's capacity in red, and the total wait ahead rising toward the back of the line"></p>

So an agent next to a long stream sees the whole stream that is ahead of it, not just the few
crowded cells around it, and it takes the detour when the detour is shorter than the wait.

### Committing to a route

A crowd cost can make agents swing back and forth: a group leaves for the detour, the jam it left
shrinks, the short route looks free again, and the group turns back. Three things prevent that:

- **The queue counts agents heading for an opening, not only the ones stuck in front of it.** A
  group that switches takes its share of the wait along, so the route it left doesn't suddenly look
  empty.
- **A route stays open while anyone walks it.** When routes are re-planned (about once a second),
  the sectors that agents' paths run through stay in the field.
- **Small changes are ignored.** A cell's wait is only updated when the new estimate is more than
  20% off.

<p align="center"><img src="docs/route-choice.png" width="680" alt="Share of a 1,200 agent crowd heading for the detour over time. With a cost from jammed agents it jumps to the detour and back twice; with queues it moves to the detour within a second and stays there"></p>

*1,200 agents in front of a one-cell gap. An earlier version of this project added a cost for jammed
agents only: the crowd went to the detour and back twice. With queues it picks the detour within a
second and keeps it, and 90% are through after about 10 seconds instead of 14.*

Adding a crowd cost to the heat field is the idea behind *continuum crowds* (Treuille, Cooper and
Popović, 2006); the queues decide how big that cost is.

## Changing the world

Drawing or erasing a wall changes the grid, which bumps its revision number. The navigator notices,
rebuilds the portals and edges, and agents get new routes on the next frame. On the demo map that
takes well under a millisecond.

## Performance

`bench` builds a random 400×400 map (1,600 sectors, about 4,200 portals), drops 20,000 agents on
it, and moves the goal every 3 seconds. On one CPU core of a desktop PC:

| | Time per frame |
| --- | --- |
| Pathfinding (routes, heat and flow fields, queues) | about 2 ms on average |
| Crowd movement and collisions (20,000 agents) | about 2 ms |

The slowest frames, about 20 to 30 ms, are when the goal has just moved and the field for most of
the map is rebuilt.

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
| Left drag | Draw walls |
| Right drag | Erase walls |
| `Ctrl` + wheel | Brush size |
| Wheel | Zoom |
| Middle drag, or `Space` + drag | Pan |
| Middle click | Move the goal there |
| Hold `A` | Spray agents at the cursor |
| `C` | Clear all agents |
| `P` | Pause |
| `Tab` | Switch view mode: agents, heat map, flow field, sectors and portals |
| `M` or `1`–`6` | Switch starter map (`Shift`+`M` goes back) |

There are six starter maps in `assets/maps`: River valley, Open field, Bottleneck, City, Maze and an
Empty one to draw your own. Maps are PNG images, one pixel per cell: black is rock and blue is water
(both are walls), red is rough terrain (four times as expensive to cross), a green pixel marks where the goal starts, and
anything else is open ground. Pass your own map as the first argument (`viewer mymap.png`), or drop
it into `assets/maps`.

### Project layout

```
core/       the library: Grid, SectorGraph, FlowField, Navigator, Crowd (no dependencies)
viewer/     interactive raylib demo
tests/      unit tests (no test framework needed)
bench/      headless benchmark
assets/     starter maps and the UI font
docs/       the images in this README
```

## History

The first version of this project (January 2023) was a research assignment for the Gameplay
Programming course at DAE (Digital Arts and Entertainment, Howest), built inside the course's
framework. Version 2 is a standalone rewrite that fixes its pathfinding bugs and adds proper
routing over portals, fast marching, line of sight, smooth steering, congestion-aware routing with queues, live wall editing,
tests and a benchmark. The original code is still in the git history.

Sources:
The fast marching method (J. A. Sethian, 1996),
[Game AI Pro, chapter 23](http://www.gameaipro.com/GameAIPro/GameAIPro_Chapter23_Crowd_Pathfinding_and_Steering_Using_Flow_Field_Tiles.pdf),
Continuum Crowds (Treuille, Cooper and Popović, SIGGRAPH 2006),
and [this talk on flow fields](https://www.youtube.com/watch?v=ZJZu3zLMYAc).
