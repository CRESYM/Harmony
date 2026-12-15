/**
 * @file PV_plant.cpp
 * @brief PSCAD single-diode array and generic PV plant ODEs.
 */
#include "PV_plant.h"
#include "Control/Controller/Controller_slot.h"

#include "Solver/Helper_Functions/Differential_equations.h"

#include <Eigen/Dense>
#include <algorithm>
#include <cmath>
#include <sstream>
#include <stdexcept>

using namespace std;
using namespace std::complex_literals;
using namespace Eigen;

namespace {


double clampExponent(double x) { return std::exp(std::min(80.0, x)); }

} // namespace

PVarray::PVarray(const PVarrayParameters& parameters) : p_(parameters) {
    const double inputs[] = {p_.Ns, p_.Np, p_.n, p_.Isc_ref, p_.Io_ref,
        p_.alpha_T, p_.Eg, p_.Tc, p_.Tc_ref, p_.G, p_.G_ref, p_.Rsr, p_.Rsh};
    if (!p_.datasheet) for (double v : inputs)
        if (!std::isfinite(v)) throw std::invalid_argument("PVarray parameters must be finite.");
    if (p_.datasheet) fitDatasheet();
    if (p_.Ns <= 0.0 || p_.Np <= 0.0 || p_.n <= 0.0)
        throw std::invalid_argument("PVarray Ns, Np and n must be positive.");
    if (p_.Isc_ref <= 0.0 || p_.Io_ref <= 0.0)
        throw std::invalid_argument("PVarray Isc_ref and Io_ref must be positive.");
    if (p_.Tc <= 0.0 || p_.Tc_ref <= 0.0 || p_.G_ref <= 0.0 || p_.G < 0.0)
        throw std::invalid_argument("PVarray temperature and irradiance are invalid.");
    if (p_.Rsr < 0.0 || p_.Rsh < 0.0)
        throw std::invalid_argument("PVarray resistances must be non-negative; Rsh=0 means open circuit.");
    if (!std::isfinite(photoCurrent()) || photoCurrent() <= 0.0)
        throw std::invalid_argument("PVarray photocurrent is not positive at this operating point.");
}

double PVarray::photoCurrent() const {
    if (p_.datasheet) return datasheetIsc() * (1.0 + p_.Rsr / p_.Rsh);
    return (p_.G / p_.G_ref) * (p_.Isc_ref + p_.alpha_T * (p_.Tc - p_.Tc_ref));
}

double PVarray::saturationCurrent() const {
    if (p_.datasheet) {
        const double isc = datasheetIsc(), voc = datasheetVoc();
        const double vt = p_.n * kPvBoltzmann * p_.Tc / kPvElectronCharge;
        return (isc * (p_.Rsr + p_.Rsh) - voc) / p_.Rsh * std::exp(-voc / vt);
    }
    const double ratio = p_.Tc / p_.Tc_ref;
    const double exponent = kPvElectronCharge * p_.Eg / (p_.n * kPvBoltzmann)
        * (1.0 / p_.Tc_ref - 1.0 / p_.Tc);
    return p_.Io_ref * std::pow(ratio, 3.0) * std::exp(exponent);
}

double PVarray::terminalCurrent(double voltage) const {
    if (!std::isfinite(voltage)) throw std::invalid_argument("PV voltage must be finite.");
    const double Ig = photoCurrent();
    const double Io = saturationCurrent();
    const double inv_thermal = kPvElectronCharge / (p_.n * kPvBoltzmann * p_.Tc);
    auto shunt = [&](double diode_voltage) {
        return (p_.Rsh > 0.0) ? diode_voltage / p_.Rsh : 0.0;
    };

    if (p_.Rsr == 0.0) {
        const double vd = voltage / p_.Ns;
        return p_.Np * (Ig - Io * (clampExponent(inv_thermal * vd) - 1.0) - shunt(vd));
    }

    // f(I) is strictly increasing, but the exponential is steep, so Newton
    // from the Rsr = 0 guess walks too slowly. Bisect instead.
    auto residual = [&](double current) {
        const double vd = voltage / p_.Ns + current * p_.Rsr / p_.Np;
        return current / p_.Np - Ig + Io * (clampExponent(inv_thermal * vd) - 1.0) + shunt(vd);
    };
    const double span = 2.0 * p_.Np * std::max(Ig, 1.0);
    double lo = -span;
    double hi = span;
    for (int expand = 0; expand < 12 && residual(lo) > 0.0; ++expand)
        lo *= 2.0;
    for (int expand = 0; expand < 12 && residual(hi) < 0.0; ++expand)
        hi *= 2.0;
    if (residual(lo) > 0.0 || residual(hi) < 0.0)
        throw std::runtime_error("PVarray terminal current has no bracket.");
    for (int k = 0; k < 80; ++k) {
        const double mid = 0.5 * (lo + hi);
        if (residual(mid) > 0.0)
            hi = mid;
        else
            lo = mid;
        if (hi - lo <= 1e-12 * std::max(1.0, std::abs(mid)))
            return 0.5 * (lo + hi);
    }
    throw std::runtime_error("PVarray terminal current did not converge.");
}

