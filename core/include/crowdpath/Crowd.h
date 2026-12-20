#pragma once

#include "crowdpath/Grid.h"
#include "crowdpath/Vec2.h"

#include <cstdint>
#include <vector>

namespace crowdpath {

class Navigator;

struct CrowdSettings {
    float radius = 0.3f;        // agent radius in cells
    float maxSpeed = 6.f;       // cells per second
    float steering = 6.f;       // how quickly velocity turns toward the flow (1/s)
    float arriveRadius = 1.5f;  // agents slow down inside this distance of the goal
    float separation = 0.5f;    // share of an overlap removed per pass (0..1)
    int separationPasses = 2;   // passes per step; more passes = a less compressible crowd
};

// A crowd of simple circular agents. Each frame an agent
//  1. steers its velocity smoothly toward the flow-field direction,
//  2. moves,
//  3. is pushed out of agents it overlaps (position-based, so there is no
//     springy bouncing), using a spatial hash to find neighbours,
//  4. slides along walls.
// Agents that reach the goal, or bump into an agent that already arrived,
// stop there, so a crowd settles around the goal instead of pushing into it.
//
// Update advances the crowd by one step of `dt` seconds. Behaviour depends on
// the step size, so call it with a fixed step (see FixedTimestep.h), not with
// the frame time.
// The agents are re-ordered by grid cell every frame, so neighbours sit close
// together in memory and the collision pass stays cache friendly.
class Crowd {
public:
    explicit Crowd(const Grid& grid, CrowdSettings settings = {});

    void Add(Vec2 position);
    // Adds `count` agents scattered on open cells within `spread` of `centre`.
    void AddCluster(Vec2 centre, int count, float spread, std::uint32_t seed = 1);
    void Clear();

    void Update(float dt, const Navigator& navigator);

    int Size() const { return static_cast<int>(m_Position.size()); }
    const std::vector<Vec2>& Positions() const { return m_Position; }
    const std::vector<Vec2>& Velocities() const { return m_Velocity; }
    // A number that stays with each agent while the arrays are re-ordered.
    const std::vector<std::uint32_t>& Ids() const { return m_Id; }
    // 1 for agents that have arrived at the goal and stopped.
    const std::vector<std::uint8_t>& Arrived() const { return m_Arrived; }
    CrowdSettings& Settings() { return m_Settings; }
    const CrowdSettings& Settings() const { return m_Settings; }

private:
    void SortIntoBuckets();
    void Separate();
    void ResolveWalls(Vec2& position) const;
    int BucketOf(Vec2 p) const;

    const Grid& m_Grid;
    CrowdSettings m_Settings;
    std::vector<Vec2> m_Position;
    std::vector<Vec2> m_Velocity;
    std::vector<std::uint32_t> m_Id;
    std::vector<std::uint8_t> m_Arrived;
    std::vector<std::uint8_t> m_CanSettle; // this update: close enough to the goal to stop on contact
    std::uint32_t m_NextId{0};
    std::uint32_t m_StepCount{0};
    Vec2 m_Goal{-1.f, -1.f};

    // Spatial hash with one bucket per grid cell. After SortIntoBuckets the
    // agents of bucket b are m_BucketStart[b] .. m_BucketStart[b + 1] - 1.
    // All buffers are kept between frames to avoid allocations.
    std::vector<int> m_BucketStart;
    std::vector<int> m_Bucket;       // per agent before sorting
    std::vector<int> m_SortedBucket; // per agent after sorting
    std::vector<int> m_Cursor;
    std::vector<Vec2> m_ScratchPosition;
    std::vector<Vec2> m_ScratchVelocity;
    std::vector<std::uint32_t> m_ScratchId;
    std::vector<std::uint8_t> m_ScratchArrived;
};

} // namespace crowdpath
