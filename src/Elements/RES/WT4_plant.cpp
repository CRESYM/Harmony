/**
 * @file WT4_plant.cpp
 * @brief Averaged PSCAD type-4 plant: turbine, shaft, PMSG, and both converters.
 *
 * Cp is the GE 4th-order polynomial PSCAD cites (Clark, Miller, Sanchez-Gasca).
 * Pitch is in degrees. Current orders use the PSCAD q-axis priority limiter.
 * The modulation ceiling is 1.15 pu of the peak phase voltage. AC voltage is
 * the measured magnitude. The LVRT lookup and the chopper hysteresis
 * thresholds are not in the extracted text.
 */
#include "WT4_plant.h"
#include "Control/Controller/Controller_slot.h"

#include "Solver/Helper_Functions/Differential_equations.h"

#include <Eigen/Dense>
#include <algorithm>
#include <cmath>
#include <complex>
#include <iostream>
#include <sstream>
#include <stdexcept>

using namespace std;
using namespace std::complex_literals;
using namespace Eigen;

namespace {

constexpr double kCpFloor = -0.05;
constexpr double kLvrtBreak = 0.9;

// alpha[i][j] multiplies pitch^i * lambda^j.
constexpr double kCp[5][5] = {
    { -4.1909e-01,  2.1808e-01, -1.2406e-02, -1.3365e-04,  1.1524e-05 },
    { -6.7606e-02,  6.0405e-02, -1.3934e-02,  1.0683e-03, -2.3895e-05 },
    {  1.5727e-02, -1.0996e-02,  2.1495e-03, -1.4855e-04,  2.7937e-06 },
    { -8.6018e-04,  5.7051e-04, -1.0479e-04,  5.9924e-06, -8.9194e-08 },
    {  1.4787e-05, -9.4839e-06,  1.6167e-06, -7.1535e-08,  4.9686e-10 }
};

void toControl(double theta, double xd, double xq, double& cd, double& cq) {
    const double c = std::cos(theta), s = std::sin(theta);
    cd = c * xd + s * xq;
    cq = -s * xd + c * xq;
}

void toGrid(double theta, double cd, double cq, double& xd, double& xq) {
    const double c = std::cos(theta), s = std::sin(theta);
    xd = c * cd - s * cq;
    xq = s * cd + c * cq;
}

double clamp(double x, double lo, double hi) {
    return std::max(lo, std::min(hi, x));
}

void limitDisc(double& d, double& q, double limit) {
    const double mag = std::hypot(d, q);
    if (limit > 0.0 && mag > limit) {
        const double scale = limit / mag;
        d *= scale;
        q *= scale;
    }
}

// PSCAD ILimPriority = 0: keep iq, then give id whatever room remains.
void limitPriority(double& d, double& q, double limit) {
    if (!(limit > 0.0))
        return;
    q = clamp(q, -limit, limit);
    const double room = std::sqrt(std::max(0.0, limit * limit - q * q));
    d = clamp(d, -room, room);
}

double cpGE(double lambda, double pitch_deg) {
    double cp = 0.0;
    double pitch_pow = 1.0;
    for (int i = 0; i < 5; ++i) {
        double lambda_pow = 1.0;
        for (int j = 0; j < 5; ++j) {
            cp += kCp[i][j] * pitch_pow * lambda_pow;
            lambda_pow *= lambda;
        }
        pitch_pow *= pitch_deg;
    }
    return std::max(cp, kCpFloor);
}

double lvrtFactor(double v_pu) {
    if (v_pu >= kLvrtBreak)
        return 1.0;
    if (v_pu <= 0.0)
        return 0.0;
    return v_pu / kLvrtBreak;
}

bool windInRange(const WT4plantParameters& p) {
    return p.v_wind >= p.v_cutin && p.v_wind <= p.v_cutout;
}

// s, follow-up time of the rate-limited pitch angle. PSCAD's rate limiter has no lag below its rate; a longer
// follow-up delays the pitch and takes damping from the 0.156 Hz pitch-speed mode (10 ms: 1.29 % against PSCAD's
// 1.71 %). With 1 ms the mode is 0.1558 Hz, 1.72 %.
constexpr double kPitchFollow = 0.001;

double mechanicalPower(const WT4plantParameters& p, double omega_m, double pitch_deg) {
    if (!windInRange(p) || p.v_wind <= 0.0 || omega_m <= 0.0)
        return 0.0;
    const double lambda = omega_m * p.radius / p.v_wind;
    const double cp = cpGE(lambda, pitch_deg);
    return 0.5 * p.rho * kPi * p.radius * p.radius * p.v_wind * p.v_wind * p.v_wind * cp;
}

struct MachineVoltage {
    double vmd;
    double vmq;
    double vt;
    double p_dc;
};

double machineLd(const WT4plantParameters& p) { return p.Ls; }
double machineLq(const WT4plantParameters& p) { return (p.Lq > 0.0) ? p.Lq : p.Ls; }

// Steady (speed) voltages of machine + reactor at the converter (vmd, vmq) and the machine terminal voltage
// magnitude vt (before the reactor), with saliency: L_d = Ls, L_q = Lq.
MachineVoltage machineVoltage(const WT4plantParameters& p, double isd, double isq, double we) {
    MachineVoltage m;
    const double Ldt = machineLd(p) + p.L_mr;
    const double Lqt = machineLq(p) + p.L_mr;
    m.vmd = p.Rs * isd - we * Lqt * isq;
    m.vmq = p.Rs * isq + we * Ldt * isd + we * p.psi;
    const double vtd = p.Rs * isd - we * machineLq(p) * isq;
    const double vtq = p.Rs * isq + we * machineLd(p) * isd + we * p.psi;
    m.vt = std::hypot(vtd, vtq);
    m.p_dc = -1.5 * (m.vmd * isd + m.vmq * isq);
    return m;
}

double electricalTorque(const WT4plantParameters& p, double isd, double isq) {
    return 1.5 * p.pole_pairs * (p.psi * isq + (machineLd(p) - machineLq(p)) * isd * isq);
}

}

WT4plant::WT4plant(const std::string& symbol, const std::string& location,
    const std::vector<double>& plant_params, const std::vector<double>& controller_params,
    const std::vector<double>& filter_params)
    : RES_base(symbol, location) {
    readPlant(plant_params);
    vm_nominal_ = p_.Vm;
    s_rated_ = p_.S_rated > 0.0 ? p_.S_rated : std::max(std::hypot(p_.Pref, p_.Qref), 1.0);
    initController(controller_params);
    readFilters(filter_params);
    validate();
    buildLayout();
    configureCore();
    Y_matrix.resize(2, 2);
}

void WT4plant::configureCore() {
    using GC = gsc::GridConverterCore;
    GC::Plant pl;
    pl.omega = p_.omega;
    pl.L1 = p_.Lf; pl.R1 = p_.Rf;
    if (p_.damper) { pl.Rd = p_.Rdamp; pl.Ld = p_.Ldamp; pl.Cd = p_.Cdamp; }
    pl.Ct = p_.Cf;   // s C_f v is stamped in the network / added to Y
    GC::Layout lo;
    lo.i1 = layout_.i_gd; lo.vcd = layout_.v_cd; lo.ild = layout_.i_dd;
    lo.xi_pll = layout_.xi_pll; lo.theta = layout_.theta;
    lo.xi_d = layout_.xi_v; lo.xi_q = layout_.xi_q; lo.xi_vac = layout_.xi_vac; lo.xi_occ = layout_.xi_id;
    GC::Control c;
    c.pll = controls_.at("pll").get();
    c.occ = controls_.at("occ").get();
    c.dloop = GC::DLoop::DcVoltage;
    c.d = controls_.at("dc_voltage").get();
    if (layout_.xi_vac >= 0) c.vac = controls_.at("ac_voltage").get();
    if (layout_.xi_q >= 0) c.q = controls_.at("reactive_power").get();
    c.qloop = (layout_.xi_vac >= 0 && layout_.xi_q >= 0) ? GC::QLoop::PowerAndVoltage
        : layout_.xi_vac >= 0 ? GC::QLoop::AcVoltage : layout_.xi_q >= 0 ? GC::QLoop::Power : GC::QLoop::Hold;
    c.iq_hold = iq_hold_;
    c.q_base = p_.Qref;
    c.decoupling = p_.decoupling;
    c.decoupling_pll = false;   // PSCAD: omega0 L_f
    c.k_ff = p_.k_ff;
    c.i_limit = currentLimit();
    c.v_limit = voltageLimit();
    core_.configure(pl, lo, c);
    if (!p_.msc_vo)
        return;
    // msc_mode 1 (PSCAD Machine_Side_Ctrl): the same converter in the rotor frame. Plant: reactor L_mr and the
    // filter damper; the terminal capacitor C_f_m and the machine stay with the plant. PLL on the terminal
    // voltage (angle from the rotor d axis), current loop on the stator current with its own q gains (msc_q),
    // decoupling at the nominal machine frequency. The outer loops (power, machine voltage) are the plant's.
    GC::Plant pm;
    pm.omega = p_.pole_pairs * p_.omega_m;
    pm.L1 = p_.L_mr;
    pm.R1 = p_.R_mr;
    if (p_.damper_m) { pm.Rd = p_.Rdamp_m; pm.Ld = p_.Ldamp_m; pm.Cd = p_.Cdamp_m; }
    GC::Layout lm;
    lm.i1 = layout_.i_rd; lm.vcd = layout_.v_mcd; lm.ild = layout_.i_mdd;
    lm.xi_pll = layout_.xi_mpll; lm.theta = layout_.phi_m; lm.xi_occ = layout_.xi_msd;
    msc_occ_ = std::make_unique<ProportionalIntegralController>("msc_occ",
        std::vector<double>{ p_.kp_m, p_.msc_q ? p_.kp_m_q : p_.kp_m },
        std::vector<double>{ p_.ki_m, p_.msc_q ? p_.ki_m_q : p_.ki_m }, std::vector<double>{ 0.0, 0.0 });
    controls_.at("pll_machine")->setReference({ 0.0 });
    GC::Control cm;
    cm.pll = controls_.at("pll_machine").get();
    cm.occ = msc_occ_.get();
    cm.decoupling = p_.decoupling;
    cm.decoupling_pll = false;
    cm.L_dec = p_.L_dec_m;
    cm.omega_nom = pm.omega;
    cm.i_limit = currentLimit();
    cm.v_limit = machineVoltageLimit();
    msc_core_.configure(pm, lm, cm);
}