double PVarray::incrementalConductance(double voltage) const {
    const double current = terminalCurrent(voltage);
    const double diode_voltage = voltage / p_.Ns + current * p_.Rsr / p_.Np;
    const double Io = saturationCurrent();
    const double inv_thermal = kPvElectronCharge / (p_.n * kPvBoltzmann * p_.Tc);
    // Differentiate the implemented exponential cap, including its flat region.
    const double exponent = inv_thermal * diode_voltage;
    const double Gd = exponent < 80.0 ? inv_thermal * Io * std::exp(exponent) : 0.0;
    const double gsh = (p_.Rsh > 0.0) ? 1.0 / p_.Rsh : 0.0;
    const double parallel = Gd + gsh;
    return (p_.Np / p_.Ns) * parallel / (1.0 + p_.Rsr * parallel);
}

double PVarray::openCircuitVoltage() const {
    const double thermal = p_.n * kPvBoltzmann * p_.Tc / kPvElectronCharge;
    const double Ig = photoCurrent();
    const double Io = saturationCurrent();
    double voltage = p_.Ns * thermal * std::log(Ig / Io + 1.0);
    for (int k = 0; k < 30; ++k) {
        const double current = terminalCurrent(voltage);
        if (std::abs(current) <= 1e-10 * std::max(1.0, Ig * p_.Np))
            return voltage;
        const double slope = dCurrentDVoltage(voltage);
        if (std::abs(slope) < 1e-18)
            break;
        voltage -= current / slope;
        if (voltage < 0.0)
            voltage = 0.0;
    }
    throw std::runtime_error("PVarray open-circuit voltage did not converge.");
}

double PVarray::voltageForPower(double power) const {
    if (!std::isfinite(power) || power < 0.0)
        throw std::invalid_argument("PVarray power must be non-negative.");
    const double voc = openCircuitVoltage();
    if (power == 0.0)
        return voc;

    auto generated = [&](double voltage) { return voltage * terminalCurrent(voltage); };
    auto slope = [&](double voltage) {
        return terminalCurrent(voltage) + voltage * dCurrentDVoltage(voltage);
    };

    // dP/dV changes from positive to negative at the MPP. The power-mode
    // boost uses the high-voltage root, which can sit within a volt of the
    // peak when the request is near Pmax.
    double low = voc * 0.05;
    double high = voc * (1.0 - 1e-6);
    if (slope(low) < 0.0)
        low = voc * 1e-3;
    for (int k = 0; k < 60; ++k) {
        const double mid = 0.5 * (low + high);
        if (slope(mid) > 0.0)
            low = mid;
        else
            high = mid;
    }
    const double v_mpp = 0.5 * (low + high);
    if (generated(v_mpp) < power)
        throw std::runtime_error("PVarray cannot supply the requested power on the high-voltage side of the MPP.");

    low = v_mpp;
    high = voc;
    for (int k = 0; k < 70; ++k) {
        const double mid = 0.5 * (low + high);
        if (generated(mid) > power)
            low = mid;
        else
            high = mid;
    }
    return 0.5 * (low + high);
}


