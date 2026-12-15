#ifndef HARMONY_CONTROL_PROPORTIONALINTEGRAL_CONTROLLER_H
#define HARMONY_CONTROL_PROPORTIONALINTEGRAL_CONTROLLER_H

#include "Controller.h"

/**
 * @file ProportionalIntegral_controller.h
 * @brief Proportional–integral (PI) controller with per-channel gains and an optional output limit.
 * @ingroup control
 */

/**
 * @brief PI controller: output per channel y = Kp e + Ki x + c, state derivative dx/dt = e, e = reference - u.
 *
 * The gains may differ per channel (a dq current loop with its own d and q gains). An optional output limit
 * (@ref Saturation) covers the anti-windup forms of the converters (PSCAD PI_AntiWindUp):
 * - conditional integration: the integrator stops while its input drives the limited output further out;
 * - back-calculation: dx/dt = e + k_aw (y_lim - y), optionally with the integral part itself held at the limit.
 * With @ref Saturation::integral_state the state is the integral part I (dI/dt = Ki e, y = Kp e + I), the form of
 * the PSCAD blocks whose integrator is written in the units of the output.
 */
class ProportionalIntegralController : public Controller {
public:
	/// Output limit and anti-windup of the PI part (without the feed-forward c).
	struct Saturation {
		enum class Windup { None, Conditional, BackCalculation };
		double limit = 0.0;               ///< |y_PI| <= limit (0 = no limit)
		Windup windup = Windup::None;
		double k_aw = 0.0;                ///< back-calculation gain, in state units per output unit
		bool hold_integral = false;       ///< back-calculation: the integral part also stops at the limit
		bool integral_state = false;      ///< the state is the integral part I (dI/dt = Ki e, y = Kp e + I)
	};
	/// One channel of a limited step.
	struct Step {
		double dx = 0.0;     ///< state derivative
		double y = 0.0;      ///< output, feed-forward included
	};

	/**
	 * @brief PI controller with the same gains on every channel.
	 * @param symbol Controller symbol/name.
	 * @param value { Kp, Ki }.
	 * @param number_signals Number of control channels.
	 * @param refs Reference values per channel (default zero).
	 */
	ProportionalIntegralController(const std::string& symbol, const std::vector<double>& value, int number_signals, std::vector<double> refs = { 0 })
		: Controller(symbol, value, number_signals, refs) {
		if (value.size() != 2) {
			throw std::invalid_argument("Controller values must contain at least Kp and Ki.");
		}
		kp_.assign(static_cast<size_t>(number_signals), value[0]);
		ki_.assign(static_cast<size_t>(number_signals), value[1]);
	}

	/**
	 * @brief PI controller with its own gains on each channel (e.g. a dq current loop).
	 * @param symbol Controller symbol/name.
	 * @param kp Proportional gain per channel.
	 * @param ki Integral gain per channel (same size as @p kp).
	 * @param refs Reference values per channel (default zero).
	 */
	ProportionalIntegralController(const std::string& symbol, const std::vector<double>& kp, const std::vector<double>& ki,
		std::vector<double> refs)
		: Controller(symbol, { kp.empty() ? 0.0 : kp[0], ki.empty() ? 0.0 : ki[0] }, static_cast<int>(kp.size()), refs),
		  kp_(kp), ki_(ki) {
		if (kp.empty() || kp.size() != ki.size())
			throw std::invalid_argument("PI controller '" + symbol + "': one Kp and one Ki per channel.");
	}

	/// Replace Kp, Ki (all channels), the damping ratio and the bandwidth.
	void updateParameters(double newKp, double newKi, double newZeta, double newBandwidth);

	virtual Eigen::VectorXd define_equations(const Eigen::VectorXd& x, const Eigen::VectorXd& u, const Eigen::VectorXd& c) override;
	virtual Eigen::VectorXd define_equations(const double x, const double u, const double c) override;

	/**
	 * @brief Channel @p ch with the output limit and anti-windup of @ref saturation.
	 * @param ch Channel.
	 * @param x State of the channel.
	 * @param u Measured input.
	 * @param c Feed-forward added to the limited PI part.
	 * @param windup_active false: plain PI dynamics (equilibrium solves, where the integrators must be free).
	 */
	Step step(int ch, double x, double u, double c = 0.0, bool windup_active = true) const;

	void setSaturation(const Saturation& s) { sat_ = s; }
	const Saturation& saturation() const { return sat_; }

	virtual void printValues() override {
		std::cout << "  Controller type: PI \n";
		for (size_t k = 0; k < kp_.size(); ++k)
			std::cout << "  Kp[" << k << "] = " << kp_[k] << ", Ki[" << k << "] = " << ki_[k] << "\n";
		std::cout << "  Damping Ratio (zeta): " << zeta << "\n"
			<< "  Bandwidth: " << bandwidth << " Hz\n"
			<< "  Reference Values: ";
		for (const auto& ref : reference) std::cout << ref << " ";
		std::cout << std::endl;
	}

	/** @brief Proportional gain of channel @p ch (default the first). */
	double getKp(int ch = 0) const { return kp_[static_cast<size_t>(ch)]; }
	/** @brief Integral gain of channel @p ch (default the first). */
	double getKi(int ch = 0) const { return ki_[static_cast<size_t>(ch)]; }
	double getZeta() const { return zeta; }
	double getBandwidth() const { return bandwidth; }

	/** @brief { Kp, Ki, zeta, bandwidth } of the first channel. */
	virtual std::vector<double> getParameters() const override {
		return { kp_[0], ki_[0], zeta, bandwidth };
	}
	/** @brief Set { Kp, Ki, zeta, bandwidth } (Kp and Ki on every channel). */
	virtual void setParameters(const std::vector<double>& params) override {
		if (params.size() != 4) {
			throw std::invalid_argument("Parameter vector must contain Kp, Ki, zeta, and bandwidth.");
		}
		std::fill(kp_.begin(), kp_.end(), params[0]);
		std::fill(ki_.begin(), ki_.end(), params[1]);
		zeta = params[2];
		bandwidth = params[3];
	}

private:
	std::vector<double> kp_;       // Proportional gain per channel
	std::vector<double> ki_;       // Integral gain per channel
	double zeta = 0.0;             // Damping ratio
	double bandwidth = 0.0;        // Bandwidth
	Saturation sat_;
};

#endif // HARMONY_CONTROL_PROPORTIONALINTEGRAL_CONTROLLER_H
