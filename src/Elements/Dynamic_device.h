#ifndef DYNAMIC_DEVICE_H
#define DYNAMIC_DEVICE_H

/**
 * @file Dynamic_device.h
 * @brief Base class of the devices with a nonlinear state-space model: converters, renewable plants, machines.
 */

#include "Elements/Element.h"
#include "Control/Controller/Controller.h"
#include "Solver/Helper_Functions/StateSpace_response.h"

#include <complex>
#include <map>
#include <memory>
#include <string>
#include <vector>

/**
 * @class DynamicDevice
 * @brief A device described by dx/dt = f(x, u): an operating point, its equilibrium, the linearisation (A, B, C, D)
 * and the eigen analysis of A.
 *
 * Every device solves its own equilibrium and forms its own linearisation (the algorithms differ); the storage, the
 * eigen and participation analysis, the state labels and the frequency response of (A, B, C, D) are shared.
 */
class DynamicDevice : public Element {
public:
	using Element::Element;
	~DynamicDevice() override = default;

	/// Equilibrium at the operating point (stored in equilibrium_ and operating_input_).
	virtual void solveEquilibrium() = 0;
	/// Linearisation at the stored equilibrium (A_, B_, C_, D_).
	virtual void computeABCD() = 0;

	const Eigen::MatrixXd& getA() const { return A_; }
	const Eigen::MatrixXd& getB() const { return B_; }
	const Eigen::MatrixXd& getC() const { return C_; }
	const Eigen::MatrixXd& getD() const { return D_; }
	const Eigen::VectorXd& getEquilibriumState() const { return equilibrium_; }
	const Eigen::VectorXd& getOperatingInput() const { return operating_input_; }

	/**
	 * @brief Participation factors of the modes of @p A: P(i, j) = |v_ij w_ji| (right and left eigenvectors of the
	 * balanced eigen decomposition), each mode's column normalised to sum 1.
	 */
	static Eigen::MatrixXd participationFactors(const Eigen::MatrixXd& A);

	/// Names of the states of A, in the order of the state vector (default x1 ... xn).
	virtual std::vector<std::string> stateLabels() const;

	/// Prints whether every eigenvalue of A has a negative real part.
	void checkStability() const;
	void printEigenvalues() const;
	void plotEigenvalues() override;
	void plotParticipationFactors() override;

