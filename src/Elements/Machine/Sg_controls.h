#pragma once
/**
 * @file Sg_controls.h
 * @brief Controls of the synchronous generator in one class: exciter, governor and
 * power system stabiliser, as the MMC keeps its controllers.
 *
 * The generator (Generator.h) keeps the machine (stator, rotor windings, mechanics) and hands
 * the control states to SgControls: their layout in the state vector, the right-hand side, the
 * equilibrium (states and references that hold the machine's operating point) and the labels.
 * Every block is selected by its "type":
 *
 *  exciter   "none"  constant field voltage (input Vref is Efd)
 *            "st1a"  static exciter: TR, lead-lag TC/TB, KA/(1+sTA), Efd limits (IEEE 421.5 ST1A
 *                    without KC, KF)
 *            "sexs"  simplified excitation system (PSS/E SEXS): lead-lag TC/TB (TA/TB of PSS/E),
 *                    K = KA, 1/(1+sTE), Efd limits; optional TR
 *            "ac1a"  IEEE 421.5 AC1A: TR, lead-lag TC/TB, KA/(1+sTA) with VA limits, VR limits,
 *                    alternator 1/(sTE) with KE, saturation SE(VE) from (E1, SE1), (E2, SE2),
 *                    demagnetisation KD·IFD, rectifier regulation FEX(KC·IFD/VE), rate feedback
 *                    sKF/(1+sTF)
 *  governor  "none"  constant mechanical torque (input Pref is Tm)
 *            "tgov1" steam: droop R, valve T1 with limits, reheat lead-lag T2/T3, damping Dt
 *            "hygov" hydro (PSS/E HYGOV): droop R on the gate, temporary droop r with Tr, filter Tf,
 *                    gate servo Tg with rate limit Velm and Gmin/Gmax, water column Tw, turbine
 *                    At·h·(q − qNL) − Dturb·g·Δω
 *  pss       "none"
 *            "pss2b" dual input (IEEE 421.5 PSS2B), integral of accelerating power: speed through the washouts
 *                    Tw1, Tw2 and the lag T6; electrical power through the washouts Tw3, Tw4 and Ks2/(1+sT7)
 *                    (Ks2 = T7/(2H)); their sum (power path times Ks3) through the ramp-tracking filter
 *                    [(1+sT8)/(1+sT9)^M]^N, less the power path, times Ks1, then the lead-lags T1/T2, T3/T4
 *                    and T10/T11 and the output limits. A time constant of 0 removes its block (Tw1, Tw3, T7
 *                    are needed). The power input is the air-gap power (terminal power plus stator loss).
 *            "pss1a" speed input: Ks, washout Tw, lead-lags T1/T2 and T3/T4, output limits;
 *                    the output adds to the exciter's summing junction (any exciter but "none")
 *
 * All quantities per unit on the machine rating; Efd and IFD in the non-reciprocal exciter base
 * (1 pu Efd = rated open-circuit voltage on the air-gap line; at steady state IFD = Efd).
 */
#include <Eigen/Dense>

#include <string>
#include <vector>

struct SgExciterData {
    std::string type = "none";   ///< "none", "st1a", "sexs" or "ac1a"
    double TR = 0.02, KA = 200.0, TA = 0.02, TC = 1.0, TB = 10.0;
    /// Smoothing of the terminal voltage before the exciter's TR (s), 0 = none. PSCAD's
    /// synchronous machine passes Vt through its own Ts (0.02 s) before the exciter.
    double TS = 0.0;
    double Efd_max = 6.0, Efd_min = -5.0;   ///< st1a, sexs
    double TE = 0.8;                        ///< sexs: exciter time constant; ac1a: alternator time constant
    // ac1a
    double VA_max = 14.5, VA_min = -14.5, VR_max = 6.03, VR_min = -5.43;
    double KE = 1.0, KF = 0.03, TF = 1.0, KC = 0.2, KD = 0.38;
    double E1 = 4.18, SE1 = 0.1, E2 = 3.14, SE2 = 0.03;
};

struct SgGovernorData {
    std::string type = "none";   ///< "none", "tgov1" or "hygov"
    double R = 0.05, T1 = 0.5, T2 = 3.0, T3 = 10.0;
    double Vmax = 1.1, Vmin = 0.0, Dt = 0.0;   ///< tgov1
    // hygov
    double r = 0.5, Tr = 5.0, Tf = 0.05, Tg = 0.5, Velm = 0.2, Gmax = 1.0, Gmin = 0.0;
    double Tw = 1.25, At = 1.2, Dturb = 0.5, qNL = 0.08;
};

