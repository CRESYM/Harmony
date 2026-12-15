#ifndef HARMONY_CONTROL_FILTER_H
#define HARMONY_CONTROL_FILTER_H

#include "Control_block.h"

#include <Eigen/Dense>
#include <string>
#include <vector>

/**
 * @file Filter.h
 * @brief Measurement filter with unity DC gain, used by every converter and plant.
 * @ingroup control
 */

/**
 * @brief Measurement filter with unity DC gain, one or more channels.
 *
 * Shapes:
 * - 0 low-pass: f > 0 second order w^2/(s^2 + 2 zeta w s + w^2) (w = 2 pi f), f = 0 first order 1/(1 + s T);
 * - 1 high-reject (w s + w^2)/(s^2 + 2 zeta w s + w^2);
 * - 2 moving average over T (48 all-pass Padé sections);
 * - 3 lead-lag (1 + zeta s)/(1 + T s) (the zeta slot holds the lead time constant);
 * - 4 third-order Butterworth at f, w/(s + w) * w^2/(s^2 + w s + w^2).
 *
 * The host owns the state vector: the states of channel ch sit at base + ch * statesPerChannel(). A low-pass
 * keeps the output as its first state (second order: the output and its time derivative).
 */
class Filter : public ControlBlock {
public:
    bool on = false;
    int shape = 0;
    double T = 0.0, zeta = 0.0, f = 0.0;
    int channels = 0;
    int base = -1;

    Filter() = default;
    /**
     * @brief Low-pass on @p channels channels: first order 1/(1 + s T) when @p omega_n is 0, otherwise second order
     * with natural frequency @p omega_n [rad/s] and damping @p damping.
     */
    static Filter lowPass(int channels, double T, double damping, double omega_n);

    int statesPerChannel() const;
    /// States of all channels.
    int stateCount() const { return on ? channels * statesPerChannel() : 0; }
    bool secondOrder() const { return (shape == 0 && f > 0.0) || shape == 1; }
    /// Read 1, T, zeta, f, shape (or 0 = off) at fp[i]; returns the next index. @p name is for messages.
    size_t read(const std::vector<double>& fp, size_t i, const std::string& name, const std::vector<int>& shapes);
    void deriv(int ch, const Eigen::VectorXd& x, double u, Eigen::VectorXd& F) const;
    /// Output (depends on the states only, except the lead-lag and the moving average, which need the input).
    double out(int ch, const Eigen::VectorXd& x, double u) const;
    /// Time derivative of the output (low-pass and high-reject), from the state derivatives.
    double rate(int ch, const Eigen::VectorXd& F) const;
    /// States of channel @p ch in steady state at the input @p u.
    void init(int ch, double u, Eigen::VectorXd& x) const;
    /// deriv + out; the input passes through when the filter is off.
    double apply(int ch, const Eigen::VectorXd& x, double u, Eigen::VectorXd& F) const {
        if (!on) return u;
        deriv(ch, x, u, F);
        return out(ch, x, u);
    }

    void printValues() override;
};

#endif // HARMONY_CONTROL_FILTER_H