void WT4plant::readPlant(const std::vector<double>& plant) {
    if (plant.size() < 33 || plant.size() > 54)
        throw std::invalid_argument("WT4 plant_params needs 33 values (up to 54 with the optional tail).");
    p_.Pref = plant[0];
    p_.Qref = plant[1];
    p_.Vm = plant[2] * std::sqrt(2.0 / 3.0);
    p_.omega = 2.0 * kPi * plant[3];
    p_.theta = plant[4];
    p_.Vdc = plant[5];
    p_.Rf = plant[6];
    p_.Lf = plant[7];
    p_.Rs = plant[8];
    p_.Ls = plant[9];
    p_.psi = plant[10];
    p_.pole_pairs = plant[11];
    p_.omega_m = plant[12];
    p_.Cdc = plant[13];
    p_.k_ff = plant[14];
    p_.radius = plant[15];
    p_.rho = plant[16];
    p_.v_wind = plant[17];
    p_.v_cutin = plant[18];
    p_.v_cutout = plant[19];
    p_.pitch_min = plant[20];
    p_.pitch_max = plant[21];
    p_.J = plant[22];
    p_.B = plant[23];
    p_.Cf = plant[24];
    p_.Rdamp = plant[25];
    p_.Ldamp = plant[26];
    p_.Cdamp = plant[27];
    p_.f_meas = plant[28];
    p_.R_chop = plant[29];
    p_.V_chop = plant[30];
    p_.i_max_pu = plant[31];
    p_.m_max_pu = plant[32];
    auto opt = [&](size_t k) { return (plant.size() > k) ? plant[k] : 0.0; };
    p_.Lq = opt(33);
    p_.L_mr = opt(34);
    p_.V_msc_max = opt(35);
    p_.i_feedback = opt(36) != 0.0;
    p_.L_ls = opt(37);
    p_.R_kd = opt(38);
    p_.L_kd = opt(39);
    p_.R_kq = opt(40);
    p_.L_kq = opt(41);
    p_.T_dc_source = opt(42);
    p_.msc_vo = opt(43) != 0.0;
    p_.Cf_m = opt(44);
    p_.Rdamp_m = opt(45);
    p_.Ldamp_m = opt(46);
    p_.Cdamp_m = opt(47);
    p_.L_dec_m = opt(48);
    p_.pitch_speed_gain = opt(49) != 0.0 ? opt(49) : 1.0;
    if (p_.pitch_speed_gain < 0.0)
        throw std::invalid_argument("WT4 pitch_speed_gain must be positive (0 or absent = 1).");
    p_.P_aero_max_pu = opt(50);
    p_.pitch_rate = opt(51);
    p_.R_mr = opt(52);
    p_.S_rated = opt(53);
    if (!(p_.S_rated >= 0.0))
        throw std::invalid_argument("WT4 S_rated_VA must be non-negative (0 = hypot(Pref, Qref)).");
    if (p_.R_mr < 0.0 || (p_.R_mr > 0.0 && !(opt(43) == 1.0)))
        throw std::invalid_argument("WT4 R_mr must be non-negative and needs msc_mode 1.");
    if (p_.P_aero_max_pu < 0.0 || p_.pitch_rate < 0.0)
        throw std::invalid_argument("WT4 P_aero_max_pu and pitch_rate_deg_s must be non-negative (0 = off).");
    p_.damper_m = p_.Ldamp_m > 0.0 && p_.Cdamp_m > 0.0;
    if (plant.size() > 43 && opt(43) != 0.0 && opt(43) != 1.0)
        throw std::invalid_argument("WT4 msc_mode must be 0 or 1.");
    p_.damper_kd = p_.R_kd > 0.0 && p_.L_kd > 0.0;
    p_.damper_kq = p_.R_kq > 0.0 && p_.L_kq > 0.0;
    p_.tau_meas = (p_.f_meas > 0.0) ? 1.0 / (2.0 * kPi * p_.f_meas) : 0.0;
    p_.damper = p_.Ldamp > 0.0 && p_.Cdamp > 0.0;
    p_.measure = p_.f_meas > 0.0;
}

void WT4plant::initController(const std::vector<double>& controller_params) {
    controls_.clear();
    p_.ac_voltage = false;
    p_.q_loop = false;
    p_.machine_voltage = false;
    p_.decoupling = false;
    p_.msc_q = false;
    p_.kp_mpll = 0.0;
    p_.ki_mpll = 0.0;
    for (int i = 0; i < static_cast<int>(controller_params.size());) {
        for (const auto& name : controller_list) {
            if (i >= static_cast<int>(controller_params.size()))
                break;
            if (name == "decoupling") {
                p_.decoupling = controller_params[i] != 0.0;
                i += 1;
                continue;
            }
            const ControllerSlot slot = readControllerSlot(controller_params, i, "WT4 " + name, false);
            if (!slot.on) continue;
            const std::vector<double>& values = slot.gains;
            controls_[name] = slot.make(name);
            if (name == "pll") {
                p_.kp_pll = values[0];
                p_.ki_pll = values[1];
                controls_[name]->setReference({ 0.0 });
            }
            else if (name == "dc_voltage") {
                p_.kp_dc = values[0];
                p_.ki_dc = values[1];
                controls_[name]->setReference({ p_.Vdc });
            }
            else if (name == "active_power") {
                p_.kp_p = values[0];
                p_.ki_p = values[1];
                controls_[name]->setReference({ p_.Pref });
            }
            else if (name == "ac_voltage") {
                p_.ac_voltage = true;
                p_.kp_v = values[0];
                p_.ki_v = values[1];
                controls_[name]->setReference({ p_.Vm });
            }
            else if (name == "reactive_power") {
                p_.q_loop = true;
                p_.kp_q = values[0];
                p_.ki_q = values[1];
                controls_[name]->setReference({ p_.Qref });
            }
            else if (name == "machine_voltage") {
                p_.machine_voltage = true;
                p_.kp_mv = values[0];
                p_.ki_mv = values[1];
                if (slot.refs.empty() || slot.refs[0] <= 0.0)
                    controls_[name]->setReference({ p_.Vm });
            }
            else if (name == "occ") {
                p_.kp_i = values[0];
                p_.ki_i = values[1];
            }
            else if (name == "msc") {
                p_.kp_m = values[0];
                p_.ki_m = values[1];
            }
            else if (name == "pitch") {
                p_.kp_pitch = values[0];
                p_.ki_pitch = values[1];
                controls_[name]->setReference({ 0.0 });
            }
            else if (name == "pll_machine") {   // msc_mode 1: rad/s per rad of angle error
                p_.kp_mpll = values[0];
                p_.ki_mpll = values[1];
            }
            else if (name == "msc_q") {         // msc_mode 1: q-axis current loop
                p_.msc_q = true;
                p_.kp_m_q = values[0];
                p_.ki_m_q = values[1];
            }
            else {
                throw std::invalid_argument("Unknown WT4 controller " + name);
            }
            // References come from the plant data (Pref, Qref, Vdc, Vll_rms); a non-zero JSON ref that differs is not used.
            const std::vector<double> used = controls_[name]->getReference();
            if (!slot.refs.empty() && !used.empty() && slot.refs[0] != 0.0
                && std::abs(slot.refs[0] - used[0]) > 1e-9 * std::max(1.0, std::abs(used[0])))
                std::cerr << "[WARN] WT4 " << element_symbol << ": controller '" << name << "' ref " << slot.refs[0]
                    << " is not used; the plant sets it to " << used[0] << " from its plant data." << std::endl;
        }
    }
    if (!controls_.count("pll") || !controls_.count("dc_voltage") || !controls_.count("active_power")
        || !controls_.count("occ") || !controls_.count("msc") || !controls_.count("pitch"))
        throw std::invalid_argument("WT4 plant requires pll, dc_voltage, active_power, occ, msc and pitch.");
}

