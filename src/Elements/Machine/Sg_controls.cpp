/**
 * @file Sg_controls.cpp
 * @brief Exciter, governor and PSS of the synchronous generator, see Sg_controls.h.
 */
#include "Sg_controls.h"

#include <algorithm>
#include <cmath>
#include <iostream>
#include <stdexcept>

using namespace std;
using namespace std::complex_literals;
using namespace Eigen;

namespace {
double clampValue(double v, double lo, double hi) { return std::min(std::max(v, lo), hi); }

/// Lead-lag (1 + s Tn) / (1 + s Td) with state x (Td > 0): output and derivative.
double leadLag(double in, double x, double Tn, double Td, double& dx) {
    dx = (in - x) / Td;
    return x + Tn / Td * (in - x);
}
} // namespace

SgControls::SgControls(const SgExciterData& exciter, const SgGovernorData& governor, const SgPssData& pss)
    : ex_(exciter), gov_(governor), pss_(pss)
{
    // saturation SE(VE) = B (VE - A)^2 / VE through (E1, SE1), (E2, SE2)
    if (ex_.type == "ac1a" && ex_.SE1 > 0.0 && ex_.SE2 > 0.0 && ex_.E1 > 0.0 && ex_.E2 > 0.0 && ex_.E1 != ex_.E2) {
        const double r = std::sqrt(ex_.SE1 * ex_.E1 / (ex_.SE2 * ex_.E2));
        satA_ = (ex_.E1 - r * ex_.E2) / (1.0 - r);
        satB_ = ex_.SE1 * ex_.E1 / ((ex_.E1 - satA_) * (ex_.E1 - satA_));
    }
}

