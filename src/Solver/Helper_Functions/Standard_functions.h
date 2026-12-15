#ifndef HARMONY_SOLVER_HELPERFUNCTIONS_STANDARD_FUNCTIONS_H
#define HARMONY_SOLVER_HELPERFUNCTIONS_STANDARD_FUNCTIONS_H

/**
 * @file Standard_functions.h
 * @brief Standard numeric constants and matrix utility functions.
 *
 * Provides physical constants, sign helpers, vector/matrix conversions,
 * and basic complex-matrix arithmetic used throughout the solver.
 */

#include "core/Constants.h"

/** @brief Vacuum permeability (H/m). */
extern const double mu_0;
/** @brief Vacuum permittivity (F/m). */
extern const double epsilon_0;
/** @brief Euler–Mascheroni constant. */
extern const double gamma_num;

/**
 * @brief Returns the sign of an integer.
 * @param v Input value.
 * @return -1, 0, or +1.
 */
extern int sgn(int v);

/**
 * @brief Converts a nested complex vector to an Eigen MatrixXcd.
 * @param vec 2-D vector of complex values.
 * @return Equivalent dense complex matrix.
 */
extern Eigen::MatrixXcd vectorToMatrix(const std::vector<std::vector<std::complex<double>>>& vec);

/**
 * @brief Converts a nested real vector to an Eigen MatrixXd.
 * @param vec 2-D vector of double values.
 * @return Equivalent dense real matrix.
 */
extern Eigen::MatrixXd vectorToMatrix(const std::vector<std::vector<double>>& vec);

/**
 * @brief Converts an Eigen MatrixXcd to a nested complex vector.
 * @param mat Input complex matrix.
 * @return 2-D vector representation.
 */
extern std::vector<std::vector<std::complex<double>>> matrixToVector(const Eigen::MatrixXcd& mat);

/**
 * @brief Converts an Eigen MatrixXd to a nested real vector.
 * @param mat Input real matrix.
 * @return 2-D vector representation.
 */
extern std::vector<std::vector<double>> matrixToVector(const Eigen::MatrixXd& mat);

/**
 * @brief Complex matrix multiplication using nested vectors.
 * @param A Left operand.
 * @param B Right operand.
 * @return Product A * B.
 */
extern std::vector<std::vector<std::complex<double>>> mat_mul(const std::vector<std::vector<std::complex<double>>>& A, const std::vector<std::vector<std::complex<double>>>& B);

/**
 * @brief Scales every entry of a complex matrix by a scalar.
 * @param A Input matrix.
 * @param scalar Complex scale factor.
 * @return Scaled matrix.
 */
extern std::vector<std::vector<std::complex<double>>> mul_scalar(const std::vector<std::vector<std::complex<double>>>& A, const std::complex<double>& scalar);

/**
 * @brief Element-wise addition of two complex matrices.
 * @param A First operand.
 * @param B Second operand.
 * @return A + B.
 */
extern std::vector<std::vector<std::complex<double>>> mat_add(const std::vector<std::vector<std::complex<double>>>& A, const std::vector<std::vector<std::complex<double>>>& B);

/**
 * @brief Transposes a complex matrix stored as nested vectors.
 * @param A Input matrix.
 * @return Transpose of A.
 */
extern std::vector<std::vector<std::complex<double>>> mat_transpose(const std::vector<std::vector<std::complex<double>>>& A);

/**
 * @brief Extracts a rectangular sub-block from a complex matrix.
 * @param Y Source matrix.
 * @param r_off Row offset (0-based).
 * @param c_off Column offset (0-based).
 * @param r_num Number of rows to extract.
 * @param c_num Number of columns to extract.
 * @return Sub-matrix of size r_num × c_num.
 */
extern std::vector<std::vector<std::complex<double>>> get_block(const std::vector<std::vector<std::complex<double>>>& Y, int r_off, int c_off, int r_num, int c_num);

/**
 * @brief Park A0 map of an n-port abc admittance (paper eq. 9).
 *
 * Y_minus is Yabc(j(ω−ωo)), Y_plus is Yabc(j(ω+ωo)). Each port is 3×3 abc;
 * the result is 2×2 dq per port (size 2n × 2n). Coupling blocks C± are not
 * included (Tier 1). A 1×1 or 2×2 matrix (1-pin AC element) is taken as the
 * same admittance in each phase (Y ⊗ I3) and gives 2×2 dq per pin. Other
 * matrices whose size is not a multiple of 3 (e.g. a 2-pin element) are returned
 * unchanged (Y_minus), with a [WARN] on stderr.
 */
extern std::vector<std::vector<std::complex<double>>> apply_park_A0(
    const std::vector<std::vector<std::complex<double>>>& Y_minus,
    const std::vector<std::vector<std::complex<double>>>& Y_plus);

/**
 * @brief Coupling C− of an n-port abc admittance (paper eq. 10).
 *
 * C−(ω) = (1/6) a Yabc(j(ω−ωo)) aᵀ. Size 2n × 2n.
 */
extern std::vector<std::vector<std::complex<double>>> apply_park_C_minus(
    const std::vector<std::vector<std::complex<double>>>& Y_minus);