void WT4plant::validate() const {
    if (p_.Lf <= 0.0 || p_.Ls <= 0.0 || p_.Cdc <= 0.0 || p_.J <= 0.0)
        throw std::invalid_argument("WT4 inductances, DC capacitance and inertia must be positive.");
    if (p_.Rf < 0.0 || p_.Rs < 0.0 || p_.B < 0.0 || p_.Cf < 0.0 || p_.Rdamp < 0.0 || p_.R_chop < 0.0)
        throw std::invalid_argument("WT4 resistances, damping, filter C and chopper R must be non-negative.");
    if ((p_.Ldamp > 0.0) != (p_.Cdamp > 0.0))
        throw std::invalid_argument("WT4 damper L and C are enabled together.");
    if (p_.Vdc <= 0.0 || p_.Vm <= 0.0 || p_.omega <= 0.0 || p_.omega_m <= 0.0)
        throw std::invalid_argument("WT4 Vdc, Vm, grid frequency and speed must be positive.");
    if (p_.psi <= 0.0 || p_.pole_pairs <= 0.0 || p_.radius <= 0.0 || p_.rho <= 0.0)
        throw std::invalid_argument("WT4 flux, pole pairs, radius and air density must be positive.");
    if (p_.v_cutout <= p_.v_cutin || p_.pitch_max <= p_.pitch_min)
        throw std::invalid_argument("WT4 wind and pitch limits must be increasing.");
    if (p_.f_meas < 0.0 || p_.V_chop < 0.0 || p_.i_max_pu <= 0.0 || p_.m_max_pu <= 0.0)
        throw std::invalid_argument("WT4 measurement frequency, chopper voltage and limits must be valid.");
    if (p_.k_ff != 0.0 && p_.k_ff != 1.0)
        throw std::invalid_argument("WT4 k_ff must be 0 or 1.");
    if (p_.ki_pll <= 0.0 || p_.ki_dc <= 0.0 || p_.ki_p <= 0.0 || p_.ki_i <= 0.0
        || p_.ki_m <= 0.0 || p_.ki_pitch <= 0.0)
        throw std::invalid_argument("WT4 PI integral gains must be positive.");
    if (p_.ac_voltage && p_.ki_v <= 0.0)
        throw std::invalid_argument("WT4 AC-voltage integral gain must be positive.");
    if (p_.q_loop && p_.ki_q <= 0.0)
        throw std::invalid_argument("WT4 reactive-power integral gain must be positive.");
    if (p_.machine_voltage && p_.ki_mv <= 0.0)
        throw std::invalid_argument("WT4 machine-voltage integral gain must be positive.");
    if (p_.Lq < 0.0 || p_.L_mr < 0.0 || p_.V_msc_max < 0.0)
        throw std::invalid_argument("WT4 Lq, L_mr and V_msc_max must be non-negative.");
    if (p_.i_feedback) {
        const MeasFilter& g = filt_[F_IG];
        if (modular_ && !(g.on && (g.shape == 0 || g.shape == 1)))
            throw std::invalid_argument("WT4 i_feedback 1 needs the grid_current filter (low-pass or high-reject).");
        if (!modular_ && p_.f_meas <= 0.0)
            throw std::invalid_argument("WT4 i_feedback 1 needs a measurement filter (f_meas > 0).");
    }
    if (!p_.msc_vo && filt_[F_MV].on && (filt_[F_MV].shape == 3 || filt_[F_MV].shape == 2))
        throw std::invalid_argument("WT4 machine_voltage filter cannot be a lead-lag or a moving average (input feed-through).");
    if (!p_.msc_vo && (filt_[F_MVQ].on || filt_[F_VMM].on || p_.msc_q || controls_.count("pll_machine")))
        throw std::invalid_argument("WT4 machine_voltage_q, machine_voltage_meter, msc_q and pll_machine need msc_mode 1.");
    if (p_.Cf_m < 0.0 || p_.Rdamp_m < 0.0 || p_.Ldamp_m < 0.0 || p_.Cdamp_m < 0.0 || p_.L_dec_m < 0.0)
        throw std::invalid_argument("WT4 machine-side filter values and L_dec_m must be non-negative.");
    if ((p_.Ldamp_m > 0.0) != (p_.Cdamp_m > 0.0) || (p_.damper_m && !(p_.Rdamp_m > 0.0)))
        throw std::invalid_argument("WT4 machine-side filter damper needs Rdamp_m, Ldamp_m and Cdamp_m together.");
    if (p_.msc_vo) {
        if (!(p_.Cf_m > 0.0) || !(p_.L_mr > 0.0))
            throw std::invalid_argument("WT4 msc_mode 1 needs the machine-side filter Cf_m and the reactor L_mr.");
        if (!(p_.ki_mpll > 0.0))
            throw std::invalid_argument("WT4 msc_mode 1 needs the pll_machine controller (Ki > 0).");
        if (!modular_ && p_.measure)
            throw std::invalid_argument("WT4 msc_mode 1 uses the named filters; set f_meas to 0 or give filters.");
        if (p_.msc_q && !(p_.ki_m_q > 0.0))
            throw std::invalid_argument("WT4 msc_q integral gain must be positive.");
    }
    else if (p_.Cf_m > 0.0 || p_.damper_m) {
        throw std::invalid_argument("WT4 machine-side filter (Cf_m, damper) needs msc_mode 1.");
    }
    if (p_.L_ls < 0.0 || p_.R_kd < 0.0 || p_.L_kd < 0.0 || p_.R_kq < 0.0 || p_.L_kq < 0.0)
        throw std::invalid_argument("WT4 damper-winding parameters must be non-negative.");
    if (p_.T_dc_source < 0.0)
        throw std::invalid_argument("WT4 T_dc_source must be non-negative.");
    if ((p_.damper_kd && p_.L_ls >= machineLd(p_)) || (p_.damper_kq && p_.L_ls >= machineLq(p_)))
        throw std::invalid_argument("WT4 L_ls must be smaller than Ls and Lq when damper windings are used.");

    if (std::abs(p_.Pref) < 1.0)
        throw std::invalid_argument("WT4 Pref must be non-zero so the pitch error is in pu.");
}

void WT4plant::buildLayout() {
    int i = 0;
    layout_.i_sd = i++;
    layout_.i_sq = i++;
    layout_.xi_p = i++;
    layout_.xi_mv = p_.machine_voltage ? i++ : -1;
    layout_.xi_msd = i++;
    layout_.xi_msq = i++;
    layout_.omega_m = i++;
    layout_.xi_pitch = i++;
    layout_.v_dc = i++;
    layout_.xi_v = i++;
    layout_.xi_vac = p_.ac_voltage ? i++ : -1;
    layout_.xi_q = p_.q_loop ? i++ : -1;
    layout_.xi_id = i++;
    layout_.xi_iq = i++;
    layout_.xi_pll = i++;
    layout_.theta = i++;
    layout_.i_gd = i++;
    layout_.i_gq = i++;
    if (p_.damper) {
        layout_.i_dd = i++;
        layout_.i_dq = i++;
        layout_.v_cd = i++;
        layout_.v_cq = i++;
    }
    if (!modular_ && p_.measure) {   // original f_meas filters
        layout_.v_fd = i++;
        layout_.v_fq = i++;
        layout_.il_fd = i++;
        layout_.il_fq = i++;
        layout_.ip_fd = i++;
        layout_.ip_fq = i++;
        layout_.vm_fd = i++;
        layout_.vm_fq = i++;
        layout_.im_fd = i++;
        layout_.im_fq = i++;
        if (p_.i_feedback) {
            layout_.vc_fd = i++;
            layout_.vc_fq = i++;
        }
    }
    for (int id = 0; id < F_COUNT; ++id) {
        MeasFilter& f = filt_[id];
        f.base = -1;
        if (!f.on)
            continue;
        f.base = i;
        i += f.channels * f.statesPerChannel();
    }
    layout_.i_kd = p_.damper_kd ? i++ : -1;
    layout_.i_kq = p_.damper_kq ? i++ : -1;
    layout_.i_src = (p_.T_dc_source > 0.0) ? i++ : -1;
    layout_.beta = (p_.pitch_rate > 0.0) ? i++ : -1;   // pitch angle behind the rate limiter
    if (p_.msc_vo) {
        layout_.phi_m = i++;
        layout_.xi_mpll = i++;
        layout_.v_td = i++;
        layout_.v_tq = i++;
        layout_.i_rd = i++;
        layout_.i_rq = i++;
        if (p_.damper_m) {
            layout_.i_mdd = i++;
            layout_.i_mdq = i++;
            layout_.v_mcd = i++;
            layout_.v_mcq = i++;
        }
    }
    layout_.n = i;
}