void SgControls::validate(const std::string& who) const {
    auto bad = [&](const std::string& what) { throw std::invalid_argument("[Generator] '" + who + "': " + what); };
    const std::string& e = ex_.type;
    if (e != "none" && e != "st1a" && e != "sexs" && e != "ac1a") bad("exciter type must be \"none\", \"st1a\", \"sexs\" or \"ac1a\"");
    if (e == "st1a" && (ex_.KA <= 0.0 || ex_.TR < 0.0 || ex_.TA < 0.0 || ex_.TB < 0.0 || ex_.TC < 0.0 || ex_.Efd_max <= ex_.Efd_min))
        bad("st1a needs KA > 0, TR, TA, TB, TC >= 0 and Efd_max > Efd_min");
    if (e == "sexs" && (ex_.KA <= 0.0 || ex_.TR < 0.0 || ex_.TE < 0.0 || ex_.TB < 0.0 || ex_.TC < 0.0 || ex_.Efd_max <= ex_.Efd_min))
        bad("sexs needs KA (K) > 0, TR, TE, TB, TC >= 0 and Efd_max > Efd_min");
    if (e == "ac1a" && (ex_.KA <= 0.0 || ex_.TE <= 0.0 || ex_.TR < 0.0 || ex_.TA < 0.0 || ex_.TB < 0.0 || ex_.TC < 0.0
        || ex_.KF < 0.0 || (ex_.KF > 0.0 && ex_.TF <= 0.0) || ex_.KC < 0.0 || ex_.KD < 0.0 || ex_.KE < 0.0
        || ex_.VA_max <= ex_.VA_min || ex_.VR_max <= ex_.VR_min))
        bad("ac1a needs KA > 0, TE > 0, TR, TA, TB, TC, KC, KD, KE, KF >= 0 (TF > 0 with KF), VA_max > VA_min and VR_max > VR_min");
    // A lead-lag with a zero denominator time constant is removed as a whole: say so when the lead is not zero.
    if (e != "none" && ex_.TB <= 0.0 && ex_.TC > 0.0)
        std::cerr << "[WARN] [Generator] '" << who << "': exciter TC = " << ex_.TC << " s is ignored because TB = 0 (no lead-lag).\n";
    if (gov_.type == "tgov1" && gov_.T3 <= 0.0 && gov_.T2 > 0.0)
        std::cerr << "[WARN] [Generator] '" << who << "': governor T2 = " << gov_.T2 << " s is ignored because T3 = 0 (no reheat lead-lag).\n";
    const std::string& g = gov_.type;
    if (g != "none" && g != "tgov1" && g != "hygov") bad("governor type must be \"none\", \"tgov1\" or \"hygov\"");
    if (g == "tgov1" && (gov_.R <= 0.0 || gov_.T1 <= 0.0 || gov_.T3 < 0.0 || gov_.T2 < 0.0 || gov_.Vmax <= gov_.Vmin))
        bad("tgov1 needs R > 0, T1 > 0, T2, T3 >= 0 and Vmax > Vmin");
    if (g == "hygov" && (gov_.R <= 0.0 || gov_.r <= 0.0 || gov_.Tr <= 0.0 || gov_.Tf <= 0.0 || gov_.Tg <= 0.0 || gov_.Tw <= 0.0
        || gov_.At <= 0.0 || gov_.Velm <= 0.0 || gov_.Gmax <= gov_.Gmin || gov_.qNL < 0.0))
        bad("hygov needs R, r, Tr, Tf, Tg, Tw, At, Velm > 0, Gmax > Gmin and qNL >= 0");
    if (pss_.type != "none" && pss_.type != "pss1a" && pss_.type != "pss2b") bad("pss type must be \"none\", \"pss1a\" or \"pss2b\"");
    if (pss_.type == "pss2b") {
        if (e == "none") bad("a pss needs an exciter (its output adds to the exciter reference)");
        const SgPssData& p = pss_;
        if (p.Tw1 <= 0.0 || p.Tw3 <= 0.0 || p.T7 <= 0.0 || p.Tw2 < 0.0 || p.Tw4 < 0.0 || p.T6 < 0.0)
            bad("pss2b needs Tw1 > 0, Tw3 > 0, T7 > 0 and Tw2, Tw4, T6 >= 0");
        if (p.T8 < 0.0 || p.T9 < 0.0 || (p.T8 > 0.0 && p.T9 <= 0.0) || p.M < 1 || p.N < 1 || p.M > 8 || p.N > 4)
            bad("pss2b ramp-tracking filter needs T8 >= 0, T9 >= 0 (T9 > 0 with T8), M = 1..8 and N = 1..4");
        if (p.T1 < 0.0 || p.T2 < 0.0 || p.T3 < 0.0 || p.T4 < 0.0 || p.T10 < 0.0 || p.T11 < 0.0
            || (p.T1 > 0.0 && p.T2 <= 0.0) || (p.T3 > 0.0 && p.T4 <= 0.0) || (p.T10 > 0.0 && p.T11 <= 0.0)
            || p.Vs_max <= p.Vs_min)
            bad("pss2b needs T1..T4, T10, T11 >= 0 (T2 > 0 with T1, T4 > 0 with T3, T11 > 0 with T10) and Vs_max > Vs_min");
    }
    if (pss_.type == "pss1a") {
        if (e == "none") bad("a pss needs an exciter (its output adds to the exciter reference)");
        if (pss_.Tw <= 0.0 || pss_.T1 < 0.0 || pss_.T2 < 0.0 || pss_.T3 < 0.0 || pss_.T4 < 0.0
            || (pss_.T1 > 0.0 && pss_.T2 <= 0.0) || (pss_.T3 > 0.0 && pss_.T4 <= 0.0) || pss_.Vs_max <= pss_.Vs_min)
            bad("pss1a needs Tw > 0, T1..T4 >= 0 (T2 > 0 with T1, T4 > 0 with T3) and Vs_max > Vs_min");
    }
}

