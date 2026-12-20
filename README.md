# Crowd Pathfinding

Flow-field pathfinding for large crowds, in modern C++ with no engine dependencies. Thousands of
agents share one goal, spread over the available routes to avoid jams, and re-route live when the
goal moves or walls are drawn.

<p align="center"><img src="docs/hero.gif" width="480" alt="3,000 agents crossing a river valley to the goal, spreading over several passes and re-routing each time the goal moves"></p>

Based on Elijah Emerson's
[Crowd Pathfinding and Steering Using Flow Field Tiles](http://www.gameaipro.com/GameAIPro/GameAIPro_Chapter23_Crowd_Pathfinding_and_Steering_Using_Flow_Field_Tiles.pdf)
(Game AI Pro, 2013), the technique behind *Supreme Commander 2*.
[Build and run](#build-and-run) is at the bottom.

## Why flow fields?

<p align="center"><img src="docs/why.png" width="760" alt="Left: every agent runs its own A* search to the goal. Right: one field of arrows covers the map and every agent follows the arrow under it"></p>

A* plans one path per agent: 20,000 agents means 20,000 searches every time the goal moves. A flow
field answers *"which way is the goal?"* once for every cell, and each agent reads the arrow under
its feet. The trick is to only compute the part of the field that agents actually need.

## How it works

<p align="center"><img src="docs/overview.png" width="900" alt="Four steps on the river valley map: the sector grid with its portal graph, one agent's route over portals, the distance to the goal computed in the sectors on that route, and the arrows that point downhill"></p>

1. [Sectors and portals](#1-sectors-and-portals): cut the map into sectors and connect them.
2. [Route over portals](#2-route-over-portals): find which sectors lead to the goal.
3. [Distance to the goal](#3-distance-to-the-goal): only inside those sectors.
4. [Arrows downhill](#4-arrows-downhill): the flow field the agents follow.

Then: [moving the agents](#moving-the-agents) and [avoiding traffic jams](#avoiding-traffic-jams).

## 1. Sectors and portals

The map is a grid of cells: open, rough (slower to cross) or wall. It is cut into sectors of 10×10
cells. Every open stretch of border between two sectors is a **portal**.

<p align="center"><img src="docs/portals.png" width="600" alt="Close-up of six sectors: the open stretches of each border are highlighted, with a portal dot at the centre of each"></p>

Inside each sector, a small Dijkstra search measures the walking distance between its portals.
Those distances are the edges of the **portal graph**. Portals that can't reach each other get no
edge.

## 2. Route over portals

A* runs on the portal graph instead of the cells. The River valley map has 10,000 cells but only
about 200 portals, so this is cheap.

<p align="center"><img src="docs/portal-graph.png" width="520" alt="The portal graph on the river valley map, with one agent's route from the west to the goal highlighted along with the sectors it passes"></p>

For a whole crowd it gets cheaper still: one Dijkstra search **backwards from the goal** gives every
portal its next step. Any agent's route is then a lookup, shared by all agents in its sector, and
lookups are spread over frames so moving the goal never stalls. The sectors on all routes become
**active**.

## 3. Distance to the goal

In the active sectors only, every cell gets its walking distance to the goal: the **heat field**.

<p align="center"><img src="docs/integration.png" width="560" alt="A small grid where each cell shows its distance to the goal; cells behind the wall count the way around it"></p>

It grows outward from the goal like Dijkstra, but uses the **fast marching method**: each cell is
solved from a horizontal and a vertical neighbour together, like a round wave front. Distances come
out right in every direction, not only the 8 grid directions, which keeps agents from zigzagging.

<p align="center">
  <img src="docs/corridor.png" width="380" alt="The heat field for one agent: only the sectors on its route are computed">
  <img src="docs/heatmap.png" width="380" alt="The heat field for a crowd spread over the whole river valley">
</p>

*Left: one agent, only its corridor is computed. Right: a crowd all over the map.*

## 4. Arrows downhill

Each cell's arrow points down the slope of the heat field, combining the drop sideways with the
drop up or down, so it can point in any direction.

<p align="center"><img src="docs/slope.png" width="560" alt="Arrows on the small grid; the highlighted cell drops 0.8 to the right and 0.7 upward, so its arrow points up and to the right"></p>

<p align="center"><img src="docs/compare.png" width="760" alt="Left: with eight-direction arrows, agents walk diagonally to the wall and slide along it. Right: with fast marching, agents head straight for the corner"></p>

*Left: Dijkstra with 8-direction arrows. Right: fast marching, straight to the corner.*

<p align="center"><img src="docs/flowfield.png" width="600" alt="The flow field around the goal on the river valley map"></p>

Two finishing touches:

- **Line of sight:** cells that can see the goal point straight at it.
- **Blending:** agents mix the arrows of the four nearest cells, so they turn smoothly.

## Moving the agents

Every frame, each agent steers toward its arrow, slows near the goal, pushes apart from agents it
overlaps and slides along walls. Neighbours are found with a grid of buckets, re-sorted every
frame with a counting sort.

## Avoiding traffic jams

The shortest route isn't always the fastest. When everyone heads for one narrow gap, agents at the
back are better off taking a detour.

<p align="center"><img src="docs/queues.gif" width="640" alt="Top: 800 agents all queue for a one-cell gap. Bottom: with queues, the back of the crowd takes the wide opening and everyone is through about twice as fast"></p>

*Top: shortest path only, 90% through after 20 s. Bottom: with queues, 10 s.*

The navigator estimates each agent's wait and adds it to the heat field as extra distance:

1. **Find the bottleneck.** Each cell measures the open width across its walking direction and
   remembers the narrowest opening ahead. All lanes through one opening share one queue.

<p align="center"><img src="docs/opening-width.png" width="420" alt="A wall with a one-cell gap and a four-cell opening; the open width across the walking direction is outlined for three cells"></p>

2. **Line the agents up** by how many steps they are from that opening.
3. **Turn the line into a wait.** About 5 agents per cell of width get through per step; the rest
   wait. The wait piles up toward the back of the line.

<p align="center"><img src="docs/queue.png" width="760" alt="Top: agents lined up in front of a gap, shaded by steps to the gap. Bottom: agents per step as bars, the part above capacity in red, and the total wait rising toward the back of the line"></p>

An agent beside a long stream sees the whole line ahead of it and takes the detour once the detour
is shorter than the wait.

**No flip-flopping.** Queues count agents *heading* for an opening, so a group that switches takes
its share of the wait along. Sectors stay in the field while agents still walk them, and small
changes in the wait are ignored.

<p align="center"><img src="docs/route-choice.png" width="640" alt="Share of 1,200 agents heading for the detour over time. With a cost for jammed agents only, it jumps to the detour and back twice; with queues it moves within a second and stays"></p>

## Changing the world

Drawing a wall bumps the grid's revision. The navigator rebuilds portals and edges and agents get
new routes the next frame, in well under a millisecond on the River valley map.

## Performance

`bench`: a random 400×400 map (1,600 sectors, about 4,200 portals), 20,000 agents, the goal moving
every 3 seconds, on one desktop CPU core.

| | Time per frame |
| --- | --- |
| Pathfinding (routes, fields, queues) | about 2 ms |
| Crowd movement and collisions | about 2 ms |

The slowest frames (20 to 30 ms) are right after the goal moves, when most of the field is
rebuilt.

## Build and run

You need a C++20 compiler and CMake 3.21 or newer. [raylib](https://www.raylib.com/) (for the
viewer) is downloaded automatically.

- **CLion or Rider:** open the folder, pick a Release profile, run `viewer`.
- **Visual Studio 2022 or newer:** *File → Open → Folder*, pick `Release`, start `viewer.exe`.
- **Command line:**

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
build/bin/viewer          # the interactive demo
build/bin/tests           # unit tests
build/bin/bench           # headless benchmark
```

On Linux, first install
`libxrandr-dev libxinerama-dev libxcursor-dev libxi-dev libgl1-mesa-dev`.

### Controls

| Input | Action |
| --- | --- |
| Left drag / right drag | Draw / erase walls |
| `Ctrl` + wheel | Brush size |
| Wheel | Zoom |
| Middle drag, or `Space` + drag | Pan |
| Middle click | Move the goal |
| Hold `A` | Spray agents |
| `C` | Clear agents |
| `P` | Pause |
| `Tab` | View mode: agents, heat map, flow field, sectors and portals |
| `M` or `1`–`6` | Next starter map (`Shift`+`M` goes back) |

### Maps

Six starter maps live in `assets/maps`: River valley, Open field, Bottleneck, City, Maze and Empty.
A map is a PNG with one pixel per cell:

| Pixel | Cell |
| --- | --- |
| Black | Rock (wall) |
| Blue | Water (wall) |
| Red | Rough terrain, 4× as slow |
| Green | Goal start |
| Anything else | Open ground |

Run `viewer mymap.png`, or drop your map into `assets/maps`.

### Project layout

```
core/       the library: Grid, SectorGraph, FlowField, Navigator, Crowd (no dependencies)
viewer/     interactive raylib demo
tests/      unit tests (no framework needed)
bench/      headless benchmark
assets/     starter maps and the UI font
docs/       the images in this README
```

## History

Version 1 (January 2023) was a research assignment for Gameplay Programming at DAE (Howest), built
inside the course framework. Version 2 is a standalone rewrite with routing over portals, fast
marching, line of sight, smooth steering, queues at bottlenecks, live wall editing, tests and a
benchmark. The original code is in the git history.

## Sources

- E. Emerson, [Crowd Pathfinding and Steering Using Flow Field Tiles](http://www.gameaipro.com/GameAIPro/GameAIPro_Chapter23_Crowd_Pathfinding_and_Steering_Using_Flow_Field_Tiles.pdf), Game AI Pro, 2013
- J. A. Sethian, the fast marching method, 1996
- A. Treuille, S. Cooper and Z. Popović, Continuum Crowds, SIGGRAPH 2006
- [Talk on flow fields](https://www.youtube.com/watch?v=ZJZu3zLMYAc)
