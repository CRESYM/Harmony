/**
 * @file ProportionalIntegral_controller.cpp
 * @brief Implementation of the proportional–integral (PI) controller.
 */
#include "ProportionalIntegral_controller.h"

#include <algorithm>

using namespace std;
using namespace std::complex_literals;
using namespace Eigen;

void ProportionalIntegralController::updateParameters(double newKp, double newKi, double newZeta, double newBandwidth) {
    std::fill(kp_.begin(), kp_.end(), newKp);
    std::fill(ki_.begin(), ki_.end(), newKi);
    zeta = newZeta;
    bandwidth = newBandwidth;
}

/**
 * @brief Vector PI: [dx/dt; y] with dx_i/dt = r_i - u_i and y_i = Kp_i (r_i - u_i) + Ki_i x_i + c_i.
 */
Eigen::VectorXd ProportionalIntegralController::define_equations(const Eigen::VectorXd& x, const Eigen::VectorXd& u, const Eigen::VectorXd& c) {
    const int n = static_cast<int>(reference.size());
    Eigen::VectorXd r(x.size() + n);
    for (int i = 0; i < n; ++i) {
        const double e = reference[static_cast<size_t>(i)] - u(i);
        r(i) = e;
        r(x.size() + i) = kp_[static_cast<size_t>(i)] * e + ki_[static_cast<size_t>(i)] * x(i) + c(i);
    }
    return r;
}

/**
 * @brief Scalar PI: [dx/dt; y] with dx/dt = r - u and y = Kp (r - u) + Ki x + c.
 */
Eigen::VectorXd ProportionalIntegralController::define_equations(const double x, const double u, const double c) {
    const double e = reference[0] - u;
    Eigen::VectorXd r(2);
    r << e, kp_[0] * e + ki_[0] * x + c;
    return r;
}

ProportionalIntegralController::Step ProportionalIntegralController::step(int ch, double x, double u, double c,
    bool windup_active) const
{
    const size_t k = static_cast<size_t>(ch);
    const double e = reference[k] - u;
    const double kp = kp_[k], ki = ki_[k];
    // PI part and the state derivative without a limit
    const double yPI = sat_.integral_state ? kp * e + x : kp * e + ki * x;
    Step s;
    s.dx = sat_.integral_state ? ki * e : e;
    if (!(sat_.limit > 0.0)) {
        s.y = yPI + c;
        return s;
    }
    const double lim = sat_.limit;
    const double yLim = std::clamp(yPI, -lim, lim);
    if (windup_active) {
        if (sat_.windup == Saturation::Windup::BackCalculation) {
            s.dx = sat_.integral_state ? ki * (e + sat_.k_aw * (yLim - yPI)) : e + sat_.k_aw * (yLim - yPI);
            if (sat_.hold_integral) {
                const double I = sat_.integral_state ? x : ki * x;   // the integral part
                if ((I >= lim && s.dx > 0.0) || (I <= -lim && s.dx < 0.0)) s.dx = 0.0;
            }
        }
        else if (sat_.windup == Saturation::Windup::Conditional) {
            // stop the integrator only while its input drives the PI part further into the limit
            if (std::abs(yPI) > lim && e * yPI > 0.0) s.dx = 0.0;
        }
    }
    s.y = c + yLim;
    return s;
}
