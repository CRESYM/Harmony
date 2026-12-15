/**
 * @file Filter.cpp
 * @brief Implementation of the measurement filter.
 */
#include "Filter.h"

#include <algorithm>
#include <cmath>
#include <iostream>
#include <stdexcept>

using namespace std;
using namespace std::complex_literals;
using namespace Eigen;

namespace {
// Moving average (1 - e^{-sT})/(sT): trapezoidal sum over a delay line of kMaSections all-pass Pade (2,2)
// sections of T/kMaSections each (like PSCAD's sampled RMS buffer). Within 0.002 of the exact average up to
// 300 Hz and 0.02 up to 2 kHz for T = 1/60 s, with exact unity gain at DC.
constexpr int kMaSections = 48;
}

Filter Filter::lowPass(int channels, double T, double damping, double omega_n)
{
    Filter fl;
    fl.on = true;
    fl.shape = 0;
    fl.channels = channels;
    fl.T = T;
    fl.zeta = damping;
    fl.f = omega_n > 0.0 ? omega_n / (2.0 * kPi) : 0.0;
    return fl;
}

int Filter::statesPerChannel() const {
    if (shape == 2) return 2 * kMaSections;
    if (shape == 4) return 3;
    return secondOrder() ? 2 : 1;
}

size_t Filter::read(const std::vector<double>& fp, size_t i, const std::string& name, const std::vector<int>& shapes) {
    const int ch = channels;
    *this = Filter();
    channels = ch;
    if (i >= fp.size()) return i;
    if (fp[i] == 0.0) return i + 1;
    if (i + 4 >= fp.size())
        throw std::invalid_argument(name + "needs 1, T, zeta, f, shape.");
    on = true;
    T = fp[i + 1];
    zeta = fp[i + 2];
    f = fp[i + 3];
    shape = static_cast<int>(std::lround(fp[i + 4]));
    if (std::find(shapes.begin(), shapes.end(), shape) == shapes.end())
        throw std::invalid_argument(name + "shape " + std::to_string(shape) + " is not available here.");
    if (shape == 4) {
        if (!(f > 0.0))
            throw std::invalid_argument(name + "butterworth3 needs f > 0.");
    }
    else if ((shape == 0 && f > 0.0) || shape == 1) {
        if (!(f > 0.0 && zeta > 0.0))
            throw std::invalid_argument(name + "second order needs f > 0 and zeta > 0.");
    }
    else if (shape == 3) {
        if (!(T > 0.0 && zeta >= 0.0))
            throw std::invalid_argument(name + "lead-lag needs T (lag) > 0 and zeta (lead) >= 0.");
    }
    else if (!(T > 0.0)) {
        throw std::invalid_argument(name + "first order and moving average need T > 0.");
    }
    return i + 5;
}

void Filter::deriv(int ch, const Eigen::VectorXd& x, double u, Eigen::VectorXd& F) const {
    const int k = base + ch * statesPerChannel();
    if (shape == 2) {
        // section j (tau = T/N): (1 - s tau/2 + (s tau)^2/12)/(1 + s tau/2 + (s tau)^2/12) = 1 - s tau z,
        // z = in/(1 + s tau/2 + (s tau)^2/12); states a_j = z, w_j = tau dz/dt; out_j = in_j - w_j
        const double tau = T / kMaSections;
        double in = u;
        for (int j = 0; j < kMaSections; ++j) {
            const int a = k + 2 * j;
            F(a) = x(a + 1) / tau;
            F(a + 1) = (12.0 * (in - x(a)) - 6.0 * x(a + 1)) / tau;
            in -= x(a + 1);
        }
    }
    else if (shape == 4) {   // w/(s+w) * w^2/(s^2 + w s + w^2)
        const double w = 2.0 * kPi * f;
        F(k) = w * (u - x(k));
        F(k + 1) = x(k + 2);
        F(k + 2) = w * w * (x(k) - x(k + 1)) - w * x(k + 2);
    }
    else if (secondOrder()) {
        const double w = 2.0 * kPi * f;
        F(k) = x(k + 1);
        F(k + 1) = w * w * (u - x(k)) - 2.0 * zeta * w * x(k + 1);
    }
    else {
        F(k) = (u - x(k)) / T;
    }
}

double Filter::out(int ch, const Eigen::VectorXd& x, double u) const {
    const int k = base + ch * statesPerChannel();
    if (shape == 2) {   // (1/N) [u/2 + y_1 + ... + y_{N-1} + y_N/2], y_j = u - (w_1 + ... + w_j)
        double cum = 0.0;
        double sum = 0.0;
        for (int j = 0; j < kMaSections; ++j) {
            cum += x(k + 2 * j + 1);
            sum += (j + 1 < kMaSections) ? cum : 0.5 * cum;
        }
        return u - sum / kMaSections;
    }
    if (shape == 4) return x(k + 1);
    if (shape == 3) return x(k) + (zeta / T) * (u - x(k));
    if (shape == 1) return x(k) + x(k + 1) / (2.0 * kPi * f);
    return x(k);
}

double Filter::rate(int ch, const Eigen::VectorXd& F) const {
    const int k = base + ch * statesPerChannel();
    if (shape == 1) return F(k) + F(k + 1) / (2.0 * kPi * f);
    if (shape == 4) return F(k + 1);
    return F(k);
}

void Filter::init(int ch, double u, Eigen::VectorXd& x) const {
    if (!on) return;
    const int k = base + ch * statesPerChannel();
    if (shape == 2) {
        for (int j = 0; j < kMaSections; ++j)
            x(k + 2 * j) = u;   // every section at the input, w = 0
        return;
    }
    x(k) = u;   // derivative states stay 0
    if (shape == 4) x(k + 1) = u;
}

void Filter::printValues() {
    static const char* names[] = { "low-pass", "high-reject", "moving average", "lead-lag", "Butterworth (3rd order)" };
    std::cout << "  Filter: " << (on ? (shape >= 0 && shape <= 4 ? names[shape] : "?") : "off")
              << ", T = " << T << " s, zeta = " << zeta << ", f = " << f << " Hz, channels " << channels << "\n";
}