double PVarray::datasheetIsc() const {
    return p_.Isc * p_.G / p_.G_ref * (1 + p_.ct_isc * 0.01 * (p_.Tc-p_.Tc_ref));
}
double PVarray::datasheetVoc() const {
    return (p_.Voc / p_.cells) * (1 + p_.voc_log_coefficient * std::log(p_.G/p_.G_ref))
        * (1 + p_.ct_voc * 0.01 * (p_.Tc-p_.Tc_ref));
}
void PVarray::fitDatasheet() {
    const double values[] = {p_.Voc,p_.Isc,p_.Vmpp,p_.Impp,p_.cells,p_.modules_series,
        p_.modules_parallel,p_.Tc,p_.Tc_ref,p_.G,p_.G_ref,p_.Gnoct,p_.Tnoct,p_.Vocnoct};
    if (!std::isfinite(p_.ct_isc) || !std::isfinite(p_.ct_voc))
        throw std::invalid_argument("Source 2 temperature coefficients must be finite.");
    for (double v: values) if (!std::isfinite(v) || v <= 0)
        throw std::invalid_argument("Source 2 datasheet values must be finite and positive (G > 0).");
    if (p_.Vmpp >= p_.Voc || p_.Impp >= p_.Isc || p_.Gnoct == p_.G_ref)
        throw std::invalid_argument("Source 2 requires Vmpp < Voc, Impp < Isc and Gnoct != Gref.");
    for (double count : {p_.modules_series, p_.modules_parallel})
        if (count != std::floor(count))
            throw std::invalid_argument("Source 2 module counts must be integers.");
    const double tcor = 1 + p_.ct_voc * .01 * (p_.Tnoct-p_.Tc_ref);
    if (tcor <= 0) throw std::invalid_argument("Invalid NOCT temperature correction.");
    p_.voc_log_coefficient = (p_.Vocnoct/(p_.Voc*tcor)-1)/std::log(p_.Gnoct/p_.G_ref);
    // Fit Rs and Rsh at STC, searching cell ideality factors 1..2, then 0.99..0.5.
    double best=1e100, bestn=0, bestrs=0, bestrsh=0;
    if (p_.ideality_cell < 0 || !std::isfinite(p_.ideality_cell))
        throw std::invalid_argument("Source 2 diode ideality factor must be positive (0 = fitted).");
    const int n_search = p_.ideality_cell > 0 ? 0 : 150;   // a given ideality factor is not searched
    for (int ni=0; ni<=n_search; ++ni) {
        const double ncell=p_.ideality_cell > 0 ? p_.ideality_cell : (ni<=100 ? 1+ni*.01 : 1-(ni-100)*.01);
        const double a=ncell*p_.cells*kPvBoltzmann*p_.Tc_ref/kPvElectronCharge;
        auto residual = [&](double x, double y, double* f) {
            const double rs=std::exp(x), rh=std::exp(y);
            const double io=(p_.Isc*(rs+rh)-p_.Voc)/(rh*std::exp(p_.Voc/a));
            const double iph=p_.Isc*(1+rs/rh);
            const double ed=std::exp((p_.Vmpp+p_.Impp*rs)/a);
            const double gd=io*ed/a+1/rh;
            f[0]=(iph-io*(ed-1)-(p_.Vmpp+p_.Impp*rs)/rh-p_.Impp)/p_.Isc;
            f[1]=(gd/(1+rs*gd)*p_.Vmpp-p_.Impp)/p_.Isc;
            if (io<=0) f[0]=f[1]=1e10;
        };
        double x=std::log(.01*p_.Voc/p_.Isc), y=std::log(100*p_.Voc/p_.Isc);
        for (int it=0;it<100;++it) {
            double f[2],fx[2],fy[2]; residual(x,y,f);
            double err=f[0]*f[0]+f[1]*f[1];
            if (err < best) {best=err;bestn=ncell;bestrs=std::exp(x);bestrsh=std::exp(y);}
            if (err<1e-20) break;
            const double h=1e-5;residual(x+h,y,fx);residual(x,y+h,fy);
            double a00=(fx[0]-f[0])/h,a10=(fx[1]-f[1])/h;
            double a01=(fy[0]-f[0])/h,a11=(fy[1]-f[1])/h;
            double det=a00*a11-a01*a10;if(std::abs(det)<1e-20)break;
            double dx=(a11*f[0]-a01*f[1])/det,dy=(-a10*f[0]+a00*f[1])/det;
            bool accepted=false;
            for(double step=1;step>1e-7;step*=.5) {
                double xn=x-step*dx,yn=y-step*dy,g[2];
                if(xn < -25 || xn>10 || yn < -10 || yn>25)continue;
                residual(xn,yn,g);
                if(g[0]*g[0]+g[1]*g[1]<err){x=xn;y=yn;accepted=true;break;}
            }
            if(!accepted)break;
        }
        if(best<1e-20)break;
    }
    if(best>1e-12)throw std::runtime_error("Source 2 datasheet fit failed: inconsistent MPP data.");
    // Store equivalent per-cell values so the existing array equation is unchanged.
    p_.n=bestn;p_.Rsr=bestrs/p_.cells;p_.Rsh=bestrsh/p_.cells;
    p_.Ns=p_.cells*p_.modules_series;p_.Np=p_.modules_parallel;
    p_.Isc_ref=p_.Isc;p_.Io_ref=1e-10;
    if(!std::isfinite(datasheetVoc()) || !std::isfinite(saturationCurrent()) ||
       !std::isfinite(photoCurrent()) || datasheetVoc()<=0 ||
       saturationCurrent()<=0 || photoCurrent()<=0)
        throw std::invalid_argument("Source 2 environmental conditions outside model domain.");
}

PVplant::PVplant(const std::string& symbol, const std::string& location,
    const std::vector<double>& plant_params, const std::vector<double>& controller_params)
    : RES_base(symbol, location), array_(PVarrayParameters{}) {
    readPlant(plant_params);
    vm_nominal_ = p_.Vm;
    array_ = PVarray(p_.pv);
    p_.pv = array_.parameters();
    initController(controller_params);
    validate();
    buildLayout();
    configureCore();
    Y_matrix.resize(2, 2);
}

void PVplant::readPlant(const std::vector<double>& plant) {
    if (plant.size() != 22 && plant.size() != 24 && plant.size() != 35 && plant.size() != 36 && plant.size() != 37)
        throw std::invalid_argument("PV plant_params needs 22/24 legacy values or 35/36/37 Source 2 values.");
    p_.Pref = plant[0];
    p_.Qref = plant[1];
    p_.pv.Ns = plant[2];
    p_.pv.Np = plant[3];
    p_.pv.n = plant[4];
    p_.pv.Isc_ref = plant[5];
    p_.pv.Io_ref = plant[6];
    p_.pv.Tc = 298.15;
    p_.pv.Tc_ref = 298.15;
    p_.pv.G = 1000.0;
    p_.pv.G_ref = 1000.0;
    p_.C_pv = plant[7];
    p_.Vdc_ref = plant[8];
    p_.L_boost = plant[9];
    p_.C_dc = plant[10];
    p_.L1 = plant[11];
    p_.R1 = plant[12];
    p_.Cf = plant[13];
    p_.Rc = plant[14];
    p_.L2 = plant[15];
    p_.Vm = plant[16] * std::sqrt(2.0 / 3.0);
    p_.omega = 2.0 * 3.14159265358979323846 * plant[17];
    p_.theta = plant[18];
    p_.tau_boost = plant[19];
    p_.Dmax = plant[20];
    p_.k_ff = plant[21];
    p_.pv.Rsr = plant.size() == 24 ? plant[22] : 0.0;
    p_.pv.Rsh = plant.size() == 24 ? plant[23] : 0.0;
    if (plant.size() >= 35) {
        p_.pv.datasheet = true;
        p_.pv.modules_series = plant[22]; p_.pv.modules_parallel = plant[23];
        p_.pv.cells = plant[24]; p_.pv.Voc = plant[25]; p_.pv.Isc = plant[26];
        p_.pv.Vmpp = plant[27]; p_.pv.Impp = plant[28];
        p_.pv.ct_isc = plant[29]; p_.pv.ct_voc = plant[30];
        p_.pv.Tnoct = plant[31] + 273.15; p_.pv.Gnoct = plant[32];
        p_.pv.Vocnoct = plant[33]; p_.pv.Tc = plant[34] + 273.15;
        p_.pv.G = plant.size() >= 36 ? plant[35] : 1000.0;
        p_.pv.ideality_cell = plant.size() == 37 ? plant[36] : 0.0;
    }
}

