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
    // The pointer is kept: `extraCost` must stay alive and unchanged until the
    // next Build (rebuild when it changes).
    void Build(Cell goal, const std::vector<std::uint8_t>& activeSectors,
               const std::vector<float>* extraCost = nullptr);
    // Grows the field into newly activated sectors without starting over:
    // the wave continues from the field's border, and also lowers old cells
    // where a new sector is a shortcut. Returns false (and does nothing) if
    // a sector was dropped or there is no field yet; then call Build.
    bool Extend(const std::vector<std::uint8_t>& activeSectors);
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
    std::vector<int> OpenSectors(const std::vector<std::uint8_t>& activeSectors); // returns the new cells
    float CostOf(int index) const;
    float Value(int x, int y) const;
    float Solve(int x, int y, float cost) const;
    void Propagate();
    void UpdateDirection(int index);
    const Grid& m_Grid;
    Cell m_Goal{};
    std::vector<float> m_Integration;
    std::vector<Vec2> m_Direction;
    std::vector<int> m_Order;
    std::vector<std::uint8_t> m_Open;  // walkable and in a sector of the field
    std::vector<std::uint8_t> m_Built; // per sector: part of the field
    const std::vector<float>* m_ExtraCost{nullptr};
    std::vector<std::pair<float, int>> m_Heap;
    std::vector<std::uint8_t> m_Scratch;
    float m_MaxIntegration{};
    std::uint64_t m_Revision{0};
};

} // namespace crowdpath