double WT4plant::currentLimit() const {
    return p_.i_max_pu * s_rated_ / (1.5 * vm_nominal_);
}

double WT4plant::voltageLimit() const {
    return p_.m_max_pu * vm_nominal_;
}

void WT4plant::readFilters(const std::vector<double>& fp) {
    size_t i = 0;
    for (int id = 0; id < F_COUNT; ++id) {
        MeasFilter& f = filt_[id];
        f = MeasFilter();
        f.channels = (id == F_PLL || id == F_FFD || id == F_FFQ || id == F_VM || id == F_DC || id == F_MOD
            || id == F_MVQ || id == F_VMM) ? 1
            : (id == F_IG ? (p_.i_feedback ? 4 : 2) : 2);
        if (i >= fp.size())
            continue;
        if (fp[i] == 0.0) {
            i += 1;
            continue;
        }
        if (i + 4 >= fp.size())
            throw std::invalid_argument("WT4 filter_params: slot '" + filter_list[id] + "' needs 1, T, zeta, f, shape.");
        f.on = true;
        f.T = fp[i + 1];
        f.zeta = fp[i + 2];
        f.f = fp[i + 3];
        f.shape = static_cast<int>(std::lround(fp[i + 4]));
        i += 5;
        const std::string name = "WT4 filter '" + filter_list[id] + "': ";
        if (f.shape < 0 || f.shape > 3)
            throw std::invalid_argument(name + "shape must be 0, 1, 2 or 3.");
        if ((f.shape == 0 && f.f > 0.0) || f.shape == 1) {
            if (!(f.f > 0.0 && f.zeta > 0.0))
                throw std::invalid_argument(name + "second order needs f > 0 and zeta > 0.");
        }
        else if (f.shape == 3) {
            if (!(f.T > 0.0 && f.zeta >= 0.0))
                throw std::invalid_argument(name + "lead-lag needs T (lag) > 0 and zeta (lead) >= 0.");
        }
        else if (!(f.T > 0.0)) {
            throw std::invalid_argument(name + "first order and moving average need T > 0.");
        }
    }
    if (i < fp.size())
        throw std::invalid_argument("WT4 filter_params has more values than the " + std::to_string(F_COUNT) + " filter slots.");
    modular_ = false;
    for (int id = 0; id < F_COUNT; ++id)
        modular_ = modular_ || filt_[id].on;
}

// x holds the filter states; u is the filter input. Outputs of the low-pass, high-reject and moving-average
// shapes depend on the states only; the lead-lag also feeds the input through.
// measurement filters: the shared Filter (states at filt_[id].base)
void WT4plant::filterDeriv(int id, int ch, const Eigen::VectorXd& x, double u, Eigen::VectorXd& F) const {
    filt_[id].deriv(ch, x, u, F);
}

double WT4plant::filterOut(int id, int ch, const Eigen::VectorXd& x, double u) const {
    return filt_[id].out(ch, x, u);
}

double WT4plant::filterRate(int id, int ch, const Eigen::VectorXd& F) const {
    return filt_[id].rate(ch, F);
}

void WT4plant::filterInit(int id, int ch, double u, Eigen::VectorXd& state) const {
    filt_[id].init(ch, u, state);
}

double WT4plant::machineVoltageLimit() const {
    return (p_.V_msc_max > 0.0) ? p_.V_msc_max : voltageLimit();
}

