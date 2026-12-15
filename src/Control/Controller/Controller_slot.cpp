/**
 * @file Controller_slot.cpp
 * @brief Reading one controller slot of a packed controller vector.
 */
#include "Controller_slot.h"

#include "ProportionalIntegral_controller.h"
#include "Proportional_controller.h"

#include <algorithm>
#include <stdexcept>

using namespace std;
using namespace std::complex_literals;
using namespace Eigen;

ControllerSlot readControllerSlot(const std::vector<double>& p, int& i, const std::string& owner, bool allowP)
{
    const int np = static_cast<int>(p.size());
    ControllerSlot s;
    if (i >= np) return s;
    if (p[static_cast<size_t>(i)] == 0.0) {   // off
        i += 1;
        return s;
    }
    if (i + 3 >= np)
        throw std::invalid_argument(owner + ": the controller slot needs 1, type, Kp, (Ki), n, references.");
    s.on = true;
    s.type = static_cast<int>(p[static_cast<size_t>(i + 1)]);
    int k = i + 2;
    if (s.type == 0) {
        if (k + 2 >= np)
            throw std::invalid_argument(owner + ": the PI controller needs Kp, Ki, n, references.");
        s.gains = { p[static_cast<size_t>(k)], p[static_cast<size_t>(k + 1)] };
        k += 2;
    }
    else if (s.type == 1 && allowP) {
        s.gains = { p[static_cast<size_t>(k)] };
        k += 1;
    }
    else {
        throw std::invalid_argument(owner + ": controller type " + std::to_string(s.type)
            + (allowP ? " is not supported (0 PI, 1 P)." : " is not supported (PI, type 0)."));
    }
    s.channels = static_cast<int>(p[static_cast<size_t>(k)]);   // k: index of n
    s.refs.assign(static_cast<size_t>(std::max(0, s.channels)), 0.0);
    if (k + s.channels < np) {
        for (int r = 0; r < s.channels; ++r) s.refs[static_cast<size_t>(r)] = p[static_cast<size_t>(k + 1 + r)];
        i = k + 1 + s.channels;
    }
    else {
        i = np;   // the vector ends before the references: they stay zero
    }
    return s;
}

std::unique_ptr<Controller> ControllerSlot::make(const std::string& name) const
{
    if (type == 0) return std::make_unique<ProportionalIntegralController>(name, gains, channels, refs);
    return std::make_unique<ProportionalController>(name, gains, channels, refs);
}
