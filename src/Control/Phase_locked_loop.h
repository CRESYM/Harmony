#ifndef PHASE_LOCKED_LOOP_H
#define PHASE_LOCKED_LOOP_H

#include "Control_block.h"
#include "Controller/Controller.h"

#include <algorithm>

/**
 * @file Phase_locked_loop.h
 * @brief Synchronous-reference-frame PLL: a PI controller on the q-axis voltage gives the frequency deviation.
 * @ingroup control
 */

/**
 * @brief SRF-PLL around the host's PI controller (its reference is 0, its measurement the q-axis voltage in the
 * convention of the host's frame).
 *
 * States (the host places them): the PI integrator and the angle. step() returns the integrator derivative and the
 * frequency deviation dw, limited to +-dw_max when dw_max > 0; the angle derivative is dw plus the host's frame
 * offset (omega_nominal - omega_frame).
 */
class PhaseLockedLoop : public ControlBlock {
public:
	struct Step {
		double dxi = 0.0;   ///< derivative of the PI integrator
		double dw = 0.0;    ///< frequency deviation [rad/s]
	};

	PhaseLockedLoop() = default;
	PhaseLockedLoop(Controller* pi, double dw_max = 0.0) : pi_(pi), dw_max_(dw_max) {}

	void setController(Controller* pi) { pi_ = pi; }
	void setFrequencyLimit(double dw_max) { dw_max_ = dw_max; }
	bool active() const { return pi_ != nullptr; }
	Controller* controller() const { return pi_; }

	/// @param xi PI integrator state. @param vq q-axis voltage (the PI's measurement).
	Step step(double xi, double vq) const {
		const Eigen::VectorXd r = pi_->define_equations(xi, vq, 0.0);
		Step s;
		s.dxi = r(0);
		s.dw = dw_max_ > 0.0 ? std::clamp(r(1), -dw_max_, dw_max_) : r(1);
		return s;
	}

private:
	Controller* pi_ = nullptr;
	double dw_max_ = 0.0;   ///< frequency-deviation limit [rad/s] (0 = none)
};

#endif // PHASE_LOCKED_LOOP_H
