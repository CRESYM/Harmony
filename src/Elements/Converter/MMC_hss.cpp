/**
 * @file MMC_hss.cpp
 * @brief The MMC's part of the linearisation about a periodic operating point (Dynamic_device_hss.cpp): its inputs
 *        (V_dc, v_gd, v_gq), state equations and Jacobian rule. The outputs are linear in the states (C constant,
 *        D = 0), in the conventions of compute_y_parameters.
 */
#include "MMC.h"

using namespace Eigen;

VectorXd MMC::hssMeanInput() const {
    if (operating_input_.size() >= 3) return VectorXd(operating_input_.head(3));
    return VectorXd(makeOperatingInput(V_dc, P_dc, controls_.count("dc_voltage") > 0, V_m, theta));
}

void MMC::hssAddRipple(VectorXd& u, double vd, double vq) const {
    u(1) += vd;
    u(2) += vq;
}

VectorXd MMC::hssDerivative(const VectorXd& x, const VectorXd& u) {
    return VectorXd(computeStateDerivatives(x, u));
}

VectorXd MMC::hssOutput(const VectorXd& x, const VectorXd&) {
    if (C_.size() == 0) computeABCD();          // the output rows
    return VectorXd(C_ * x);
}

DynamicDevice::Linearisation MMC::hssLinearise(const VectorXd& x, const VectorXd& u, bool outputs) {
    RHSFunc rhs = [this](double, const VectorXd& xx, const VectorXd& uu) { return computeStateDerivatives(xx, uu); };
    Linearisation L;
    std::tie(L.A, L.B) = computeJacobiansScaled(rhs, x, u);
    if (outputs) {
        if (C_.size() == 0) computeABCD();      // the output rows
        L.C = C_;
        L.D = MatrixXd::Zero(C_.rows(), L.B.cols());
    }
    return L;
}

std::shared_ptr<void> MMC::hssGuard(const VectorXd& u0) {
    return std::make_shared<AntiWindupLatch>(*this, equilibrium_, u0);
}
