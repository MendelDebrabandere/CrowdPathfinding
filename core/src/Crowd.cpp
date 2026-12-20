#include "crowdpath/Crowd.h"

#include "crowdpath/Navigator.h"

#include <algorithm>
#include <cmath>
#include <random>

namespace crowdpath {

Crowd::Crowd(const Grid& grid, CrowdSettings settings)
    : m_Grid{grid}
    , m_Settings{settings}
{
}

void Crowd::Add(Vec2 position)
{
    m_Position.push_back(position);
    m_Velocity.push_back({});
    m_Id.push_back(m_NextId++);
}

void Crowd::AddCluster(Vec2 centre, int count, float spread, std::uint32_t seed)
{
    std::mt19937 rng{seed};
    std::uniform_real_distribution<float> offset{-spread, spread};
    int added = 0;
    for (int attempt = 0; added < count && attempt < count * 20; ++attempt) {
        const Vec2 p = centre + Vec2{offset(rng), offset(rng)};
        if (!m_Grid.IsWalkable(Grid::CellAt(p)))
            continue;
        Add(p);
        ++added;
    }
}

void Crowd::Clear()
{
    m_Position.clear();
    m_Velocity.clear();
    m_Id.clear();
}

int Crowd::BucketOf(Vec2 p) const
{
    const int x = std::clamp(static_cast<int>(p.x), 0, m_Grid.Width() - 1);
    const int y = std::clamp(static_cast<int>(p.y), 0, m_Grid.Height() - 1);
    return y * m_Grid.Width() + x;
}

void Crowd::SortIntoBuckets()
{
    // Counting sort by grid cell. The agent arrays themselves are permuted,
    // so agents in the same or neighbouring cells end up close in memory.
    const int n = Size();
    const int cells = m_Grid.Width() * m_Grid.Height();
    m_BucketStart.assign(static_cast<std::size_t>(cells) + 1, 0);
    m_Bucket.resize(n);
    for (int i = 0; i < n; ++i) {
        m_Bucket[i] = BucketOf(m_Position[i]);
        ++m_BucketStart[m_Bucket[i] + 1];
    }
    for (int c = 0; c < cells; ++c)
        m_BucketStart[c + 1] += m_BucketStart[c];

    m_Cursor.assign(m_BucketStart.begin(), m_BucketStart.end() - 1);
    m_ScratchPosition.resize(n);
    m_ScratchVelocity.resize(n);
    m_ScratchId.resize(n);
    for (int i = 0; i < n; ++i) {
        const int slot = m_Cursor[m_Bucket[i]]++;
        m_ScratchPosition[slot] = m_Position[i];
        m_ScratchVelocity[slot] = m_Velocity[i];
        m_ScratchId[slot] = m_Id[i];
    }
    m_Position.swap(m_ScratchPosition);
    m_Velocity.swap(m_ScratchVelocity);
    m_Id.swap(m_ScratchId);
}

void Crowd::Update(float dt, const Navigator& navigator)
{
    if (m_Position.empty() || dt <= 0.f)
        return;

    // Bucket the agents by where they are now. They move less than a cell per
    // frame, so these buckets are still good for finding neighbours after moving.
    SortIntoBuckets();
    m_ScratchPosition = m_Position; // start positions, to derive the real velocity later

    // 1 + 2. Steer toward the flow field and move.
    const Vec2 goal = navigator.Goal();
    const float steerBlend = 1.f - std::exp(-m_Settings.steering * dt);
    for (int i = 0; i < Size(); ++i) {
        Vec2& pos = m_Position[i];
        Vec2& vel = m_Velocity[i];
        // A cell's cost is how long it takes to cross, so slow ground (cost 4)
        // is walked at a quarter of the speed.
        const Cell cell = Grid::CellAt(pos);
        const float cost = m_Grid.IsWalkable(cell) ? static_cast<float>(m_Grid.Cost(cell)) : 1.f;
        Vec2 desired = navigator.SampleFlow(pos) * (m_Settings.maxSpeed / cost);
        const float goalDist = (goal - pos).Length();
        if (goalDist < m_Settings.arriveRadius)
            desired *= goalDist / m_Settings.arriveRadius;
        vel += (desired - vel) * steerBlend;
        pos += vel * dt;
    }

    // 3. Push overlapping agents apart, 4. keep them out of walls.
    Separate();
    for (Vec2& p : m_Position)
        ResolveWalls(p);

    // The velocity becomes the distance actually travelled, so an agent stuck
    // in a queue really slows down instead of pushing harder and harder.
    const float invDt = 1.f / dt;
    for (int i = 0; i < Size(); ++i) {
        Vec2 v = (m_Position[i] - m_ScratchPosition[i]) * invDt;
        const float speedSq = v.LengthSq();
        if (speedSq > m_Settings.maxSpeed * m_Settings.maxSpeed) // e.g. pushed out of a new wall
            v = v * (m_Settings.maxSpeed / std::sqrt(speedSq));
        m_Velocity[i] = v;
    }
}

void Crowd::Separate()
{
    const float minDist = 2.f * m_Settings.radius;
    const float minDistSq = minDist * minDist;
    const float strength = 0.5f * m_Settings.separation; // each agent of a pair moves half
    const int w = m_Grid.Width();
    const int h = m_Grid.Height();

    for (int cy = 0; cy < h; ++cy) {
        for (int cx = 0; cx < w; ++cx) {
            const int bucket = cy * w + cx;
            const int begin = m_BucketStart[bucket];
            const int end = m_BucketStart[bucket + 1];
            if (begin == end)
                continue;
            // Each pair is handled once: within this cell, and with the four
            // neighbouring cells that come "after" it (right, and the row below).
            const int neighbours[4][2] = {{1, 0}, {-1, 1}, {0, 1}, {1, 1}};
            for (int i = begin; i < end; ++i) {
                auto resolve = [&](int j) {
                    Vec2 d = m_Position[i] - m_Position[j];
                    float distSq = d.LengthSq();
                    if (distSq >= minDistSq)
                        return;
                    if (distSq < 1e-10f) {
                        d = {((i * 7919 + j) & 1) ? 0.01f : -0.01f, 0.005f}; // stacked: pick any direction
                        distSq = d.LengthSq();
                    }
                    const float dist = std::sqrt(distSq);
                    const Vec2 push = d * ((minDist - dist) / dist * strength);
                    m_Position[i] += push;
                    m_Position[j] -= push;
                };
                for (int j = i + 1; j < end; ++j)
                    resolve(j);
                for (const auto& offset : neighbours) {
                    const int nx = cx + offset[0];
                    const int ny = cy + offset[1];
                    if (nx < 0 || nx >= w || ny >= h)
                        continue;
                    const int nb = ny * w + nx;
                    for (int j = m_BucketStart[nb]; j < m_BucketStart[nb + 1]; ++j)
                        resolve(j);
                }
            }
        }
    }
}

void Crowd::ResolveWalls(Vec2& p) const
{
    const float r = m_Settings.radius;
    p.x = std::clamp(p.x, r, m_Grid.Width() - r);
    p.y = std::clamp(p.y, r, m_Grid.Height() - r);

    const Cell c = Grid::CellAt(p);
    if (!m_Grid.IsWalkable(c)) {
        // Inside a wall (one was drawn on top of the agent): move to the
        // nearest open cell, searching outward ring by ring.
        for (int ring = 1; ring <= 64; ++ring) {
            float best = 1e9f;
            Vec2 target = p;
            for (int y = c.y - ring; y <= c.y + ring; ++y) {
                for (int x = c.x - ring; x <= c.x + ring; ++x) {
                    if (std::max(std::abs(x - c.x), std::abs(y - c.y)) != ring || !m_Grid.IsWalkable({x, y}))
                        continue;
                    const Vec2 centre = Grid::CellCenter({x, y});
                    const float d = (centre - p).LengthSq();
                    if (d < best) {
                        best = d;
                        target = centre;
                    }
                }
            }
            if (best < 1e9f) {
                p = target;
                return;
            }
        }
        return;
    }

    // Circle against the wall cells around it: push out along the shortest way.
    for (int y = c.y - 1; y <= c.y + 1; ++y) {
        for (int x = c.x - 1; x <= c.x + 1; ++x) {
            if (m_Grid.IsWalkable({x, y}) || !m_Grid.InBounds({x, y}))
                continue;
            const Vec2 closest{std::clamp(p.x, float(x), float(x + 1)), std::clamp(p.y, float(y), float(y + 1))};
            const Vec2 d = p - closest;
            const float distSq = d.LengthSq();
            if (distSq < r * r && distSq > 1e-10f) {
                const float dist = std::sqrt(distSq);
                p += d * ((r - dist) / dist);
            }
        }
    }
}

} // namespace crowdpath
