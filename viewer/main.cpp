// Interactive viewer for the crowd pathfinding library.
//
// Draw walls, move the goal and watch thousands of agents reroute.
// Usage: viewer [map.png]   (starter maps live in assets/maps)
//
// Controls: left drag draws walls, right drag erases (hold Shift to drag a
// box), Ctrl + wheel changes the brush size, wheel zooms, middle drag or
// Space + drag pans, double-click moves the goal, holding A sprays agents,
// C clears them, P pauses, Tab switches the view, M or 1-6 switch map.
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
constexpr Color kWall{128, 136, 154, 255};
constexpr Color kWallEdge{176, 184, 200, 255};
constexpr Color kRough{92, 70, 50, 255};
constexpr Color kSectorLine{255, 255, 255, 28};
constexpr Color kPortal{80, 200, 255, 255};
constexpr Color kActive{80, 200, 255, 22};
constexpr Color kFlow{255, 255, 255, 120};
constexpr Color kGoal{120, 255, 140, 255};
constexpr Color kCard{10, 12, 18, 190};
constexpr Color kText{232, 236, 244, 255};
constexpr Color kTextDim{150, 158, 175, 255};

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

// What is drawn on top of the map. Tab cycles through these.
enum class View { Agents, HeatMap, FlowField, Sectors, Count };
const char* ViewName(View v)
{
    switch (v) {
    case View::HeatMap: return "Heat map";
    case View::FlowField: return "Flow field";
    case View::Sectors: return "Sectors & portals";
    default: return "Agents";
    }
}

struct App {
    std::vector<std::string> maps; // starter maps (and the one given on the command line)
    int mapIndex = 0;
    std::string mapName;
    Grid grid{1, 1};
    Navigator* navigator = nullptr;
    Crowd* crowd = nullptr;
    Camera2D camera{};
    View view = View::Agents;
    Font font{};
    bool hasLastPaint = false;
    Cell lastPaint{};
    int brush = 2;          // brush width in cells
    bool boxDragging = false;
    bool boxErase = false;
    Cell boxStart{};
    bool paused = false;

    // The cells changed by the current paint stroke and their old costs, so
    // the stroke of the first click of a double-click can be undone.
    std::vector<std::pair<int, std::uint8_t>> stroke;
    bool strokeMoved = false;  // the stroke covered more than the cell it started in
    Cell strokeStart{};
    double lastPressTime = -1.0;
    bool ignoreUntilRelease = false;

    Texture2D mapTexture{};
    Texture2D heatTexture{};
    Texture2D agentTexture{}; // a soft white disc, tinted per agent
    std::uint64_t mapTextureRevision = 0;
    std::uint64_t heatTextureRevision = 0;
    std::vector<Color> pixels;
};

App g_App;

void FitCamera(App& app)
{
    const float sx = (GetScreenWidth() - 40.f) / app.grid.Width();
    const float sy = (GetScreenHeight() - 120.f) / app.grid.Height();
    app.camera.zoom = std::max(1.f, std::min(sx, sy));
    app.camera.target = {app.grid.Width() / 2.f, app.grid.Height() / 2.f};
    app.camera.offset = {GetScreenWidth() / 2.f, GetScreenHeight() / 2.f};
    app.camera.rotation = 0.f;
}

void SpawnScattered(App& app, int count);

void RecreateWorld(App& app, LoadedMap map)
{
    delete app.crowd;
    delete app.navigator;
    app.grid = std::move(map.grid);
    app.mapName = std::move(map.name);
    app.navigator = new Navigator(app.grid);
    app.crowd = new Crowd(app.grid);

    // The goal is the map's green pixel, or else the open cell closest to the centre.
    Cell goal{0, 0};
    if (map.goal && app.grid.IsWalkable(*map.goal)) {
        goal = *map.goal;
    } else {
        float bestDist = 1e9f;
        const Vec2 centre{app.grid.Width() / 2.f, app.grid.Height() / 2.f};
        for (int y = 0; y < app.grid.Height(); ++y)
            for (int x = 0; x < app.grid.Width(); ++x)
                if (app.grid.IsWalkable({x, y})) {
                    const float d = (Grid::CellCenter({x, y}) - centre).LengthSq();
                    if (d < bestDist) {
                        bestDist = d;
                        goal = {x, y};
                    }
                }
    }
    app.navigator->SetGoal(Grid::CellCenter(goal));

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
    app.boxDragging = false;
    FitCamera(app);
    SpawnScattered(app, 3000);
}