void PVplant::initController(const std::vector<double>& controller_params) {
    controls_.clear();
    p_.power_boost = false;
    p_.vdc_loop = false;
    p_.q_loop = false;
    p_.decoupling = false;
    bool voltage_boost = false;
    for (int i = 0; i < static_cast<int>(controller_params.size());) {
        for (const auto& name : controller_list) {
            if (i >= static_cast<int>(controller_params.size()))
                break;
            if (name == "decoupling") {
                p_.decoupling = controller_params[i] != 0.0;
                i += 1;
                continue;
            }
            const ControllerSlot slot = readControllerSlot(controller_params, i, "PV " + name, false);
            if (!slot.on) continue;
            const std::vector<double>& values = slot.gains;
            controls_[name] = slot.make(name);
            if (name == "pll") {
                p_.kp_pll = values[0];
                p_.ki_pll = values[1];
                controls_[name]->setReference({ 0.0 });
            }
            else if (name == "dc_voltage") {
                p_.vdc_loop = true;
                p_.kp_dc = values[0];
                p_.ki_dc = values[1];
                controls_[name]->setReference({ p_.Vdc_ref });
            }
            else if (name == "boost_power") {
                p_.power_boost = true;
                p_.kp_boost = values[0];
                p_.ki_boost = values[1];
                controls_[name]->setReference({ p_.Pref });
            }
            else if (name == "boost_voltage") {
                voltage_boost = true;
                p_.kp_boost = values[0];
                p_.ki_boost = values[1];
            }
            else if (name == "reactive_power") {
                p_.q_loop = true;
                p_.kp_q = values[0];
                p_.ki_q = values[1];
                controls_[name]->setReference({ p_.Qref });
            }
            else if (name == "occ") {
                p_.kp_i = values[0];
                p_.ki_i = values[1];
            }
            else {
                throw std::invalid_argument("Unknown PV controller " + name);
            }
        }
    }
    if (p_.power_boost == voltage_boost)
        throw std::invalid_argument("PV plant needs exactly one of boost_power and boost_voltage.");
    if (!controls_.count("pll") || !controls_.count("occ"))
        throw std::invalid_argument("PV plant requires pll and occ.");
}

void PVplant::validate() const {
    if (p_.C_pv <= 0.0 || p_.L_boost <= 0.0 || p_.C_dc <= 0.0)
        throw std::invalid_argument("PVplant capacitances and boost inductance must be positive.");
    if (p_.L1 <= 0.0 || p_.Cf <= 0.0 || p_.L2 < 0.0 || p_.R1 < 0.0 || p_.Rc < 0.0)
        throw std::invalid_argument("PVplant filter parameters are invalid.");
    if (p_.L2 == 0.0 && p_.Rc <= 0.0)
        throw std::invalid_argument("PVplant with L2 = 0 needs a positive capacitor series resistance.");
    if (p_.Vdc_ref <= 0.0 || p_.Vm <= 0.0 || p_.omega <= 0.0)
        throw std::invalid_argument("PVplant Vdc, Vm and omega must be positive.");
    if (p_.Dmax <= 0.0 || p_.Dmax > 1.0)
        throw std::invalid_argument("PVplant Dmax must lie in (0, 1].");
    if (p_.tau_boost < 0.0)
        throw std::invalid_argument("PVplant boost filter time constant must be non-negative.");
    if (p_.ki_boost <= 0.0 || p_.ki_i <= 0.0 || p_.ki_pll <= 0.0)
        throw std::invalid_argument("PVplant PI integral gains must be positive.");
    if (p_.vdc_loop && p_.ki_dc <= 0.0)
        throw std::invalid_argument("PVplant DC-voltage integral gain must be positive.");
    if (p_.q_loop && p_.ki_q <= 0.0)
        throw std::invalid_argument("PVplant reactive-power integral gain must be positive.");
    if (p_.k_ff != 0.0 && p_.k_ff != 1.0)
        throw std::invalid_argument("PVplant k_ff must be 0 or 1.");
}

void PVplant::configureCore() {
    using GC = gsc::GridConverterCore;
    GC::Plant pl;
    pl.omega = p_.omega;
    pl.L1 = p_.L1; pl.R1 = p_.R1;
    pl.Cf = p_.Cf; pl.Rc = p_.Rc; pl.L2 = p_.L2;
    GC::Layout lo;
    lo.i1 = layout_.i1d; lo.vc = layout_.vcd; lo.i2 = layout_.i2d;
    lo.xi_pll = layout_.xi_pll; lo.theta = layout_.theta;
    lo.xi_d = layout_.xi_v; lo.xi_q = layout_.xi_q; lo.xi_occ = layout_.xi_id;
    GC::Control c;
    c.pll = controls_.at("pll").get();
    c.occ = controls_.at("occ").get();
    if (p_.vdc_loop) { c.dloop = GC::DLoop::DcVoltage; c.d = controls_.at("dc_voltage").get(); }
    if (p_.q_loop) { c.qloop = GC::QLoop::Power; c.q = controls_.at("reactive_power").get(); }
    c.id_hold = id_hold_; c.iq_hold = iq_hold_;
    c.decoupling = p_.decoupling;
    c.decoupling_pll = true;
    c.k_ff = p_.k_ff;
    core_.configure(pl, lo, c);
}

