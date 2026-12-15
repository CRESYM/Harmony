#pragma once
/**
 * @file StateSpace_response.h
 * @brief Fast frequency response Y(s) = C (sI - A)^-1 B + D of a real state-space model.
 *
 * The object keeps a copy of (A, B, C, D) and prepares, once per model, the fastest
 * representation that reproduces the direct LU solve (checked at four test frequencies,
 * relative tolerance 1e-9):
 *  1. modal form    A = V diag(lambda) V^-1    -> O(p n m) per frequency;
 *  2. Hessenberg    A = Q H Q^T (after diagonal balancing) -> O(n^2 m) per frequency;
 *  3. direct        one LU of (sI - A) and a solve against B -> O(n^3) per frequency.
 * None of them forms (sI - A)^-1 explicitly. When the matrices change (new operating
 * point) the preparation is redone automatically.
 * Environment: HARMONY_SS_MODE=direct|hessenberg|modal|auto (default auto) to force a path.
 */
#include <Eigen/Dense>
#include <complex>

class StateSpaceResponse {
public:
    enum class Path { None, Modal, Hessenberg, Direct };

    /// Y(s) for the given model. Cheap O(n^2) check that the model is unchanged.
    Eigen::MatrixXcd evaluate(const Eigen::MatrixXd& A, const Eigen::MatrixXd& B,
        const Eigen::MatrixXd& C, const Eigen::MatrixXd& D, std::complex<double> s);

    /// Direct LU solve, no caching (reference path).
    static Eigen::MatrixXcd direct(const Eigen::MatrixXd& A, const Eigen::MatrixXd& B,
        const Eigen::MatrixXd& C, const Eigen::MatrixXd& D, std::complex<double> s);

    Path path() const { return path_; }

private:
    bool sameModel(const Eigen::MatrixXd& A, const Eigen::MatrixXd& B,
        const Eigen::MatrixXd& C, const Eigen::MatrixXd& D) const;
    void prepare(const Eigen::MatrixXd& A, const Eigen::MatrixXd& B,
        const Eigen::MatrixXd& C, const Eigen::MatrixXd& D);
    bool prepareModal();
    bool prepareHessenberg();
    Eigen::MatrixXcd evalModal(std::complex<double> s) const;
    Eigen::MatrixXcd evalHessenberg(std::complex<double> s);
    bool selfTest(Path p);

    bool prepared_ = false;
    Path path_ = Path::None;
    Eigen::MatrixXd A_, B_, C_, D_;
    Eigen::MatrixXcd Dc_;                  ///< complex D
    // modal
    Eigen::VectorXcd lambda_;              ///< eigenvalues of A
    Eigen::MatrixXcd CV_;                  ///< C V    (p x n)
    Eigen::MatrixXcd WB_;                  ///< V^-1 B (n x m)
    // Hessenberg
    Eigen::MatrixXcd Hc_;                  ///< Hessenberg form of the balanced A
    Eigen::MatrixXcd QtB_;                 ///< Q^T S^-1 B
    Eigen::MatrixXcd CQ_;                  ///< C S Q
};
