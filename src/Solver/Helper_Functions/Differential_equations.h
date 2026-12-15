#ifndef HARMONY_SOLVER_HELPERFUNCTIONS_DIFFERENTIAL_EQUATIONS_H
#define HARMONY_SOLVER_HELPERFUNCTIONS_DIFFERENTIAL_EQUATIONS_H

/**
 * @file Differential_equations.h
 * @brief Equilibrium finding, Padé delays, and discretization utilities.
 *
 * Wraps KINSOL (nonlinear equilibrium solvers), finite-difference Jacobian
 * computation, Padé delay approximations, and Tustin (bilinear) discretization
 * of state-space models.
 */

#include "core/Constants.h"

/// Right-hand side of dx/dt = f(t, x, u).
using RHSFunc = std::function<Eigen::VectorXd(double t,
    const Eigen::VectorXd& x, const Eigen::VectorXd& u)>;

/// Jacobian J = ∂f/∂x(t, x, u).
using JacFunc = std::function<Eigen::MatrixXd(double t,
    const Eigen::VectorXd& x, const Eigen::VectorXd& u)>;

/**
 * @brief Nonlinear solver strategy for KINSOL equilibrium finding.
 */
enum class KINSOLStrategy {
    Newton,
    LineSearch,
    Picard,
    FixedPoint
};

/**
 * @brief Convergence and scaling settings for KINSOL.
 */
struct KINSOLConfig {
    double ftol = 1e-10;
    double stol = 1e-10;
    int max_iter = 200;
    bool use_analytical_jac = false;
    KINSOLStrategy strategy = KINSOLStrategy::LineSearch;
    double maa = 0;
    double damping = 1.0;
    Eigen::VectorXd x_scale;
    Eigen::VectorXd f_scale;
};

/**
 * @brief Robust equilibrium finder with a cascade of solver strategies.
 *
 * Attempts Newton, then LineSearch, relaxed warmup, and Picard + Newton
 * until convergence or all strategies are exhausted.
 *
 * @param rhs ODE right-hand side.
 * @param x0 Initial guess for the state vector.
 * @param u Fixed input vector.
 * @param jac Optional analytical Jacobian.
 * @param x_typical Optional typical size of each state (scaling of the states and of the equations); empty:
 *        max(|x0|, 1). Give it for states that are small by construction (e.g. Pade delay states), whose floor 1
 *        would inflate the scale of the equations they enter and loosen the residual test.
 * @return Equilibrium state vector.
 *
 * A KINSOL stop on the step tolerance (KIN_STEP_LT_STPTOL) counts as converged only when the scaled residual
 * is small (max norm below max(1e-6, 1e3 ftol)); otherwise the next strategy is tried.
 */
Eigen::VectorXd findEquilibriumRobust(
    const RHSFunc& rhs,
    const Eigen::VectorXd& x0,
    const Eigen::VectorXd& u,
    const JacFunc& jac = nullptr,
    const Eigen::VectorXd& x_typical = Eigen::VectorXd());

/**
 * @brief ∂f/∂x and ∂f/∂u by central differences with a step chosen per entry.
 *
 * One fixed step cannot serve every state. A state that is zero at the operating point but large by
 * nature (a current, an integrator) needs a large step, or round-off (about 1e-16 |f| / step) reaches
 * the entries; a state that is small by scaling (a filter state stored as y/omega_n^2) needs a small
 * one, or the step leaves the linear range. For a state below 0.25 in magnitude the column is therefore
 * evaluated with three steps, small = max(1e-3 |x|, 1e-8), large = 1e-3 and their geometric mean. Per entry
 * the large-step value is kept when it agrees with the middle one at least as well as the small-step
 * value does (the difference was round-off); otherwise the small-step value is kept (the difference
 * was curvature). Larger states use the relative step 1e-3 directly. Inputs: step 1e-3 of the largest
 * absolute input, as in computeJacobians.
 */
std::pair<Eigen::MatrixXd, Eigen::MatrixXd> computeJacobiansScaled(
    const RHSFunc& rhs,
    const Eigen::VectorXd& x,
    const Eigen::VectorXd& u,
    double t = 0.0);

