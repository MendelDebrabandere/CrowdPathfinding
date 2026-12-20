// Interactive viewer for the crowd pathfinding library.
//
// Paint walls, drop the goal anywhere and watch thousands of agents reroute.
// Usage: viewer [map.png]
#include "Map.h"

#include "crowdpath/Crowd.h"
#include "crowdpath/Navigator.h"

#include <raylib.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#if defined(PLATFORM_WEB)
#include <emscripten/emscripten.h>
#endif

using namespace crowdpath;

namespace {

// ---- Palette ---------------------------------------------------------------
constexpr Color kBackground{14, 17, 24, 255};
constexpr Color kOpen{30, 35, 48, 255};
constexpr Color kWall{200, 205, 215, 255};
constexpr Color kRough{92, 70, 50, 255};
constexpr Color kSectorLine{255, 255, 255, 28};
constexpr Color kPortal{80, 200, 255, 255};
constexpr Color kActive{80, 200, 255, 22};
constexpr Color kFlow{255, 255, 255, 120};
constexpr Color kGoal{120, 255, 140, 255};
constexpr Color kPanel{10, 12, 18, 220};
constexpr Color kText{220, 225, 235, 255};
constexpr Color kTextDim{140, 148, 165, 255};

Vector2 ToRl(Vec2 v) { return {v.x, v.y}; }
Vec2 FromRl(Vector2 v) { return {v.x, v.y}; }

// Heat colour ramp: close to the goal is bright yellow, far away deep purple.
Color HeatColor(float t)
{
    t = std::clamp(t, 0.f, 1.f);
    const Color stops[] = {{252, 255, 164, 255}, {249, 142, 9, 255}, {188, 55, 84, 255}, {87, 16, 110, 255}, {20, 11, 52, 255}};
    const float scaled = t * 4.f;
    const int i = std::min(static_cast<int>(scaled), 3);
    const float f = scaled - i;
    auto lerp = [f](unsigned char a, unsigned char b) { return static_cast<unsigned char>(a + (b - a) * f); };
    return {lerp(stops[i].r, stops[i + 1].r), lerp(stops[i].g, stops[i + 1].g), lerp(stops[i].b, stops[i + 1].b), 200};
}

struct Overlays {
    bool sectors = false;
    bool portals = false;
    bool heat = false;
    bool flow = false;
    bool active = false;
    bool help = true;
};

enum class Brush { Wall, Rough, Erase };

struct App {
    std::string mapPath;
    Grid grid{1, 1};
    Navigator* navigator = nullptr;
    Crowd* crowd = nullptr;
    Camera2D camera{};
    Overlays overlays;
    Brush brush = Brush::Wall;
    int brushSize = 1;
    bool paused = false;

