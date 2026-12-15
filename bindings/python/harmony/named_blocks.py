"""Named blocks of the converters and plants, and conversion of old numeric-vector cases.

Harmony reads the MMC, the two-level VSC (2LC) and the PV, type-3 and type-4 plants only in the named form,
like the synchronous generator ("machine", "exciter", ...):

    mmc, 2lc:                         "converter" {name: value}, "controllers" {loop: {type, kp, ki, ref}},
                                      "filters" {name: {T, zeta, omega_n}} (mmc; omega_n in rad/s),
                                      {name: {shape, T, zeta, f}} (2lc; low_pass or butterworth3, f in Hz)
    wt4_plant, pv_plant, wt3_plant:   "plant" {name: value}, "controllers" {loop: {kp, ki, ref}},
                                      "filters" {name: {shape, T, zeta, f}} (wt4_plant, wt3_plant; f in Hz)

A loop or filter that is absent is off. ``to_named`` converts a component written with the old numeric
vectors (converter_params, plant_params, controller_params, filter_params); ``to_vectors`` gives the vectors
of a named component (the C++ constructors take them; src/json/named_blocks.cpp does the same in Harmony).
Parameter references (strings) are kept as they are.
"""
from __future__ import annotations

import copy

WT4_PLANT = ["Pref", "Qref", "Vll_rms", "f_Hz", "theta", "Vdc", "Rf", "Lf", "Rs", "Ls", "psi",
             "pole_pairs", "omega_m", "Cdc", "k_ff", "radius", "rho", "v_wind", "v_cutin",
             "v_cutout", "pitch_min_deg", "pitch_max_deg", "J", "B", "Cf", "Rdamp", "Ldamp",
             "Cdamp", "f_meas", "R_chop", "V_chop", "i_max_pu", "m_max_pu",
             "Lq", "L_mr", "V_msc_max", "i_feedback", "L_ls", "R_kd", "L_kd", "R_kq", "L_kq",
             "T_dc_source", "msc_mode", "Cf_m", "Rdamp_m", "Ldamp_m", "Cdamp_m", "L_dec_m",
             "pitch_speed_gain", "P_aero_max_pu", "pitch_rate_deg_s", "R_mr", "S_rated_VA"]
WT4_REQUIRED = 33
PV_PLANT = ["Pref", "Qref", "Ns", "Np", "n", "Isc", "Io", "Cpv", "Vdc", "Lboost", "Cdc",
            "L1", "R1", "Cf", "Rc", "L2", "Vll_rms", "f_Hz", "theta", "tau_boost", "Dmax", "k_ff",
            "Rsr", "Rsh"]
PV_DATASHEET = ["modules_series", "modules_parallel", "cells", "module_Voc", "module_Isc", "module_Vmpp",
                "module_Impp", "ct_isc_pct", "ct_voc_pct", "Tnoct_C", "Gnoct", "Vocnoct", "Tcell_C", "G",
                "diode_ideality"]
WT3_PLANT = ["Pref", "Qref", "Vll_rms", "f_Hz", "theta", "Vdc", "Smachine", "Vstator", "Vgsc",
             "Rs_pu", "Rr_pu", "Rc_pu", "Xm_pu", "Xls_pu", "Xlr_pu", "Xlc_pu", "Xrc_pu",
             "turns", "J", "D", "speed_pu", "slip_max", "Cdc", "Lgsc", "Lrsc", "f_cut",
             "radius", "rho", "v_wind", "v_cutin", "v_cutout", "pitch_min_deg",
             "pitch_max_deg", "rpm_nom", "Xl12", "Xl13", "Xl23", "CuL", "i_max_pu",
             "m_max_pu", "Rconv_ohm", "Imag_pu", "NLL_pu", "Sconv_VA", "control_mode", "Rbrk_ohm",
             "Ptorque_base_W", "Prated_W", "gsc_only", "gsc_delay_s"]
MMC_CONVERTER = ["omega_0", "P_nom", "Q_nom", "theta_nom", "V_ac", "P_dc", "V_dc",
                 "L_arm", "R_arm", "C_arm", "N_sm", "L_reactor", "R_reactor", "t_delay", "pade_order"]
