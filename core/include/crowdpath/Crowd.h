#pragma once

#include "crowdpath/Grid.h"
#include "crowdpath/Vec2.h"

#include <cstdint>
#include <vector>

namespace crowdpath {

class Navigator;

struct CrowdSettings {
    float radius = 0.3f;            // agent radius in cells
    float maxSpeed = 6.f;           // cells per second
    float steering = 8.f;           // how quickly velocity turns toward the flow (1/s)
    float separation = 30.f;        // push strength between overlapping agents
    float arriveRadius = 1.5f;      // agents slow down inside this distance of the goal
};

// A crowd of simple circular agents. Each frame an agent
//  - steers its velocity toward the flow field direction,
//  - is pushed apart from overlapping neighbours (found with a spatial hash),
//  - and is pushed out of wall cells.
// Data is stored as flat arrays so tens of thousands of agents stay cache friendly.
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
    CrowdSettings& Settings() { return m_Settings; }
    const CrowdSettings& Settings() const { return m_Settings; }

private:
    void BuildSpatialHash();
    void ResolveWalls(Vec2& position) const;

    const Grid& m_Grid;
    CrowdSettings m_Settings;
    std::vector<Vec2> m_Position;
    std::vector<Vec2> m_Velocity;

    // Spatial hash with one bucket per grid cell, rebuilt every frame with a
    // counting sort: m_BucketStart[cell]..m_BucketStart[cell+1] index m_Sorted.
    std::vector<int> m_BucketStart;
    std::vector<int> m_Sorted;
};

} // namespace crowdpath