void LoadMapAt(App& app, int index)
{
    if (app.maps.empty()) {
        Grid empty(100, 100, 10);
        RecreateWorld(app, LoadedMap{"Empty", std::move(empty), std::nullopt});
        return;
    }
    const int count = static_cast<int>(app.maps.size());
    app.mapIndex = ((index % count) + count) % count;
    if (auto map = LoadMap(app.maps[app.mapIndex]))
        RecreateWorld(app, std::move(*map));
    else
        std::fprintf(stderr, "Could not load map '%s'\n", app.maps[app.mapIndex].c_str());
}

void UpdateTextures(App& app)
{
    const Grid& grid = app.grid;
    if (app.mapTextureRevision != grid.Revision()) {
        for (int i = 0; i < grid.Width() * grid.Height(); ++i) {
            const std::uint8_t cost = grid.Costs()[i];
            if (cost == Grid::kWall) {
                // Solid walls, with a lighter rim where they meet open ground.
                const Cell c = grid.CellAt(i);
                const bool edge = grid.IsWalkable({c.x - 1, c.y}) || grid.IsWalkable({c.x + 1, c.y}) ||
                                  grid.IsWalkable({c.x, c.y - 1}) || grid.IsWalkable({c.x, c.y + 1});
                app.pixels[i] = edge ? kWallEdge : kWall;
            } else
                app.pixels[i] = cost > Grid::kOpen ? kRough : kOpen;
        }
        UpdateTexture(app.mapTexture, app.pixels.data());
        app.mapTextureRevision = grid.Revision();
    }

    const FlowField& field = app.navigator->Field();
    if (app.view == View::HeatMap && app.heatTextureRevision != field.Revision()) {
        const float maxValue = std::max(1.f, field.MaxIntegration());
        for (int i = 0; i < grid.Width() * grid.Height(); ++i) {
            const Cell c = grid.CellAt(i);
            app.pixels[i] = field.Covers(c) ? HeatColor(field.Integration(c) / maxValue) : BLANK;
        }
        UpdateTexture(app.heatTexture, app.pixels.data());
        app.heatTextureRevision = field.Revision();
    }
}

// Sets one cell, never walling over the goal.
void SetCell(App& app, Cell c, std::uint8_t cost)
{
    if (!app.grid.InBounds(c))
        return;
    if (cost == Grid::kWall && Grid::CellAt(app.navigator->Goal()) == c)
        return;
    const std::uint8_t old = app.grid.Cost(c);
    if (app.grid.SetCost(c, cost))
        app.stroke.push_back({app.grid.Index(c), old});
}

// The square of cells the brush covers when centred on `c`.
void BrushBounds(const App& app, Cell c, Cell& min, Cell& max)
{
    min = {c.x - (app.brush - 1) / 2, c.y - (app.brush - 1) / 2};
    max = {min.x + app.brush - 1, min.y + app.brush - 1};
}

// Paints the brush along the line from the previous mouse position, so fast
// strokes don't leave gaps.
void Paint(App& app, Vec2 world, std::uint8_t cost)
{
    const Cell to = Grid::CellAt(world);
    const Cell from = app.hasLastPaint ? app.lastPaint : to;
    const int steps = std::max(std::abs(to.x - from.x), std::abs(to.y - from.y));
    for (int i = 0; i <= steps; ++i) {
        const float t = steps ? float(i) / steps : 0.f;
        const Cell c{static_cast<int>(std::lround(from.x + (to.x - from.x) * t)),
                     static_cast<int>(std::lround(from.y + (to.y - from.y) * t))};
        Cell min, max;
        BrushBounds(app, c, min, max);
        for (int y = min.y; y <= max.y; ++y)
            for (int x = min.x; x <= max.x; ++x)
                SetCell(app, {x, y}, cost);
    }
    app.lastPaint = to;
    app.hasLastPaint = true;
}

void BoxBounds(Cell a, Cell b, Cell& min, Cell& max)
{
    min = {std::min(a.x, b.x), std::min(a.y, b.y)};
    max = {std::max(a.x, b.x), std::max(a.y, b.y)};
}