struct SgPssData {
    std::string type = "none";   ///< "none", "pss1a" or "pss2b"
    double Ks = 10.0, Tw = 10.0, T1 = 0.15, T2 = 0.03, T3 = 0.15, T4 = 0.03;
    double Vs_max = 0.1, Vs_min = -0.1;
    // pss2b (T1..T4 and the limits as above)
    double Ks1 = 10.0, Ks2 = 0.2, Ks3 = 1.0;
    double Tw1 = 2.0, Tw2 = 2.0, Tw3 = 2.0, Tw4 = 0.0, T6 = 0.0, T7 = 2.0;
    double T8 = 0.5, T9 = 0.1, T10 = 0.0, T11 = 0.0;
    int M = 5, N = 1;
};

class SgControls {
public:
    SgControls() = default;
    SgControls(const SgExciterData& exciter, const SgGovernorData& governor, const SgPssData& pss);

    /// Parameter checks; throws std::invalid_argument naming @p who.
    void validate(const std::string& who) const;
    /// Places the control states from index @p first on; returns the next free index.
    int layout(int first);
    /// Writes the labels of the control states into @p labels (sized by the caller).
    void labels(std::vector<std::string>& labels) const;

    struct Inputs {
        double vt = 1.0;     ///< terminal voltage magnitude (pu)
        double vref = 1.0;   ///< exciter reference (or Efd without exciter)
        double pref = 1.0;   ///< governor reference (or Tm without governor)
        double w = 1.0;      ///< rotor speed (pu)
        double ifd = 1.0;    ///< field current, exciter base (pu)
        double pe = 0.0;     ///< air-gap electrical power (pu), input of the pss2b
    };
    struct Outputs { double efd = 0.0, tm = 0.0, vs = 0.0; };
    /// Control dynamics: writes the derivatives of the control states into @p F, returns Efd, Tm.
    Outputs evaluate(const Eigen::VectorXd& x, const Inputs& in, Eigen::VectorXd& F) const;

    /// Equilibrium: control states in @p x and the references that hold @p efd0, @p pm0 at terminal
    /// voltage @p vt and field current @p ifd0 (speed 1 pu). Messages about limits go to std::cerr.
    void initialize(double efd0, double pm0, double vt, double ifd0, Eigen::VectorXd& x,
                    double& vref, double& pref, const std::string& who) const;

    /// Step of the governor reference (input Pref) that moves the steady-state mechanical power by @p dPm (pu) at
    /// rated speed: dPm for "none" (torque) and "tgov1" (power reference); for "hygov" the reference is the speed
    /// reference R * gate and Pm = At (gate - qNL), so the step is R * dPm / At.
    double referenceStep(double dPm) const { return gov_.type == "hygov" ? gov_.R * dPm / gov_.At : dPm; }

    bool hasExciter() const { return ex_.type != "none"; }
    bool hasGovernor() const { return gov_.type != "none"; }
    bool hasPss() const { return pss_.type != "none"; }
    const SgExciterData& exciter() const { return ex_; }
    const SgGovernorData& governor() const { return gov_; }
    const SgPssData& pss() const { return pss_; }

    /// AC1A rectifier regulation FEX(IN) (IEEE 421.5), exposed for tests.
    static double fex(double in);
    /// Exciter saturation SE(VE) = B (VE - A)^2 / VE through (E1, SE1), (E2, SE2); 0 without data.
    double saturation(double ve) const;

private:
    SgExciterData ex_;
    SgGovernorData gov_;
    SgPssData pss_;
    // state indices (-1: not present)
    int vm_ = -1, ll_ = -1, va_ = -1, ve_ = -1, vf_ = -1, efd_ = -1;   // exciter
    int ts_ = -1;                                                       // exciter: terminal-voltage smoothing TS (last state)
    int g1_ = -1, g2_ = -1, g3_ = -1, g4_ = -1;                        // governor
    int pw_ = -1, p1_ = -1, p2_ = -1;                                  // pss
    int pb_ = -1, pbn_ = 0, pbp_ = -1, p3_ = -1;                       // pss2b: first state, count, power washout, third lead-lag
    double satA_ = 0.0, satB_ = 0.0;
    double pssOutput(const Eigen::VectorXd& x, double w, double pe, Eigen::VectorXd& F) const;
};