/**
 * @brief Coupling C+ of an n-port abc admittance (paper eq. 11).
 *
 * C+(ω) = (1/6) a* Yabc(j(ω+ωo)) aᴴ. Size 2n × 2n.
 */
extern std::vector<std::vector<std::complex<double>>> apply_park_C_plus(
    const std::vector<std::vector<std::complex<double>>>& Y_plus);

/**
 * @brief Effective dq admittance Yeff (paper eq. 18) for an n-port abc Y.
 *
 * Y_m3, Y_m1, Y_p1, Y_p3 are Yabc at ω−3ωo, ω−ωo, ω+ωo, ω+3ωo.
 * Yeff = A0(ω) − C−(ω) A0(ω−2ωo)⁻¹ C+(ω−2ωo) − C+(ω) A0(ω+2ωo)⁻¹ C−(ω+2ωo).
 * Y_m3 and Y_p3 cancel exactly: per port pair C− = u uᵀ c, C+ = ū ūᵀ c′, A0 = u ūᵀ α + ū uᵀ β (u = [1, −j],
 * uᵀu = 0), and C− A0⁻¹ C+ keeps only β of A0(ω−2ωo), which comes from Y_m1 (likewise Y_p1 on the + side). They are
 * only needed to make A0(ω∓2ωo) invertible; passing Y_m1 for Y_m3 and Y_p1 for Y_p3 gives the same result. For the
 * same reason apply_park_Yeff_order gives this order-1 result for every N.
 */
extern std::vector<std::vector<std::complex<double>>> apply_park_Yeff(
    const std::vector<std::vector<std::complex<double>>>& Y_m3,
    const std::vector<std::vector<std::complex<double>>>& Y_m1,
    const std::vector<std::vector<std::complex<double>>>& Y_p1,
    const std::vector<std::vector<std::complex<double>>>& Y_p3);

/**
 * @brief Effective dq admittance Yeff to harmonic order N (recursive Schur complement, paper eq. 40).
 *
 * Y_abc[m] is Yabc at ω + (2m − 2N − 1)ωo, m = 0 … 2N+1 (the odd multiples ω ∓ ωo, ω ∓ 3ωo, …, ω ∓ (2N+1)ωo,
 * in increasing order). Each branch is folded inward from h = ∓N:
 *   Σ−N = A0(ω − 2Nωo),  Σ−k = A0(ω − 2kωo) − C−(ω − 2kωo) Σ−(k+1)⁻¹ C+(ω − 2(k+1)ωo),
 *   Σ+N = A0(ω + 2Nωo),  Σ+k = A0(ω + 2kωo) − C+(ω + 2kωo) Σ+(k+1)⁻¹ C−(ω + 2(k+1)ωo),
 *   Yeff = A0(ω) − C−(ω) Σ−1⁻¹ C+(ω − 2ωo) − C+(ω) Σ+1⁻¹ C−(ω + 2ωo).
 * N = 1 is apply_park_Yeff.
 */
extern std::vector<std::vector<std::complex<double>>> apply_park_Yeff_order(
    const std::vector<std::vector<std::vector<std::complex<double>>>>& Y_abc, int order);

/**
 * @brief The dq admittance of an n-port abc admittance over the bands ω + 2kωo, k = −N … N (block tridiagonal).
 *
 * Y_abc as in apply_park_Yeff_order. Block (k, k) is A0(ω + 2kωo), block (k, k − 1) is C−(ω + 2kωo) (current in band k
 * per voltage in band k − 1), block (k, k + 1) is C+(ω + 2kωo). Block size 2n; band k at offset 2n (k + N).
 */
extern std::vector<std::vector<std::complex<double>>> park_lifted_grid(
    const std::vector<std::vector<std::vector<std::complex<double>>>>& Y_abc, int order);

/**
 * @brief dq admittance of the grid at ω with its sidebands closed by a device.
 *
 * H_dev is the device's admittance over the same bands as park_lifted_grid (load convention: current into the
 * device; size 2n (2N + 1), block (k, l) = current in band k per voltage in band l). With L = grid + device over
 * all bands, the result is the reduction of L onto band 0 (no current injected in the sidebands) minus the device's
 * own block (0, 0):
 *   Ycl = A0(ω) − (L_0s) (L_ss)⁻¹ (L_s0).
 * H_dev = 0 is apply_park_Yeff_order (sideband currents zero); a device with large diagonal blocks gives A0
 * (sideband voltages zero); a device without coupling blocks gives A0 − C−(A0(ω−2ωo) + Yd(ω−2ωo))⁻¹C+ − … .
 * The closed-loop poles are the zeros of det(Ycl + H_dev(0, 0)).
 */
extern std::vector<std::vector<std::complex<double>>> apply_park_Yclosed_order(
    const std::vector<std::vector<std::vector<std::complex<double>>>>& Y_abc, int order,
    const std::vector<std::vector<std::complex<double>>>& H_dev);

#endif // HARMONY_SOLVER_HELPERFUNCTIONS_STANDARD_FUNCTIONS_H