void HandleInput(App& app)
{
    const Vec2 mouse = FromRl(GetScreenToWorld2D(GetMousePosition(), app.camera));
    const Cell mouseCell = Grid::CellAt(mouse);
    const bool shift = IsKeyDown(KEY_LEFT_SHIFT) || IsKeyDown(KEY_RIGHT_SHIFT);
    const bool ctrl = IsKeyDown(KEY_LEFT_CONTROL) || IsKeyDown(KEY_RIGHT_CONTROL);
    const bool space = IsKeyDown(KEY_SPACE);

    // Camera: middle drag (or Space + left drag) pans, the wheel zooms at the
    // cursor. Ctrl + wheel changes the brush size instead.
    if (IsMouseButtonDown(MOUSE_BUTTON_MIDDLE) || (space && IsMouseButtonDown(MOUSE_BUTTON_LEFT))) {
        const Vector2 delta = GetMouseDelta();
        app.camera.target.x -= delta.x / app.camera.zoom;
        app.camera.target.y -= delta.y / app.camera.zoom;
    }
    if (const float wheel = GetMouseWheelMove(); wheel != 0.f) {
        if (ctrl) {
            app.brush = std::clamp(app.brush + (wheel > 0.f ? 1 : -1), 1, 12);
        } else {
            app.camera.offset = GetMousePosition();
            app.camera.target = ToRl(mouse);
            app.camera.zoom = std::clamp(app.camera.zoom * std::pow(1.15f, wheel), 0.5f, 80.f);
        }
    }

    // Double-click: move the goal there. The first click of the pair already
    // painted a wall, so that stroke is undone first.
    if (!space && !shift && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
        const double now = GetTime();
        const bool doubleClick = now - app.lastPressTime < 0.35 && mouseCell == app.strokeStart && !app.strokeMoved;
        if (doubleClick) {
            for (auto it = app.stroke.rbegin(); it != app.stroke.rend(); ++it)
                app.grid.SetCost(app.grid.CellAt(it->first), it->second);
            if (app.grid.IsWalkable(mouseCell))
                app.navigator->SetGoal(Grid::CellCenter(mouseCell));
            app.ignoreUntilRelease = true;
            app.lastPressTime = -1.0;
        } else {
            app.lastPressTime = now;
        }
        app.stroke.clear();
        app.strokeMoved = false;
        app.strokeStart = mouseCell;
    }
    if (IsMouseButtonDown(MOUSE_BUTTON_LEFT) && mouseCell != app.strokeStart)
        app.strokeMoved = true;

    // Walls: left drag draws, right drag erases. With Shift held, dragging
    // places (or clears) a whole box at once when the button is released.
    if (shift && (IsMouseButtonPressed(MOUSE_BUTTON_LEFT) || IsMouseButtonPressed(MOUSE_BUTTON_RIGHT))) {
        app.boxDragging = true;
        app.boxErase = IsMouseButtonPressed(MOUSE_BUTTON_RIGHT);
        app.boxStart = mouseCell;
    }
    if (app.ignoreUntilRelease && !IsMouseButtonDown(MOUSE_BUTTON_LEFT))
        app.ignoreUntilRelease = false;
    if (app.boxDragging) {
        const bool released = app.boxErase ? IsMouseButtonReleased(MOUSE_BUTTON_RIGHT) : IsMouseButtonReleased(MOUSE_BUTTON_LEFT);
        if (released) {
            Cell min, max;
            BoxBounds(app.boxStart, mouseCell, min, max);
            for (int y = min.y; y <= max.y; ++y)
                for (int x = min.x; x <= max.x; ++x)
                    SetCell(app, {x, y}, app.boxErase ? Grid::kOpen : Grid::kWall);
            app.boxDragging = false;
        }
    } else if (IsMouseButtonDown(MOUSE_BUTTON_LEFT) && !space && !app.ignoreUntilRelease) {
        Paint(app, mouse, Grid::kWall);
    } else if (IsMouseButtonDown(MOUSE_BUTTON_RIGHT)) {
        Paint(app, mouse, Grid::kOpen);
    } else {
        app.hasLastPaint = false;
    }

    if (IsKeyPressed(KEY_M)) {
        LoadMapAt(app, app.mapIndex + (shift ? -1 : 1));
        return;
    }
    for (int k = 0; k < 9; ++k)
        if (IsKeyPressed(KEY_ONE + k) && k < static_cast<int>(app.maps.size())) {
            LoadMapAt(app, k);
            return;
        }

    // Holding A sprays agents around the cursor (about 2,000 per second).
    if (IsKeyDown(KEY_A) && app.grid.IsWalkable(mouseCell)) {
        const int count = std::max(1, static_cast<int>(2000.f * GetFrameTime()));
        app.crowd->AddCluster(mouse, count, 2.5f, static_cast<std::uint32_t>(GetTime() * 100000.0));
    }
    if (IsKeyPressed(KEY_C))
        app.crowd->Clear();
    if (IsKeyPressed(KEY_P))
        app.paused = !app.paused;
    if (IsKeyPressed(KEY_TAB))
        app.view = static_cast<View>((static_cast<int>(app.view) + 1) % static_cast<int>(View::Count));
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
    if (app.view == View::HeatMap)
        DrawTexturePro(app.heatTexture, src, dst, {0, 0}, 0.f, WHITE);

    const float pixel = 1.f / app.camera.zoom; // one screen pixel in world units

    if (app.view == View::Sectors) {
        for (int s = 0; s < grid.SectorCount(); ++s) {
            if (!nav.ActiveSectors()[s])
                continue;
            Cell min, max;
            grid.SectorBounds(s, min, max);
            DrawRectangleV({float(min.x), float(min.y)}, {float(max.x - min.x), float(max.y - min.y)}, kActive);
            DrawRectangleLinesEx({float(min.x), float(min.y), float(max.x - min.x), float(max.y - min.y)}, 2.f * pixel, Fade(kPortal, 0.5f));
        }
    }

    if (app.view == View::Sectors) {
        for (int x = 0; x <= grid.Width(); x += grid.SectorSize())
            DrawLineEx({float(x), 0}, {float(x), h}, pixel, kSectorLine);
        for (int y = 0; y <= grid.Height(); y += grid.SectorSize())
            DrawLineEx({0, float(y)}, {w, float(y)}, pixel, kSectorLine);
    }

    if (app.view == View::Sectors) {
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

    if (app.view == View::FlowField) {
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
    // One textured quad per agent (2 triangles) instead of a 36-triangle
    // circle: much cheaper with tens of thousands of agents.
    const Rectangle agentSrc{0, 0, float(app.agentTexture.width), float(app.agentTexture.height)};
    for (std::size_t i = 0; i < positions.size(); ++i) {
        const float t = std::clamp(velocities[i].Length() / maxSpeed, 0.f, 1.f);
        const Color c{static_cast<unsigned char>(70 + 185 * t), static_cast<unsigned char>(150 + 30 * t),
                      static_cast<unsigned char>(255 - 200 * t), 255};
        const Rectangle dst{positions[i].x - radius, positions[i].y - radius, 2.f * radius, 2.f * radius};
        DrawTexturePro(app.agentTexture, agentSrc, dst, {0, 0}, 0.f, c);
    }

    // Goal marker.
    const float pulse = 0.6f + 0.25f * std::sin(static_cast<float>(GetTime()) * 4.f);
    DrawCircleLinesV(ToRl(nav.Goal()), pulse, kGoal);
    DrawCircleV(ToRl(nav.Goal()), 0.25f, kGoal);

    // Brush preview, or the box being dragged.
    const Vector2 m = GetScreenToWorld2D(GetMousePosition(), app.camera);
    const Cell mc = Grid::CellAt(FromRl(m));
    Cell min, max;
    if (app.boxDragging)
        BoxBounds(app.boxStart, mc, min, max);
    else
        BrushBounds(app, mc, min, max);
    const Rectangle area{float(min.x), float(min.y), float(max.x - min.x + 1), float(max.y - min.y + 1)};
    if (app.boxDragging)
        DrawRectangleRec(area, app.boxErase ? Fade(kOpen, 0.6f) : Fade(kWall, 0.6f));
    DrawRectangleLinesEx(area, 1.5f * pixel, Fade(WHITE, 0.6f));
}

void DrawHud(const App& app)
{
    const Font& font = app.font;
    char buf[192];

    // Top left: title, live numbers, map and brush.
    std::snprintf(buf, sizeof buf, "%d agents  \xC2\xB7  %d fps", app.crowd->Size(), GetFPS());
    char mapLine[128];
    std::snprintf(mapLine, sizeof mapLine, "%s  \xC2\xB7  brush %d%s", app.mapName.c_str(), app.brush,
                  app.paused ? "  \xC2\xB7  paused" : "");
    const Vector2 titleSize = MeasureTextEx(font, "Crowd Pathfinding", 26, 0);
    const Vector2 statsSize = MeasureTextEx(font, buf, 18, 0);
    const Vector2 mapSize = MeasureTextEx(font, mapLine, 18, 0);
    const float cardW = std::max({titleSize.x, statsSize.x, mapSize.x}) + 32.f;
    DrawRectangleRounded({16, 16, cardW, 102}, 0.25f, 8, kCard);
    DrawTextEx(font, "Crowd Pathfinding", {32, 26}, 26, 0, kText);
    DrawTextEx(font, buf, {32, 60}, 18, 0, kTextDim);
    DrawTextEx(font, mapLine, {32, 84}, 18, 0, kTextDim);

    // Bottom: the few controls there are, and the current view.
    std::snprintf(buf, sizeof buf,
                  "Left draw  \xC2\xB7  Right erase  \xC2\xB7  Shift box  \xC2\xB7  Ctrl+wheel brush  \xC2\xB7  Double-click goal  \xC2\xB7  Hold A agents  \xC2\xB7  C clear  \xC2\xB7  P pause  \xC2\xB7  M map  \xC2\xB7  Tab: %s",
                  ViewName(app.view));
    const Vector2 size = MeasureTextEx(font, buf, 18, 0);
    const float x = (GetScreenWidth() - size.x) / 2.f;
    const float y = GetScreenHeight() - size.y - 28.f;
    DrawRectangleRounded({x - 18, y - 10, size.x + 36, size.y + 20}, 0.5f, 8, kCard);
    DrawTextEx(font, buf, {x, y}, 18, 0, kText);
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
        app.navigator->Update(app.crowd->Positions(), app.crowd->Velocities());
        app.crowd->Update(dt, *app.navigator);
    }
    UpdateTextures(app);

    BeginDrawing();
    ClearBackground(kBackground);
    BeginMode2D(app.camera);
    DrawWorld(app);
    EndMode2D();
    DrawHud(app);
    EndDrawing();
}

} // namespace