void PVplant::buildLayout() {
    int i = 0;
    layout_.v_pv = i++;
    layout_.i_L = i++;
    layout_.xi_b = i++;
    layout_.p_f = (p_.tau_boost > 0.0) ? i++ : -1;
    layout_.v_dc = i++;
    layout_.xi_v = p_.vdc_loop ? i++ : -1;
    layout_.xi_q = p_.q_loop ? i++ : -1;
    layout_.xi_id = i++;
    layout_.xi_iq = i++;
    layout_.xi_pll = i++;
    layout_.theta = i++;
    layout_.i1d = i++;
    layout_.i1q = i++;
    layout_.vcd = i++;
    layout_.vcq = i++;
    if (p_.L2 > 0.0) {
        layout_.i2d = i++;
        layout_.i2q = i++;
    }
    else {
        layout_.i2d = -1;
        layout_.i2q = -1;
    }
    layout_.n = i;
}

Eigen::VectorXd PVplant::evaluate(const Eigen::VectorXd& x, const Eigen::VectorXd& u, Eigen::Vector2d* port) {
    Eigen::VectorXd F = Eigen::VectorXd::Zero(layout_.n);
    const double v_pv = x(layout_.v_pv);
    const double i_L = x(layout_.i_L);
    const double v_dc_state = x(layout_.v_dc);
    const double vd = u(0);
    const double vq = u(1);
    const double i_array = array_.terminalCurrent(v_pv);

    // PSCAD compares Pref with the DC-link power. tau_boost > 0 filters it and breaks
    // the algebraic loop through D. tau_boost = 0 uses v_pv*i_L (closed-form check only).
    const double p_pv = v_pv * i_L;
    const double p_ctrl = (layout_.p_f >= 0) ? x(layout_.p_f) : p_pv;
    const std::string boost_name = p_.power_boost ? "boost_power" : "boost_voltage";
    double boost_measure = p_ctrl;
    if (!p_.power_boost) {
        const double v_star = controls_.at(boost_name)->getReference().empty()
            ? v_pv : controls_.at(boost_name)->getReference()[0];
        boost_measure = 2.0 * v_star - v_pv;
    }
    const Eigen::VectorXd boost_pi = controls_.at(boost_name)->define_equations(
        x(layout_.xi_b), boost_measure, 0.0);
    double duty = std::clamp(boost_pi(1), 0.0, p_.Dmax);
    F(layout_.v_pv) = (i_array - i_L) / p_.C_pv;
    F(layout_.i_L) = (v_pv - (1.0 - duty) * v_dc_state) / p_.L_boost;
    F(layout_.xi_b) = boost_pi(0);
    if (layout_.p_f >= 0)
        F(layout_.p_f) = ((1.0 - duty) * i_L * v_dc_state - p_ctrl) / p_.tau_boost;

    double v_dc = v_dc_state;
    if (std::abs(v_dc) < 1e-3)
        v_dc = (v_dc_state >= 0.0) ? 1e-3 : -1e-3;

    // grid side: shared converter core; PLL and feed-forward on the terminal voltage, Q at the terminal
    const auto r = core_.evaluate(x, Eigen::Vector2d(vd, vq), v_dc, F,
        [&](const gsc::GridConverterCore::Signals& s) {
            gsc::GridConverterCore::Measured m;
            m.v_pll_q = s.v_t_c(1);
            m.v_ff = s.v_t_c;
            m.i_loop = s.i1_c;
            m.Q = 1.5 * (vq * s.i_port(0) - vd * s.i_port(1));
            m.V_dc = v_dc_state;
            return m;
        });
    F(layout_.v_dc) = ((1.0 - duty) * i_L - r.p_conv / v_dc) / p_.C_dc;
    if (port)
        *port = r.i_port;
    return F;
}

Eigen::MatrixXd PVplant::computeStateDerivatives(const Eigen::VectorXd& x,
    const Eigen::VectorXd& u) {
    return evaluate(x, u, nullptr);
}

void PVplant::update_operating_point(double Vm, double theta, double Pac, double Qac, double Vdc, double Pdc) {
    (void)Pdc;
    if (Vm > 0.0)
        p_.Vm = Vm;
    p_.theta = theta;
    p_.Pref = Pac;
    p_.Qref = Qac;
    if (Vdc > 0.0) {
        p_.Vdc_ref = Vdc;
        if (controls_.count("dc_voltage"))
            controls_.at("dc_voltage")->setReference({ p_.Vdc_ref });
    }
    if (controls_.count("boost_power"))
        controls_.at("boost_power")->setReference({ p_.Pref });
    if (controls_.count("reactive_power"))
        controls_.at("reactive_power")->setReference({ p_.Qref });
}