	// --- Linearisation about a periodic operating point (Dynamic_device_hss.cpp) ------------------------------
	/// True for the devices that supply the hss... hooks (MMC, 2LC, the plants).
	virtual bool supportsPeriodicLinearisation() const { return false; }
	/// 100 Hz component of the terminal voltage at the operating point (the negative-sequence fundamental seen in
	/// the dq frame): v_d(t) = v_d0 + Re{Ud e^{j 2 w0 t}}, v_q(t) = v_q0 + Re{Uq e^{j 2 w0 t}}, at the device's bus in
	/// the dq frame of compute_y_parameters (V peak). Zero is the balanced operating point. @p Udc: the same
	/// component of a converter's DC voltage (V), v_dc(t) = v_dc0 + Re{Udc e^{j 2 w0 t}}.
	void setPeriodicInput(std::complex<double> Ud, std::complex<double> Uq, std::complex<double> Udc = 0.0) {
		hss_Ud_ = Ud; hss_Uq_ = Uq; hss_Udc_ = Udc; hss_A_.clear();
	}
	/// Mean and 100 Hz phasor (y = mean + Re{Y e^{j 2 w0 t}}) of the port currents along the periodic orbit, rows
	/// and conventions of compute_y_parameters ([dc, d, q] of a converter, [d, q] of a plant). Needs
	/// solvePeriodicOrbit().
	void periodicPortCurrent(Eigen::VectorXd& mean, Eigen::VectorXcd& phasor);
	/// Mean terminal voltage (d, q) at the operating point, the frame of setPeriodicInput.
	Eigen::Vector2d periodicMeanVoltage() const;
	/// Periodic steady state x0(t) of the state equations for that input (period pi / w0) by harmonic balance at
	/// @p points instants (odd); needs solveEquilibrium(). Returns the Newton iterations used; throws if not converged.
	int solvePeriodicOrbit(int points = 17);
	/// Fourier coefficients A_m, B_m, C_m, D_m (m = -4..4, in units of 2 w0) of the linearisation along x0(t).
	void computePeriodicJacobians();
	/// Harmonic transfer function at @p frequency for the harmonics k = -order..order of 2 w0: p (2 order + 1)
	/// square with p the size of compute_y_parameters, block (k, l) = output at w + 2 k w0 per input at
	/// w + 2 l w0, k and l ascending; the conventions of compute_y_parameters. With a zero periodic input, block
	/// (0, 0) is compute_y_parameters and the blocks off the diagonal are zero.
	Eigen::MatrixXcd compute_y_parameters_hss(double frequency, int order = 1) const;
	/// State (rows) at the collocation instants t_n = n pi / (w0 N) (columns).
	const Eigen::MatrixXd& periodicOrbit() const { return hss_orbit_; }
	/// Size of the last step of the periodic-orbit solve (set by Dynamic_device_hss.cpp).
	double periodicOrbitStep() const { return hss_orbit_step_; }
	/// True once computePeriodicJacobians() has run for the present periodic input.
	bool hasPeriodicLinearisation() const { return !hss_A_.empty(); }
	/// Largest order of compute_y_parameters_hss.
	static int hssMaxOrder() { return HSS_M / 2; }
	/// Number of eigenvalues of the lifted state matrix (bands -order..order) in the right half plane: the
	/// open-loop poles of compute_y_parameters_hss(f, order). order < 0: of the model about the equilibrium.
	int periodicRhpPoles(int order) const;
	/// Frobenius norms of A_m, m = 0..4.
	std::vector<double> periodicJacobianNorms() const;

protected:
	struct Linearisation { Eigen::MatrixXd A, B, C, D; };
	/// Input of the state equations at the balanced operating point.
	virtual Eigen::VectorXd hssMeanInput() const { return operating_input_; }
	/// Adds the terminal-voltage ripple (vd, vq: V at the bus, the dq frame of compute_y_parameters) to the input.
	virtual void hssAddRipple(Eigen::VectorXd& u, double vd, double vq) const;
	/// Adds a DC-voltage ripple (V) to the input; a device without a DC port has none.
	virtual void hssAddDcRipple(Eigen::VectorXd& u, double vdc) const { (void)u; (void)vdc; }
	/// State derivative f(x, u).
	virtual Eigen::VectorXd hssDerivative(const Eigen::VectorXd& x, const Eigen::VectorXd& u);
	/// Port currents g(x, u), rows and conventions of compute_y_parameters.
	virtual Eigen::VectorXd hssOutput(const Eigen::VectorXd& x, const Eigen::VectorXd& u);
	/// Capacitance C at the bus whose current C dv/dt hssToPorts takes off the AC port current (F); 0 for none.
	virtual double hssPortCapacitance() const { return 0.0; }
	/// A, B (and with @p outputs C, D) at (x, u), by the rule of the device's computeABCD.
	virtual Linearisation hssLinearise(const Eigen::VectorXd& x, const Eigen::VectorXd& u, bool outputs);
	/// Nominal angular frequency w0.
	virtual double hssOmega() const { return 0.0; }
	/// Held while Jacobians are formed along the orbit (e.g. latched anti-windup decisions).
	virtual std::shared_ptr<void> hssGuard(const Eigen::VectorXd& u0) { (void)u0; return nullptr; }
	/// Model outputs per model inputs (blocks of the lifted transfer at s) -> the conventions of compute_y_parameters.
	virtual Eigen::MatrixXcd hssToPorts(Eigen::MatrixXcd H, int order, std::complex<double> s) const { (void)order; (void)s; return H; }

	std::complex<double> hss_Ud_ = 0.0, hss_Uq_ = 0.0, hss_Udc_ = 0.0;
	Eigen::MatrixXd hss_orbit_;                                     ///< n x N
	double hss_orbit_step_ = 0.0;                                   ///< last step of the orbit solve
	std::vector<Eigen::MatrixXcd> hss_A_, hss_B_, hss_C_, hss_D_;   ///< index m + HSS_M, m = -HSS_M..HSS_M
	static constexpr int HSS_M = 4;
	Eigen::VectorXd hssInput(int n, int N) const;

	/// Noun used in plot titles ("Converter", "Plant", ...).
	virtual std::string deviceKind() const { return "device"; }

	Eigen::MatrixXd A_, B_, C_, D_;      ///< linearisation at the equilibrium
	StateSpaceResponse ss_response_;     ///< cached frequency response of (A, B, C, D)
	Eigen::VectorXd equilibrium_;        ///< equilibrium state
	Eigen::VectorXd operating_input_;    ///< input at the equilibrium (non-empty: a set operating point)
	std::map<std::string, std::unique_ptr<Controller>> controls_;   ///< named controllers
};

#endif // DYNAMIC_DEVICE_H
