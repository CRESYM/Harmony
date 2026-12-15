/**
 * @file Transformer_base.cpp
 * @brief Implementation of Base class for transformer models with winding R-L parameters.
 */
#include "Transformer_base.h"

using namespace std;
using namespace std::complex_literals;
using namespace Eigen;

Transformer_base::Transformer_base(const std::string& symbol, const std::string& location, int pins, const std::vector<double>& values)
	: Element(symbol, location, pins, pins) {
    m_pins = pins;
}

// Destructor
Transformer_base::~Transformer_base() = default;

void Transformer_base::applyWindingConnection(bool deltaPrimary, bool deltaSecondary) {
    if (m_pins != 3) {
        throw std::invalid_argument("Invalid number of pins. It must be 3!");
    }
    delta_primary_ = deltaPrimary;
    delta_secondary_ = deltaSecondary;

    // Paper eqs. (4)–(5): Ti and Tv, each scaled by 1/√3.
    auto Ti = DenseMatrix(3, 3, {
        integer(1), zero, integer(-1),
        integer(-1), integer(1), zero,
        zero, integer(-1), integer(1)
    });
    mul_dense_scalar(Ti, real_double(1.0 / sqrt(3.0)), Ti);
    auto Tv = DenseMatrix(3, 3, {
        one, minus_one, zero,
        zero, one, minus_one,
        minus_one, zero, one
    });
    mul_dense_scalar(Tv, real_double(1.0 / sqrt(3.0)), Tv);

    auto N1 = createZeroMatrix(6, 6);
    auto N2 = createZeroMatrix(6, 6);
    for (int i = 0; i < 3; i++) {
        if (!deltaPrimary) {
            N1.set(i, i, integer(1));
            N2.set(i, i, integer(1));
        }
        if (!deltaSecondary) {
            N1.set(3 + i, 3 + i, integer(1));
            N2.set(3 + i, 3 + i, integer(1));
        }
        for (int j = 0; j < 3; j++) {
            if (deltaPrimary) {
                N1.set(i, j, Ti.get(i, j));
                N2.set(i, j, Tv.get(i, j));
            }
            if (deltaSecondary) {
                N1.set(3 + i, 3 + j, Ti.get(i, j));
                N2.set(3 + i, 3 + j, Tv.get(i, j));
            }
        }
    }

    DenseMatrix tmp = createZeroMatrix(6, 6);
    mul_dense_dense(N1, Y_matrix, tmp);
    mul_dense_dense(tmp, N2, Y_matrix);
}

