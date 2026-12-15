#ifndef HARMONY_ELEMENTS_RES_PV_PLANT_H
#define HARMONY_ELEMENTS_RES_PV_PLANT_H

/**
 * One PV plant. Controller packing matches MMC: enable, type 0, Kp, Ki, nref, refs.
 * decoupling is only 0 or 1. Exactly one of boost_power and boost_voltage.
 * pll and occ are required. Pref, Qref and Vdc in plant_params are the setpoints.
 *
 * plant_params, 22 values (24 adds Rsr, Rsh):
 *   Pref, Qref, Ns, Np, n, Isc, Io, Cpv, Vdc, Lboost, Cdc, L1, R1, Cf, Rc, L2,
 *   Vll_rms, f_Hz, theta, tau_boost, Dmax, k_ff
 * tau_boost > 0: boost PI uses the filtered DC-link power (PSCAD); tau_boost = 0: v_pv*i_L.
 * Source 2 uses 35 or 36 values: the same first 22, then
 *   Nseries, Nparallel, Ncells, Voc, Isc, Vmpp, Impp, CT_Isc_%, CT_Voc_%,
 *   Tnoct_C, Gnoct, Vocnoct, Tcell_C [, G [, diode_ideality]]
 * diode_ideality (37th value, needs G): ideality factor per cell, as set in the PSCAD array (1.4);
 * Rs and Rsh are then fitted to the datasheet for this factor. 0 or absent: the factor is searched too.
 */

#include "RES_base.h"
#include "Elements/Converter/GridConverterCore.h"
#include "Control/Controller/ProportionalIntegral_controller.h"
#include "Solver/Helper_Functions/StateSpace_response.h"

#include <map>
#include <memory>
#include <string>
#include <vector>

#include <complex>

inline constexpr double kPvElectronCharge = 1.602176634e-19;
inline constexpr double kPvBoltzmann = 1.380649e-23;

struct PVarrayParameters {
    double Ns = 1.0;
    double Np = 1.0;
    double n = 1.5;
    double Isc_ref = 8.0;
    double Io_ref = 1e-10;
    double alpha_T = 0.0;
    double Eg = 1.12;
    double Tc = 298.15;
    double Tc_ref = 298.15;
    double G = 1000.0;
    double G_ref = 1000.0;
    double Rsr = 0.0;
    double Rsh = 0.0;
    // PSCAD Source 2 module data; voltages V, currents A, temperatures K.
    bool datasheet = false;
    double modules_series = 1, modules_parallel = 1;
    double Voc = 32.9, Isc = 8.21, Vmpp = 26.3, Impp = 7.61;
    double cells = 54, Tnoct = 318.15, Gnoct = 800, Vocnoct = 30.7;
    double ct_isc = 0.05, ct_voc = -0.29; // percent/K
    double voc_log_coefficient = 0; // fitted from NOCT
    double ideality_cell = 0;       // diode ideality factor per cell; 0 = fitted together with Rs, Rsh

};

class PVarray {
public:
    explicit PVarray(const PVarrayParameters& parameters);
    const PVarrayParameters& parameters() const { return p_; }
    double photoCurrent() const;
    double saturationCurrent() const;
    double terminalCurrent(double voltage) const;
    double incrementalConductance(double voltage) const;
    double dCurrentDVoltage(double voltage) const { return -incrementalConductance(voltage); }
    double openCircuitVoltage() const;
    double voltageForPower(double power) const;

private:
    PVarrayParameters p_;
    void fitDatasheet();
    double datasheetIsc() const;
    double datasheetVoc() const;
};

struct PVplantParameters {
    PVarrayParameters pv;
    double C_pv = 1e-3;
    double L_boost = 1e-3;
    double C_dc = 5e-3;
    double Vdc_ref = 800.0;
    double Pref = 1e4;
    double Qref = 0.0;
    double Dmax = 0.95;
    double kp_boost = 1e-5;
    double ki_boost = 1e-3;
    double tau_boost = 0.0;
    double L1 = 200e-6;
    double R1 = 0.01;
    double Cf = 50e-6;
    double Rc = 0.2;
    double L2 = 0.0;
    double Vm = 187.794;
    double theta = 0.0;
    double omega = 2.0 * 3.14159265358979323846 * 50.0;
    double kp_dc = 0.5;
    double ki_dc = 40.0;
    double kp_q = 1e-4;
    double ki_q = 1e-2;
    double kp_i = 0.5;
    double ki_i = 80.0;
    double kp_pll = 10.0;
    double ki_pll = 200.0;
    double k_ff = 0.0;
    bool q_loop = true;
    bool vdc_loop = true;
    bool power_boost = true;
    bool decoupling = true;
};