int SgControls::layout(int k) {
    vm_ = ll_ = va_ = ve_ = vf_ = efd_ = g1_ = g2_ = g3_ = g4_ = pw_ = p1_ = p2_ = ts_ = -1;
    pb_ = pbp_ = p3_ = -1;
    pbn_ = 0;
    const std::string& e = ex_.type;
    if (e == "st1a") {
        vm_ = ex_.TR > 0.0 ? k++ : -1;
        ll_ = ex_.TB > 0.0 ? k++ : -1;
        efd_ = ex_.TA > 0.0 ? k++ : -1;
    }
    else if (e == "sexs") {
        vm_ = ex_.TR > 0.0 ? k++ : -1;
        ll_ = ex_.TB > 0.0 ? k++ : -1;
        efd_ = ex_.TE > 0.0 ? k++ : -1;
    }
    else if (e == "ac1a") {
        vm_ = ex_.TR > 0.0 ? k++ : -1;
        ll_ = ex_.TB > 0.0 ? k++ : -1;
        va_ = ex_.TA > 0.0 ? k++ : -1;
        ve_ = k++;
        vf_ = ex_.KF > 0.0 ? k++ : -1;
    }
    if (gov_.type == "tgov1") {
        g1_ = k++;
        g2_ = gov_.T3 > 0.0 ? k++ : -1;
    }
    else if (gov_.type == "hygov") {
        g1_ = k++;   // filter output e
        g2_ = k++;   // integral part of the desired gate c
        g3_ = k++;   // gate g
        g4_ = k++;   // water flow q
    }
    if (pss_.type == "pss1a") {
        pw_ = k++;
        p1_ = pss_.T2 > 0.0 ? k++ : -1;
        p2_ = pss_.T4 > 0.0 ? k++ : -1;
    }
    if (pss_.type == "pss2b") {
        const SgPssData& p = pss_;
        pb_ = k;
        k += 1 + (p.Tw2 > 0.0) + (p.T6 > 0.0);   // speed path
        pbp_ = k;                                 // first washout of the power path (holds Pe at rest)
        k += 1 + (p.Tw4 > 0.0) + 1;               // power path
        if (p.T9 > 0.0) k += p.M * p.N;           // ramp-tracking filter
        pbn_ = k - pb_;
        p1_ = p.T2 > 0.0 ? k++ : -1;
        p2_ = p.T4 > 0.0 ? k++ : -1;
        p3_ = p.T11 > 0.0 ? k++ : -1;
    }
    ts_ = (ex_.type != "none" && ex_.TS > 0.0) ? k++ : -1;   // after all others: existing state indices unchanged
    return k;
}

void SgControls::labels(std::vector<std::string>& s) const {
    auto set = [&](int i, const char* name) { if (i >= 0 && i < static_cast<int>(s.size())) s[static_cast<size_t>(i)] = name; };
    set(vm_, "exc_vmeas"); set(ll_, "exc_leadlag"); set(va_, "exc_VA"); set(ve_, "exc_VE"); set(vf_, "exc_rate_fb");
    set(efd_, "exc_Efd"); set(ts_, "exc_vt_smooth");
    if (gov_.type == "hygov") { set(g1_, "gov_filter"); set(g2_, "gov_integral"); set(g3_, "gov_gate"); set(g4_, "gov_flow"); }
    else { set(g1_, "gov_valve"); set(g2_, "gov_reheat"); }
    set(pw_, "pss_washout"); set(p1_, "pss_leadlag1"); set(p2_, "pss_leadlag2"); set(p3_, "pss_leadlag3");
    if (pb_ >= 0) {
        const SgPssData& p = pss_;
        int k = pb_;
        set(k++, "pss_speed_washout1");
        if (p.Tw2 > 0.0) set(k++, "pss_speed_washout2");
        if (p.T6 > 0.0) set(k++, "pss_speed_lag");
        set(k++, "pss_power_washout1");
        if (p.Tw4 > 0.0) set(k++, "pss_power_washout2");
        set(k++, "pss_power_integral");
        for (; k < pb_ + pbn_; ++k) set(k, "pss_ramp_filter");
    }
}

double SgControls::fex(double in) {
    if (in <= 0.0) return 1.0;
    if (in <= 0.433) return 1.0 - 0.577 * in;
    if (in <= 0.75) return std::sqrt(std::max(0.0, 0.75 - in * in));
    if (in <= 1.0) return 1.732 * (1.0 - in);
    return 0.0;
}

