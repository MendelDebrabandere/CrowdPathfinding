#pragma once

#include <algorithm>

namespace crowdpath {

// Turns variable frame times into a whole number of fixed simulation steps,
// so the crowd behaves the same at 30, 60 or 240 frames per second.
//
//   const int steps = timestep.Advance(GetFrameTime());
//   for (int i = 0; i < steps; ++i) { navigator.Update(...); crowd.Update(timestep.Step(), navigator); }
class FixedTimestep {
public:
    explicit FixedTimestep(float step = 1.f / 60.f, int maxStepsPerFrame = 4)
        : m_Step{step}
        , m_MaxSteps{maxStepsPerFrame}
    {
    }

    // Adds the frame time and returns how many steps to run now. After a long
    // hitch at most maxStepsPerFrame steps run; the rest of the time is dropped
    // (the simulation slows down instead of freezing the frame).
    int Advance(float frameSeconds)
    {
        m_Accumulated += std::max(0.f, frameSeconds);
        int steps = static_cast<int>(m_Accumulated / m_Step);
        if (steps > m_MaxSteps) {
            steps = m_MaxSteps;
            m_Accumulated = 0.f;
        } else {
            m_Accumulated -= steps * m_Step;
        }
        return steps;
    }

    float Step() const { return m_Step; }

private:
    float m_Step;
    int m_MaxSteps;
    float m_Accumulated{0.f};
};

} // namespace crowdpath