MMC_REQUIRED = 14
TWOLC_CONVERTER = ["omega_0", "P_nom", "Q_nom", "theta_nom", "V_ac", "P_dc", "V_dc",
                   "L_reactor", "R_reactor", "t_delay", "pade_order",
                   "C_f", "L_f2", "R_f2", "R_damp", "L_damp", "C_damp"]   # optional LCL and damping branch
TWOLC_REQUIRED = 10

CONTROLLERS = {
    "mmc": ["pll", "dc_voltage", "active_power", "ac_voltage", "reactive_power", "energy", "zcc",
            "occ", "ccc", "droop", "gfm"],
    "wt4_plant": ["pll", "dc_voltage", "active_power", "ac_voltage", "reactive_power",
                  "machine_voltage", "occ", "msc", "pitch", "decoupling", "pll_machine", "msc_q"],
    "pv_plant": ["pll", "dc_voltage", "boost_power", "boost_voltage", "reactive_power", "occ", "decoupling"],
    "wt3_plant": ["pll_gsc", "pll_rsc", "dc_voltage", "gsc_q", "gsc", "active_power", "reactive_power",
                  "ac_voltage", "rsc_d", "rsc_q", "pitch", "decoupling"],
}
CONTROLLERS["2lc"] = CONTROLLERS["mmc"] + ["frequency_droop", "cf_compensation", "voltage_droop"]
FLAGS = ("decoupling", "cf_compensation")   # enable flag only
# number of references of each loop (the "n_ref" of the vector form)
REFS = {
    "mmc": {"pll": 1, "dc_voltage": 1, "active_power": 1, "ac_voltage": 1, "reactive_power": 1, "energy": 1,
            "zcc": 1, "occ": 2, "ccc": 2, "droop": 1, "gfm": 4},
    "wt4_plant": {"pll": 1, "dc_voltage": 1, "active_power": 1, "ac_voltage": 1, "reactive_power": 1,
                  "machine_voltage": 1, "occ": 2, "msc": 2, "pitch": 1, "pll_machine": 1, "msc_q": 1},
    "pv_plant": {"pll": 1, "dc_voltage": 1, "boost_power": 1, "boost_voltage": 1, "reactive_power": 1, "occ": 2},
    "wt3_plant": {"pll_gsc": 1, "pll_rsc": 1, "dc_voltage": 1, "gsc_q": 1, "gsc": 2, "active_power": 1,
                  "reactive_power": 1, "ac_voltage": 1, "rsc_d": 1, "rsc_q": 1, "pitch": 1},
}
REFS["2lc"] = {**REFS["mmc"], "frequency_droop": 1, "voltage_droop": 1}
FILTERS = {
    "mmc": ["ac_voltage_dq", "ac_voltage", "active_power", "reactive_power", "dc_voltage"],
    "wt4_plant": ["pll_voltage", "ff_voltage_d", "ff_voltage_q", "grid_current", "power_meter",
                  "voltage_meter", "dc_voltage", "modulation_dc", "machine_voltage", "machine_current",
                  "machine_voltage_q", "machine_voltage_meter"],
    "2lc": ["pll_voltage", "ff_voltage", "power_meter", "voltage_meter"],
    "wt3_plant": ["gsc_voltage", "gsc_current", "rotor_current", "gsc_reactive_power", "dc_voltage", "modulation_dc",
                  "rsc_power", "rsc_voltage"],
}
SHAPES = ["low_pass", "high_reject", "moving_average", "lead_lag", "butterworth3"]
TYPES = ("mmc", "2lc", "wt4_plant", "pv_plant", "wt3_plant")
VECTOR_KEYS = ("converter_params", "plant_params", "controller_params", "filter_params")


def _num(v, params):
    """Structural entries (enable flag, PI type, number of references, shape) may be parameter names."""
    return params[v] if isinstance(v, str) else v


# ---------------------------------------------------------------- vectors -> named