Eigen::VectorXd WT4plant::evaluate(const Eigen::VectorXd& x, const Eigen::VectorXd& u, Eigen::Vector2d* port) {
    Eigen::VectorXd F = Eigen::VectorXd::Zero(layout_.n);
    const double isd = x(layout_.i_sd);
    const double isq = x(layout_.i_sq);
    const double omega_m = x(layout_.omega_m);
    const double v_dc = x(layout_.v_dc);
    const double vd = u(0);
    const double vq = u(1);
    const double w = p_.omega;
    const double we = p_.pole_pairs * omega_m;
    const MachineVoltage flux = machineVoltage(p_, isd, isq, we);

    // Measurements. With filter_params (modular_): each path has its own filter. Without: the original
    // first-order f_meas filters on the grid voltage and currents (used by every loop).
    auto meas = [&](int id, int ch, double input) {
        if (!filt_[id].on)
            return input;
        filterDeriv(id, ch, x, input, F);
        return filterOut(id, ch, x, input);
    };
    double p_pcc = 0.0;
    double v_mag = 0.0;
    // grid side: shared converter core (PLL, DC-voltage and Q / AC-voltage loops, current loop, filter plant);
    // the measurement chain is the plant's
    if (layout_.xi_q >= 0 && layout_.xi_vac < 0)
        controls_.at("reactive_power")->setReference({ p_.Qref });
    core_.control().q_base = p_.Qref;
    const auto gsc_r = core_.evaluate(x, Eigen::Vector2d(vd, vq), v_dc, F,
        [&](const gsc::GridConverterCore::Signals& s) {
            const double theta = s.theta;
            const double vg_d = s.v_t_c(0), vg_q = s.v_t_c(1);
            const double il_d = s.i1_c(0), il_q = s.i1_c(1);
            const double ip_d = s.i_port_c(0), ip_q = s.i_port_c(1);
            double vgd = vg_d;          // feed-forward voltage
            double vgq = vg_q;
            double v_pll_q = vg_q;      // PLL input
            double i_loop_d = il_d;     // current-loop feedback
            double i_loop_q = il_q;
            double q_pcc = 0.0;
            v_mag = std::hypot(vg_d, vg_q);
            double v_ac_loop = v_mag;   // |V| of the AC-voltage loop
            if (!modular_) {
                double ild = il_d;
                double ilq = il_q;
                double ipdf = ip_d;
                double ipqf = ip_q;
                if (layout_.v_fd >= 0) {
                    const double inv_tau = 1.0 / p_.tau_meas;
                    vgd = x(layout_.v_fd);
                    vgq = x(layout_.v_fq);
                    ild = x(layout_.il_fd);
                    ilq = x(layout_.il_fq);
                    ipdf = x(layout_.ip_fd);
                    ipqf = x(layout_.ip_fq);
                    F(layout_.v_fd) = (vg_d - vgd) * inv_tau;
                    F(layout_.v_fq) = (vg_q - vgq) * inv_tau;
                    F(layout_.il_fd) = (il_d - ild) * inv_tau;
                    F(layout_.il_fq) = (il_q - ilq) * inv_tau;
                    F(layout_.ip_fd) = (ip_d - ipdf) * inv_tau;
                    F(layout_.ip_fq) = (ip_q - ipqf) * inv_tau;
                    if (layout_.vc_fd >= 0) {
                        // terminal current incl. Cf dv/dt (grid frame) through the same first-order filter
                        F(layout_.vc_fd) = (vd - x(layout_.vc_fd)) * inv_tau;
                        F(layout_.vc_fq) = (vq - x(layout_.vc_fq)) * inv_tau;
                        double dcd = 0.0;
                        double dcq = 0.0;
                        toControl(theta, p_.Cf * F(layout_.vc_fd), p_.Cf * F(layout_.vc_fq), dcd, dcq);
                        ipdf -= dcd;
                        ipqf -= dcq;
                    }
                }
                v_pll_q = vgq;
                i_loop_d = p_.i_feedback ? ipdf : ild;
                i_loop_q = p_.i_feedback ? ipqf : ilq;
                p_pcc = 1.5 * (vgd * ipdf + vgq * ipqf);
                q_pcc = 1.5 * (vgq * ipdf - vgd * ipqf);
                v_mag = std::hypot(vgd, vgq);
                v_ac_loop = v_mag;
            }
            else {
                v_pll_q = meas(F_PLL, 0, vg_q);
                vgd = meas(F_FFD, 0, vg_d);
                vgq = meas(F_FFQ, 0, vg_q);
                if (p_.i_feedback) {
                    i_loop_d = meas(F_IG, 0, ip_d);
                    i_loop_q = meas(F_IG, 1, ip_q);
                    // terminal current incl. Cf dv/dt (grid frame), through the current filter
                    filterDeriv(F_IG, 2, x, vd, F);
                    filterDeriv(F_IG, 3, x, vq, F);
                    double dcd = 0.0;
                    double dcq = 0.0;
                    toControl(theta, p_.Cf * filterRate(F_IG, 2, F), p_.Cf * filterRate(F_IG, 3, F), dcd, dcq);
                    i_loop_d -= dcd;
                    i_loop_q -= dcq;
                }
                else {
                    i_loop_d = meas(F_IG, 0, il_d);
                    i_loop_q = meas(F_IG, 1, il_q);
                }
                p_pcc = meas(F_PQ, 0, 1.5 * (vg_d * ip_d + vg_q * ip_q));
                q_pcc = meas(F_PQ, 1, 1.5 * (vg_q * ip_d - vg_d * ip_q));
                v_ac_loop = meas(F_VM, 0, v_mag);
            }
            gsc::GridConverterCore::Measured m;
            m.v_pll_q = v_pll_q;
            m.v_ff = Eigen::Vector2d(vgd, vgq);
            m.i_loop = Eigen::Vector2d(i_loop_d, i_loop_q);
            m.P = p_pcc;
            m.Q = q_pcc;
            m.V_ac = v_ac_loop;
            m.V_dc = modular_ ? meas(F_DC, 0, v_dc) : v_dc;
            // averaged modulation: the voltage follows the measured DC voltage
            m.k_mod = (modular_ && filt_[F_MOD].on) ? meas(F_MOD, 0, v_dc) / p_.Vdc : 1.0;
            return m;
        });

    const double v_pu = v_mag / vm_nominal_;
    controls_.at("active_power")->setReference({ p_.Pref * lvrtFactor(v_pu) });
    const Eigen::VectorXd power = controls_.at("active_power")->define_equations(
        x(layout_.xi_p), p_pcc, 0.0);
    F(layout_.xi_p) = power(0);

    double vmd = 0.0;   // machine-side converter voltage (rotor frame)
    double vmq = 0.0;
    double p_msc = 0.0;  // power from the DC link into the machine-side converter (motor convention)
    if (p_.msc_vo) {
        // PSCAD Machin_Side_Ctrl on the shared converter core (configureCore), in the rotor frame turning at we.
        // The core's current leaves the converter, so the loop gets the stator current in motor convention and
        // the negated references (PSCAD: generator convention); the integrators are the negated PSCAD ones.
        const double vtd = x(layout_.v_td);
        const double vtq = x(layout_.v_tq);
        const double v_rms = meas(F_VMM, 0, std::hypot(vtd, vtq));
        // d: active power at the grid terminal; q: machine terminal voltage (generator convention)
        double id_ord = power(1);
        double iq_ord = 0.0;
        if (layout_.xi_mv >= 0) {
            const Eigen::VectorXd mv = controls_.at("machine_voltage")->define_equations(x(layout_.xi_mv), v_rms, 0.0);
            F(layout_.xi_mv) = mv(0);
            iq_ord = mv(1);
        }
        msc_core_.setFrameSpeed(we);
        msc_core_.control().id_hold = -id_ord;
        msc_core_.control().iq_hold = -iq_ord;
        const auto msc_r = msc_core_.evaluate(x, Eigen::Vector2d(vtd, vtq), v_dc, F,
            [&](const gsc::GridConverterCore::Signals& s) {
                gsc::GridConverterCore::Measured mm;
                const double vpd = s.v_t_c(0), vpq = s.v_t_c(1);
                mm.v_pll_q = std::atan2(vpq, vpd);   // the PLL works on the angle error
                const Eigen::Vector2d ip = gsc::toControl(s.theta, Eigen::Vector2d(-isd, -isq));
                mm.i_loop = Eigen::Vector2d(-meas(F_MI, 0, ip(0)), -meas(F_MI, 1, ip(1)));
                mm.v_ff(0) = meas(F_MV, 0, vpd);
                mm.v_ff(1) = meas(F_MV, 1, vpq);
                if (filt_[F_MVQ].on)
                    mm.v_ff(1) = meas(F_MVQ, 0, vpq);
                if (modular_ && filt_[F_MOD].on)
                    mm.k_mod = meas(F_MOD, 0, v_dc) / p_.Vdc;
                return mm;
            });
        vmd = msc_r.v_conv(0);
        vmq = msc_r.v_conv(1);
        // stator and damper windings fed by the terminal voltage (motor convention, rotor frame)
        const double ikd = (layout_.i_kd >= 0) ? x(layout_.i_kd) : 0.0;
        const double ikq = (layout_.i_kq >= 0) ? x(layout_.i_kq) : 0.0;
        const double Ld = machineLd(p_);
        const double Lq = machineLq(p_);
        const double Lmd = Ld - p_.L_ls;
        const double Lmq = Lq - p_.L_ls;
        const double rhs_d = vtd - (p_.Rs * isd - we * Lq * isq) + ((layout_.i_kq >= 0) ? we * Lmq * ikq : 0.0);
        const double rhs_q = vtq - (p_.Rs * isq + we * Ld * isd + we * p_.psi) - ((layout_.i_kd >= 0) ? we * Lmd * ikd : 0.0);
        if (layout_.i_kd >= 0) {
            const double Lkk = Lmd + p_.L_kd;
            const double det = Ld * Lkk - Lmd * Lmd;
            F(layout_.i_sd) = (Lkk * rhs_d + Lmd * p_.R_kd * ikd) / det;
            F(layout_.i_kd) = (-Ld * p_.R_kd * ikd - Lmd * rhs_d) / det;
        }
        else {
            F(layout_.i_sd) = rhs_d / Ld;
        }
        if (layout_.i_kq >= 0) {
            const double Lkk = Lmq + p_.L_kq;
            const double det = Lq * Lkk - Lmq * Lmq;
            F(layout_.i_sq) = (Lkk * rhs_q + Lmq * p_.R_kq * ikq) / det;
            F(layout_.i_kq) = (-Lq * p_.R_kq * ikq - Lmq * rhs_q) / det;
        }
        else {
            F(layout_.i_sq) = rhs_q / Lq;
        }
        // terminal capacitor: converter-side current (reactor less the filter damper) less the stator current
        F(layout_.v_td) = (msc_r.i_port(0) - isd + we * p_.Cf_m * vtq) / p_.Cf_m;
        F(layout_.v_tq) = (msc_r.i_port(1) - isq - we * p_.Cf_m * vtd) / p_.Cf_m;
        p_msc = msc_r.p_conv;
    }
    else {
        double isd_meas = isd;
        double isq_meas = isq;
        double vt_meas = flux.vt;
        if (layout_.im_fd >= 0) {
            isd_meas = x(layout_.im_fd);
            isq_meas = x(layout_.im_fq);
            vt_meas = std::hypot(x(layout_.vm_fd), x(layout_.vm_fq));
        }
        if (modular_) {
            isd_meas = meas(F_MI, 0, isd);
            isq_meas = meas(F_MI, 1, isq);
            if (filt_[F_MV].on)   // output from the states; the input follows below
                vt_meas = std::hypot(filterOut(F_MV, 0, x, 0.0), filterOut(F_MV, 1, x, 0.0));
        }
        double isd_ref = 0.0;
        double isq_ref = -power(1);
        if (layout_.xi_mv >= 0) {
            const Eigen::VectorXd mv = controls_.at("machine_voltage")->define_equations(
                x(layout_.xi_mv), vt_meas, 0.0);
            F(layout_.xi_mv) = mv(0);
            isd_ref = mv(1);
        }
        const double i_lim = currentLimit();
        limitPriority(isd_ref, isq_ref, i_lim);

        const double we_nom = p_.pole_pairs * p_.omega_m;
        const double Ldt = machineLd(p_) + p_.L_mr;
        const double Lqt = machineLq(p_) + p_.L_mr;
        const double mff_d = p_.decoupling ? -we_nom * Lqt * isq_meas : 0.0;
        const double mff_q = p_.decoupling ? we_nom * Ldt * isd_meas : 0.0;
        controls_.at("msc")->setReference({ isd_ref, isq_ref });
        const Eigen::VectorXd msc = controls_.at("msc")->define_equations(
            x.segment(layout_.xi_msd, 2),
            Eigen::Vector2d(isd_meas, isq_meas),
            Eigen::Vector2d(mff_d, mff_q));
        vmd = msc(2);
        vmq = msc(3);
        limitDisc(vmd, vmq, machineVoltageLimit());
        F(layout_.xi_msd) = msc(0);
        F(layout_.xi_msq) = msc(1);
        // stator (+ reactor) and damper windings, motor convention, rotor frame:
        // (Ld+Lmr) id' + Lmd ikd' = vd - Rs id + we (Lq+Lmr) iq + we Lmq ikq,   Lmd id' + (Lmd+Lkd) ikd' = -Rkd ikd
        // (Lq+Lmr) iq' + Lmq ikq' = vq - Rs iq - we (Ld+Lmr) id - we Lmd ikd - we psi, likewise on q
        const double ikd = (layout_.i_kd >= 0) ? x(layout_.i_kd) : 0.0;
        const double ikq = (layout_.i_kq >= 0) ? x(layout_.i_kq) : 0.0;
        const double Lmd = machineLd(p_) - p_.L_ls;
        const double Lmq = machineLq(p_) - p_.L_ls;
        const double rhs_d = vmd - flux.vmd + ((layout_.i_kq >= 0) ? we * Lmq * ikq : 0.0);
        const double rhs_q = vmq - flux.vmq - ((layout_.i_kd >= 0) ? we * Lmd * ikd : 0.0);
        if (layout_.i_kd >= 0) {
            const double Lkk = Lmd + p_.L_kd;
            const double det = Ldt * Lkk - Lmd * Lmd;
            F(layout_.i_sd) = (Lkk * rhs_d + Lmd * p_.R_kd * ikd) / det;
            F(layout_.i_kd) = (-Ldt * p_.R_kd * ikd - Lmd * rhs_d) / det;
        }
        else {
            F(layout_.i_sd) = rhs_d / Ldt;
        }
        if (layout_.i_kq >= 0) {
            const double Lkk = Lmq + p_.L_kq;
            const double det = Lqt * Lkk - Lmq * Lmq;
            F(layout_.i_sq) = (Lkk * rhs_q + Lmq * p_.R_kq * ikq) / det;
            F(layout_.i_kq) = (-Lqt * p_.R_kq * ikq - Lmq * rhs_q) / det;
        }
        else {
            F(layout_.i_sq) = rhs_q / Lqt;
        }
        // machine terminal voltage = converter voltage minus the drop on the machine-side reactor
        const double vtd = vmd - p_.L_mr * (F(layout_.i_sd) - we * isq);
        const double vtq = vmq - p_.L_mr * (F(layout_.i_sq) + we * isd);
        if (layout_.im_fd >= 0) {
            const double inv_tau = 1.0 / p_.tau_meas;
            F(layout_.vm_fd) = (vtd - x(layout_.vm_fd)) * inv_tau;
            F(layout_.vm_fq) = (vtq - x(layout_.vm_fq)) * inv_tau;
            F(layout_.im_fd) = (isd - x(layout_.im_fd)) * inv_tau;
            F(layout_.im_fq) = (isq - x(layout_.im_fq)) * inv_tau;
        }
        if (modular_ && filt_[F_MV].on) {
            filterDeriv(F_MV, 0, x, vtd, F);
            filterDeriv(F_MV, 1, x, vtq, F);
        }
        p_msc = 1.5 * (vmd * isd + vmq * isq);
    }

    const double vdc_use = (std::abs(v_dc) < 1e-3) ? ((v_dc >= 0.0) ? 1e-3 : -1e-3) : v_dc;
    double p_machine = -p_msc;
    if (layout_.i_src >= 0) {   // test mode: DC source i = P_dc / v_dc through a lag instead of the machine side
        const double i_src = x(layout_.i_src);
        F(layout_.i_src) = (p_dc_source_ / std::max(std::abs(vdc_use), 0.5 * p_.Vdc) - i_src) / p_.T_dc_source;
        p_machine = v_dc * i_src;
    }
    const double p_grid = gsc_r.p_conv;
    const double p_chop = (p_.R_chop > 0.0 && v_dc > p_.V_chop) ? (v_dc * v_dc / p_.R_chop) : 0.0;
    F(layout_.v_dc) = (p_machine - p_grid - p_chop) / (p_.Cdc * vdc_use);

    const bool running = windInRange(p_) && omega_m > 1e-3;
    const double speed_pu = omega_m / p_.omega_m - 1.0;
    // The pitch loop compares the power with the operating-point (rated) power, not with the P reference of a
    // set-point event: after a P step the rotor accelerates until the speed term balances it (as in PSCAD).
    const double power_pu = p_pcc / pitchPowerBase() - 1.0;
    const Eigen::VectorXd pitch = controls_.at("pitch")->define_equations(
        x(layout_.xi_pitch), -(p_.pitch_speed_gain * speed_pu + power_pu), 0.0);
    const double beta_cmd = pitch(1);
    const double beta = clamp(beta_cmd, p_.pitch_min, p_.pitch_max);
    const bool saturated = beta_cmd > p_.pitch_max || beta_cmd < p_.pitch_min;
    F(layout_.xi_pitch) = (running && !saturated) ? pitch(0) : 0.0;
    double beta_aero = beta;
    if (layout_.beta >= 0) {   // rate limiter: the angle follows the PI output with 10 ms, at most pitch_rate deg/s
        beta_aero = x(layout_.beta);
        F(layout_.beta) = clamp((beta - beta_aero) / kPitchFollow, -p_.pitch_rate, p_.pitch_rate);
    }
    double p_mech = running ? mechanicalPower(p_, omega_m, beta_aero) : 0.0;
    if (p_.P_aero_max_pu > 0.0)   // PSCAD: the aerodynamic power is limited (Pwind_pu <= 1.1)
        p_mech = std::min(p_mech, p_.P_aero_max_pu * std::abs(pitchPowerBase()));
    const double t_turb = p_mech / std::max(omega_m, 1e-3);
    double t_em = electricalTorque(p_, isd, isq);
    if (layout_.i_kd >= 0)
        t_em += 1.5 * p_.pole_pairs * (machineLd(p_) - p_.L_ls) * x(layout_.i_kd) * isq;
    if (layout_.i_kq >= 0)
        t_em -= 1.5 * p_.pole_pairs * (machineLq(p_) - p_.L_ls) * x(layout_.i_kq) * isd;
    F(layout_.omega_m) = (t_turb + t_em - p_.B * omega_m) / p_.J;

    if (port)
        *port = gsc_r.i_port;
    return F;
}