void PVplant::solveEquilibrium() {
    const double vd = p_.Vm * std::cos(p_.theta);
    const double vq = p_.Vm * std::sin(p_.theta);
    const double v_pv = array_.voltageForPower(p_.Pref);
    const double i_array = array_.terminalCurrent(v_pv);
    const double duty = 1.0 - v_pv / p_.Vdc_ref;
    if (duty <= 0.0 || duty >= p_.Dmax) {
        std::ostringstream message;
        message << "[PVplant::solveEquilibrium] Duty " << duty
            << " is outside (0, Dmax). Array voltage " << v_pv
            << " V does not fit under Vdc_ref " << p_.Vdc_ref << " V.";
        throw std::runtime_error(message.str());
    }
    if (std::abs(v_pv * i_array - p_.Pref) > 1e-6 * std::max(1.0, std::abs(p_.Pref)))
        throw std::runtime_error("[PVplant::solveEquilibrium] Array power does not match Pref.");

    const double denom = vd * vd + vq * vq;
    Eigen::Vector2d grid_current;
    grid_current << (2.0 / 3.0) * (vd * p_.Pref + vq * p_.Qref) / denom,
        (2.0 / 3.0) * (vq * p_.Pref - vd * p_.Qref) / denom;

    // AC steady state of the converter core for a terminal current: converter power and terminal Q
    const Eigen::Vector2d v_t(vd, vq);
    auto qpcc = [&](const Eigen::Vector2d& i2) { return 1.5 * (vq * i2(0) - vd * i2(1)); };
    Eigen::Vector2d residual;
    for (int k = 0; k < 25; ++k) {
        const gsc::GridConverterCore::Steady ac = core_.steady(v_t, grid_current);
        residual(0) = ac.p_conv - p_.Pref;
        residual(1) = qpcc(grid_current) - p_.Qref;
        if (residual.norm() <= 1e-8 * std::max(1.0, std::abs(p_.Pref)))
            break;
        Eigen::Matrix2d jacobian;
        const double step = 1e-6 * std::max(1.0, grid_current.norm());
        for (int col = 0; col < 2; ++col) {
            Eigen::Vector2d perturbed = grid_current;
            perturbed(col) += step;
            const gsc::GridConverterCore::Steady ac_p = core_.steady(v_t, perturbed);
            jacobian(0, col) = (ac_p.p_conv - ac.p_conv) / step;
            jacobian(1, col) = (qpcc(perturbed) - qpcc(grid_current)) / step;
        }
        grid_current -= jacobian.colPivHouseholderQr().solve(residual);
    }
    const gsc::GridConverterCore::Steady ac = core_.steady(v_t, grid_current);
    residual(0) = ac.p_conv - p_.Pref;
    residual(1) = qpcc(grid_current) - p_.Qref;
    if (residual.norm() > 1e-6 * std::max(1.0, std::abs(p_.Pref))) {
        std::ostringstream message;
        message << "[PVplant::solveEquilibrium] AC power balance residual " << residual.norm();
        throw std::runtime_error(message.str());
    }

    gsc::GridConverterCore::Measured m;
    m.v_ff = gsc::toControl(p_.theta, v_t);
    m.v_pll_q = m.v_ff(1);
    m.i_loop = gsc::toControl(p_.theta, ac.i1);
    m.Q = qpcc(grid_current);
    m.V_dc = p_.Vdc_ref;
    id_hold_ = m.i_loop(0);
    iq_hold_ = m.i_loop(1);
    core_.control().id_hold = id_hold_;
    core_.control().iq_hold = iq_hold_;
    if (!p_.power_boost)
        controls_.at("boost_voltage")->setReference({ v_pv });

    Eigen::VectorXd x = Eigen::VectorXd::Zero(layout_.n);
    x(layout_.v_pv) = v_pv;
    x(layout_.i_L) = i_array;
    x(layout_.xi_b) = duty / p_.ki_boost;
    if (layout_.p_f >= 0)
        x(layout_.p_f) = v_pv * i_array; // the filter state is the array power of this point (Pref within the search tolerance)
    x(layout_.v_dc) = p_.Vdc_ref;
    core_.initialise(ac, p_.theta, m, p_.Vdc_ref, x);
    core_.initOuter(core_.referencesFor(m), m, x);

    operating_input_ = Eigen::Vector2d(vd, vq);
    Eigen::VectorXd derivative = evaluate(x, operating_input_, nullptr);
    // v_pv * I(v_pv) meets Pref only within the tolerance of the current bisection (relative 1e-12),
    // which scales with the plant power. The mismatch shows in the power-loop integrator row (W) and,
    // with tau_boost > 0, in the filter row (W / tau_boost). Test those rows as a power with the
    // tolerance of the array-power check above; the other rows keep the absolute bound.
    double power_mismatch = 0.0;
    if (layout_.p_f >= 0) {
        power_mismatch = std::max(power_mismatch, std::abs(derivative(layout_.p_f)) * p_.tau_boost);
        derivative(layout_.p_f) = 0.0;
    }
    if (p_.power_boost) {
        power_mismatch = std::max(power_mismatch, std::abs(derivative(layout_.xi_b)));
        derivative(layout_.xi_b) = 0.0;
    }
    if (power_mismatch > 1e-6 * std::max(1.0, std::abs(p_.Pref))) {
        std::ostringstream message;
        message << "[PVplant::solveEquilibrium] Boost power mismatch " << power_mismatch << " W";
        throw std::runtime_error(message.str());
    }
    const double ode_residual = derivative.lpNorm<Eigen::Infinity>();
    if (ode_residual > 1e-4) {
        std::ostringstream message;
        message << "[PVplant::solveEquilibrium] ODE residual " << ode_residual;
        throw std::runtime_error(message.str());
    }
    equilibrium_ = x;
    point_.v_pv = v_pv;
    point_.i_array = i_array;
    point_.duty = duty;
    point_.g_pv = array_.incrementalConductance(v_pv);
    point_.p_conv = ac.p_conv;
    point_.q_pcc = m.Q;
    point_.i2d = grid_current(0);
    point_.i2q = grid_current(1);
    point_.i1d = ac.i1(0);
    point_.i1q = ac.i1(1);
    point_.vsd = ac.v_conv(0);
    point_.vsq = ac.v_conv(1);
}