void Transformer_base::setFloatingNeutral(bool primary, bool secondary) {
    if (!primary && !secondary) return;
    if (m_pins != 3)
        throw std::invalid_argument("[" + element_symbol + "] a floating neutral needs a 3-pin transformer.");
    if ((primary && delta_primary_) || (secondary && delta_secondary_))
        throw std::invalid_argument("[" + element_symbol + "] a floating neutral needs a star winding (a delta winding has no neutral).");
    if ((primary && float_primary_) || (secondary && float_secondary_))
        return;
    // Exactly one star winding floats and the other one is a grounded star: the other winding carries zero
    // sequence, so P Y P is not the Kron reduction. Neutral node n with zero current, u = 1 on the floating
    // winding: Y <- Y - (Y u)(u^T Y) / (u^T Y u).
    const bool onlyPrimary = primary && !secondary, onlySecondary = secondary && !primary;
    if ((onlyPrimary && !delta_secondary_ && !float_secondary_) || (onlySecondary && !delta_primary_ && !float_primary_)) {
        const int w0 = onlyPrimary ? 0 : 3;
        std::vector<RCP<const Basic>> Yu(6, zero), uY(6, zero);
        RCP<const Basic> s = zero;
        for (int i = 0; i < 6; ++i)
            for (int k = 0; k < 3; ++k) {
                Yu[i] = add(Yu[i], Y_matrix.get(i, w0 + k));
                uY[i] = add(uY[i], Y_matrix.get(w0 + k, i));
            }
        for (int k = 0; k < 3; ++k) s = add(s, Yu[w0 + k]);
        std::vector<RCP<const Basic>> Yk(36);
        for (int i = 0; i < 6; ++i)
            for (int k = 0; k < 6; ++k)
                Yk[6 * i + k] = sub(Y_matrix.get(i, k), div(mul(Yu[i], uY[k]), s));
        for (int i = 0; i < 6; ++i)
            for (int k = 0; k < 6; ++k)
                Y_matrix.set(i, k, Yk[6 * i + k]);
        float_primary_ = float_primary_ || primary;
        float_secondary_ = float_secondary_ || secondary;
        return;
    }
    // The other winding is delta or floats too (no zero-sequence coupling left between the windings):
    // the Kron reduction is P = I - J/3 on each floating winding, identity elsewhere; Y <- P Y P.
    auto P = createZeroMatrix(6, 6);
    for (int w = 0; w < 2; ++w) {
        const bool fl = (w == 0) ? (primary && !float_primary_) : (secondary && !float_secondary_);
        for (int i = 0; i < 3; ++i)
            for (int k = 0; k < 3; ++k) {
                const double v = fl ? ((i == k ? 1.0 : 0.0) - 1.0 / 3.0) : (i == k ? 1.0 : 0.0);
                if (v != 0.0) P.set(3 * w + i, 3 * w + k, real_double(v));
            }
    }
    DenseMatrix tmp = createZeroMatrix(6, 6);
    mul_dense_dense(P, Y_matrix, tmp);
    mul_dense_dense(tmp, P, Y_matrix);
    float_primary_ = float_primary_ || primary;
    float_secondary_ = float_secondary_ || secondary;
}

bool Transformer_base::portStateSpace(Eigen::MatrixXd& A, Eigen::MatrixXd& B,
    Eigen::MatrixXd& C, Eigen::MatrixXd& D) const
{
    Eigen::MatrixXd Bw, Cw;
    if (!windingStateSpace(A, Bw, Cw)) return false;
    const int p = m_pins, np = 2 * p;
    // Same connection matrices as applyWindingConnection(): Y = N1 Yw N2.
    Eigen::MatrixXd N1 = Eigen::MatrixXd::Identity(np, np), N2 = Eigen::MatrixXd::Identity(np, np);
    if (delta_primary_ || delta_secondary_) {
        const double k = 1.0 / std::sqrt(3.0);
        Eigen::Matrix3d Ti, Tv;
        Ti << 1, 0, -1, -1, 1, 0, 0, -1, 1;
        Tv << 1, -1, 0, 0, 1, -1, -1, 0, 1;
        Ti *= k; Tv *= k;
        if (delta_primary_) { N1.block<3, 3>(0, 0) = Ti; N2.block<3, 3>(0, 0) = Tv; }
        if (delta_secondary_) { N1.block<3, 3>(3, 3) = Ti; N2.block<3, 3>(3, 3) = Tv; }
    }
    // One floating star winding with a grounded star on the other side: Kron reduction (see setFloatingNeutral).
    const bool kron = (float_primary_ != float_secondary_) && !delta_primary_ && !delta_secondary_;
    if ((float_primary_ || float_secondary_) && !kron) {
        // floating star neutral: P = I - J/3 on that winding (see setFloatingNeutral)
        const Eigen::Matrix3d P = Eigen::Matrix3d::Identity() - Eigen::Matrix3d::Constant(1.0 / 3.0);
        if (float_primary_) { N1.block<3, 3>(0, 0) = P; N2.block<3, 3>(0, 0) = P; }
        if (float_secondary_) { N1.block<3, 3>(3, 3) = P; N2.block<3, 3>(3, 3) = P; }
    }
    B = Bw * N2;
    C = N1 * Cw;
    D = Eigen::MatrixXd::Zero(np, np);
    if (kron) {
        // Neutral voltage v_n (input direction u on the floating winding) such that the zero-sequence
        // current c x = u^T C x stays zero: v_n = (c A x + c B v) / g, g = c B u. The constrained direction
        // is then removed: x = T z, T an orthonormal basis of null(c).
        Eigen::VectorXd u = Eigen::VectorXd::Zero(np);
        u.segment(float_primary_ ? 0 : p, p).setOnes();
        const Eigen::RowVectorXd c = u.transpose() * C;
        const Eigen::VectorXd b = B * u;
        const double g = c.dot(b);
        const int n = static_cast<int>(A.rows());
        if (!(std::abs(g) > 1e-12 * c.norm() * b.norm()) || n < 2)
            throw std::runtime_error("[" + element_symbol + "] floating neutral: no state-space model (zero-sequence "
                "current not driven by the winding voltage).");
        const Eigen::RowVectorXd cA = c * A, cB = c * B;
        A -= b * cA / g;
        B -= b * cB / g;
        Eigen::HouseholderQR<Eigen::MatrixXd> qr(c.transpose());
        const Eigen::MatrixXd Q = qr.householderQ();
        const Eigen::MatrixXd T = Q.rightCols(n - 1);
        A = (T.transpose() * A * T).eval();
        B = (T.transpose() * B).eval();
        C = (C * T).eval();
    }
    return true;
}

