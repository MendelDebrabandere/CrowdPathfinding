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
}

void Crowd::BuildSpatialHash()
{
    const int cells = m_Grid.Width() * m_Grid.Height();
    m_BucketStart.assign(static_cast<std::size_t>(cells) + 1, 0);
    m_Sorted.resize(m_Position.size());

    auto bucketOf = [&](Vec2 p) {
        const Cell c = Grid::CellAt(p);
        const int x = std::clamp(c.x, 0, m_Grid.Width() - 1);
        const int y = std::clamp(c.y, 0, m_Grid.Height() - 1);
        return y * m_Grid.Width() + x;
    };

    for (const Vec2& p : m_Position)
        ++m_BucketStart[bucketOf(p) + 1];
    for (int i = 0; i < cells; ++i)
        m_BucketStart[i + 1] += m_BucketStart[i];
    std::vector<int> fill(m_BucketStart.begin(), m_BucketStart.end() - 1);
    for (int i = 0; i < Size(); ++i)
        m_Sorted[fill[bucketOf(m_Position[i])]++] = i;
}

void Crowd::Update(float dt, const Navigator& navigator)
{
    if (m_Position.empty() || dt <= 0.f)
        return;

    BuildSpatialHash();

    const float radius = m_Settings.radius;
    const float minDist = 2.f * radius;
    const Vec2 goal = navigator.Goal();
    const float steerBlend = 1.f - std::exp(-m_Settings.steering * dt);

    std::vector<Vec2> newVelocity(m_Velocity.size());
    for (int i = 0; i < Size(); ++i) {
        const Vec2 pos = m_Position[i];

        // 1. Follow the flow field, slowing down near the goal.
        Vec2 desired = navigator.SampleFlow(pos) * m_Settings.maxSpeed;
        const float goalDist = (goal - pos).Length();
        if (goalDist < m_Settings.arriveRadius)
            desired *= goalDist / m_Settings.arriveRadius;

        // 2. Separation from neighbours within two radii.
        Vec2 push{};
        const Cell c = Grid::CellAt(pos);
        for (int y = c.y - 1; y <= c.y + 1; ++y) {
            if (y < 0 || y >= m_Grid.Height())
                continue;
            for (int x = c.x - 1; x <= c.x + 1; ++x) {
                if (x < 0 || x >= m_Grid.Width())
                    continue;
                const int bucket = y * m_Grid.Width() + x;
                for (int k = m_BucketStart[bucket]; k < m_BucketStart[bucket + 1]; ++k) {
                    const int j = m_Sorted[k];
                    if (j == i)
                        continue;
                    const Vec2 d = pos - m_Position[j];
                    const float distSq = d.LengthSq();
                    if (distSq >= minDist * minDist)
                        continue;
                    if (distSq < 1e-8f) {
                        // Exactly on top of each other: nudge apart deterministically.
                        push += Vec2{i < j ? -1.f : 1.f, 0.f} * minDist;
                        continue;
                    }
                    const float dist = std::sqrt(distSq);
                    push += d * ((minDist - dist) / dist);
                }
            }
        }

        Vec2 v = m_Velocity[i] + (desired - m_Velocity[i]) * steerBlend;
        v += push * (m_Settings.separation * dt);
        const float speedSq = v.LengthSq();
        const float maxSpeed = m_Settings.maxSpeed * 1.5f;
        if (speedSq > maxSpeed * maxSpeed)
            v = v * (maxSpeed / std::sqrt(speedSq));
        newVelocity[i] = v;
    }

    for (int i = 0; i < Size(); ++i) {
        m_Velocity[i] = newVelocity[i];
        Vec2 next = m_Position[i] + m_Velocity[i] * dt;
        ResolveWalls(next);
        m_Position[i] = next;
    }
}

void Crowd::ResolveWalls(Vec2& p) const
{
    const float r = m_Settings.radius;
    // Keep agents inside the map.
    p.x = std::clamp(p.x, r, m_Grid.Width() - r);
    p.y = std::clamp(p.y, r, m_Grid.Height() - r);

    const Cell c = Grid::CellAt(p);
    if (!m_Grid.IsWalkable(c)) {
        // Inside a wall (e.g. painted on top of the agent): move to the nearest open neighbour.
        float best = 1e9f;
        Vec2 target = p;
        for (int y = c.y - 1; y <= c.y + 1; ++y) {
            for (int x = c.x - 1; x <= c.x + 1; ++x) {
                if (!m_Grid.IsWalkable({x, y}))
                    continue;
                const Vec2 centre = Grid::CellCenter({x, y});
                const float d = (centre - p).LengthSq();
                if (d < best) {
                    best = d;
                    target = centre;
                }
            }
        }
        p = target;
        return;
    }

    // Circle vs. the walls in the 3x3 neighbourhood: push out along the
    // shortest separating direction.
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
