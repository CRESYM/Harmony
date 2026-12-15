#ifndef HSS_CHECKS_H
#define HSS_CHECKS_H

/**
 * @file hss_checks.h
 * @brief Checks of the linearisation about a periodic operating point shared by the device tests.
 */

#include <gtest/gtest.h>

#include "Elements/Dynamic_device.h"

#include <Eigen/Dense>
#include <complex>
#include <vector>

/// @p dev with its equilibrium and linearisation; @p ripple the 100 Hz voltage ripple (V) of the checks with ripple.
/// 1. Ripple zero: block (0, 0) is compute_y_parameters (relative @p tol), the other blocks are exactly zero.
/// 2. With ripple: the coupling blocks are there; H(k, l)(jw) = conj(H(-k, -l)(-jw)) (a real periodic system);
///    the result does not depend on the number of collocation points (17 against 25, relative @p tolPoints: the
///    accuracy of the device's finite-difference Jacobians).
inline void hssChecks(DynamicDevice& dev, double ripple, double tol = 1e-10, double tolPoints = 1e-5) {
    using cd = std::complex<double>;
    ASSERT_TRUE(dev.supportsPeriodicLinearisation());
    auto ymat = [&](double f) {
        const auto Y = dev.compute_y_parameters(f);
        Eigen::MatrixXcd M(Y.size(), Y.size());
        for (size_t i = 0; i < Y.size(); ++i)
            for (size_t j = 0; j < Y.size(); ++j) M(i, j) = Y[i][j];
        return M;
    };
    const std::vector<double> freqs = { 7.0, 33.0, 46.0, 120.0 };

    dev.setPeriodicInput(0.0, 0.0);
    EXPECT_EQ(dev.solvePeriodicOrbit(), 0);
    dev.computePeriodicJacobians();
    ASSERT_TRUE(dev.hasPeriodicLinearisation());
    for (int K = 1; K <= 2; ++K)
        for (double f : freqs) {
            const Eigen::MatrixXcd Y = ymat(f);
            const int p = static_cast<int>(Y.rows()), nb = 2 * K + 1;
            const Eigen::MatrixXcd H = dev.compute_y_parameters_hss(f, K);
            ASSERT_EQ(H.rows(), p * nb);
            EXPECT_LT((H.block(p * K, p * K, p, p) - Y).norm(), tol * Y.norm()) << "f " << f << " order " << K;
            for (int k = 0; k < nb; ++k)
                for (int l = 0; l < nb; ++l)
                    if (k != l) EXPECT_EQ(H.block(p * k, p * l, p, p).norm(), 0.0) << "f " << f << " block " << k - K << ", " << l - K;
        }
    EXPECT_EQ(dev.periodicRhpPoles(1), 3 * dev.periodicRhpPoles(-1));

    dev.setPeriodicInput(cd(ripple, 0.3 * ripple), cd(-0.4 * ripple, 0.8 * ripple));
    ASSERT_NO_THROW(dev.solvePeriodicOrbit(17));
    dev.computePeriodicJacobians();
    std::vector<Eigen::MatrixXcd> H17;
    for (double f : freqs) {
        const Eigen::MatrixXcd H = dev.compute_y_parameters_hss(f, 1), Hn = dev.compute_y_parameters_hss(-f, 1);
        const int p = static_cast<int>(H.rows()) / 3;
        EXPECT_GT(H.block(0, p, p, p).norm(), 1e-9 * H.block(p, p, p, p).norm()) << "f " << f;
        EXPECT_GT(H.block(2 * p, p, p, p).norm(), 1e-9 * H.block(p, p, p, p).norm()) << "f " << f;
        Eigen::MatrixXcd Hm(3 * p, 3 * p);      // blocks (k, l) -> (-k, -l)
        for (int k = 0; k < 3; ++k)
            for (int l = 0; l < 3; ++l) Hm.block(p * k, p * l, p, p) = Hn.block(p * (2 - k), p * (2 - l), p, p).conjugate();
        EXPECT_LT((H - Hm).norm(), 1e-6 * H.norm()) << "f " << f;
        H17.push_back(H);
    }
    ASSERT_NO_THROW(dev.solvePeriodicOrbit(25));
    dev.computePeriodicJacobians();
    for (size_t i = 0; i < freqs.size(); ++i)
        EXPECT_LT((dev.compute_y_parameters_hss(freqs[i], 1) - H17[i]).norm(), tolPoints * H17[i].norm()) << "f " << freqs[i];
    // 3. The 100 Hz port current of a small ripple of the AC (and, for a converter with ports [dc, d, q], the DC)
    //    voltage is the admittance at 100 Hz times the ripple, and the mean current stays that of the equilibrium.
    {
        const int p = static_cast<int>(ymat(100.0).rows());
        Eigen::VectorXd mean0, mean;
        Eigen::VectorXcd phasor;
        dev.setPeriodicInput(0.0, 0.0);
        dev.solvePeriodicOrbit();
        dev.periodicPortCurrent(mean0, phasor);
        EXPECT_LT(phasor.norm(), 1e-12 * mean0.norm());
        const double r = 0.1 * ripple;
        Eigen::VectorXcd U = Eigen::VectorXcd::Zero(p);
        if (p == 3) U(0) = cd(0.2 * r, -0.1 * r);
        U(p - 2) = cd(r, 0.3 * r);
        U(p - 1) = cd(-0.4 * r, 0.8 * r);
        dev.setPeriodicInput(U(p - 2), U(p - 1), U(0) * (p == 3 ? 1.0 : 0.0));
        ASSERT_NO_THROW(dev.solvePeriodicOrbit());
        dev.periodicPortCurrent(mean, phasor);
        const Eigen::VectorXcd lin = ymat(100.0) * U;
        EXPECT_LT((phasor - lin).norm(), 2e-2 * lin.norm());
        EXPECT_LT((mean - mean0).norm(), 1e-3 * mean0.norm());
    }
    dev.setPeriodicInput(0.0, 0.0);
}

#endif // HSS_CHECKS_H