    Texture2D mapTexture{};
    Texture2D heatTexture{};
    std::uint64_t mapTextureRevision = 0;
    std::uint64_t heatTextureRevision = 0;
    std::vector<Color> pixels;
    std::vector<std::uint8_t> outside;
};

App g_App;

void FitCamera(App& app)
{
    const float sx = (GetScreenWidth() - 300.f) / app.grid.Width();
    const float sy = (GetScreenHeight() - 40.f) / app.grid.Height();
    app.camera.zoom = std::max(1.f, std::min(sx, sy));
    app.camera.target = {app.grid.Width() / 2.f, app.grid.Height() / 2.f};
    app.camera.offset = {(GetScreenWidth() - 280.f) / 2.f, GetScreenHeight() / 2.f};
    app.camera.rotation = 0.f;
}

void RecreateWorld(App& app, Grid grid, std::vector<std::uint8_t> outside)
{
    app.outside = std::move(outside);
    app.outside.resize(static_cast<std::size_t>(grid.Width()) * grid.Height(), 0);
    delete app.crowd;
    delete app.navigator;
    app.grid = std::move(grid);
    app.navigator = new Navigator(app.grid);
    app.crowd = new Crowd(app.grid);

    // Default goal: the open cell closest to the map centre.
    Cell best{0, 0};
    float bestDist = 1e9f;
    const Vec2 centre{app.grid.Width() / 2.f, app.grid.Height() / 2.f};
    for (int y = 0; y < app.grid.Height(); ++y)
        for (int x = 0; x < app.grid.Width(); ++x)
            if (app.grid.IsWalkable({x, y})) {
                const float d = (Grid::CellCenter({x, y}) - centre).LengthSq();
                if (d < bestDist) {
                    bestDist = d;
                    best = {x, y};
                }
            }
    app.navigator->SetGoal(Grid::CellCenter(best));

    if (app.mapTexture.id != 0)
        UnloadTexture(app.mapTexture);
    if (app.heatTexture.id != 0)
        UnloadTexture(app.heatTexture);
    Image blank = GenImageColor(app.grid.Width(), app.grid.Height(), BLANK);
    app.mapTexture = LoadTextureFromImage(blank);
    app.heatTexture = LoadTextureFromImage(blank);
    UnloadImage(blank);
    app.mapTextureRevision = 0;
    app.heatTextureRevision = ~0ull;
    app.pixels.resize(static_cast<std::size_t>(app.grid.Width()) * app.grid.Height());
    FitCamera(app);
}

void LoadDefaultMap(App& app)
{
    if (auto map = LoadMap(app.mapPath))
        RecreateWorld(app, std::move(map->grid), std::move(map->outside));
    else {
        std::fprintf(stderr, "Could not load map '%s', starting with an empty 100x100 map\n", app.mapPath.c_str());
        RecreateWorld(app, Grid(100, 100, 10), {});
    }
}

void UpdateTextures(App& app)
{
    const Grid& grid = app.grid;
    if (app.mapTextureRevision != grid.Revision()) {
        for (int i = 0; i < grid.Width() * grid.Height(); ++i) {
            const std::uint8_t cost = grid.Costs()[i];
            if (cost == Grid::kWall)
                app.pixels[i] = app.outside[i] ? kBackground : kWall;
            else
                app.pixels[i] = cost > Grid::kOpen ? kRough : kOpen;
        }
        UpdateTexture(app.mapTexture, app.pixels.data());
        app.mapTextureRevision = grid.Revision();
    }

    const FlowField& field = app.navigator->Field();
    if (app.overlays.heat && app.heatTextureRevision != field.Revision()) {
        const float maxValue = std::max(1.f, field.MaxIntegration());
        for (int i = 0; i < grid.Width() * grid.Height(); ++i) {
            const Cell c = grid.CellAt(i);
            app.pixels[i] = field.Covers(c) ? HeatColor(field.Integration(c) / maxValue) : BLANK;
        }
        UpdateTexture(app.heatTexture, app.pixels.data());
        app.heatTextureRevision = field.Revision();
    }
}

void Paint(App& app, Vec2 world, std::uint8_t cost)
{
    const Cell centre = Grid::CellAt(world);
    const int r = app.brushSize - 1;
    for (int y = centre.y - r; y <= centre.y + r; ++y)
        for (int x = centre.x - r; x <= centre.x + r; ++x)
            app.grid.SetCost({x, y}, cost);
}

void SpawnScattered(App& app, int count);

void HandleInput(App& app)
{
    const Vec2 mouse = FromRl(GetScreenToWorld2D(GetMousePosition(), app.camera));
    const bool overPanel = GetMouseX() > GetScreenWidth() - 280;

    // Camera: middle mouse (or space + left mouse) drag pans, wheel zooms at the cursor.
    const bool panning = IsMouseButtonDown(MOUSE_BUTTON_MIDDLE) || (IsKeyDown(KEY_SPACE) && IsMouseButtonDown(MOUSE_BUTTON_LEFT));
    if (panning) {
        const Vector2 delta = GetMouseDelta();
        app.camera.target.x -= delta.x / app.camera.zoom;
        app.camera.target.y -= delta.y / app.camera.zoom;
    }
    if (const float wheel = GetMouseWheelMove(); wheel != 0.f && !overPanel) {
        app.camera.offset = GetMousePosition();
        app.camera.target = ToRl(mouse);
        app.camera.zoom = std::clamp(app.camera.zoom * std::pow(1.15f, wheel), 0.5f, 80.f);
    }

    if (!panning && !overPanel) {
        if (IsMouseButtonDown(MOUSE_BUTTON_LEFT) && (IsKeyDown(KEY_LEFT_CONTROL) || IsKeyDown(KEY_RIGHT_CONTROL))) {
            if (app.grid.IsWalkable(Grid::CellAt(mouse)))
                app.navigator->SetGoal(Grid::CellCenter(Grid::CellAt(mouse)));
        } else if (IsMouseButtonDown(MOUSE_BUTTON_LEFT)) {
            Paint(app, mouse, app.brush == Brush::Wall ? Grid::kWall : app.brush == Brush::Rough ? 4 : Grid::kOpen);
        } else if (IsMouseButtonDown(MOUSE_BUTTON_RIGHT)) {
            Paint(app, mouse, Grid::kOpen);
        }
    }

    if (IsKeyPressed(KEY_G) && app.grid.IsWalkable(Grid::CellAt(mouse)))
        app.navigator->SetGoal(Grid::CellCenter(Grid::CellAt(mouse)));
    if (IsKeyPressed(KEY_A) || IsKeyPressedRepeat(KEY_A)) {
        const bool many = IsKeyDown(KEY_LEFT_SHIFT) || IsKeyDown(KEY_RIGHT_SHIFT);
        app.crowd->AddCluster(mouse, many ? 1000 : 100, many ? 8.f : 3.f, static_cast<std::uint32_t>(GetTime() * 1000.0));
    }
    if (IsKeyPressed(KEY_C))
        app.crowd->Clear();
    if (IsKeyPressed(KEY_S))
        SpawnScattered(app, 1000);
    if (IsKeyPressed(KEY_ONE)) app.overlays.sectors = !app.overlays.sectors;
    if (IsKeyPressed(KEY_TWO)) app.overlays.portals = !app.overlays.portals;
    if (IsKeyPressed(KEY_THREE)) app.overlays.active = !app.overlays.active;
    if (IsKeyPressed(KEY_FOUR)) app.overlays.heat = !app.overlays.heat;
    if (IsKeyPressed(KEY_FIVE)) app.overlays.flow = !app.overlays.flow;
    if (IsKeyPressed(KEY_H)) app.overlays.help = !app.overlays.help;
    if (IsKeyPressed(KEY_P)) app.paused = !app.paused;
    if (IsKeyPressed(KEY_B)) app.brush = static_cast<Brush>((static_cast<int>(app.brush) + 1) % 3);
    if (IsKeyPressed(KEY_LEFT_BRACKET)) app.brushSize = std::max(1, app.brushSize - 1);
    if (IsKeyPressed(KEY_RIGHT_BRACKET)) app.brushSize = std::min(8, app.brushSize + 1);
    if (IsKeyPressed(KEY_R)) LoadDefaultMap(app);
    if (IsKeyPressed(KEY_F)) FitCamera(app);
}

void DrawWorld(const App& app)
{
    const Grid& grid = app.grid;
    const Navigator& nav = *app.navigator;
    const float w = static_cast<float>(grid.Width());
    const float h = static_cast<float>(grid.Height());
    const Rectangle src{0, 0, w, h};
    const Rectangle dst{0, 0, w, h};

    DrawTexturePro(app.mapTexture, src, dst, {0, 0}, 0.f, WHITE);
    if (app.overlays.heat)
        DrawTexturePro(app.heatTexture, src, dst, {0, 0}, 0.f, WHITE);

    const float pixel = 1.f / app.camera.zoom; // one screen pixel in world units

    if (app.overlays.active) {
        for (int s = 0; s < grid.SectorCount(); ++s) {
            if (!nav.ActiveSectors()[s])
                continue;
            Cell min, max;
            grid.SectorBounds(s, min, max);
            DrawRectangleV({float(min.x), float(min.y)}, {float(max.x - min.x), float(max.y - min.y)}, kActive);
            DrawRectangleLinesEx({float(min.x), float(min.y), float(max.x - min.x), float(max.y - min.y)}, 2.f * pixel, Fade(kPortal, 0.5f));
        }
    }

    if (app.overlays.sectors) {
        for (int x = 0; x <= grid.Width(); x += grid.SectorSize())
            DrawLineEx({float(x), 0}, {float(x), h}, pixel, kSectorLine);
        for (int y = 0; y <= grid.Height(); y += grid.SectorSize())
            DrawLineEx({0, float(y)}, {w, float(y)}, pixel, kSectorLine);
    }

    if (app.overlays.portals) {
        for (const Portal& p : nav.Graph().Portals()) {
            // The opening lies on the border between cellA and cellB.
            const bool vertical = p.cellB.x != p.cellA.x;
            Vector2 a, b;
            if (vertical) {
                const float x = float(p.cellB.x);
                a = {x, float(p.firstA.y) + 0.1f};
                b = {x, float(p.lastA.y) + 0.9f};
            } else {
                const float y = float(p.cellB.y);
                a = {float(p.firstA.x) + 0.1f, y};
                b = {float(p.lastA.x) + 0.9f, y};
            }
            DrawLineEx(a, b, std::max(0.15f, 3.f * pixel), kPortal);
            const Vec2 mid = (Grid::CellCenter(p.cellA) + Grid::CellCenter(p.cellB)) * 0.5f;
            DrawCircleV(ToRl(mid), std::max(0.2f, 4.f * pixel), kPortal);
        }
    }

    if (app.overlays.flow && app.camera.zoom >= 4.f) {
        // Only draw the arrows that are on screen.
        const Vector2 tl = GetScreenToWorld2D({0, 0}, app.camera);
        const Vector2 br = GetScreenToWorld2D({float(GetScreenWidth()), float(GetScreenHeight())}, app.camera);
        const int x0 = std::max(0, int(tl.x)), y0 = std::max(0, int(tl.y));
        const int x1 = std::min(grid.Width() - 1, int(br.x)), y1 = std::min(grid.Height() - 1, int(br.y));
        const FlowField& field = nav.Field();
        for (int y = y0; y <= y1; ++y) {
            for (int x = x0; x <= x1; ++x) {
                if (!field.Covers({x, y}))
                    continue;
                const Vec2 c = Grid::CellCenter({x, y});
                const Vec2 d = field.Direction({x, y});
                const Vec2 tip = c + d * 0.4f;
                const Vec2 side{-d.y, d.x};
                DrawLineEx(ToRl(c - d * 0.35f), ToRl(tip), 1.5f * pixel, kFlow);
                DrawLineEx(ToRl(tip), ToRl(tip - d * 0.18f + side * 0.12f), 1.5f * pixel, kFlow);
                DrawLineEx(ToRl(tip), ToRl(tip - d * 0.18f - side * 0.12f), 1.5f * pixel, kFlow);
            }
        }
    }

    // Agents, coloured by speed: slow agents (queuing, arrived) are blue, fast ones orange.
    const auto& positions = app.crowd->Positions();
    const auto& velocities = app.crowd->Velocities();
    const float radius = app.crowd->Settings().radius;
    const float maxSpeed = app.crowd->Settings().maxSpeed;
    for (std::size_t i = 0; i < positions.size(); ++i) {
        const float t = std::clamp(velocities[i].Length() / maxSpeed, 0.f, 1.f);
        const Color c{static_cast<unsigned char>(70 + 185 * t), static_cast<unsigned char>(150 + 30 * t),
                      static_cast<unsigned char>(255 - 200 * t), 255};
        DrawCircleV(ToRl(positions[i]), radius, c);
    }

    // Goal marker.
    const float pulse = 0.6f + 0.25f * std::sin(static_cast<float>(GetTime()) * 4.f);
    DrawCircleLinesV(ToRl(nav.Goal()), pulse, kGoal);
    DrawCircleV(ToRl(nav.Goal()), 0.25f, kGoal);

    // Brush preview.
    const Vector2 m = GetScreenToWorld2D(GetMousePosition(), app.camera);
    const Cell mc = Grid::CellAt(FromRl(m));
    const int r = app.brushSize - 1;
    DrawRectangleLinesEx({float(mc.x - r), float(mc.y - r), float(2 * r + 1), float(2 * r + 1)}, 1.5f * pixel, Fade(WHITE, 0.6f));
}

void DrawPanel(const App& app)
{
    const int x = GetScreenWidth() - 280;
    DrawRectangle(x, 0, 280, GetScreenHeight(), kPanel);
    int y = 16;
    auto line = [&](const char* text, Color color = kText, int size = 18) {
        DrawText(text, x + 16, y, size, color);
        y += size + 6;
    };
    char buf[128];

    line("Crowd Pathfinding", kText, 24);
    line("sectors + portals + flow fields", kTextDim, 14);
    y += 8;

    const NavigatorStats& s = app.navigator->Stats();
    std::snprintf(buf, sizeof buf, "%d FPS", GetFPS());
    line(buf);
    std::snprintf(buf, sizeof buf, "Agents: %d", app.crowd->Size());
    line(buf);
    std::snprintf(buf, sizeof buf, "Map: %dx%d, %d sectors", app.grid.Width(), app.grid.Height(), app.grid.SectorCount());
    line(buf, kTextDim, 16);
    std::snprintf(buf, sizeof buf, "Active sectors: %d", s.activeSectors);
    line(buf, kTextDim, 16);
    std::snprintf(buf, sizeof buf, "Portals: %zu", app.navigator->Graph().Portals().size());
    line(buf, kTextDim, 16);
    std::snprintf(buf, sizeof buf, "Route lookups: %d (%.2f ms)", s.pathQueriesLastUpdate, s.pathMs);
    line(buf, kTextDim, 16);
    std::snprintf(buf, sizeof buf, "Field build: %.2f ms", s.fieldMs);
    line(buf, kTextDim, 16);
    if (app.paused)
        line("PAUSED", kGoal);
    y += 10;

    auto toggle = [&](const char* key, const char* name, bool on) {
        std::snprintf(buf, sizeof buf, "[%s] %s", key, name);
        line(buf, on ? kPortal : kTextDim, 16);
    };
    line("Overlays", kText, 18);
    toggle("1", "Sector grid", app.overlays.sectors);
    toggle("2", "Portals", app.overlays.portals);
    toggle("3", "Active sectors", app.overlays.active);
    toggle("4", "Heat map", app.overlays.heat);
    toggle("5", "Flow field (zoom in)", app.overlays.flow);
    y += 10;

    const char* brushNames[] = {"Wall", "Rough terrain", "Erase"};
    std::snprintf(buf, sizeof buf, "Brush: %s, size %d", brushNames[static_cast<int>(app.brush)], app.brushSize);
    line(buf, kText, 16);
    y += 10;

    if (app.overlays.help) {
        line("Controls  [H] hide", kText, 18);
        const char* help[] = {
            "LMB         paint with brush",
            "RMB         erase",
            "G / Ctrl+LMB  move goal",
            "A           spawn 100 agents",
            "Shift+A     spawn 1000 agents",
            "S           scatter 1000 agents",
            "C           clear agents",
            "B           change brush",
            "[ ]         brush size",
            "MMB / Space+LMB  pan",
            "Wheel       zoom",
            "F           fit view",
            "P           pause",
            "R           reload map",
        };
        for (const char* h : help)
            line(h, kTextDim, 14);
    }
}

// Drops agents on random open cells all over the map.
void SpawnScattered(App& app, int count)
{
    std::vector<int> open;
    for (int i = 0; i < app.grid.Width() * app.grid.Height(); ++i)
        if (app.grid.Costs()[i] != Grid::kWall)
            open.push_back(i);
    if (open.empty())
        return;
    for (int i = 0; i < count; ++i) {
        const Cell c = app.grid.CellAt(open[GetRandomValue(0, static_cast<int>(open.size()) - 1)]);
        app.crowd->Add(Grid::CellCenter(c) + Vec2{GetRandomValue(-40, 40) / 100.f, GetRandomValue(-40, 40) / 100.f});
    }
}

void Frame()
{
    App& app = g_App;
    HandleInput(app);

    if (!app.paused) {
        const float dt = std::min(GetFrameTime(), 1.f / 30.f);
        app.navigator->Update(app.crowd->Positions());
        app.crowd->Update(dt, *app.navigator);
    } else {
        app.navigator->Update(app.crowd->Positions());
    }
    UpdateTextures(app);

    BeginDrawing();
    ClearBackground(kBackground);
    BeginMode2D(app.camera);
    DrawWorld(app);
    EndMode2D();
    DrawPanel(app);
    EndDrawing();
}

} // namespace

int main(int argc, char** argv)
{
    SetConfigFlags(FLAG_WINDOW_RESIZABLE | FLAG_MSAA_4X_HINT | FLAG_VSYNC_HINT);
    InitWindow(1400, 860, "Crowd Pathfinding");
    SetTargetFPS(144);

    g_App.mapPath = argc > 1 ? argv[1] : FindAsset("assets/map.png");
    LoadDefaultMap(g_App);
    SpawnScattered(g_App, 3000);

#if defined(PLATFORM_WEB)
    emscripten_set_main_loop(Frame, 0, 1);
#else
    while (!WindowShouldClose())
        Frame();
#endif

    delete g_App.crowd;
    delete g_App.navigator;
    UnloadTexture(g_App.mapTexture);
    UnloadTexture(g_App.heatTexture);
    CloseWindow();
    return 0;
}