def _plant_named(t, vec, params):
    if t == "pv_plant":
        out = {n: v for n, v in zip(PV_PLANT[:22], vec)}
        if len(vec) == 24:
            out.update(Rsr=vec[22], Rsh=vec[23])
        elif len(vec) >= 35:
            out.update({n: v for n, v in zip(PV_DATASHEET, vec[22:])})
        return out
    names = {"mmc": MMC_CONVERTER, "2lc": TWOLC_CONVERTER, "wt4_plant": WT4_PLANT, "wt3_plant": WT3_PLANT}[t]
    return {n: v for n, v in zip(names, vec)}


def _controllers_named(t, vec, params):
    out, i = {}, 0
    for name in CONTROLLERS[t]:
        if i >= len(vec):
            break
        if _num(vec[i], params) == 0:   # off: left out (an absent loop is off)
            i += 1
            continue
        if name in FLAGS:
            out[name] = True
            i += 1
            continue
        kind = "P" if _num(vec[i + 1], params) == 1 else "PI"
        j = i + 2
        slot = {"type": kind} if kind == "P" else {}
        slot["kp"] = vec[j]
        j += 1
        if kind == "PI":
            slot["ki"] = vec[j]
            j += 1
        n = int(_num(vec[j], params))
        j += 1
        refs = list(vec[j:j + n])
        refs += [0.0] * (n - len(refs))
        slot["ref"] = refs[0] if n == 1 else refs
        out[name] = slot
        i = j + n
    return out


def _filters_named(t, vec, params):
    out, i = {}, 0
    for name in FILTERS[t]:
        if i >= len(vec):
            break
        if _num(vec[i], params) == 0:
            i += 1
            continue
        if t in ("wt4_plant", "2lc", "wt3_plant"):
            T, zeta, f, shape = vec[i + 1:i + 5]
            shape = int(round(_num(shape, params)))
            if shape == 4:
                slot = {"shape": "butterworth3", "f": f}
            elif shape == 3:
                slot = {"shape": "lead_lag", "T": T, "T_lead": zeta}
            elif shape == 2:
                slot = {"shape": "moving_average", "T": T}
            elif shape == 0 and _num(f, params) == 0:
                slot = {"shape": "low_pass", "T": T}
            else:
                slot = {"shape": SHAPES[shape], "f": f, "zeta": zeta}
            i += 5
        else:
            T, zeta, wn = vec[i + 1:i + 4]   # MMC: second order with omega_n (rad/s), or 1/(1 + sT) when omega_n = 0
            slot = {k: v for k, v in (("T", T), ("zeta", zeta), ("omega_n", wn)) if isinstance(v, str) or v != 0}
            i += 4
        out[name] = slot
    return out


def to_named(comp: dict, params: dict | None = None) -> dict:
    """A copy of a component with its numeric vectors replaced by the named blocks (others unchanged).
    params: the case's "parameters" (needed when structural vector entries are parameter names)."""
    comp = copy.deepcopy(comp)
    t = str(comp.get("type", "")).lower()
    if t not in TYPES:
        return comp
    params = {**(params or {}), **comp.get("local_parameters", {})}
    first = "converter" if t in ("mmc", "2lc") else "plant"
    vkey = "converter_params" if t in ("mmc", "2lc") else "plant_params"
    out = {}
    for k, v in comp.items():   # keep the key order, the blocks where the vectors were
        if k == vkey:
            out[first] = _plant_named(t, v, params)
        elif k == "controller_params":
            out["controllers"] = _controllers_named(t, v, params)
        elif k == "filter_params":
            if t in FILTERS:
                out["filters"] = _filters_named(t, v, params)
        else:
            out[k] = v
    return out


def convert_case(doc: dict) -> dict:
    """A copy of a whole case with every converter / plant component in the named form."""
    doc = copy.deepcopy(doc)
    doc["components"] = [to_named(c, doc.get("parameters", {})) for c in doc.get("components", [])]
    return doc


def uses_vectors(comp: dict) -> bool:
    return any(k in comp for k in VECTOR_KEYS)


# ---------------------------------------------------------------- named -> vectors (for the C++ twins)

def _shape_code(s):
    return s if isinstance(s, (int, float)) else SHAPES.index(s)


