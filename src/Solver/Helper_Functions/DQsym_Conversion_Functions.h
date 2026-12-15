#ifndef HARMONY_SOLVER_HELPERFUNCTIONS_DQSYM_CONVERSION_FUNCTIONS_H
#define HARMONY_SOLVER_HELPERFUNCTIONS_DQSYM_CONVERSION_FUNCTIONS_H

/**
 * @file DQsym_Conversion_Functions.h
 * @brief Dynamic-phasor arithmetic and abc ↔ dqn domain conversions.
 *
 * Provides element-wise phasor operations, harmonic truncation, and
 * reconstruction of three-phase abc waveforms from dqn coefficient blocks
 * used by the DQsym solver.
 */

#include "core/Constants.h"

/**
 * @brief Time-domain abc waveform reconstructed from dqn coefficients.
 */
struct ABCResult
{
    std::vector<double> t;
    Eigen::MatrixXd Xabc;
};

/**
 * @brief Element-wise addition of two dynamic-phasor coefficient matrices.
 * @param a First operand.
 * @param b Second operand.
 * @return a + b in the phasor domain.
 */
extern Eigen::MatrixXcd dq_add(const Eigen::MatrixXcd& a, const Eigen::MatrixXcd& b);

/**
 * @brief Element-wise subtraction of two dynamic-phasor coefficient matrices.
 * @param a Minuend.
 * @param b Subtrahend.
 * @return a - b in the phasor domain.
 */
extern Eigen::MatrixXcd dq_subtract(const Eigen::MatrixXcd& a, const Eigen::MatrixXcd& b);

/**
 * @brief Integrates a dynamic-phasor signal over one time step.
 * @param Zpnz_old Previous integrated state (updated in place).
 * @param Xpnz_old Previous input sample (updated in place).
 * @param Xpnz Current input sample.
 * @param dt Time step (s).
 * @param w Angular frequency (rad/s).
 * @return Integrated phasor coefficients.
 */
extern Eigen::MatrixXcd dq_integrate(Eigen::MatrixXcd& Zpnz_old, Eigen::MatrixXcd& Xpnz_old, const Eigen::MatrixXcd& Xpnz,
    double dt, double w);

/**
 * @brief Multiplies two dynamic-phasor coefficient matrices (convolution in harmonic domain).
 * @param x_coef1_in First operand coefficients.
 * @param y_coef1_in Second operand coefficients.
 * @return Product coefficients.
 */
extern Eigen::MatrixXcd dq_multiply(const Eigen::MatrixXcd& x_coef1_in, const Eigen::MatrixXcd& y_coef1_in);

/**
 * @brief Harmonic product written into @p out (resizes if needed; reuses storage).
 * @param x_coef1_in First operand (3 × Hx).
 * @param y_coef1_in Second operand (3 × Hy).
 * @param out Product coefficients (3 × H). Existing allocation is reused when the
 *        shape already matches.
 * @param nColsToKeep If > 0, keep only the first this many harmonic columns
 *        (same as truncateHarmonics after a full product). If 0, keep 2N+1.
 */
extern void dq_multiply_into(const Eigen::MatrixXcd& x_coef1_in, const Eigen::MatrixXcd& y_coef1_in,
    Eigen::MatrixXcd& out, int nColsToKeep = 0);

/**
 * @brief Converts abc-stacked state-space matrices to phasor/sequence domain.
 * @param A Continuous-time state matrix (abc layout).
 * @param B Continuous-time input matrix (abc layout).
 * @param C Continuous-time output matrix (abc layout).
 * @param D Continuous-time feed-through matrix (abc layout).
 * @param Adc Output: phasor-domain state matrix.
 * @param Bdc Output: phasor-domain input matrix.
 * @param Cdc Output: phasor-domain output matrix.
 * @param Ddc Output: phasor-domain feed-through matrix.
 */
extern void convertToPhasor(const Eigen::MatrixXcd& A, const Eigen::MatrixXcd& B,
    const Eigen::MatrixXcd& C, const Eigen::MatrixXcd& D,
    Eigen::MatrixXcd& Adc, Eigen::MatrixXcd& Bdc,
    Eigen::MatrixXcd& Cdc, Eigen::MatrixXcd& Ddc);

/**
 * @brief Truncates harmonic columns beyond nKeep in a coefficient matrix.
 * @param X Input coefficient matrix (3 rows × H columns).
 * @param nColsToKeep Number of harmonic columns to retain.
 * @return Truncated matrix.
 */
extern Eigen::MatrixXcd truncateHarmonics(const Eigen::MatrixXcd& X, int nColsToKeep);

/**
 * @brief Reconstructs abc values for all 3-row output groups at one angle.
 * @param Y Output coefficient matrix with rows grouped in triplets.
 * @param theta Electrical angle (rad) at which to evaluate.
 * @return One abc vector per output group.
 */
extern std::vector<Eigen::Vector3d> dqn2abc_groups_at_time(const Eigen::MatrixXcd& Y, double theta);

/**
 * @brief Reconstructs abc values for selected 3-row groups of Y at one angle.
 * @param Y Output coefficient matrix with rows grouped in triplets.
 * @param theta Electrical angle (rad) at which to evaluate.
 * @param groups 0-based group indices to convert. Empty means all groups.
 * @return One abc vector per requested group, in the same order as @p groups
 *         (or group order 0..n-1 when @p groups is empty).
 */
extern std::vector<Eigen::Vector3d> dqn2abc_groups_at_time(const Eigen::MatrixXcd& Y, double theta,
    const std::vector<int>& groups);

/**
 * @brief Reconstructs one 3-row group of Y into @p out (no heap allocation).
 * @param Y Output coefficient matrix with rows grouped in triplets.
 * @param group 0-based group index (rows 3*group .. 3*group+2).
 * @param theta Electrical angle (rad).
 * @param out Instantaneous abc vector.
 */
extern void dqn2abc_group_into(const Eigen::MatrixXcd& Y, int group, double theta, Eigen::Vector3d& out);

/**
 * @brief Simulates abc waveform reconstruction over a time interval.
 * @param Xdcpnz_c dqn coefficient block (3 rows × H columns).
 * @param freq_hz Fundamental frequency in Hz.
 * @param t0 Start time (s).
 * @param t1 End time (s).
 * @param Ts Sample period (s).
 * @return Time vector and abc waveform matrix.
 */
extern ABCResult simulate_dqn2abc(const Eigen::MatrixXcd& Xdcpnz_c,
    double freq_hz, double t0, double t1, double Ts);

#endif // HARMONY_SOLVER_HELPERFUNCTIONS_DQSYM_CONVERSION_FUNCTIONS_H