void PVplant::computeABCD() {
    linearizePlant("PVplant");
}

std::vector<std::vector<std::complex<double>>> PVplant::compute_y_parameters(double frequency) {
    return plantAdmittance(frequency, "PVplant", 0.0);
}

std::vector<std::vector<std::complex<double>>> PVplant::admittanceBlock(double frequency) const {
    using Complex = std::complex<double>;
    using Mat4 = Eigen::Matrix<Complex, 4, 4>;
    using Vec4 = Eigen::Matrix<Complex, 4, 1>;
    using Mat5 = Eigen::Matrix<Complex, 5, 5>;
    using Vec5 = Eigen::Matrix<Complex, 5, 1>;
    if (p_.L2 != 0.0 || std::abs(p_.theta) > 1e-12 || p_.tau_boost != 0.0)
        throw std::invalid_argument("PV block admittance needs L2 = 0, theta = 0 and tau_boost = 0.");
    if (equilibrium_.size() == 0)
        throw std::runtime_error("PV block admittance needs solveEquilibrium() first.");

    const Complex s(0.0, 2.0 * kPi * frequency);
    const double vpv = point_.v_pv;
    const double i_l = point_.i_array;
    const double duty = point_.duty;
    const double g = point_.g_pv;
    const double vdc = p_.Vdc_ref;
    const double w = p_.omega;
    const double l1 = p_.L1;
    Mat4 boost = Mat4::Zero();
    Vec4 column = Vec4::Zero();
    boost(0, 0) = s * p_.C_pv + g;
    boost(0, 1) = 1.0;
    boost(1, 3) = 1.0 - duty;
    boost(1, 2) = -vdc * p_.ki_boost;
    boost(2, 2) = s;
    if (p_.power_boost) {
        boost(1, 0) = -1.0 + vdc * p_.kp_boost * i_l;
        boost(1, 1) = s * p_.L_boost + vdc * p_.kp_boost * vpv;
        boost(2, 0) = i_l;
        boost(2, 1) = vpv;
        boost(3, 0) = -i_l * p_.kp_boost * i_l;
        boost(3, 1) = -(1.0 - duty) - i_l * p_.kp_boost * vpv;
        boost(3, 2) = i_l * p_.ki_boost;
    }
    else {
        boost(1, 0) = -1.0 - vdc * p_.kp_boost;
        boost(1, 1) = s * p_.L_boost;
        boost(2, 0) = -1.0;
        boost(3, 0) = i_l * p_.kp_boost;
        boost(3, 1) = -(1.0 - duty);
        boost(3, 2) = i_l * p_.ki_boost;
    }
    boost(3, 3) = s * p_.C_dc - point_.p_conv / (vdc * vdc);
    column(3) = -1.0 / vdc;
    const Complex z_vdc = boost.colPivHouseholderQr().solve(column)(3);

    auto pi = [](double kp, double ki, Complex s_value) { return kp + ki / s_value; };
    const Complex hpll = pi(p_.kp_pll, p_.ki_pll, s);
    const Complex g_theta = hpll / (s + p_.Vm * hpll);
    const Complex gi = pi(p_.kp_i, p_.ki_i, s);
    const Complex gdc = p_.vdc_loop ? pi(p_.kp_dc, p_.ki_dc, s) : Complex(0.0, 0.0);
    const Complex gq = p_.q_loop ? pi(p_.kp_q, p_.ki_q, s) : Complex(0.0, 0.0);
    const double dec = p_.decoupling ? 1.0 : 0.0;

    Vec5 vsd_x = Vec5::Zero();
    Eigen::Matrix<Complex, 2, 1> vsd_u = Eigen::Matrix<Complex, 2, 1>::Zero();
    Vec5 vsq_x = Vec5::Zero();
    Eigen::Matrix<Complex, 2, 1> vsq_u = Eigen::Matrix<Complex, 2, 1>::Zero();
    vsd_x(0) += -gi;
    vsd_u(1) += -gi * point_.i1q * g_theta;
    vsd_x(1) += -dec * l1 * w;
    vsd_u(1) += -dec * l1 * w * (-point_.i1d * g_theta);
    vsd_u(1) += -dec * l1 * point_.i1q * s * g_theta;
    vsd_u(1) += -point_.vsq * g_theta;
    vsd_u(0) += p_.k_ff;
    vsd_x(4) += gi * gdc * z_vdc;

    Vec5 q_x = Vec5::Zero();
    Eigen::Matrix<Complex, 2, 1> q_u = Eigen::Matrix<Complex, 2, 1>::Zero();
    q_x(1) = -1.5 * p_.Vm;
    q_x(3) = -1.5 * p_.Vm / p_.Rc;
    q_u(0) = 1.5 * (-point_.i2q);
    q_u(1) = 1.5 * point_.i2d + 1.5 * p_.Vm / p_.Rc;
    vsq_x += gi * gq * q_x;
    vsq_u += gi * gq * q_u;
    vsq_x(1) += -gi;
    vsq_u(1) += -gi * (-point_.i1d * g_theta);
    vsq_x(0) += dec * l1 * w;
    vsq_u(1) += dec * l1 * w * (point_.i1q * g_theta);
    vsq_u(1) += dec * l1 * point_.i1d * s * g_theta;
    vsq_u(1) += point_.vsd * g_theta;
    vsq_u(1) += p_.k_ff * (1.0 - p_.Vm * g_theta);

    Mat5 closed = Mat5::Zero();
    Eigen::Matrix<Complex, 5, 2> rhs = Eigen::Matrix<Complex, 5, 2>::Zero();
    closed(0, 0) = s * l1 + p_.R1;
    closed(0, 1) = -w * l1;
    closed.row(0) -= vsd_x.transpose();
    rhs(0, 0) = -(1.0 - vsd_u(0));
    rhs(0, 1) = vsd_u(1);
    closed(1, 1) = s * l1 + p_.R1;
    closed(1, 0) = w * l1;
    closed.row(1) -= vsq_x.transpose();
    rhs(1, 0) = vsq_u(0);
    rhs(1, 1) = -(1.0 - vsq_u(1));
    closed(2, 2) = s * p_.Cf + 1.0 / p_.Rc;
    closed(2, 3) = -w * p_.Cf;
    rhs(2, 0) = 1.0 / p_.Rc;
    closed(3, 3) = s * p_.Cf + 1.0 / p_.Rc;
    closed(3, 2) = w * p_.Cf;
    rhs(3, 1) = 1.0 / p_.Rc;
    closed(4, 4) = 1.0;
    closed(4, 0) -= 1.5 * point_.vsd;
    closed(4, 1) -= 1.5 * point_.vsq;
    closed.row(4) -= (1.5 * point_.i1d * vsd_x + 1.5 * point_.i1q * vsq_x).transpose();
    rhs.row(4) = (1.5 * point_.i1d * vsd_u + 1.5 * point_.i1q * vsq_u).transpose();

    const Eigen::Matrix<Complex, 5, 2> response = closed.colPivHouseholderQr().solve(rhs);
    Eigen::Matrix<Complex, 2, 2> y_matlab;
    y_matlab.row(0) = response.row(0) - ((Eigen::Matrix<Complex, 1, 2>() << 1.0, 0.0).finished() - response.row(2)) / p_.Rc;
    y_matlab.row(1) = response.row(1) - ((Eigen::Matrix<Complex, 1, 2>() << 0.0, 1.0).finished() - response.row(3)) / p_.Rc;
    std::vector<std::vector<Complex>> y(2, std::vector<Complex>(2));
    y[0][0] = y_matlab(0, 0);
    y[0][1] = -y_matlab(0, 1);
    y[1][0] = -y_matlab(1, 0);
    y[1][1] = y_matlab(1, 1);
    return y;
}