def to_vectors(comp: dict) -> dict:
    """The vectors of a named component, as Harmony builds them: {"plant"|"converter", "controllers",
    ["filters"]} -> lists. Values that are parameter names stay names."""
    t = str(comp.get("type", "")).lower()
    out = {}
    first = "converter" if t in ("mmc", "2lc") else "plant"
    blk = comp.get(first, {})
    if t == "pv_plant":
        v = [blk[n] for n in PV_PLANT[:22]]
        if "Rsr" in blk or "Rsh" in blk:
            v += [blk.get("Rsr", 0.0), blk.get("Rsh", 0.0)]
        if any(n in blk for n in PV_DATASHEET):
            v += [blk[n] for n in PV_DATASHEET[:-2]]
            if "G" in blk or "diode_ideality" in blk:
                v.append(blk.get("G", 1000.0))     # G defaults to 1000 W/m2
            if "diode_ideality" in blk:
                v.append(blk["diode_ideality"])
    elif t == "wt3_plant":
        v = [blk[n] for n in WT3_PLANT[:40]]
        if "Rconv_ohm" in blk:
            v += [blk[n] for n in WT3_PLANT[40:43]]
        tail = [n for n in ("Sconv_VA", "control_mode", "Rbrk_ohm", "Ptorque_base_W", "Prated_W", "gsc_only", "gsc_delay_s") if n in blk]
        if tail:   # absent = 0, up to the last one given
            v += [blk.get("Sconv_VA", 0.0), blk.get("control_mode", 0.0)]
        later = lambda *ns: any(n in blk for n in ns)
        if later("Rbrk_ohm", "Ptorque_base_W", "Prated_W", "gsc_only", "gsc_delay_s"):
            v.append(blk.get("Rbrk_ohm", 0.0))
        if later("Ptorque_base_W", "Prated_W", "gsc_only", "gsc_delay_s"):
            v.append(blk.get("Ptorque_base_W", 0.0))
        if later("Prated_W", "gsc_only", "gsc_delay_s"):
            v.append(blk.get("Prated_W", 0.0))
        if later("gsc_only", "gsc_delay_s"):
            v.append(blk.get("gsc_only", 0.0))
        if "gsc_delay_s" in blk:
            v.append(blk["gsc_delay_s"])
    else:
        names, req = {"mmc": (MMC_CONVERTER, MMC_REQUIRED), "2lc": (TWOLC_CONVERTER, TWOLC_REQUIRED),
                      "wt4_plant": (WT4_PLANT, WT4_REQUIRED)}[t]
        last = max([k + 1 for k, n in enumerate(names) if n in blk] + [req])
        v = [blk[n] if n in blk else 0.0 for n in names[:last]]
    out[first] = v
    c = []
    ctr = comp.get("controllers", {})
    for name in CONTROLLERS[t]:
        slot = ctr.get(name)
        if slot is None or slot is False:
            c.append(0)
            continue
        if name in FLAGS:
            c.append(1)
            continue
        kind = slot.get("type", "PI")
        n = REFS[t][name]
        ref = slot.get("ref", [0.0] * n if n > 1 else 0.0)
        refs = ref if isinstance(ref, list) else [ref]
        c += [1, 0 if kind == "PI" else 1, slot["kp"]] + ([slot["ki"]] if kind == "PI" else []) + [n] + refs
    out["controllers"] = c
    if t in FILTERS:
        f = []
        fil = comp.get("filters", {})
        for name in FILTERS[t]:
            slot = fil.get(name)
            if slot is None or slot is False:
                f.append(0)
                continue
            if t in ("wt4_plant", "2lc", "wt3_plant"):
                shape = _shape_code(slot.get("shape", 0))
                zeta = slot.get("T_lead", slot.get("zeta", 0.0)) if shape == 3 else slot.get("zeta", 0.0)
                f += [1, slot.get("T", 0.0), zeta, slot.get("f", 0.0), shape]
            else:
                f += [1, slot.get("T", 0.0), slot.get("zeta", 0.0), slot.get("omega_n", 0.0)]
        out["filters"] = f
    return out