int main(int argc, char** argv)
{
    SetConfigFlags(FLAG_WINDOW_RESIZABLE | FLAG_MSAA_4X_HINT | FLAG_VSYNC_HINT);
    InitWindow(1400, 860, "Crowd Pathfinding");
    SetTargetFPS(144);

    // ASCII plus the middle dot used as a separator in the HUD.
    std::vector<int> codepoints;
    for (int c = 32; c < 127; ++c)
        codepoints.push_back(c);
    codepoints.push_back(0xB7);
    g_App.font = LoadFontEx(FindAsset("assets/fonts/Inter-Medium.ttf").c_str(), 52, codepoints.data(),
                            static_cast<int>(codepoints.size()));
    if (g_App.font.texture.id == 0)
        g_App.font = GetFontDefault();
    SetTextureFilter(g_App.font.texture, TEXTURE_FILTER_BILINEAR);

    // Agent sprite: a white disc with a soft edge, smoothed by bilinear filtering.
    Image disc = GenImageColor(32, 32, BLANK);
    for (int y = 0; y < 32; ++y)
        for (int x = 0; x < 32; ++x) {
            const float d = std::sqrt((x - 15.5f) * (x - 15.5f) + (y - 15.5f) * (y - 15.5f));
            const float a = std::clamp(16.f - d, 0.f, 1.f);
            ImageDrawPixel(&disc, x, y, Color{255, 255, 255, static_cast<unsigned char>(a * 255)});
        }
    g_App.agentTexture = LoadTextureFromImage(disc);
    UnloadImage(disc);
    GenTextureMipmaps(&g_App.agentTexture);
    SetTextureFilter(g_App.agentTexture, TEXTURE_FILTER_TRILINEAR);

    g_App.maps = FindStarterMaps();
    if (argc > 1)
        g_App.maps.insert(g_App.maps.begin(), argv[1]);
    LoadMapAt(g_App, 0);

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
    UnloadFont(g_App.font);
    UnloadTexture(g_App.agentTexture);
    CloseWindow();
    return 0;
}
