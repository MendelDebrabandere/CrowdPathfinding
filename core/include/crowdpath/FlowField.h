#pragma once

#include "crowdpath/Grid.h"

#include <cstdint>
#include <vector>

namespace crowdpath {

// The low-level field that agents actually follow.
//
// Build() grows a fast-marching wave outward from the goal, but only through
// the sectors that are "active" (the sectors on the routes of the agents).
// The result is
//  - an integration field: walking cost from every cell to the goal, and
//  - a flow field: the direction to walk in from every cell, down the slope
//    of the integration field (any angle, not only the 8 grid directions).
class FlowField {
public:
    explicit FlowField(const Grid& grid);

    // `extraCost` (optional, one value per cell) is added to the cost of
    // walking into a cell; the navigator uses it to make crowded cells look
    // farther away, so agents spread over other routes.
    void Build(Cell goal, const std::vector<std::uint8_t>& activeSectors,
               const std::vector<float>* extraCost = nullptr);
    void Clear();

    bool Covers(Cell c) const { return m_Grid.InBounds(c) && m_Integration[m_Grid.Index(c)] < kUnreached; }
    float Integration(Cell c) const { return m_Integration[m_Grid.Index(c)]; }
    const std::vector<float>& Integrations() const { return m_Integration; }
    Vec2 Direction(Cell c) const { return m_Direction[m_Grid.Index(c)]; }
    float MaxIntegration() const { return m_MaxIntegration; }
    // The covered cells, from the goal outward (increasing integration).
    const std::vector<int>& Order() const { return m_Order; }
    // Bumped every time the field changes (useful for redrawing overlays).
    std::uint64_t Revision() const { return m_Revision; }

    // Smoothly interpolated walking direction at a world position (unit length,
    // or zero at the goal or outside the field).
    Vec2 Sample(Vec2 world) const;

    static constexpr float kUnreached = 1e30f;

private:
    const Grid& m_Grid;
    Cell m_Goal{};
    std::vector<float> m_Integration;
    std::vector<Vec2> m_Direction;
    std::vector<int> m_Order;
    float m_MaxIntegration{};
    std::uint64_t m_Revision{0};
};

} // namespace crowdpath
