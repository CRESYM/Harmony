/**
 * @file Transformer_real.cpp
 * @brief Implementation of Real transformer model with turns ratio and phase shift.
 */
#include "Transformer_real.h"

using namespace std;
using namespace std::complex_literals;
using namespace Eigen;

// Constructor
Transformer_real::Transformer_real(const std::string& symbol, const std::string& location, int pins, const std::vector<double>& values)
    : Transformer_base(symbol, location, pins, values) {
    RCP<const Basic> Y_m = zero; // magnetization admittance

    if (values.size() == 6) {
        R = { values[0], values[2] };  // Primary and secondary resistances
        L = { values[1], values[3] };  // Primary and secondary reactances
        a = values[4];  // Turns ratio
        phase_shift = values[5];
    }
    else if (values.size() == 8) {
        R = { values[0], values[2], values[4] };  // Primary, secondary and magnetization resistances
        L = { values[1], values[3], values[5] };  // Primary, secondary and magnetization reactances
        a = values[6];  // Turns ratio
        phase_shift = values[7];
        Y_m = add(div(integer(1), real_double(R[2])), div(integer(1), mul(j, mul(omega, real_double(L[2])))));
    }
    else {
        throw std::invalid_argument("Invalid number of values, must be 6 (R_P, L_P, R_S, L_S, a, phi) or 8 (R_P, L_P, R_S, L_S, R_m, L_m, a, phi)!");
    }

    // Check if the values are properly initialized (a zero Y-matrix would be a silent open circuit)
    for (int i = 0; i < 2; ++i) {
        if ((R[i] == 0 && L[i] == 0) || a == 0 || !std::isfinite(a)) {
            throw std::invalid_argument("[" + symbol + "] transformer parameters not initialized correctly for winding "
                + std::to_string(i + 1) + " (R = L = 0 or turns ratio 0).");
        }
    }

    // Y parameters matrix
    // Define symbolic resistances and reactances for primary and secondary windings
    // and calculate primary and secondary side impedances
    RCP<const Basic> Z_p = add(real_double(R[0]), mul(j,mul(omega, real_double(L[0]))));
    RCP<const Basic> Z_s = add(real_double(R[1]), mul(j, mul(omega, real_double(L[1]))));
    // Paper eq. (1): Vp/Vs = k = a exp(jφ). Ideal stage with a complex ratio: e_p = k e_s and, power
    // invariant, i_p' = -i_s / conj(k). Hence |k|^2 = a^2 in the impedance transfer, Y12 = -k / D and
    // Y21 = -conj(k) / D; φ = 0 gives the real-ratio model.
    // Three phases: the shift is made by the windings, e_p = a M e_s with the real matrix M of shiftMatrix()
    // (positive sequence exp(jφ), negative sequence exp(-jφ), zero sequence 1), so Y12 = -a M / D and
    // Y21 = -a M^T / D: reciprocal, and the same model as in the time domain. One phase alone keeps the
    // complex ratio (frequency domain only).
    RCP<const Basic> a_val = mul(real_double(a), exp(mul(j, real_double(phase_shift))));
    RCP<const Basic> a_conj = mul(real_double(a), exp(mul(j, real_double(-phase_shift))));
    RCP<const Basic> a_sq = real_double(a * a);

    RCP<const Basic> Y_11 = div(integer(1), add(Z_p, div(integer(1), add(Y_m, div(integer(1), mul(a_sq, Z_s))))));
    RCP<const Basic> D_12 = add(Z_p, mul(mul(a_sq, Z_s), add(mul(Y_m, Z_p), integer(1))));
    RCP<const Basic> Y_12 = div(neg(a_val), D_12);
    RCP<const Basic> Y_21 = div(neg(a_conj), D_12);
    RCP<const Basic> Y_22 = div(integer(1), add(Z_s, div(integer(1), mul(a_sq, add(Y_m, div(integer(1), Z_p))))));

    // Compute Y-parameters
    const bool windingShift = pins == 3 && phase_shift != 0.0;
    const Eigen::Matrix3d M = windingShift ? shiftMatrix() : Eigen::Matrix3d::Identity();
    RCP<const Basic> Y_12real = div(neg(real_double(a)), D_12);   // -a / D
    for (int i = 0; i < pins; i++) {
        Y_matrix.set(i, i, Y_11);  // Y11
        Y_matrix.set(pins + i, pins + i, Y_22);  // Y22
        if (!windingShift) {
            Y_matrix.set(i, pins + i, Y_12);  // Y12
            Y_matrix.set(pins + i, i, Y_21);  // Y21 (= Y12 only for φ = 0)
            continue;
        }
        for (int k = 0; k < pins; k++) {
            Y_matrix.set(i, pins + k, mul(real_double(M(i, k)), Y_12real));  // Y12 = -a M / D
            Y_matrix.set(pins + i, k, mul(real_double(M(k, i)), Y_12real));  // Y21 = Y12^T
        }
    }

}