Eigen::MatrixXd WT4plant::computeStateDerivatives(const Eigen::VectorXd& x, const Eigen::VectorXd& u) {
    return evaluate(x, u, nullptr);
}

void WT4plant::update_operating_point(double Vm, double theta, double Pac, double Qac, double Vdc, double Pdc) {
    (void)Pdc;
    if (Vm > 0.0)
        p_.Vm = Vm;
    p_.theta = theta;
    p_.Pref = Pac;
    p_.Qref = Qac;
    // The rating (current and modulation limits) stays the one of the input: S_rated_VA (absent: hypot of the
    // input Pref, Qref) and Vll_rms. Reported above 1 % (a dispatched Q of a plant rated at Q = 0 alone is not an overload).
    if (std::hypot(Pac, Qac) > 1.01 * s_rated_)
        std::cerr << "[WARN] [WT4plant::update_operating_point] " << element_symbol << ": dispatched S "
            << std::hypot(Pac, Qac) << " VA is above the rating " << s_rated_
            << " VA (" << (p_.S_rated > 0.0 ? "S_rated_VA" : "hypot of the input Pref, Qref")
            << "); the current limit i_max_pu applies to that rating." << std::endl;
    if (controls_.count("active_power"))
        controls_.at("active_power")->setReference({ p_.Pref });
    if (controls_.count("reactive_power"))
        controls_.at("reactive_power")->setReference({ p_.Qref });
    if (controls_.count("ac_voltage"))
        controls_.at("ac_voltage")->setReference({ p_.Vm });
    if (Vdc > 0.0) {
        p_.Vdc = Vdc;
        if (controls_.count("dc_voltage"))
            controls_.at("dc_voltage")->setReference({ p_.Vdc });
    }
}