/**
 * @brief Computes ∂f/∂x and ∂f/∂u by central finite differences.
 * @param rhs ODE right-hand side.
 * @param x State at which to evaluate.
 * @param u Input at which to evaluate.
 * @param t Evaluation time (default 0).
 * @param eps Finite-difference step size (default 1e-8). Each input step is
 *        eps times the largest absolute input, so a zero channel keeps the
 *        scale of the rest of u.
 * @param state_floor Smallest state step. The step of state i is max(eps*|x_i|, state_floor);
 *        a negative value (default) means eps, which is the earlier eps*max(1, |x_i|).
 *        A floor below eps lets a larger relative step be used for the large states without
 *        overstepping states that are small by scaling (e.g. filter states stored as y/omega_n^2).
 * @return Pair (df/dx, df/du).
 */
std::pair<Eigen::MatrixXd, Eigen::MatrixXd> computeJacobians(
    const RHSFunc& rhs,
    const Eigen::VectorXd& x,
    const Eigen::VectorXd& u,
    double t = 0.0,
    double eps = 1e-8,
    double state_floor = -1.0);

/**
 * @brief Padé delay approximation for multiple independent signals (order 3).
 * @param tdelay Transport delay (s).
 * @param A Output state matrix.
 * @param B Output input matrix.
 * @param C Output output matrix.
 * @param D Output feed-through matrix.
 * @param num_signals Number of delayed input channels.
 */
void padeDelaySystemMulti3(double tdelay, Eigen::MatrixXd& A, Eigen::MatrixXd& B,
    Eigen::MatrixXd& C, Eigen::MatrixXd& D, int num_signals);

/**
 * @brief Padé delay approximation for multiple independent signals (order 2).
 * @param tdelay Transport delay (s).
 * @param A Output state matrix.
 * @param B Output input matrix.
 * @param C Output output matrix.
 * @param D Output feed-through matrix.
 * @param num_signals Number of delayed input channels.
 */
void padeDelaySystemMulti2(double tdelay, Eigen::MatrixXd& A, Eigen::MatrixXd& B,
    Eigen::MatrixXd& C, Eigen::MatrixXd& D, int num_signals);

/**
 * @brief Discretizes a continuous-time state-space model using the Tustin (bilinear) method.
 * @param A Continuous-time state matrix.
 * @param B Continuous-time input matrix.
 * @param C Continuous-time output matrix.
 * @param D Continuous-time feed-through matrix.
 * @param Ts Sample period (s).
 * @param Ad Output discrete-time state matrix.
 * @param Bd Output discrete-time input matrix.
 * @param Cd Output discrete-time output matrix.
 * @param Dd Output discrete-time feed-through matrix.
 */
void discretizeABCD(
    const Eigen::MatrixXd& A, const Eigen::MatrixXd& B,
    const Eigen::MatrixXd& C, const Eigen::MatrixXd& D,
    double Ts,
    Eigen::MatrixXd& Ad, Eigen::MatrixXd& Bd,
    Eigen::MatrixXd& Cd, Eigen::MatrixXd& Dd);


/**
 * @brief Eigenvalues (and right eigenvectors) of a real matrix after diagonal balancing.
 *
 * State matrices of devices mix very different scales (a Pade delay block has entries of 1e10 next to
 * controller terms of 1e-9). Eigen's EigenSolver does not balance and can then return wrong
 * eigenvalues (spurious right-half-plane modes). The matrix is scaled with a diagonal similarity
 * transformation S^-1 A S (powers of two, Parlett-Reinsch) first; the eigenvalues are unchanged and the
 * eigenvectors are scaled back.
 * @param A Square real matrix.
 * @param V Optional: right eigenvectors (columns), in the original coordinates.
 * @param ok Optional: false if the decomposition did not converge.
 */
Eigen::VectorXcd balancedEigenvalues(const Eigen::MatrixXd& A, Eigen::MatrixXcd* V = nullptr, bool* ok = nullptr);

#endif