double SgControls::saturation(double ve) const {
    if (satB_ <= 0.0 || ve <= satA_ || ve <= 0.0) return 0.0;
    return satB_ * (ve - satA_) * (ve - satA_) / ve;
}

double SgControls::pssOutput(const Eigen::VectorXd& x, double w, double pe, Eigen::VectorXd& F) const {
    if (pss_.type == "pss2b") {
        const SgPssData& p = pss_;
        int k = pb_;
        auto washout = [&](double u, double Tw) {   // s Tw / (1 + s Tw)
            if (Tw <= 0.0) return u;
            const double y = u - x(k);
            F(k++) = y / Tw;
            return y;
        };
        auto lag = [&](double u, double T, double gain) {   // gain / (1 + s T)
            if (T <= 0.0) return gain * u;
            F(k) = (gain * u - x(k)) / T;
            return x(k++);
        };
        const double a = lag(washout(washout(w - 1.0, p.Tw1), p.Tw2), p.T6, 1.0);
        const double b = lag(washout(washout(pe, p.Tw3), p.Tw4), p.T7, p.Ks2);   // ~ integral of dPe / 2H
        double r = a + p.Ks3 * b;                                                  // ~ integral of dPm / 2H
        if (p.T9 > 0.0)
            for (int n = 0; n < p.N; ++n) {   // [(1 + s T8) / (1 + s T9)^M]
                double d;
                r = leadLag(r, x(k), p.T8, p.T9, d);
                F(k++) = d;
                for (int m = 1; m < p.M; ++m) r = lag(r, p.T9, 1.0);
            }
        double y = p.Ks1 * (r - b);                                                // integral of accelerating power
        if (p1_ >= 0) { double d; y = leadLag(y, x(p1_), p.T1, p.T2, d); F(p1_) = d; }
        if (p2_ >= 0) { double d; y = leadLag(y, x(p2_), p.T3, p.T4, d); F(p2_) = d; }
        if (p3_ >= 0) { double d; y = leadLag(y, x(p3_), p.T10, p.T11, d); F(p3_) = d; }
        return clampValue(y, p.Vs_min, p.Vs_max);
    }
    if (pss_.type != "pss1a") return 0.0;
    const double u = pss_.Ks * (w - 1.0);
    F(pw_) = (u - x(pw_)) / pss_.Tw;
    double y = u - x(pw_);   // washout s Tw / (1 + s Tw)
    if (p1_ >= 0) { double d; y = leadLag(y, x(p1_), pss_.T1, pss_.T2, d); F(p1_) = d; }
    if (p2_ >= 0) { double d; y = leadLag(y, x(p2_), pss_.T3, pss_.T4, d); F(p2_) = d; }
    return clampValue(y, pss_.Vs_min, pss_.Vs_max);
}