void WT4plant::solveEquilibrium() {
    if (!windInRange(p_))
        throw std::runtime_error("[WT4plant::solveEquilibrium] Wind speed is outside cut-in/cut-out.");
    const double vd = p_.Vm * std::cos(p_.theta);
    const double vq = p_.Vm * std::sin(p_.theta);
    const double denom = vd * vd + vq * vq;
    if (denom < 1e-6)
        throw std::runtime_error("[WT4plant::solveEquilibrium] Voltage magnitude is too small.");
    const double ipd = (2.0 / 3.0) * (vd * p_.Pref + vq * p_.Qref) / denom;
    const double ipq = (2.0 / 3.0) * (vq * p_.Pref - vd * p_.Qref) / denom;
    // grid side: steady state of the converter core (filter inductor, damping branch, filter capacitor)
    const gsc::GridConverterCore::Steady gsc_ss = core_.steady(Eigen::Vector2d(vd, vq), Eigen::Vector2d(ipd, ipq));
    const double igd = gsc_ss.i1(0);
    const double igq = gsc_ss.i1(1);
    const double vsd = gsc_ss.v_conv(0);
    const double vsq = gsc_ss.v_conv(1);
    const double p_grid = gsc_ss.p_conv;
    const double p_chop = (p_.R_chop > 0.0 && p_.Vdc > p_.V_chop) ? (p_.Vdc * p_.Vdc / p_.R_chop) : 0.0;
    const double v_lim = voltageLimit();
    if (std::hypot(vsd, vsq) > v_lim)
        throw std::runtime_error("[WT4plant::solveEquilibrium] Grid converter voltage exceeds the modulation limit.");

    double vmac_ref = 0.0;
    if (p_.machine_voltage && !controls_.at("machine_voltage")->getReference().empty())
        vmac_ref = controls_.at("machine_voltage")->getReference()[0];
    if (p_.machine_voltage && vmac_ref <= 0.0) {
        vmac_ref = vm_nominal_;
        controls_.at("machine_voltage")->setReference({ vm_nominal_ });
    }

    const double we = p_.pole_pairs * p_.omega_m;
    const double p_target = p_grid + p_chop;
    double isd = 0.0;
    double isq = 0.0;
    // msc_mode 1: steady state of machine, terminal filter and reactor for the stator current (motor convention)
    struct MscSteady {
        double vtd = 0.0, vtq = 0.0, p_dc = 0.0;
        gsc::GridConverterCore::Steady st;   // converter side (reactor, damper) from msc_core_
    };
    if (p_.msc_vo)
        msc_core_.setFrameSpeed(we);
    auto mscSteady = [&](double id, double iq) {
        MscSteady m;
        m.vtd = p_.Rs * id - we * machineLq(p_) * iq;
        m.vtq = p_.Rs * iq + we * machineLd(p_) * id + we * p_.psi;
        if (!p_.msc_vo)
            return m;
        // the converter feeds the stator current and the terminal capacitor
        const Eigen::Vector2d i_t(id - we * p_.Cf_m * m.vtq, iq + we * p_.Cf_m * m.vtd);
        m.st = msc_core_.steady(Eigen::Vector2d(m.vtd, m.vtq), i_t);
        m.p_dc = -m.st.p_conv;
        return m;
    };
    if (p_.msc_vo) {
        const double v_ref = (vmac_ref > 0.0) ? vmac_ref : vm_nominal_;
        Eigen::Vector2d z(0.0, -p_target / (1.5 * we * p_.psi));
        auto mismatch = [&](double id, double iq) {
            const MscSteady m = mscSteady(id, iq);
            Eigen::Vector2d r;
            r(0) = (m.p_dc - p_target) / std::max(1.0, std::abs(p_target));
            r(1) = (std::hypot(m.vtd, m.vtq) - v_ref) / v_ref;
            return r;
        };
        Eigen::Vector2d residual = mismatch(z(0), z(1));
        for (int k = 0; k < 60 && residual.norm() > 1e-12; ++k) {
            Eigen::Matrix2d jacobian;
            const double step = 1e-7 * std::max(1.0, z.norm());
            for (int col = 0; col < 2; ++col) {
                Eigen::Vector2d perturbed = z;
                perturbed(col) += step;
                jacobian.col(col) = (mismatch(perturbed(0), perturbed(1)) - residual) / step;
            }
            z -= jacobian.colPivHouseholderQr().solve(residual);
            residual = mismatch(z(0), z(1));
        }
        if (residual.norm() > 1e-8) {
            std::ostringstream message;
            message << "[WT4plant::solveEquilibrium] Machine side (msc_mode 1) residual " << residual.norm();
            throw std::runtime_error(message.str());
        }
        isd = z(0);
        isq = z(1);
    }
    else if (vmac_ref <= 0.0) {
        // p_dc = -1.5*Rs*isq^2 - 1.5*we*psi*isq with isd = 0.
        const double b = 1.5 * we * p_.psi;
        if (p_.Rs == 0.0) {
            isq = -p_target / b;
        }
        else {
            const double a = 1.5 * p_.Rs;
            const double disc = b * b - 4.0 * a * p_target;
            if (disc < 0.0)
                throw std::runtime_error("[WT4plant::solveEquilibrium] Machine power has no id = 0 solution.");
            isq = (-b + std::sqrt(disc)) / (2.0 * a);
        }
    }
    else {
        Eigen::Vector2d z(0.0, -p_target / (1.5 * we * p_.psi));
        auto mismatch = [&](double id, double iq) {
            const MachineVoltage m = machineVoltage(p_, id, iq, we);
            Eigen::Vector2d r;
            r(0) = m.p_dc - p_target;
            r(1) = m.vt - vmac_ref;
            return r;
        };
        Eigen::Vector2d residual = mismatch(z(0), z(1));
        for (int k = 0; k < 40 && residual.norm() > 1e-8; ++k) {
            Eigen::Matrix2d jacobian;
            const double step = 1e-7 * std::max(1.0, z.norm());
            for (int col = 0; col < 2; ++col) {
                Eigen::Vector2d perturbed = z;
                perturbed(col) += step;
                jacobian.col(col) = (mismatch(perturbed(0), perturbed(1)) - residual) / step;
            }
            z -= jacobian.colPivHouseholderQr().solve(residual);
            residual = mismatch(z(0), z(1));
        }
        if (residual.norm() > 1e-5) {
            std::ostringstream message;
            message << "[WT4plant::solveEquilibrium] Machine residual " << residual.norm();
            throw std::runtime_error(message.str());
        }
        isd = z(0);
        isq = z(1);
    }
    const MachineVoltage machine = machineVoltage(p_, isd, isq, we);
    const MscSteady msc_ss = mscSteady(isd, isq);
    if ((p_.msc_vo ? msc_ss.st.v_conv.norm() : std::hypot(machine.vmd, machine.vmq)) > machineVoltageLimit())
        throw std::runtime_error("[WT4plant::solveEquilibrium] Machine-side converter voltage exceeds its limit.");

    const double i_lim = currentLimit();
    if (std::hypot(igd, igq) > i_lim || std::hypot(isd, isq) > i_lim) {
        std::ostringstream message;
        message << "[WT4plant::solveEquilibrium] Rated current exceeds the " << p_.i_max_pu
            << " pu limit (grid " << std::hypot(igd, igq) << " A, machine " << std::hypot(isd, isq)
            << " A, ceiling " << i_lim << " A = i_max_pu of the rating " << s_rated_
            << " VA (" << (p_.S_rated > 0.0 ? "S_rated_VA" : "hypot of the input Pref, Qref") << ") at the nominal voltage).";
        throw std::runtime_error(message.str());
    }

    const double t_em = electricalTorque(p_, isd, isq);
    const double p_shaft = -t_em * p_.omega_m + p_.B * p_.omega_m * p_.omega_m;
    auto gap = [&](double beta) {
        return mechanicalPower(p_, p_.omega_m, beta) - p_shaft;
    };
    double lo = p_.pitch_min;
    double hi = p_.pitch_max;
    double glo = gap(lo);
    double ghi = gap(hi);
    if (glo * ghi > 0.0) {
        std::ostringstream message;
        message << "[WT4plant::solveEquilibrium] No pitch in [" << lo << ", " << hi
            << "] deg supplies " << p_shaft << " W (ends " << (glo + p_shaft) << " and " << (ghi + p_shaft) << ").";
        throw std::runtime_error(message.str());
    }
    double beta = 0.5 * (lo + hi);
    for (int k = 0; k < 60; ++k) {
        beta = 0.5 * (lo + hi);
        const double g = gap(beta);
        if (std::abs(g) < 1e-6 * std::max(1.0, std::abs(p_shaft)))
            break;
        if (glo * g <= 0.0) {
            hi = beta;
            ghi = g;
        }
        else {
            lo = beta;
            glo = g;
        }
    }
    if (std::abs(gap(beta)) > 1e-3 * std::max(1.0, std::abs(p_shaft)))
        throw std::runtime_error("[WT4plant::solveEquilibrium] Pitch search did not converge.");
    const double lambda = p_.omega_m * p_.radius / p_.v_wind;
    const double cp = cpGE(lambda, beta);
    if (lambda <= 3.0 || lambda >= 15.0 || cp <= kCpFloor + 1e-4) {
        std::ostringstream message;
        message << "[WT4plant::solveEquilibrium] Cp point is outside the PSCAD polynomial range (lambda "
            << lambda << ", Cp " << cp << ").";
        throw std::runtime_error(message.str());
    }
    if (beta <= p_.pitch_min + 1e-3 || beta >= p_.pitch_max - 1e-3)
        throw std::runtime_error("[WT4plant::solveEquilibrium] Pitch sits on its stop, so the rated point is not linear.");
    pitch_deg_ = beta;

    double ild = 0.0;
    double ilq = 0.0;
    double ipdf = 0.0;
    double ipqf = 0.0;
    toControl(p_.theta, igd, igq, ild, ilq);
    toControl(p_.theta, ipd, ipq, ipdf, ipqf);
    double vgd = 0.0;
    double vgq = 0.0;
    toControl(p_.theta, vd, vq, vgd, vgq);
    const double i_loop_d = p_.i_feedback ? ipdf : ild;
    const double i_loop_q = p_.i_feedback ? ipqf : ilq;
    const double mff_d = p_.decoupling ? -we * (machineLq(p_) + p_.L_mr) * isq : 0.0;
    const double mff_q = p_.decoupling ? we * (machineLd(p_) + p_.L_mr) * isd : 0.0;
    iq_hold_ = i_loop_q;
    core_.control().iq_hold = iq_hold_;

    Eigen::VectorXd state = Eigen::VectorXd::Zero(layout_.n);
    state(layout_.i_sd) = isd;
    state(layout_.i_sq) = isq;
    state(layout_.xi_p) = -isq / p_.ki_p;
    if (layout_.xi_mv >= 0)
        state(layout_.xi_mv) = isd / p_.ki_mv;
    state(layout_.xi_msd) = (machine.vmd - mff_d) / p_.ki_m;
    state(layout_.xi_msq) = (machine.vmq - mff_q) / p_.ki_m;
    state(layout_.omega_m) = p_.omega_m;
    state(layout_.xi_pitch) = beta / p_.ki_pitch;
    if (layout_.beta >= 0)
        state(layout_.beta) = beta;
    state(layout_.v_dc) = p_.Vdc;
    {
        gsc::GridConverterCore::Measured m;
        m.v_ff = Eigen::Vector2d(vgd, vgq);
        m.v_pll_q = vgq;
        m.i_loop = Eigen::Vector2d(i_loop_d, i_loop_q);
        m.V_dc = p_.Vdc;
        core_.initialise(gsc_ss, p_.theta, m, p_.Vdc, state);
        core_.initOuter(core_.referencesFor(m), m, state);
    }
    if (layout_.v_fd >= 0) {
        state(layout_.v_fd) = vgd;
        state(layout_.v_fq) = vgq;
        state(layout_.il_fd) = ild;
        state(layout_.il_fq) = ilq;
        state(layout_.ip_fd) = ipdf;
        state(layout_.ip_fq) = ipqf;
        state(layout_.vm_fd) = machine.vmd + we * p_.L_mr * isq;
        state(layout_.vm_fq) = machine.vmq - we * p_.L_mr * isd;
        state(layout_.im_fd) = isd;
        state(layout_.im_fq) = isq;
        if (layout_.vc_fd >= 0) {
            state(layout_.vc_fd) = vd;
            state(layout_.vc_fq) = vq;
        }
    }
    // filter_params: every filter starts at its steady input (unity DC gain, derivative states 0)
    filterInit(F_PLL, 0, vgq, state);
    filterInit(F_FFD, 0, vgd, state);
    filterInit(F_FFQ, 0, vgq, state);
    filterInit(F_IG, 0, i_loop_d, state);
    filterInit(F_IG, 1, i_loop_q, state);
    if (p_.i_feedback) {
        filterInit(F_IG, 2, vd, state);
        filterInit(F_IG, 3, vq, state);
    }
    filterInit(F_PQ, 0, 1.5 * (vgd * ipdf + vgq * ipqf), state);
    filterInit(F_PQ, 1, 1.5 * (vgq * ipdf - vgd * ipqf), state);
    filterInit(F_VM, 0, std::hypot(vgd, vgq), state);
    filterInit(F_DC, 0, p_.Vdc, state);
    filterInit(F_MOD, 0, p_.Vdc, state);
    filterInit(F_MV, 0, machine.vmd + we * p_.L_mr * isq, state);
    filterInit(F_MV, 1, machine.vmq - we * p_.L_mr * isd, state);
    filterInit(F_MI, 0, isd, state);
    filterInit(F_MI, 1, isq, state);

    if (layout_.i_src >= 0) {
        p_dc_source_ = p_target;
        state(layout_.i_src) = p_target / p_.Vdc;
    }
    if (p_.msc_vo) {
        const MscSteady& m = msc_ss;
        const double phi = std::atan2(m.vtq, m.vtd);
        double vpd = 0.0, vpq = 0.0, ipd_m = 0.0, ipq_m = 0.0;
        toControl(phi, m.vtd, m.vtq, vpd, vpq);
        toControl(phi, -isd, -isq, ipd_m, ipq_m);
        state(layout_.v_td) = m.vtd;
        state(layout_.v_tq) = m.vtq;
        // reactor, damper, PLL and current loop
        gsc::GridConverterCore::Measured mm;
        mm.v_ff = Eigen::Vector2d(vpd, vpq);
        mm.i_loop = Eigen::Vector2d(-ipd_m, -ipq_m);
        msc_core_.initialise(m.st, phi, mm, p_.Vdc, state);
        state(layout_.xi_p) = ipd_m / p_.ki_p;
        if (layout_.xi_mv >= 0)
            state(layout_.xi_mv) = ipq_m / p_.ki_mv;
        filterInit(F_MI, 0, ipd_m, state);
        filterInit(F_MI, 1, ipq_m, state);
        filterInit(F_MV, 0, vpd, state);
        filterInit(F_MV, 1, vpq, state);
        filterInit(F_MVQ, 0, vpq, state);
        filterInit(F_VMM, 0, std::hypot(m.vtd, m.vtq), state);
    }

    operating_input_ = Eigen::Vector2d(vd, vq);
    const Eigen::VectorXd ode = evaluate(state, operating_input_, nullptr);
    const double ode_residual = ode.lpNorm<Eigen::Infinity>();
    if (ode_residual > 1e-4) {
        std::ostringstream message;
        message << "[WT4plant::solveEquilibrium] ODE residual " << ode_residual;
        for (int k = 0; k < ode.size(); ++k) {
            if (std::abs(ode(k)) > 1e-4)
                message << "  [" << k << "]=" << ode(k);
        }
        throw std::runtime_error(message.str());
    }
    equilibrium_ = state;
}

