/**
 * @file WT3_plant.cpp
 * @brief Averaged PSCAD type-3 turbine: DFIG, both converters, filter, transformer.
 *
 * Machine pu data, gains and the filter recipe are the Type3_Ave_Nov_2018 case.
 * Rotor quantities use v_sr = v_rotor * (Ns/Nr) and i_rotor = i_sr * (Ns/Nr).
 * The average converter carries the shunt filter: Cf to ground, and Rd parallel to
 * Ld in series with Cd. Filter_Calc builds the values from f_cut and Lgsc.
 * d-axis rotor current is the power channel, as drawn on the rotor-side page.
 */
#include "WT3_plant.h"
#include "Control/Controller/Controller_slot.h"

#include "Solver/Helper_Functions/Differential_equations.h"

#include <Eigen/Dense>
#include <algorithm>
#include <cmath>
#include <complex>
#include <iostream>
#include <limits>
#include <sstream>
#include <stdexcept>

using namespace std;
using namespace std::complex_literals;
using namespace Eigen;

namespace {

struct FilterShunt {
    double i_d;
    double i_q;
    double iLd;
    double iLq;
    double vmd;
    double vmq;
};

FilterShunt filterShunt(double vfd, double vfq, double w, double Cf,
    double Rd, double Ld, double Cd) {
    const std::complex<double> V(vfd, vfq);
    const std::complex<double> Y = 1.0 / Rd + 1.0 / std::complex<double>(0.0, w * Ld);
    const std::complex<double> Vm = Y / (Y + std::complex<double>(0.0, w * Cd)) * V;
    const std::complex<double> iL = (V - Vm) / std::complex<double>(0.0, w * Ld);
    const std::complex<double> iD = (V - Vm) / Rd + iL;
    const std::complex<double> iC(-w * Cf * vfq, w * Cf * vfd);
    const std::complex<double> iS = iC + iD;
    return { iS.real(), iS.imag(), iL.real(), iL.imag(), Vm.real(), Vm.imag() };
}

namespace {

constexpr double kCpFloor = -0.05;
constexpr double kNll = 0.002;
constexpr double kImag = 0.02;
constexpr double kFgsc = 600.0;
constexpr double kFrsc = 500.0;
constexpr double kTq = 0.02;
constexpr double kTecap = 0.005;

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

double clamp(double x, double lo, double hi) {
    return std::max(lo, std::min(hi, x));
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

double peak(double vll) {
    return vll * std::sqrt(2.0 / 3.0);
}

}

}

WT3plant::WT3plant(const std::string& symbol, const std::string& location,
    const std::vector<double>& plant_params, const std::vector<double>& controller_params,
    const std::vector<double>& filter_params)
    : RES_base(symbol, location) {
    readPlant(plant_params);
    vm_nominal_ = p_.Vm;
    initController(controller_params);
    readFilters(filter_params);
    validate();
    buildLayout();
    configureCore();
    Y_matrix.resize(2, 2);
}

void WT3plant::readPlant(const std::vector<double>& plant) {
    if (plant.size() != 40 && plant.size() != 43 && plant.size() != 45 && plant.size() != 46 && plant.size() != 47 && plant.size() != 48
        && plant.size() != 49 && plant.size() != 50)
        throw std::invalid_argument("WT3 plant_params needs 40, 43, 45, 46, 47, 48, 49 or 50 values.");
    p_.Pref = plant[0];
    p_.Qref = plant[1];
    p_.Vhv = plant[2];
    p_.Vm = peak(plant[2]);
    p_.omega = 2.0 * kPi * plant[3];
    p_.theta = plant[4];
    p_.Vdc = plant[5];
    p_.Smachine = plant[6];
    p_.Vstator = plant[7];
    p_.Vgsc = plant[8];
    const double Zs = p_.Vstator * p_.Vstator / p_.Smachine;
    p_.Rs = plant[9] * Zs;
    p_.Rs_pu_raw = plant[9];
    p_.Rr = plant[10] * Zs;
    p_.Rc = plant[11] * Zs;
    p_.Lm = plant[12] * Zs / p_.omega;
    p_.Lls = plant[13] * Zs / p_.omega;
    p_.Llr = plant[14] * Zs / p_.omega;
    p_.Llc = plant[15] * Zs / p_.omega;
    p_.Lrc = plant[16] * Zs / p_.omega;
    p_.turns = plant[17];
    p_.J = plant[18];
    p_.D = plant[19];
    p_.speed_pu = plant[20];
    p_.slip_max = plant[21];
    p_.Cdc = plant[22];
    p_.Lgsc = plant[23];
    p_.Lrsc = plant[24];
    p_.f_cut = plant[25];
    p_.radius = plant[26];
    p_.rho = plant[27];
    p_.v_wind = plant[28];
    p_.v_cutin = plant[29];
    p_.v_cutout = plant[30];
    p_.pitch_min = plant[31];
    p_.pitch_max = plant[32];
    p_.rpm_nom = plant[33];
    p_.Xl12 = plant[34];
    p_.Xl13 = plant[35];
    p_.Xl23 = plant[36];
    p_.CuL = plant[37];
    p_.i_max_pu = plant[38];
    p_.m_max_pu = plant[39];
    double imag_pu = kImag;
    double nll_pu = kNll;
    if (plant.size() >= 43) {
        p_.Rconv = plant[40];
        imag_pu = plant[41];
        nll_pu = plant[42];
        if (p_.Rconv < 0.0 || imag_pu <= 0.0 || nll_pu <= 0.0)
            throw std::invalid_argument("WT3 Rconv must be >= 0; Imag and NLL must be positive.");
    }

    p_.n2 = p_.Vhv / p_.Vgsc;
    p_.n3 = p_.Vhv / p_.Vstator;
    p_.Sconv = p_.slip_max * p_.Smachine;
    if (plant.size() >= 45) {   // converter rating and the PSCAD control structure
        if (plant[43] < 0.0)
            throw std::invalid_argument("WT3 Sconv_VA must be >= 0 (0 = slip_max Smachine).");
        if (plant[43] > 0.0) p_.Sconv = plant[43];
        p_.control_mode = static_cast<int>(std::lround(plant[44]));
        if (p_.control_mode != 0 && p_.control_mode != 1)
            throw std::invalid_argument("WT3 control_mode is 0 or 1.");
    }
    if (plant.size() >= 46) {   // stator breaker on-resistance (series, stator side)
        if (plant[45] < 0.0)
            throw std::invalid_argument("WT3 Rbrk_ohm must be >= 0.");
        p_.Rbrk = plant[45];
    }
    if (plant.size() >= 47) {   // per-unit base of the aerodynamic torque
        if (plant[46] < 0.0)
            throw std::invalid_argument("WT3 Ptorque_base_W must be >= 0 (0 = Smachine).");
        p_.Ptorque_base = plant[46];
    }
    if (plant.size() >= 49) {   // grid-side converter alone
        if (plant[48] != 0.0 && plant[48] != 1.0)
            throw std::invalid_argument("WT3 gsc_only is 0 or 1.");
        p_.gsc_only = plant[48] == 1.0;
    }
    if (plant.size() >= 50) {   // delay of the grid-side modulation
        if (plant[49] < 0.0)
            throw std::invalid_argument("WT3 gsc_delay_s must be >= 0.");
        p_.gsc_delay = plant[49];
    }
    if (plant.size() >= 48) {   // rated power, the per-unit base of the P and Q loops
        if (plant[47] < 0.0)
            throw std::invalid_argument("WT3 Prated_W must be >= 0 (0 = Pref).");
        p_.Prated = plant[47];
    }
    p_.Llr += p_.Lrsc * p_.turns * p_.turns;
    // Xrc_pu is the mutual leakage of the two rotor circuits (EMTDC's Xkd12, Canay): flux that links
    // the wound rotor and the cage but not the stator. It belongs to both rotor self-inductances as well as to their
    // mutual, L_rr = L_m + L_kd12 + L_lr, L_cc = L_m + L_kd12 + L_lc, L_rc = L_m + L_kd12.
    // Against PSCAD T1 (pscad_wt3): 1.3 % at 55 Hz and 100-700 Hz, 2.5 % at the 300 Hz maximum.
    p_.Llr += p_.Lrc;
    p_.Llc += p_.Lrc;

    const double wc = 2.0 * kPi * p_.f_cut;
    p_.Cf = 1.0 / (wc * wc * p_.Lgsc);
    p_.Ldamp = 5.0 * p_.Lgsc;
    p_.Cdamp = 0.5 * p_.Cf;
    p_.Rdamp = std::sqrt(p_.Ldamp / p_.Cdamp);

    const double Zhv = p_.Vhv * p_.Vhv / p_.Smachine;
    const double X1 = 0.5 * (p_.Xl12 + p_.Xl13 - p_.Xl23);
    const double X2 = 0.5 * (p_.Xl12 + p_.Xl23 - p_.Xl13);
    const double X3 = 0.5 * (p_.Xl13 + p_.Xl23 - p_.Xl12);
    const double Rw = (p_.CuL / 3.0) * Zhv;
    p_.R1 = Rw;
    p_.R2 = Rw;
    p_.R3 = Rw;
    p_.L1 = X1 * Zhv / p_.omega;
    p_.L2 = X2 * Zhv / p_.omega;
    p_.L3 = X3 * Zhv / p_.omega;
    p_.Lm_tr = (1.0 / imag_pu) * Zhv / p_.omega;
    p_.Rm_tr = (1.0 / nll_pu) * Zhv;
}

void WT3plant::initController(const std::vector<double>& controller_params) {
    controls_.clear();
    p_.ac_voltage = false;
    p_.q_loop = false;
    p_.decoupling = false;
    for (int i = 0; i < static_cast<int>(controller_params.size());) {
        for (const auto& name : controller_list) {
            if (i >= static_cast<int>(controller_params.size()))
                break;
            if (name == "decoupling") {
                p_.decoupling = controller_params[i] != 0.0;
                i += 1;
                continue;
            }
            const ControllerSlot slot = readControllerSlot(controller_params, i, "WT3 " + name, false);
            if (!slot.on) continue;
            const std::vector<double>& values = slot.gains;
            controls_[name] = slot.make(name);
            if (name == "pll_gsc") {
                p_.kp_pll_g = values[0];
                p_.ki_pll_g = values[1];
                controls_[name]->setReference({ 0.0 });
            }
            else if (name == "pll_rsc") {
                p_.kp_pll_r = values[0];
                p_.ki_pll_r = values[1];
                controls_[name]->setReference({ 0.0 });
            }
            else if (name == "dc_voltage") {
                p_.kp_dc = values[0];
                p_.ki_dc = values[1];
                controls_[name]->setReference({ 1.0 });
            }
            else if (name == "gsc_q") {
                p_.kp_gq = values[0];
                p_.ki_gq = values[1];
                controls_[name]->setReference({ 0.0 });
            }
            else if (name == "gsc") {
                p_.kp_gi = values[0];
                p_.ki_gi = values[1];
            }
            else if (name == "active_power") {
                p_.kp_p = values[0];
                p_.ki_p = values[1];
                controls_[name]->setReference({ 1.0 });
            }
            else if (name == "reactive_power") {
                p_.q_loop = true;
                p_.kp_q = values[0];
                p_.ki_q = values[1];
                controls_[name]->setReference({ p_.Qref / powerBase() });
            }
            else if (name == "ac_voltage") {
                p_.ac_voltage = true;
                p_.kp_v = values[0];
                p_.ki_v = values[1];
                controls_[name]->setReference({ 1.0 });
            }
            else if (name == "rsc_d") {
                p_.kp_rd = values[0];
                p_.ki_rd = values[1];
            }
            else if (name == "rsc_q") {
                p_.kp_rq = values[0];
                p_.ki_rq = values[1];
            }
            else if (name == "pitch") {
                p_.kp_pitch = values[0];
                p_.ki_pitch = values[1];
                controls_[name]->setReference({ 0.0 });
            }
            else {
                throw std::invalid_argument("Unknown WT3 controller " + name);
            }
            // References are per unit or come from the plant data (Qref); a non-zero JSON ref that differs is not used.
            const std::vector<double> used = controls_[name]->getReference();
            if (!slot.refs.empty() && !used.empty() && slot.refs[0] != 0.0
                && std::abs(slot.refs[0] - used[0]) > 1e-9 * std::max(1.0, std::abs(used[0])))
                std::cerr << "[WARN] WT3 " << element_symbol << ": controller '" << name << "' ref " << slot.refs[0]
                    << " is not used; the plant sets it to " << used[0] << " from its plant data." << std::endl;
        }
    }
    if (!controls_.count("pll_gsc") || !controls_.count("pll_rsc") || !controls_.count("dc_voltage")
        || !controls_.count("gsc_q") || !controls_.count("gsc") || !controls_.count("active_power")
        || !controls_.count("rsc_d") || !controls_.count("rsc_q") || !controls_.count("pitch"))
        throw std::invalid_argument("WT3 plant is missing a required controller.");
    if (!p_.q_loop && !p_.ac_voltage)
        throw std::invalid_argument("WT3 plant needs reactive_power or ac_voltage.");
}

void WT3plant::validate() const {
    if (p_.Lgsc <= 0.0 || p_.Cdc <= 0.0 || p_.J <= 0.0 || p_.Lm <= 0.0 || p_.f_cut <= 0.0)
        throw std::invalid_argument("WT3 inductances, capacitance, inertia and cutoff must be positive.");
    if (p_.Vhv <= 0.0 || p_.Vstator <= 0.0 || p_.Vgsc <= 0.0 || p_.Smachine <= 0.0 || p_.turns <= 0.0)
        throw std::invalid_argument("WT3 voltage, power and turns ratio must be positive.");
    if (p_.L1 <= 0.0 || p_.L2 <= 0.0 || p_.L3 <= 0.0)
        throw std::invalid_argument("WT3 transformer leakage is not positive. Check Xl12, Xl13 and Xl23.");
}

void WT3plant::buildLayout() {
    int k = 0;
    auto take = [&]() { return k++; };
    layout_.i1d = take(); layout_.i1q = take(); layout_.i2d = take(); layout_.i2q = take();
    layout_.isd = take(); layout_.isq = take();
    layout_.ird = take(); layout_.irq = take();
    layout_.icd = take(); layout_.icq = take();
    layout_.imd = take(); layout_.imq = take();
    layout_.xi_pll_g = take(); layout_.theta_g = take();
    layout_.xi_pll_r = take(); layout_.theta_r = take();
    layout_.xi_dc = take(); layout_.xi_gq = take();
    layout_.xi_gid = take(); layout_.xi_giq = take();
    layout_.xi_p = take();
    layout_.xi_q = p_.q_loop ? take() : -1;
    layout_.xi_v = p_.ac_voltage ? take() : -1;
    layout_.xi_rd = take(); layout_.xi_rq = take();
    layout_.xi_pitch = take(); layout_.omega = take(); layout_.v_dc = take();
    for (int id = 0; id < F_COUNT; ++id) {   // measurement filters, in the order of filter_list
        Filter& f = filt_[id];
        f.base = -1;
        if (!f.on)
            continue;
        f.base = k;
        k += f.channels * f.statesPerChannel();
    }
    layout_.i_gd = take(); layout_.i_gq = take();
    layout_.v_fd = take(); layout_.v_fq = take();
    layout_.i_dd = take(); layout_.i_dq = take();
    layout_.v_cd = take(); layout_.v_cq = take();
    layout_.delay = -1;
    if (p_.gsc_delay > 0.0) { layout_.delay = k; k += 2 * 2; }   // Padé delay of the GSC modulation (order 2)
    layout_.n = k;
}

void WT3plant::readFilters(const std::vector<double>& fp) {
    size_t i = 0;
    modular_ = false;
    for (int id = 0; id < F_COUNT; ++id) {
        Filter& f = filt_[id];
        f.channels = (id == F_GV || id == F_GI || id == F_RI || id == F_RP) ? 2 : 1;
        i = f.read(fp, i, "WT3 filter '" + filter_list[id] + "': ", { 0, 1, 2, 3 });
        modular_ = modular_ || f.on;
    }
    if (i < fp.size())
        throw std::invalid_argument("WT3 filter_params has more values than the " + std::to_string(F_COUNT) + " filter slots.");
    modular_ = false;
    for (int id = 0; id < F_RP; ++id) modular_ = modular_ || filt_[id].on;   // the two rotor-side slots are additions
    if (modular_)
        return;
    // no slot given: the original fixed filters
    auto second = [&](int id, double f_Hz) { filt_[id].on = true; filt_[id].shape = 0; filt_[id].f = f_Hz; filt_[id].zeta = 1.0; };
    auto first = [&](int id, double T) { filt_[id].on = true; filt_[id].shape = 0; filt_[id].T = T; };
    second(F_GV, kFgsc);
    second(F_GI, kFgsc);
    second(F_RI, kFrsc);
    first(F_QG, kTq);
    first(F_DC, kTecap);
}

void WT3plant::configureCore() {
    using GC = gsc::GridConverterCore;
    GC::Plant pl;
    pl.omega = p_.omega;
    pl.L1 = p_.Lgsc;
    pl.R1 = p_.Rconv;
    GC::Layout lo;
    lo.i1 = layout_.i_gd;
    lo.xi_pll = layout_.xi_pll_g;
    lo.theta = layout_.theta_g;
    lo.xi_d = layout_.xi_dc;
    lo.xi_q = layout_.xi_gq;
    lo.xi_occ = layout_.xi_gid;
    lo.delay = layout_.delay;
    GC::Control ct;
    // Delay between the grid-side voltage order and the bridge. PSCAD's averaged bridge has no
    // delay block, but its controlled sources use the controls of the previous solution step (offline_gsc.md, T1b):
    // one time step, 10 us in the scans. T1b (grid-side converter alone) against PSCAD: without the delay the 450 Hz
    // resonance and the 600 Hz dip are 10 % less damped in PSCAD; with gsc_delay_s = 1e-5 the error at 450 Hz is 5 %
    // (17 % without).
    if (p_.gsc_delay > 0.0) { ct.t_delay = p_.gsc_delay; ct.pade_order = 2; }
    ct.pll = controls_.at("pll_gsc").get();
    ct.d = controls_.at("dc_voltage").get();
    ct.dloop = GC::DLoop::DcVoltage;
    ct.q = controls_.at("gsc_q").get();
    ct.qloop = GC::QLoop::Power;
    ct.occ = controls_.at("gsc").get();
    ct.decoupling = p_.decoupling;
    ct.decoupling_pll = false;                                  // decoupling at the nominal frequency
    ct.L_dec = p_.Lgsc / (p_.Vgsc * p_.Vgsc / p_.Sconv);        // per unit: omega L / Z_base
    ct.k_ff = 1.0;
    ct.i_limit = p_.i_max_pu;
    ct.limit_d_first = true;                                    // the DC-voltage axis keeps its current
    ct.v_limit = p_.m_max_pu;
    core_.configure(pl, lo, ct);

    // rotor-side converter: control only; current loops with their own gains on d and q
    rsc_occ_ = std::make_unique<ProportionalIntegralController>("rsc_occ", std::vector<double>{ p_.kp_rd, p_.kp_rq },
        std::vector<double>{ p_.ki_rd, p_.ki_rq }, std::vector<double>{ 0.0, 0.0 });
    GC::Plant pr;
    pr.omega = p_.omega;
    pr.external = true;
    GC::Layout lr;
    lr.theta = layout_.theta_r;
    lr.xi_d = layout_.xi_p;
    lr.xi_q = layout_.xi_q;
    lr.xi_vac = layout_.xi_v;
    lr.xi_occ = layout_.xi_rd;
    GC::Control cr;
    cr.d = controls_.at("active_power").get();
    cr.dloop = GC::DLoop::Power;
    cr.q = p_.q_loop ? controls_.at("reactive_power").get() : nullptr;
    cr.vac = p_.ac_voltage ? controls_.at("ac_voltage").get() : nullptr;
    cr.qloop = (p_.q_loop && p_.ac_voltage) ? GC::QLoop::PowerAndVoltage
        : p_.q_loop ? GC::QLoop::Power : GC::QLoop::AcVoltage;
    cr.occ = rsc_occ_.get();
    cr.decoupling = false;
    cr.k_ff = 0.0;
    cr.i_limit = p_.i_max_pu;        // keeps i_q, then i_d
    cr.v_limit = p_.m_max_pu;
    rsc_core_.configure(pr, lr, cr);
}

Eigen::VectorXd WT3plant::evaluate(const Eigen::VectorXd& x, const Eigen::VectorXd& u, Eigen::Vector2d* port) {
    Eigen::VectorXd F = Eigen::VectorXd::Zero(layout_.n);
    const double w = p_.omega;
    const double vd = u(0);
    const double vq = u(1);
    const double isd = x(layout_.isd), isq = x(layout_.isq);
    const double ird = x(layout_.ird), irq = x(layout_.irq);
    const double icd = x(layout_.icd), icq = x(layout_.icq);
    const double i1d = x(layout_.i1d), i1q = x(layout_.i1q);
    const double i2d = x(layout_.i2d), i2q = x(layout_.i2q);
    const double igd = x(layout_.i_gd), igq = x(layout_.i_gq);
    const double vfd = x(layout_.v_fd), vfq = x(layout_.v_fq);
    const double idd = x(layout_.i_dd), idq = x(layout_.i_dq);
    const double vcd = x(layout_.v_cd), vcq = x(layout_.v_cq);
    const double imd = x(layout_.imd), imq = x(layout_.imq);
    const double omega_pu = x(layout_.omega);
    const double v_dc = x(layout_.v_dc);
    const double theta_r = x(layout_.theta_r);

    const double n3 = p_.n3;
    const double R3r = p_.R3 / (n3 * n3) + p_.Rbrk;   // stator winding of the transformer + stator breaker
    const double L3r = p_.L3 / (n3 * n3);
    const double i3d = -isd / n3;
    const double i3q = -isq / n3;
    const double vn_d = p_.Rm_tr * (i1d + i2d + i3d - imd);
    const double vn_q = p_.Rm_tr * (i1q + i2q + i3q - imq);

    const double Lss = p_.Lls + p_.Lm + L3r;
    const double Lrr = p_.Llr + p_.Lm;
    const double Lcc = p_.Llc + p_.Lm;
    const double Lsr = p_.Lm;
    const double Lsc = p_.Lm;
    const double Lrc = p_.Lm + p_.Lrc;
    const double Rs = p_.Rs + R3r;
    const double ws = w * (1.0 - omega_pu);

    const double psid = (p_.Lls + p_.Lm) * isd + Lsr * ird + Lsc * icd;
    const double psiq = (p_.Lls + p_.Lm) * isq + Lsr * irq + Lsc * icq;
    const double psrd = Lsr * isd + Lrr * ird + Lrc * icd;
    const double psrq = Lsr * isq + Lrr * irq + Lrc * icq;
    const double pscd = Lsc * isd + Lrc * ird + Lcc * icd;
    const double pscq = Lsc * isq + Lrc * irq + Lcc * icq;

    const double Vpg = peak(p_.Vgsc);
    const double Ipg = p_.Sconv * std::sqrt(2.0 / 3.0) / p_.Vgsc;
    const double Vps = peak(p_.Vstator);
    const double Ips = p_.Smachine * std::sqrt(2.0 / 3.0) / p_.Vstator;

    // grid-side converter: the shared core in the controller's per unit (voltages on Vpg, currents on Ipg)
    const auto gsc_r = core_.evaluate(x, Eigen::Vector2d(vfd, vfq), v_dc, F,
        [&](const gsc::GridConverterCore::Signals& s) {
            gsc::GridConverterCore::Measured m;
            const double bus_df = filt_[F_GV].apply(0, x, s.v_t_c(0), F);
            const double bus_qf = filt_[F_GV].apply(1, x, s.v_t_c(1), F);
            m.v_pll_q = (p_.control_mode == 1 ? s.v_t_c(1) : bus_qf) / Vpg;   // PSCAD: PLL on the raw voltage
            m.v_ff = Eigen::Vector2d(bus_df / Vpg, bus_qf / Vpg);
            m.i_loop = Eigen::Vector2d(filt_[F_GI].apply(0, x, s.i1_c(0), F) / Ipg,
                filt_[F_GI].apply(1, x, s.i1_c(1), F) / Ipg);
            // control_mode 1: Q at the transformer side of the filter (PSCAD Q_GS includes the filter)
            const double Qgsc = p_.control_mode == 1 ? 1.5 * p_.n2 * (vfq * i2d - vfd * i2q)
                                                     : 1.5 * (vfq * igd - vfd * igq);
            m.Q = filt_[F_QG].apply(0, x, Qgsc / p_.Sconv, F);
            // The bridge low-pass on Ecap is 5 ms. The DC regulator uses that voltage.
            m.V_dc = filt_[F_DC].apply(0, x, v_dc, F) / p_.Vdc;
            m.k_mod = Vpg * (filt_[F_MOD].on ? filt_[F_MOD].apply(0, x, v_dc, F) / p_.Vdc : 1.0);
            return m;
        });
    const double mdc = gsc_r.meas.k_mod / Vpg;   // 1 unless modulation_dc is on
    const double ed = gsc_r.v_conv(0), eq = gsc_r.v_conv(1);

    const double ipd = -i1d;
    const double ipq = -i1q;
    const double Pport = 1.5 * (vd * ipd + vq * ipq);
    const double Qport = 1.5 * (vq * ipd - vd * ipq);
    const double p_base = powerBase();
    // rotor-side converter: the shared core as control only (the rotor circuit is the machine's). d axis:
    // active power; q axis: reactive power, AC voltage, or the voltage loop on top of the Q reference.
    // The rotor-side PLL stays below: its input needs the stator-current derivative.
    if (layout_.xi_q >= 0)
        controls_.at("reactive_power")->setReference({ p_.Qref / p_base });
    rsc_core_.control().q_base = p_.Qref / p_base;
    // The voltage-loop output is the Q reference in per unit of Pref, as the Q loop's own
    // reference (PSCAD Qref_pu_); it is not scaled again by 1/Pref.
    rsc_core_.control().vac_gain = 1.0;
    if (p_.control_mode == 1)   // PSCAD MPPT: Pref_pu = min(1.2, 0.5787 w^3), 0.5787 = 1 / 1.2^3
        controls_.at("active_power")->setReference({ p_scale_ * std::min(1.2, p_.Pref / p_base * std::pow(omega_pu / p_.speed_pu, 3)) });
    else
        controls_.at("active_power")->setReference({ p_scale_ * p_.Pref / p_base });
    const double mdc_r = mdc;
    rsc_core_.setExternalCurrent(Eigen::Vector2d(ird, irq));
    const auto rsc_r = rsc_core_.evaluate(x, Eigen::Vector2d::Zero(), v_dc, F,
        [&](const gsc::GridConverterCore::Signals& s) {
            gsc::GridConverterCore::Measured m;
            m.i_loop = Eigen::Vector2d(filt_[F_RI].apply(0, x, s.i1_c(0), F) * p_.turns / Ipg,
                filt_[F_RI].apply(1, x, s.i1_c(1), F) * p_.turns / Ipg);
            m.P = filt_[F_RP].apply(0, x, Pport / p_base, F);
            m.Q = filt_[F_RP].apply(1, x, Qport / p_base, F);
            m.V_ac = filt_[F_RV].apply(0, x, std::hypot(vd, vq) / p_.Vm, F);
            m.k_mod = rotorVoltageBase() * p_.turns * mdc_r;
            return m;
        });
    double vrd_c = rsc_r.v_conv(0), vrq_c = rsc_r.v_conv(1);

    Eigen::Matrix3d L;
    L << Lss, Lsr, Lsc,
         Lsr, Lrr, Lrc,
         Lsc, Lrc, Lcc;
    Eigen::Vector3d rhs_d, rhs_q;
    rhs_d << vn_d / n3 - Rs * isd + w * (psiq + L3r * isq),
             vrd_c - p_.Rr * ird + ws * psrq,
             -p_.Rc * icd + ws * pscq;
    rhs_q << vn_q / n3 - Rs * isq - w * (psid + L3r * isd),
             vrq_c - p_.Rr * irq - ws * psrd,
             -p_.Rc * icq - ws * pscd;
    const auto ldlt = L.ldlt();
    Eigen::Vector3d di_d = ldlt.solve(rhs_d);
    Eigen::Vector3d di_q = ldlt.solve(rhs_q);
    double Pdc_ff = 0.0;
    if (p_.control_mode == 1) {
        // PSCAD slip feed-forward vr = PI - (V1 / TRN) dw, V1 the R-compensated stator voltage at the transformer's
        // stator winding, in stator-referred volts dw mdc times V1. v_pin depends on the
        // stator-current derivative (transformer leakage), so the loop is closed by a few fixed-point passes
        // (the coupling is the transformer's L3, 0.0005 pu).
        const double dw = std::max(omega_pu - 1.0, 1e-6);
        const double vr0d = vrd_c, vr0q = vrq_c;
        for (int it = 0; it < 4; ++it) {
            const double vpd = vn_d / n3 - R3r * isd - L3r * di_d(0) + w * L3r * isq;
            const double vpq = vn_q / n3 - R3r * isq - L3r * di_q(0) - w * L3r * isd;
            // In the controller frame PSCAD's term is -(dw / TRN) (V1d, -V1q): its rotor-side q sign flips (on the
            // measured current and on the voltage order) do not apply to V1q, so the q part has the opposite sign of
            // the slip voltage -dw V1. V1q is 0 at the operating point; the sign acts in small signal only.
            const Eigen::Vector2d v1 = gsc::toControl(theta_r, Eigen::Vector2d(vpd - ctrlRs() * isd, vpq - ctrlRs() * isq));
            const Eigen::Vector2d ffg = gsc::toGrid(theta_r, Eigen::Vector2d(-dw * mdc * v1(0),
                dw * mdc * v1(1)));
            const double ffd = ffg(0), ffq = ffg(1);
            vrd_c = vr0d + ffd;
            vrq_c = vr0q + ffq;
            rhs_d(1) = vrd_c - p_.Rr * ird + ws * psrq;
            rhs_q(1) = vrq_c - p_.Rr * irq - ws * psrd;
            di_d = ldlt.solve(rhs_d);
            di_q = ldlt.solve(rhs_q);
            Pdc_ff = 1.5 * (ffd * ird + ffq * irq);
        }
    }
    F(layout_.isd) = di_d(0); F(layout_.ird) = di_d(1); F(layout_.icd) = di_d(2);
    F(layout_.isq) = di_q(0); F(layout_.irq) = di_q(1); F(layout_.icq) = di_q(2);

    const double vpin_d = vn_d / n3 - R3r * isd - L3r * di_d(0) + w * L3r * isq;
    const double vpin_q = vn_q / n3 - R3r * isq - L3r * di_q(0) - w * L3r * isd;
    double ed_r = 0.0, eq_r = 0.0;
    toControl(theta_r, vpin_d - ctrlRs() * isd, vpin_q - ctrlRs() * isq, ed_r, eq_r);
    const Eigen::VectorXd pll_r = controls_.at("pll_rsc")->define_equations(
        x(layout_.xi_pll_r), -eq_r / Vps, 0.0);
    F(layout_.xi_pll_r) = pll_r(0);
    F(layout_.theta_r) = pll_r(1);

    F(layout_.i1d) = (vd - vn_d - p_.R1 * i1d + w * p_.L1 * i1q) / p_.L1;
    F(layout_.i1q) = (vq - vn_q - p_.R1 * i1q - w * p_.L1 * i1d) / p_.L1;
    F(layout_.i2d) = (p_.n2 * vfd - vn_d - p_.R2 * i2d + w * p_.L2 * i2q) / p_.L2;
    F(layout_.i2q) = (p_.n2 * vfq - vn_q - p_.R2 * i2q - w * p_.L2 * i2d) / p_.L2;
    F(layout_.i_dd) = (vfd - vcd + w * p_.Ldamp * idq) / p_.Ldamp;
    F(layout_.i_dq) = (vfq - vcq - w * p_.Ldamp * idd) / p_.Ldamp;
    const double iRd = (vfd - vcd) / p_.Rdamp;
    const double iRq = (vfq - vcq) / p_.Rdamp;
    F(layout_.v_cd) = (iRd + idd + w * p_.Cdamp * vcq) / p_.Cdamp;
    F(layout_.v_cq) = (iRq + idq - w * p_.Cdamp * vcd) / p_.Cdamp;
    const double icf_d = igd - p_.n2 * i2d - (iRd + idd);
    const double icf_q = igq - p_.n2 * i2q - (iRq + idq);
    F(layout_.v_fd) = (icf_d + w * p_.Cf * vfq) / p_.Cf;
    F(layout_.v_fq) = (icf_q - w * p_.Cf * vfd) / p_.Cf;
    F(layout_.imd) = (vn_d + w * p_.Lm_tr * imq) / p_.Lm_tr;
    F(layout_.imq) = (vn_q - w * p_.Lm_tr * imd) / p_.Lm_tr;

    const double vdc_use = (std::abs(v_dc) < 1.0) ? ((v_dc >= 0.0) ? 1.0 : -1.0) : v_dc;
    const double Pdc_g = gsc_r.p_conv;
    const double Pdc_r = rsc_r.p_conv + Pdc_ff;
    F(layout_.v_dc) = -(Pdc_g + Pdc_r) / (p_.Cdc * vdc_use);

    const bool running = p_.v_wind >= p_.v_cutin && p_.v_wind <= p_.v_cutout && omega_pu > 1e-3;
    const Eigen::VectorXd pitch = controls_.at("pitch")->define_equations(
        x(layout_.xi_pitch), p_.speed_pu - omega_pu, 0.0);
    const double beta_cmd = pitch(1);
    const double beta = clamp(beta_cmd, p_.pitch_min, p_.pitch_max);
    const bool saturated = beta_cmd > p_.pitch_max || beta_cmd < p_.pitch_min;
    F(layout_.xi_pitch) = (running && !saturated) ? pitch(0) : 0.0;
    const double omega_m = omega_pu * p_.rpm_nom * 2.0 * kPi / 60.0;
    double p_mech = 0.0;
    if (running && p_.v_wind > 0.0 && omega_m > 0.0) {
        const double lambda = omega_m * p_.radius / p_.v_wind;
        p_mech = 0.5 * p_.rho * kPi * p_.radius * p_.radius * p_.v_wind * p_.v_wind * p_.v_wind
            * (cpGE(lambda, beta) + cpOffset());
    }
    const double tm = (omega_pu > 1e-3) ? p_mech / (torqueBase() * omega_pu) : 0.0;
    const double te = (psid * isq - psiq * isd) * w / (Vps * Ips);
    F(layout_.omega) = (running ? (tm + te - p_.D * omega_pu) / p_.J : -omega_pu);

    if (p_.gsc_only) {
        // PSCAD T1b: the rotor-side converter blocked and the stator breaker open. The machine
        // carries no current, the rotor-side controls and the shaft are inactive: their states are held (relaxed to
        // their rest value with a 0.1 ms time constant, which keeps the Jacobian regular), so the plant is the
        // grid-side converter with its reactor, the AC filter, the DC link and the unit transformer.
        const double tau = 1.0e-4;
        auto hold = [&](int i, double rest) { if (i >= 0) F(i) = (rest - x(i)) / tau; };
        for (int i : { layout_.isd, layout_.isq, layout_.ird, layout_.irq, layout_.icd, layout_.icq,
                       layout_.xi_pll_r, layout_.theta_r, layout_.xi_p, layout_.xi_q, layout_.xi_v,
                       layout_.xi_rd, layout_.xi_rq, layout_.xi_pitch })
            hold(i, 0.0);
        hold(layout_.omega, p_.speed_pu);
        for (int id : { F_RI, F_RP, F_RV }) {
            const Filter& f = filt_[id];
            if (!f.on || f.base < 0) continue;
            for (int k = 0; k < f.channels * f.statesPerChannel(); ++k) hold(f.base + k, 0.0);
        }
    }
    if (port)
        *port << ipd, ipq;
    return F;
}

Eigen::VectorXd WT3plant::initialState() const {
    Eigen::VectorXd x = Eigen::VectorXd::Zero(layout_.n);
    const double w = p_.omega;
    const double vd = p_.Vm * std::cos(p_.theta);
    const double vq = p_.Vm * std::sin(p_.theta);
    const double n2 = p_.n2;
    const double n3 = p_.n3;
    const double L3r = p_.L3 / (n3 * n3);
    const double R3r = p_.R3 / (n3 * n3) + p_.Rbrk;   // stator winding of the transformer + stator breaker
    const double Lm = p_.Lm;
    const double Lss0 = p_.Lls + Lm;
    const double Lrr = p_.Llr + Lm;
    const double Lcc = p_.Llc + Lm;
    const double Lrc = Lm + p_.Lrc;
    const double Rs = p_.Rs + R3r;
    const double ws = w * (1.0 - p_.speed_pu);
    const double denom = vd * vd + vq * vq;
    const double ipd = (2.0 / 3.0) * (vd * p_.Pref + vq * p_.Qref) / denom;
    const double ipq = (2.0 / 3.0) * (vq * p_.Pref - vd * p_.Qref) / denom;
    const double i1d = -ipd;
    const double i1q = -ipq;
    const double Vpg = peak(p_.Vgsc);
    const double Ipg = p_.Sconv * std::sqrt(2.0 / 3.0) / p_.Vgsc;
    const double Vps = peak(p_.Vstator);
    const double Ips = p_.Smachine * std::sqrt(2.0 / 3.0) / p_.Vstator;

    // Columns: isd isq ird irq icd icq vrd vrq imd imq vnd vnq ed eq.
    // The reactor current is the free variable. The filter current returns through winding 2.
    constexpr int N = 14;
    auto circuit = [&](double igd, double igq) {
        double sd = 0.0, sq = 0.0;
        Eigen::VectorXd solved = Eigen::VectorXd::Zero(N);
        for (int it = 0; it < 12; ++it) {
            const double i2d = (igd - sd) / n2;
            const double i2q = (igq - sq) / n2;
            Eigen::MatrixXd A = Eigen::MatrixXd::Zero(N, N);
            Eigen::VectorXd b = Eigen::VectorXd::Zero(N);
            A(0, 10) = -1.0; b(0) = -vd + p_.R1 * i1d - w * p_.L1 * i1q;
            A(1, 11) = -1.0; b(1) = -vq + p_.R1 * i1q + w * p_.L1 * i1d;
            A(2, 10) = 1.0; A(2, 9) = w * p_.Lm_tr;
            A(3, 11) = 1.0; A(3, 8) = -w * p_.Lm_tr;
            A(4, 10) = 1.0; A(4, 0) = p_.Rm_tr / n3; A(4, 8) = p_.Rm_tr; b(4) = p_.Rm_tr * (i1d + i2d);
            A(5, 11) = 1.0; A(5, 1) = p_.Rm_tr / n3; A(5, 9) = p_.Rm_tr; b(5) = p_.Rm_tr * (i1q + i2q);
            A(6, 10) = 1.0 / n3; A(6, 0) = -Rs; A(6, 1) = w * (Lss0 + L3r); A(6, 3) = w * Lm; A(6, 5) = w * Lm;
            A(7, 11) = 1.0 / n3; A(7, 1) = -Rs; A(7, 0) = -w * (Lss0 + L3r); A(7, 2) = -w * Lm; A(7, 4) = -w * Lm;
            A(8, 6) = 1.0; A(8, 2) = -p_.Rr; A(8, 1) = ws * Lm; A(8, 3) = ws * Lrr; A(8, 5) = ws * Lrc;
            A(9, 7) = 1.0; A(9, 3) = -p_.Rr; A(9, 0) = -ws * Lm; A(9, 2) = -ws * Lrr; A(9, 4) = -ws * Lrc;
            A(10, 4) = -p_.Rc; A(10, 1) = ws * Lm; A(10, 3) = ws * Lrc; A(10, 5) = ws * Lcc;
            A(11, 5) = -p_.Rc; A(11, 0) = -ws * Lm; A(11, 2) = -ws * Lrc; A(11, 4) = -ws * Lcc;
            A(12, 12) = n2; A(12, 10) = -1.0;
            b(12) = n2 * p_.Rconv * igd - n2 * w * p_.Lgsc * igq + p_.R2 * i2d - w * p_.L2 * i2q;
            A(13, 13) = n2; A(13, 11) = -1.0;
            b(13) = n2 * p_.Rconv * igq + n2 * w * p_.Lgsc * igd + p_.R2 * i2q + w * p_.L2 * i2d;
            solved = A.colPivHouseholderQr().solve(b);
            const double vfd = solved(12) - p_.Rconv * igd + w * p_.Lgsc * igq;
            const double vfq = solved(13) - p_.Rconv * igq - w * p_.Lgsc * igd;
            const FilterShunt shunt = filterShunt(
                vfd, vfq, w, p_.Cf, p_.Rdamp, p_.Ldamp, p_.Cdamp);
            sd = shunt.i_d;
            sq = shunt.i_q;
        }
        return solved;
    };
    auto pcc = [&](double igd, double igq, const Eigen::VectorXd& sol, double& vd_p, double& vq_p) {
        vd_p = sol(12) - p_.Rconv * igd + w * p_.Lgsc * igq;
        vq_p = sol(13) - p_.Rconv * igq - w * p_.Lgsc * igd;
    };
    // Q of the GSC Q loop: at the reactor, or (control_mode 1) at the transformer side of the filter
    auto qloop = [&](double igd_, double igq_, double vpd, double vpq) {
        if (p_.control_mode != 1) return 1.5 * (vpq * igd_ - vpd * igq_);
        const FilterShunt sh = filterShunt(vpd, vpq, w, p_.Cf, p_.Rdamp, p_.Ldamp, p_.Cdamp);
        return 1.5 * (vpq * (igd_ - sh.i_d) - vpd * (igq_ - sh.i_q));
    };
    const double Pst = p_.Pref / std::max(p_.speed_pu, 1e-3);
    double igd = (p_.Pref - Pst) / (1.5 * Vpg);
    double igq = 0.0;
    Eigen::VectorXd z = circuit(igd, igq);
    for (int k = 0; k < 12; ++k) {
        double vpd = 0.0, vpq = 0.0;
        pcc(igd, igq, z, vpd, vpq);
        const double q = qloop(igd, igq, vpd, vpq);
        const double pdc = 1.5 * (z(12) * igd + z(13) * igq + z(6) * z(2) + z(7) * z(3));
        if (std::abs(q) < 1.0 && std::abs(pdc) < 1.0)
            break;
        const double h = 1e-4 * std::max(1.0, std::hypot(igd, igq));
        const Eigen::VectorXd zd = circuit(igd + h, igq);
        const Eigen::VectorXd zq = circuit(igd, igq + h);
        double vpd_d = 0.0, vpq_d = 0.0, vpd_q = 0.0, vpq_q = 0.0;
        pcc(igd + h, igq, zd, vpd_d, vpq_d);
        pcc(igd, igq + h, zq, vpd_q, vpq_q);
        const double qd = qloop(igd + h, igq, vpd_d, vpq_d);
        const double pd = 1.5 * (zd(12) * (igd + h) + zd(13) * igq + zd(6) * zd(2) + zd(7) * zd(3));
        const double qq = qloop(igd, igq + h, vpd_q, vpq_q);
        const double pq = 1.5 * (zq(12) * igd + zq(13) * (igq + h) + zq(6) * zq(2) + zq(7) * zq(3));
        Eigen::Matrix2d J;
        J << (pd - pdc) / h, (pq - pdc) / h,
             (qd - q) / h, (qq - q) / h;
        const Eigen::Vector2d step = J.colPivHouseholderQr().solve(Eigen::Vector2d(-pdc, -q));
        igd += step(0);
        igq += step(1);
        z = circuit(igd, igq);
    }

    const double isd = z(0), isq = z(1), ird = z(2), irq = z(3), icd = z(4), icq = z(5);
    const double vrd = z(6), vrq = z(7);
    const double ed = z(12), eq = z(13);
    double vbd = 0.0, vbq = 0.0;
    pcc(igd, igq, z, vbd, vbq);
    const FilterShunt shunt = filterShunt(vbd, vbq, w, p_.Cf, p_.Rdamp, p_.Ldamp, p_.Cdamp);
    const double i2d0 = (igd - shunt.i_d) / n2;
    const double i2q0 = (igq - shunt.i_q) / n2;
    const double psid = Lss0 * isd + Lm * ird + Lm * icd;
    const double psiq = Lss0 * isq + Lm * irq + Lm * icq;
    const double vpin_d = z(10) / n3 - R3r * isd + w * L3r * isq;
    const double vpin_q = z(11) / n3 - R3r * isq - w * L3r * isd;
    const double theta_g = std::atan2(vbq, vbd);
    const double theta_r = std::atan2(vpin_q - ctrlRs() * isq, vpin_d - ctrlRs() * isd);

    x(layout_.i1d) = i1d; x(layout_.i1q) = i1q;
    x(layout_.i2d) = i2d0; x(layout_.i2q) = i2q0;
    x(layout_.i_gd) = igd; x(layout_.i_gq) = igq;
    x(layout_.v_fd) = vbd; x(layout_.v_fq) = vbq;
    x(layout_.i_dd) = shunt.iLd; x(layout_.i_dq) = shunt.iLq;
    x(layout_.v_cd) = shunt.vmd; x(layout_.v_cq) = shunt.vmq;
    x(layout_.isd) = isd; x(layout_.isq) = isq;
    x(layout_.ird) = ird; x(layout_.irq) = irq;
    x(layout_.icd) = icd; x(layout_.icq) = icq;
    x(layout_.imd) = z(8); x(layout_.imq) = z(9);
    x(layout_.omega) = p_.speed_pu;
    x(layout_.v_dc) = p_.Vdc;
    filt_[F_DC].init(0, p_.Vdc, x);
    filt_[F_MOD].init(0, p_.Vdc, x);
    x(layout_.theta_g) = theta_g;
    x(layout_.theta_r) = theta_r;

    double bus_d = 0.0, bus_q = 0.0, igc_d = 0.0, igc_q = 0.0;
    toControl(theta_g, vbd, vbq, bus_d, bus_q);
    toControl(theta_g, igd, igq, igc_d, igc_q);
    filt_[F_GV].init(0, bus_d, x); filt_[F_GV].init(1, bus_q, x);
    filt_[F_GI].init(0, igc_d, x); filt_[F_GI].init(1, igc_q, x);
    filt_[F_QG].init(0, qloop(igd, igq, vbd, vbq) / p_.Sconv, x);
    double ird_c = 0.0, irq_c = 0.0, vrd_c = 0.0, vrq_c = 0.0, ed_c = 0.0, eq_c = 0.0;
    toControl(theta_r, ird, irq, ird_c, irq_c);
    toControl(theta_r, vrd, vrq, vrd_c, vrq_c);
    toControl(theta_g, ed, eq, ed_c, eq_c);
    filt_[F_RI].init(0, ird_c, x);
    filt_[F_RI].init(1, irq_c, x);
    const double ird_pu = ird_c * p_.turns / Ipg;
    const double irq_pu = irq_c * p_.turns / Ipg;
    const double igd_pu = igc_d / Ipg;
    const double igq_pu = igc_q / Ipg;
    const double xg = w * p_.Lgsc / (p_.Vgsc * p_.Vgsc / p_.Sconv);
    const double dec_d = p_.decoupling ? -xg * igq_pu : 0.0;
    const double dec_q = p_.decoupling ? xg * igd_pu : 0.0;
    if (p_.ki_p > 0.0) x(layout_.xi_p) = ird_pu / p_.ki_p;
    if (p_.ki_q > 0.0 && layout_.xi_q >= 0) x(layout_.xi_q) = -irq_pu / p_.ki_q;
    if (p_.ki_rd > 0.0) x(layout_.xi_rd) = (vrd_c / (rotorVoltageBase() * p_.turns)) / p_.ki_rd;
    if (p_.ki_rq > 0.0) x(layout_.xi_rq) = (vrq_c / (rotorVoltageBase() * p_.turns)) / p_.ki_rq;
    {   // rotor-side P, Q and voltage filters at the operating point
        const double pb = powerBase();
        filt_[F_RP].init(0, p_.Pref / pb, x);
        filt_[F_RP].init(1, p_.Qref / pb, x);
        filt_[F_RV].init(0, 1.0, x);
    }
    if (p_.ki_gi > 0.0) {
        x(layout_.xi_gid) = (ed_c / Vpg - dec_d - bus_d / Vpg) / p_.ki_gi;
        x(layout_.xi_giq) = (eq_c / Vpg - dec_q - bus_q / Vpg) / p_.ki_gi;
    }
    if (p_.ki_dc > 0.0) x(layout_.xi_dc) = -igd_pu / p_.ki_dc;
    if (p_.ki_gq > 0.0) x(layout_.xi_gq) = -igq_pu / p_.ki_gq;

    const double te = (psid * isq - psiq * isd) * w / (Vps * Ips);
    const double p_mech = (-te + p_.D * p_.speed_pu) * torqueBase() * p_.speed_pu;
    double lo = p_.pitch_min, hi = p_.pitch_max;
    const double omega_m = p_.speed_pu * p_.rpm_nom * 2.0 * kPi / 60.0;
    const double lambda = (p_.v_wind > 0.0) ? omega_m * p_.radius / p_.v_wind : 0.0;
    auto aero = [&](double beta) {
        return 0.5 * p_.rho * kPi * p_.radius * p_.radius
            * p_.v_wind * p_.v_wind * p_.v_wind * (cpGE(lambda, beta) + cpOffset());
    };
    for (int k = 0; k < 50; ++k) {
        const double mid = 0.5 * (lo + hi);
        if (aero(mid) > p_mech)
            lo = mid;
        else
            hi = mid;
    }
    const double pitch = 0.5 * (lo + hi);
    if (p_.ki_pitch > 0.0)
        x(layout_.xi_pitch) = pitch / p_.ki_pitch;
    return x;
}

double WT3plant::rotorVoltageBase() const {
    return peak(p_.control_mode == 1 ? p_.Vstator : p_.Vgsc);
}

Eigen::MatrixXd WT3plant::computeStateDerivatives(const Eigen::VectorXd& x, const Eigen::VectorXd& u) {
    return evaluate(x, u, nullptr);
}

void WT3plant::update_operating_point(double Vm, double theta, double Pac, double Qac, double Vdc, double Pdc) {
    (void)Pdc;
    // Only the operating voltage changes. The transformer keeps its nominal ratios (Vll_rms / Vgsc and
    // Vll_rms / Vstator), so the low-voltage windings follow the terminal voltage.
    if (Vm > 0.0)
        p_.Vm = Vm;
    p_.theta = theta;
    p_.Pref = Pac;
    p_.Qref = Qac;
    if (controls_.count("reactive_power"))
        controls_.at("reactive_power")->setReference({ p_.Qref / powerBase() });
    if (controls_.count("ac_voltage"))
        controls_.at("ac_voltage")->setReference({ 1.0 });
    if (Vdc > 0.0)
        p_.Vdc = Vdc;
}

void WT3plant::solveEquilibrium() {
    if (p_.v_wind < p_.v_cutin || p_.v_wind > p_.v_cutout)
        throw std::runtime_error("[WT3plant::solveEquilibrium] Wind speed is outside cut-in/cut-out.");
    operating_input_ = Eigen::Vector2d(p_.Vm * std::cos(p_.theta), p_.Vm * std::sin(p_.theta));
    Eigen::VectorXd state = initialState();
    if (p_.gsc_only) {   // the held states at rest (the machine carries no current)
        const Eigen::VectorXd F0 = evaluate(state, operating_input_, nullptr);
        for (int i : { layout_.isd, layout_.isq, layout_.ird, layout_.irq, layout_.icd, layout_.icq,
                       layout_.xi_pll_r, layout_.theta_r, layout_.xi_p, layout_.xi_q, layout_.xi_v,
                       layout_.xi_rd, layout_.xi_rq, layout_.xi_pitch })
            if (i >= 0) state(i) = 0.0;
        state(layout_.omega) = p_.speed_pu;
        for (int id : { F_RI, F_RP, F_RV }) {
            const Filter& f = filt_[id];
            if (!f.on || f.base < 0) continue;
            for (int k = 0; k < f.channels * f.statesPerChannel(); ++k) state(f.base + k) = 0.0;
        }
        (void)F0;
    }
    auto residual = [&](const Eigen::VectorXd& z) {
        return evaluate(z, operating_input_, nullptr);
    };
    // Pitch on its lower stop: at speed_pu the wind gives less than the shaft power even at pitch_min
    // (initialState's bisection ends on the stop). The pitch PI is then saturated and its integrator frozen
    // (F = 0 in evaluate), so the integrator is no unknown: its row and column of the Jacobian are zero, and the
    // shaft balance has to come from the rotor speed. The integrator is held at the value with which the PI
    // reaches the stop (output pitch_min at zero speed error) and left out of the Newton step; the Jacobian is
    // equilibrated (rows by their largest entry, columns by the state size), because the Pade delay and filter rows
    // are up to 1e13 larger than the shaft row and the column-pivoting QR otherwise drops the speed direction.
    const bool on_stop = !p_.gsc_only && p_.ki_pitch > 0.0
        && state(layout_.xi_pitch) * p_.ki_pitch <= p_.pitch_min + 1e-9;
    if (on_stop)
        state(layout_.xi_pitch) = p_.pitch_min / p_.ki_pitch;
    for (int iter = 0; iter < (p_.gsc_only ? 80 : (on_stop ? 60 : 30)); ++iter) {
        const Eigen::VectorXd F = residual(state);
        double merit = 0.0;
        for (int i = 0; i < F.size(); ++i) {
            const double scale = std::max(1.0, std::abs(state(i)));
            merit += (F(i) / scale) * (F(i) / scale);
        }
        if (merit < 1e-12)
            break;
        const auto jac = computeJacobians(
            [this](double, const Eigen::VectorXd& z, const Eigen::VectorXd& in) {
                return computeStateDerivatives(z, in);
            }, state, operating_input_);
        Eigen::VectorXd step;
        if (!on_stop) {
            step = jac.first.colPivHouseholderQr().solve(-F);
        }
        else {
            const int ip = layout_.xi_pitch;
            Eigen::MatrixXd J = jac.first;
            Eigen::VectorXd rhs = -F;
            J.row(ip).setZero();
            J.col(ip).setZero();
            J(ip, ip) = 1.0;
            rhs(ip) = 0.0;
            const Eigen::VectorXd col_scale = state.cwiseAbs().cwiseMax(1.0);
            J = J * col_scale.asDiagonal();
            for (int r = 0; r < J.rows(); ++r) {
                const double row_max = J.row(r).cwiseAbs().maxCoeff();
                if (row_max > 0.0) {
                    J.row(r) /= row_max;
                    rhs(r) /= row_max;
                }
            }
            step = col_scale.cwiseProduct(J.colPivHouseholderQr().solve(rhs));
            step(ip) = 0.0;
        }
        double best = merit;
        Eigen::VectorXd chosen = state;
        for (int ls = 0; ls < 10; ++ls) {
            const double alpha = std::pow(0.5, ls);
            const Eigen::VectorXd trial = state + alpha * step;
            const Eigen::VectorXd Ft = residual(trial);
            double mt = 0.0;
            for (int i = 0; i < Ft.size(); ++i) {
                const double scale = std::max(1.0, std::abs(trial(i)));
                mt += (Ft(i) / scale) * (Ft(i) / scale);
            }
            if (mt < best) {
                best = mt;
                chosen = trial;
                break;
            }
        }
        if ((chosen - state).norm() < 1e-12 && best >= merit * 0.999) {
            state = chosen;
            break;
        }
        state = chosen;
    }
    const Eigen::VectorXd left = residual(state);
    double worst = 0.0;
    int worst_i = 0;
    for (int i = 0; i < left.size(); ++i) {
        if (std::abs(left(i)) > worst) {
            worst = std::abs(left(i));
            worst_i = i;
        }
    }
    // Convergence report: the Newton iteration stops on the scaled merit (sum of squares < 1e-12, so
    // every scaled derivative < 1e-6), when the line search stalls or after the last iteration. A point
    // that misses the Newton target is reported (the run continues; it fails only above 1.0 absolute).
    // The target of row i is 1e-6 max(1, |x_i|), but not below the round-off of the row itself, 4 eps times its
    // largest term max_j |dF_i/dx_j| max(1, |x_j|): the 500 Hz rotor-current filter row has terms
    // w^2 |i_r| ~ 1e10, so its derivative cannot be computed to better than about 1e-6.
    double worst_scaled = 0.0;
    int worst_scaled_i = 0;
    for (int i = 0; i < left.size(); ++i) {
        const double scaled = std::abs(left(i)) / std::max(1.0, std::abs(state(i)));
        if (scaled > worst_scaled) {
            worst_scaled = scaled;
            worst_scaled_i = i;
        }
    }
    if (worst <= 1.0 && worst_scaled > 1e-6) {
        const Eigen::MatrixXd A = computeJacobians(
            [this](double, const Eigen::VectorXd& z, const Eigen::VectorXd& in) {
                return computeStateDerivatives(z, in);
            }, state, operating_input_).first;
        const Eigen::VectorXd x_size = state.cwiseAbs().cwiseMax(1.0);
        double worst_ratio = 0.0;
        int worst_ratio_i = 0;
        for (int i = 0; i < left.size(); ++i) {
            const double floor_i = 4.0 * std::numeric_limits<double>::epsilon()
                * (A.row(i).cwiseAbs().transpose().cwiseProduct(x_size)).maxCoeff();
            const double ratio = std::abs(left(i)) / std::max(1e-6 * x_size(i), floor_i);
            if (ratio > worst_ratio) {
                worst_ratio = ratio;
                worst_ratio_i = i;
            }
        }
        if (worst_ratio > 1.0)
            std::cerr << "[WARN] [WT3plant::solveEquilibrium] " << element_symbol
                << ": equilibrium not fully converged, largest derivative relative to its state "
                << std::abs(left(worst_ratio_i)) / x_size(worst_ratio_i) << " 1/s at state " << worst_ratio_i
                << " (absolute " << std::abs(left(worst_ratio_i)) << ", " << worst_ratio << " times its target)" << std::endl;
    }
    if (worst > 1.0) {
        std::ostringstream message;
        message << "[WT3plant::solveEquilibrium] ODE residual " << worst << " at state " << worst_i;
        for (int k = 0; k < left.size(); ++k) {
            if (std::abs(left(k)) > 1.0)
                message << " [" << k << "]=" << left(k);
        }
        throw std::runtime_error(message.str());
    }
    equilibrium_ = state;
    Eigen::Vector2d port;
    evaluate(state, operating_input_, &port);
    const Eigen::VectorXd pitch = controls_.at("pitch")->define_equations(
        state(layout_.xi_pitch), p_.speed_pu - state(layout_.omega), 0.0);
    pitch_deg_ = clamp(pitch(1), p_.pitch_min, p_.pitch_max);
}

void WT3plant::computeABCD() {
    linearizePlant("WT3plant");
}

std::vector<std::vector<std::complex<double>>> WT3plant::compute_y_parameters(double frequency) {
    return plantAdmittance(frequency, "WT3plant", 0.0);
}

void WT3plant::printElementValues() {
    std::cout << "WT3plant Pref=" << p_.Pref << " W, Qref=" << p_.Qref
        << " var, Vll=" << p_.Vm / std::sqrt(2.0 / 3.0) << " V (nominal " << p_.Vhv << " V), wind=" << p_.v_wind
        << " m/s, pitch=" << pitch_deg_ << " deg, states=" << layout_.n << std::endl;
}

void WT3plant::resStateNames(std::vector<std::string>& names) const
{
    auto set = [&](int i, const char* s) { if (i >= 0 && i < static_cast<int>(names.size())) names[static_cast<size_t>(i)] = std::string("x") + std::to_string(i) + " " + s; };
    set(layout_.i1d, "HV winding current d");
    set(layout_.i1q, "HV winding current q");
    set(layout_.i2d, "GSC winding current d");
    set(layout_.i2q, "GSC winding current q");
    set(layout_.isd, "stator current d");
    set(layout_.isq, "stator current q");
    set(layout_.ird, "rotor current d");
    set(layout_.irq, "rotor current q");
    set(layout_.icd, "cage current d");
    set(layout_.icq, "cage current q");
    set(layout_.imd, "magnetising current d");
    set(layout_.imq, "magnetising current q");
    set(layout_.xi_pll_g, "GSC PLL integrator");
    set(layout_.theta_g, "GSC PLL angle");
    set(layout_.xi_pll_r, "RSC PLL integrator");
    set(layout_.theta_r, "RSC PLL angle");
    set(layout_.xi_dc, "DC voltage integrator");
    set(layout_.xi_gq, "GSC Q integrator");
    set(layout_.xi_gid, "GSC current integrator d");
    set(layout_.xi_giq, "GSC current integrator q");
    set(layout_.xi_p, "P integrator");
    set(layout_.xi_q, "Q integrator");
    set(layout_.xi_v, "AC voltage integrator");
    set(layout_.xi_rd, "RSC current integrator d");
    set(layout_.xi_rq, "RSC current integrator q");
    set(layout_.xi_pitch, "pitch integrator");
    set(layout_.omega, "rotor speed (pu)");
    set(layout_.v_dc, "DC voltage");
    set(layout_.i_gd, "GSC current d");
    set(layout_.i_gq, "GSC current q");
    set(layout_.v_fd, "filter voltage d");
    set(layout_.v_fq, "filter voltage q");
}