void Transformer_base::computePowerFlow(std::map<std::string, double>& branchData,
    std::map<std::string, double>& globalParams) const
{
    using cd = std::complex<double>;

	string area = element_location.substr(0, 2); // Extract area code from element_location

    if ((area[0] == 'D' || area[0] == 'd') && (area[1] == 'C' || area[1] == 'c')) { // DC network
        cd Y12 = substitute_symbol(Y_matrix.get(0, m_pins), omega, 0.0);

        cd zs = -cd(1.0) / Y12 / globalParams.at("DCZbase");

        branchData["r"] = std::real(zs);
        branchData["x"] = 0.0;
        branchData["b"] = 0.0;
        branchData["grid"] = locationAreaNumber(element_location); // Example of setting grid based on element_location

        for (auto& [key, value] : element_OPF_info)
            branchData[key] = value;
    }
    else if ((area[0] == 'A' || area[0] == 'a') && (area[1] == 'c' || area[1] == 'C')) { // AC network
        const double w0 = globalParams.at("omega");
        auto y = [&](int r, int c) { return substitute_symbol(Y_matrix.get(r, c), omega, w0); };
        cd Y11 = y(0, 0);
        cd Y12 = y(0, m_pins);
        cd Y21 = y(m_pins, 0);
        cd Y22 = y(m_pins, m_pins);
        if (m_pins == 3) {
            // Positive-sequence two-port (rows conj(e+)/3, columns e+, e+ = [1, a^2, a]): independent of the
            // winding connection and of a floating neutral (zero sequence only), unlike the phase-a entries.
            const cd al = std::polar(1.0, 2.0 * M_PI / 3.0);
            const cd rot[3] = { 1.0, al * al, al };
            auto project = [&](int r0, int c0) {
                cd acc = 0.0;
                for (int i = 0; i < 3; ++i)
                    for (int k = 0; k < 3; ++k)
                        acc += std::conj(rot[i]) * y(r0 + i, c0 + k) * rot[k];
                return acc / 3.0;
            };
            Y11 = project(0, 0);
            Y12 = project(0, 3);
            Y21 = project(3, 0);
            Y22 = project(3, 3);
        }

        // Complex ratio N = tap exp(j shift) of the from side (MATPOWER form Yft = -Ys/conj(N), Ytf = -Ys/N,
        // Ytt = Ys + Yc). Y12/Y21 = N/conj(N) fixes the shift up to pi; conj(-Y22/Y12) ~ N picks the branch.
        // The shift includes the vector group of a delta winding (Y-D, Yd1: +30 deg as Vp/Vs) and phi.
        double tap = std::sqrt(std::real(Y22 / Y11));
        const double shiftApprox = std::arg(std::conj(-Y22 / Y12));
        double shift = 0.5 * std::arg(Y12 / Y21);
        if (std::abs(std::arg(std::polar(1.0, shift - shiftApprox))) > M_PI / 2.0) shift += M_PI;
        shift = std::arg(std::polar(1.0, shift));
        cd Ys = -Y12 * tap * std::polar(1.0, -shift);
        cd Yc = Y22 - Ys;

        cd Zs = cd(1.0) / Ys / globalParams.at("ACZbase");

        // The OPF branch is the MATPOWER pi model with the fixed ratio at the from side (primary):
        // Yff = Ys/tap^2, Yft = Ytf = -Ys/tap, Ytt = Ys. An AC network of components has one voltage base (ACZbase),
        // and in that base this is the transformer's own two-port (Y11, Y12, Y22) without the magnetizing shunt.
        // Within 1e-12 of 1 the column stays 0 (= 1), so a 1:1 transformer gives the numbers of before.
        // The phase shift (phase_shift and the vector group of a delta
        // winding) is the branch angle in degrees (column "angle", MATPOWER: N = tap exp(j angle) at the from side).
        // "tap" and "shift" (rad) repeat the two as information. opf_info has no "ratio" and no "angle" (refused).
        // Two voltage levels: with a voltage base per bus (bus opf_info baseKV) ACZbase is the base of the secondary
        // bus and "ACbaseKVfrom" the base voltage of the primary bus; the per-unit ratio is then
        // tap x kV_secondary / kV_primary (1 for a transformer at its rated ratio between its two levels).
        const auto fromKv = globalParams.find("ACbaseKVfrom");
        const double ratioPu = (fromKv != globalParams.end() && fromKv->second > 0.0)
            ? tap * globalParams.at("ACbaseKV") / fromKv->second : tap;
        branchData["transformer"] = 1;
        branchData["tap"] = tap;
        branchData["shift"] = shift;
        if (std::abs(ratioPu - 1.0) > 1e-9 || (fromKv == globalParams.end() && std::abs(tap - 1.0) > 1e-12))
            branchData["ratio"] = ratioPu;
        if (std::abs(shift) > 1e-12)
            branchData["angle"] = shift * 180.0 / M_PI;

        branchData["r"] = std::real(Zs);
        branchData["x"] = std::imag(Zs);

        // Magnetising shunt in per unit (informational: not used by the OPF).
        branchData["g_fr"] = branchData["g_to"] = std::real(Yc) * globalParams.at("ACZbase");
        branchData["b_fr"] = branchData["b_to"] = std::imag(Yc) * globalParams.at("ACZbase");

        branchData["c_rating_a"] = 1.0;
        branchData["grid"] = locationAreaNumber(element_location); // Example of setting grid based on element_location

        for (auto& [key, value] : element_OPF_info)
            branchData[key] = value;

        // Once per transformer: a per-unit ratio far from 1 joins two voltage levels whose buses have the same
        // voltage base, so the per-unit voltages of the buses behind it are scaled by 1/ratio while their limits
        // and set points stay on that base (an off-nominal tap is well inside 0.5..2). The buses of the other
        // level need their own base: bus opf_info baseKV.
        if (!opf_warned_) {
            opf_warned_ = true;
            const double ratioUsed = branchData["ratio"] != 0.0 ? branchData["ratio"] : 1.0;
            if (ratioUsed < 0.5 || ratioUsed > 2.0)
                std::cerr << "[WARN] " << element_symbol << ": per-unit voltage ratio " << ratioUsed
                          << " joins two voltage levels on one voltage base, so the secondary-side bus voltages are about 1/"
                          << ratioUsed << " per unit, outside usual voltage limits. Give the buses of the other level"
                             " their voltage base (bus opf_info baseKV, in kV).\n";
        }
    }
    else {
        throw std::runtime_error("Invalid network type specified in element_location.");
	}  
}