void WT4plant::computeABCD() {
    linearizePlant("WT4plant");
}

std::vector<std::vector<std::complex<double>>> WT4plant::compute_y_parameters(double frequency) {
    return plantAdmittance(frequency, "WT4plant", p_.Cf);
}

void WT4plant::printElementValues() {
    std::cout << "WT4plant Pref=" << p_.Pref << " W, Qref=" << p_.Qref
        << " var, wind=" << p_.v_wind << " m/s, pitch=" << pitch_deg_
        << " deg, states=" << layout_.n << std::endl;
}

void WT4plant::resStateNames(std::vector<std::string>& names) const
{
    auto set = [&](int i, const char* s) { if (i >= 0 && i < static_cast<int>(names.size())) names[static_cast<size_t>(i)] = std::string("x") + std::to_string(i) + " " + s; };
    set(layout_.i_sd, "stator current d");
    set(layout_.i_sq, "stator current q");
    set(layout_.xi_p, "P loop integrator");
    set(layout_.xi_mv, "machine voltage integrator");
    set(layout_.xi_msd, "MSC current integrator d");
    set(layout_.xi_msq, "MSC current integrator q");
    set(layout_.omega_m, "rotor speed (rad/s)");
    set(layout_.xi_pitch, "pitch integrator");
    set(layout_.v_dc, "DC voltage");
    set(layout_.xi_v, "DC voltage integrator");
    set(layout_.xi_vac, "AC voltage integrator");
    set(layout_.xi_q, "Q integrator");
    set(layout_.xi_id, "GSC current integrator d");
    set(layout_.xi_iq, "GSC current integrator q");
    set(layout_.xi_pll, "PLL integrator");
    set(layout_.theta, "PLL angle");
    set(layout_.i_gd, "GSC current d");
    set(layout_.i_gq, "GSC current q");
    set(layout_.v_cd, "filter capacitor voltage d");
    set(layout_.v_cq, "filter capacitor voltage q");
    set(layout_.i_kd, "damper current d");
    set(layout_.i_kq, "damper current q");
    set(layout_.beta, "pitch angle (deg)");
    set(layout_.phi_m, "machine PLL angle");
    set(layout_.xi_mpll, "machine PLL integrator");
    set(layout_.v_td, "machine terminal voltage d");
    set(layout_.v_tq, "machine terminal voltage q");
    set(layout_.i_rd, "MSC reactor current d");
    set(layout_.i_rq, "MSC reactor current q");
}
