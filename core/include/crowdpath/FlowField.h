#pragma once

#include "crowdpath/Grid.h"

#include <cstdint>
#include <vector>

namespace crowdpath {

// The low-level field that agents actually follow.
//
// Build() runs Dijkstra outwards from the goal, but only through the sectors
// that are "active" (the sectors on the high-level paths of the agents), so
// the cost stays proportional to the area agents use, not to the whole map.
// The result is
//  - an integration field: walking cost from every cell to the goal, and
//  - a flow field: the direction to walk in from every cell.
// Cells with an unobstructed straight line to the goal point straight at it,
// which removes the 45-degree zig-zag typical of grid paths.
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
    bool HasLineOfSight(Cell c) const { return m_LineOfSight[m_Grid.Index(c)] != 0; }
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
    bool LineOfSight(Cell from, Cell to) const;
    bool SegmentClear(Vec2 a, Vec2 b) const;

    const Grid& m_Grid;
    Cell m_Goal{};
    std::vector<float> m_Integration;
    std::vector<Vec2> m_Direction;
    std::vector<std::uint8_t> m_LineOfSight;
    std::vector<int> m_Order;
    float m_MaxIntegration{};
    std::uint64_t m_Revision{0};
};

} // namespace crowdpath