SgControls::Outputs SgControls::evaluate(const Eigen::VectorXd& x, const Inputs& in, Eigen::VectorXd& F) const {
    Outputs out;
    out.vs = pssOutput(x, in.w, in.pe, F);
    // ---- exciter -> Efd
    out.efd = in.vref;
    const std::string& e = ex_.type;
    if (e != "none") {
        double vts = in.vt;
        if (ts_ >= 0) { vts = x(ts_); F(ts_) = (in.vt - vts) / ex_.TS; }
        double meas = vts;
        if (vm_ >= 0) { meas = x(vm_); F(vm_) = (vts - meas) / ex_.TR; }
        double vfb = 0.0, vfe = 0.0, ve = 0.0;
        if (e == "ac1a") {
            ve = x(ve_);
            vfe = ex_.KD * in.ifd + ve * (ex_.KE + saturation(ve));
            if (vf_ >= 0) { vfb = ex_.KF * (vfe - x(vf_)) / ex_.TF; F(vf_) = (vfe - x(vf_)) / ex_.TF; }
        }
        const double err = in.vref - meas + out.vs - vfb;
        double ll = err;
        if (ll_ >= 0) { double d; ll = leadLag(err, x(ll_), ex_.TC, ex_.TB, d); F(ll_) = d; }
        if (e == "st1a" || e == "sexs") {
            const double T = e == "st1a" ? ex_.TA : ex_.TE;
            if (efd_ >= 0) {
                out.efd = clampValue(x(efd_), ex_.Efd_min, ex_.Efd_max);
                double d = (ex_.KA * ll - x(efd_)) / T;
                if ((x(efd_) >= ex_.Efd_max && d > 0.0) || (x(efd_) <= ex_.Efd_min && d < 0.0)) d = 0.0;   // non-windup
                F(efd_) = d;
            }
            else out.efd = clampValue(ex_.KA * ll, ex_.Efd_min, ex_.Efd_max);
        }
        else {   // ac1a
            double va = ex_.KA * ll;
            if (va_ >= 0) {
                va = clampValue(x(va_), ex_.VA_min, ex_.VA_max);
                double d = (ex_.KA * ll - x(va_)) / ex_.TA;
                if ((x(va_) >= ex_.VA_max && d > 0.0) || (x(va_) <= ex_.VA_min && d < 0.0)) d = 0.0;
                F(va_) = d;
            }
            else va = clampValue(va, ex_.VA_min, ex_.VA_max);
            const double vr = clampValue(va, ex_.VR_min, ex_.VR_max);
            double d = (vr - vfe) / ex_.TE;
            if (ve <= 0.0 && d < 0.0) d = 0.0;   // VE >= 0 (diode bridge)
            F(ve_) = d;
            const double vePos = std::max(ve, 1e-9);
            out.efd = vePos * fex(ex_.KC * in.ifd / vePos);
        }
    }
    // ---- governor -> Tm
    out.tm = in.pref;
    const double dw = in.w - 1.0;
    if (gov_.type == "tgov1") {
        const double gin = in.pref - dw / gov_.R;
        const double xv = clampValue(x(g1_), gov_.Vmin, gov_.Vmax);
        double d = (gin - x(g1_)) / gov_.T1;
        if ((x(g1_) >= gov_.Vmax && d > 0.0) || (x(g1_) <= gov_.Vmin && d < 0.0)) d = 0.0;   // non-windup
        F(g1_) = d;
        double pm = xv;
        if (g2_ >= 0) {
            F(g2_) = (xv - x(g2_)) / gov_.T3;
            pm = x(g2_) + gov_.T2 / gov_.T3 * (xv - x(g2_));
        }
        pm -= gov_.Dt * dw;
        out.tm = pm / in.w;
    }
    else if (gov_.type == "hygov") {
        // desired gate c = e / r + integral; the droop R acts on c
        const double eF = x(g1_);
        const double c = eF / gov_.r + x(g2_);
        F(g1_) = (in.pref - dw - gov_.R * c - eF) / gov_.Tf;
        F(g2_) = eF / (gov_.r * gov_.Tr);
        const double g = x(g3_);
        double dg = clampValue((c - g) / gov_.Tg, -gov_.Velm, gov_.Velm);
        if ((g >= gov_.Gmax && dg > 0.0) || (g <= gov_.Gmin && dg < 0.0)) dg = 0.0;
        F(g3_) = dg;
        const double gate = clampValue(g, std::max(gov_.Gmin, 1e-6), gov_.Gmax);
        const double q = x(g4_);
        const double h = (q / gate) * (q / gate);
        F(g4_) = (1.0 - h) / gov_.Tw;
        const double pm = gov_.At * h * (q - gov_.qNL) - gov_.Dturb * gate * dw;
        out.tm = pm / in.w;
    }
    return out;
}