Eigen::Matrix3d Transformer_real::shiftMatrix() const
{
    // Rotation by φ about the zero-sequence axis (1, 1, 1): M = cos φ I + sin φ K + (1 - cos φ) J / 3 with
    // K = [[0, -1, 1], [1, 0, -1], [-1, 1, 0]] / sqrt(3). K e+ = j e+ for e+ = [1, a^2, a], so M e+ = exp(jφ) e+.
    // M is orthogonal (M^-1 = M^T): the ideal stage e_p = a M e_s, i_s = -a M^T i_p' is lossless.
    Eigen::Matrix3d K;
    K << 0, -1, 1, 1, 0, -1, -1, 1, 0;
    K /= std::sqrt(3.0);
    const double c = std::cos(phase_shift), s = std::sin(phase_shift);
    return c * Eigen::Matrix3d::Identity() + s * K + Eigen::Matrix3d::Constant((1.0 - c) / 3.0);
}

// Destructor
Transformer_real::~Transformer_real() = default;

bool Transformer_real::windingStateSpace(Eigen::MatrixXd& A, Eigen::MatrixXd& B, Eigen::MatrixXd& C) const
{
    // T-model per phase: Zp -- (Rm || Lm) -- ideal a:1 -- Zs.  Currents ip, i2 flow from the
    // primary / secondary node into the transformer; the ideal stage gives -M i2/a on the primary side
    // (M = shiftMatrix(), the identity without a phase shift): e_p = a M e_s, i2 = -a M^T i_p'.
    if (phase_shift != 0.0 && m_pins != 3)
        throw std::runtime_error("[" + element_symbol + "] a phase shift needs the three phases in the time domain "
            "(pins = 3): on one phase alone a complex turns ratio has no time-domain equivalent.");
    if (a == 0.0)
        throw std::runtime_error("[" + element_symbol + "] turns ratio is zero.");
    const int p = m_pins, np = 2 * p;
    const double Rp = R[0], Lp = L[0], Rs = R[1], Ls = L[1];
    Eigen::MatrixXd M = Eigen::MatrixXd::Identity(p, p);
    if (phase_shift != 0.0) M = shiftMatrix();
    if (R.size() < 3) {
        // No magnetising branch: ip = -i2/a, one state per phase (primary current).
        const double Lt = Lp + a * a * Ls, Rt = Rp + a * a * Rs;
        if (!(Lt > 0.0))
            throw std::runtime_error("[" + element_symbol + "] state-space model needs Lp + a^2 Ls > 0.");
        A = Eigen::MatrixXd::Zero(p, p);
        B = Eigen::MatrixXd::Zero(p, np);
        C = Eigen::MatrixXd::Zero(np, p);
        // Lt dip/dt = vp - a M vs - Rt ip,  i2 = -a M^T ip
        for (int i = 0; i < p; ++i) {
            A(i, i) = -Rt / Lt;
            B(i, i) = 1.0 / Lt;
            C(i, i) = 1.0;
        }
        B.block(0, p, p, p) = -a / Lt * M;
        C.block(p, 0, p, p) = -a * M.transpose();
        return true;
    }
    const double Rm = R[2], Lm = L[2];
    if (!(Lp > 0.0) || !(Ls > 0.0) || !(Rm > 0.0) || !(Lm > 0.0) || !std::isfinite(Rm) || !std::isfinite(Lm))
        throw std::runtime_error("[" + element_symbol + "] state-space model needs Lp, Ls, Rm, Lm > 0.");
    // States [ip (p), i2 (p), iLm (p)];  vm = Rm (ip + M i2/a - iLm).
    const int n = 3 * p;
    A = Eigen::MatrixXd::Zero(n, n);
    B = Eigen::MatrixXd::Zero(n, np);
    C = Eigen::MatrixXd::Zero(np, n);
    for (int i = 0; i < p; ++i) {
        const int kp = i, ks = p + i, km = 2 * p + i;
        const double cp = Rm, cs = Rm / a, cm = -Rm;   // vm = cp ip + cs M i2 + cm iLm
        // Lp dip/dt = vp - Rp ip - vm
        A(kp, kp) = (-Rp - cp) / Lp; A(kp, km) = -cm / Lp;
        B(kp, i) = 1.0 / Lp;
        // Ls di2/dt = vs - Rs i2 - M^T vm/a   (M^T M = I)
        A(ks, ks) = (-Rs - cs / a) / Ls;
        B(ks, p + i) = 1.0 / Ls;
        // Lm diLm/dt = vm
        A(km, kp) = cp / Lm; A(km, km) = cm / Lm;
        C(i, kp) = 1.0;
        C(p + i, ks) = 1.0;
    }
    A.block(0, p, p, p) = -Rm / a / Lp * M;                       // ip  <- i2
    A.block(p, 0, p, p) = -Rm / (a * Ls) * M.transpose();         // i2  <- ip
    A.block(p, 2 * p, p, p) = Rm / (a * Ls) * M.transpose();      // i2  <- iLm
    A.block(2 * p, p, p, p) = Rm / a / Lm * M;                    // iLm <- i2
    return true;
}


 