void PVplant::printElementValues() {
    Element::printElementInfo();
    std::cout << "PVplant Pref=" << p_.Pref << " W, Qref=" << p_.Qref
        << " var, Vdc=" << p_.Vdc_ref << " V, states=" << layout_.n << "\n";
    if (equilibrium_.size() != 0) {
        std::cout << "  v_pv=" << point_.v_pv << " V, I_pv=" << point_.i_array
            << " A, D=" << point_.duty << ", g_pv=" << point_.g_pv << " S\n";
    }
}

bool PVplant::setPowerReference(double P)
{
    if (controls_.count("boost_power")) {
        p_.Pref = P;
        controls_.at("boost_power")->setReference({ P });
        return true;
    }
    if (controls_.count("boost_voltage")) {
        try {
            const double v = array_.voltageForPower(P);   // throws above the array's maximum power
            if (!std::isfinite(v)) return false;
            p_.Pref = P;
            controls_.at("boost_voltage")->setReference({ v });
            return true;
        }
        catch (const std::exception&) { return false; }
    }
    return false;
}

void PVplant::resStateNames(std::vector<std::string>& names) const
{
    auto set = [&](int i, const char* s) { if (i >= 0 && i < static_cast<int>(names.size())) names[static_cast<size_t>(i)] = std::string("x") + std::to_string(i) + " " + s; };
    set(layout_.v_pv, "array voltage");
    set(layout_.xi_b, "boost integrator");
    set(layout_.v_dc, "DC voltage");
    set(layout_.xi_v, "DC voltage integrator");
    set(layout_.xi_q, "Q integrator");
    set(layout_.xi_id, "current integrator d");
    set(layout_.xi_iq, "current integrator q");
    set(layout_.xi_pll, "PLL integrator");
    set(layout_.theta, "PLL angle");
    set(layout_.i1d, "converter current d");
    set(layout_.i1q, "converter current q");
    set(layout_.vcd, "filter capacitor voltage d");
    set(layout_.vcq, "filter capacitor voltage q");
    set(layout_.i2d, "grid current d");
    set(layout_.i2q, "grid current q");
}