class PVplant : public RES_base {
public:
    PVplant(const std::string& symbol, const std::string& location,
        const std::vector<double>& plant_params,
        const std::vector<double>& controller_params);

    const std::vector<std::string> controller_list = {
        "pll", "dc_voltage", "boost_power", "boost_voltage", "reactive_power", "occ", "decoupling"
    };

    const PVplantParameters& parameters() const { return p_; }
    double ratedPower() const { return p_.Pref; }
    double nominalPeakVoltage() const override { return vm_nominal_; }
    void update_operating_point(double Vm, double theta, double Pac, double Qac, double Vdc, double Pdc) override;
    const PVarray& pvArray() const { return array_; }
    int numberOfStates() const { return layout_.n; }

    void solveEquilibrium() override;
    Eigen::MatrixXd computeStateDerivatives(const Eigen::VectorXd& x, const Eigen::VectorXd& u);
    void computeABCD() override;
    std::vector<std::vector<std::complex<double>>> compute_y_parameters(double frequency) override;
    std::vector<std::vector<std::complex<double>>> admittanceBlock(double frequency) const;

    const Eigen::VectorXd& operatingInput() const { return operating_input_; }
    int pvVoltageIndex() const { return layout_.v_pv; }
    int boostCurrentIndex() const { return layout_.i_L; }

    struct OperatingPoint {
        double v_pv = 0.0;
        double i_array = 0.0;
        double duty = 0.0;
        double g_pv = 0.0;
        double p_conv = 0.0;
        double q_pcc = 0.0;
        double i2d = 0.0;
        double i2q = 0.0;
        double i1d = 0.0;
        double i1q = 0.0;
        double vsd = 0.0;
        double vsq = 0.0;
    };
    const OperatingPoint& operatingPoint() const { return point_; }
    void printElementValues() override;

protected:
    Eigen::VectorXd resEvaluate(const Eigen::VectorXd& x, const Eigen::VectorXd& u, Eigen::Vector2d* port) override {
        return evaluate(x, u, port);
    }
    double resOmega() const override { return p_.omega; }
    void resSetpoint(double& P, double& Q) const override { P = p_.Pref; Q = p_.Qref; }
    bool resSetReference(const std::string& quantity, double value) override {
        if (quantity == "P") return setPowerReference(value);
        if (quantity == "Q") { p_.Qref = value; if (controls_.count("reactive_power")) controls_.at("reactive_power")->setReference({ value }); return true; }
        return false;
    }
    /// Boost in power control: the reference itself; in voltage control: the array voltage that gives P.
    bool setPowerReference(double P);
    bool resReference(const std::string& quantity, double& value) const override {
        if (quantity == "P") { value = p_.Pref; return true; }
        if (quantity == "Q") { value = p_.Qref; return true; }
        return false;
    }

private:
    struct Layout {
        int v_pv = 0;
        int i_L = 1;
        int xi_b = 2;
        int p_f = -1;
        int v_dc = 3;
        int xi_v = -1;
        int xi_q = -1;
        int xi_id = 6;
        int xi_iq = 7;
        int xi_pll = 8;
        int theta = 9;
        int i1d = 10;
        int i1q = 11;
        int vcd = 12;
        int vcq = 13;
        int i2d = -1;
        int i2q = -1;
        int n = 0;
    };
    void readPlant(const std::vector<double>& plant_params);
    void initController(const std::vector<double>& controller_params);
    void buildLayout();
    void resStateNames(std::vector<std::string>& names) const override;
    int resStateCount() const override { return layout_.n; }
    /// Grid-side converter on the shared core (PLL, DC-voltage and Q loops, current loop, LCL plant).
    void configureCore();
    void validate() const;
    Eigen::VectorXd evaluate(const Eigen::VectorXd& x, const Eigen::VectorXd& u, Eigen::Vector2d* port);

    PVplantParameters p_;
    gsc::GridConverterCore core_;
    double vm_nominal_ = 0.0;
    PVarray array_;
    double id_hold_ = 0.0;
    double iq_hold_ = 0.0;
    Layout layout_;
    OperatingPoint point_;
};

#endif