void SgControls::initialize(double efd0, double pm0, double vt, double ifd0, Eigen::VectorXd& x,
                            double& vref, double& pref, const std::string& who) const {
    vref = efd0;   // no exciter: the input is the field voltage
    const std::string& e = ex_.type;
    if (e == "st1a" || e == "sexs") {
        const double err = efd0 / ex_.KA;
        vref = vt + err;
        if (vm_ >= 0) x(vm_) = vt;
        if (ts_ >= 0) x(ts_) = vt;
        if (ll_ >= 0) x(ll_) = err;
        if (efd_ >= 0) x(efd_) = efd0;
        if (efd0 > ex_.Efd_max || efd0 < ex_.Efd_min)
            std::cerr << "[WARN] [Generator] '" << who << "': field voltage " << efd0 << " pu is outside the exciter limits.\n";
    }
    else if (e == "ac1a") {
        // VE with Efd = VE FEX(KC IFD / VE): Efd/VE grows with VE, so bisection on [Efd, upper]
        auto resid = [&](double ve) { return ve * fex(ex_.KC * ifd0 / ve) - efd0; };
        double lo = std::max(1e-6, efd0), hi = std::max(2.0 * efd0, 1.0);
        for (int i = 0; i < 60 && resid(hi) < 0.0; ++i) hi *= 2.0;
        if (efd0 <= 0.0 || resid(hi) < 0.0)
            throw std::runtime_error("[Generator] '" + who + "': ac1a cannot supply the field voltage " + std::to_string(efd0)
                + " pu (rectifier regulation KC too large or Efd <= 0).");
        if (resid(lo) > 0.0) lo = 1e-6;
        for (int i = 0; i < 200 && hi - lo > 1e-14 * hi; ++i) {
            const double mid = 0.5 * (lo + hi);
            (resid(mid) < 0.0 ? lo : hi) = mid;
        }
        const double ve = 0.5 * (lo + hi);
        const double vfe = ex_.KD * ifd0 + ve * (ex_.KE + saturation(ve));
        const double va = vfe;   // VR = VFE at rest, VR = VA inside the limits
        const double err = va / ex_.KA;
        vref = vt + err;
        if (vm_ >= 0) x(vm_) = vt;
        if (ts_ >= 0) x(ts_) = vt;
        if (ll_ >= 0) x(ll_) = err;
        if (va_ >= 0) x(va_) = va;
        x(ve_) = ve;
        if (vf_ >= 0) x(vf_) = vfe;
        if (va > ex_.VA_max || va < ex_.VA_min || va > ex_.VR_max || va < ex_.VR_min)
            std::cerr << "[WARN] [Generator] '" << who << "': regulator output " << va << " pu is outside the ac1a limits.\n";
    }
    if (pss_.type == "pss1a") {
        x(pw_) = 0.0;
        if (p1_ >= 0) x(p1_) = 0.0;
        if (p2_ >= 0) x(p2_) = 0.0;
    }
    if (pss_.type == "pss2b") {   // all blocks at rest; the first power washout holds the power (= pm0 at rated speed)
        for (int k = pb_; k < pb_ + pbn_; ++k) x(k) = 0.0;
        x(pbp_) = pm0;
        for (int k : { p1_, p2_, p3_ }) if (k >= 0) x(k) = 0.0;
    }
    pref = pm0;    // no governor: the input is the mechanical torque
    if (gov_.type == "tgov1") {
        x(g1_) = pm0;
        if (g2_ >= 0) x(g2_) = pm0;
        if (pm0 > gov_.Vmax || pm0 < gov_.Vmin)
            std::cerr << "[WARN] [Generator] '" << who << "': mechanical power " << pm0 << " pu is outside the governor limits.\n";
    }
    else if (gov_.type == "hygov") {
        const double q = pm0 / gov_.At + gov_.qNL;   // h = 1 at rest
        const double g = q;                          // q = g sqrt(h)
        x(g1_) = 0.0;
        x(g2_) = g;
        x(g3_) = g;
        x(g4_) = q;
        pref = gov_.R * g;
        if (g > gov_.Gmax || g < gov_.Gmin)
            std::cerr << "[WARN] [Generator] '" << who << "': gate opening " << g << " pu is outside the governor limits.\n";
    }
}
