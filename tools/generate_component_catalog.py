#!/usr/bin/env python3
"""Generate schema/harmony-components.json — the component catalogue used by the
Harmony GUI and the scripting bindings.

The catalogue lists every JSON component type with its category, terminals,
pin rule, labelled parameter vectors and a ready-to-use template. Templates for
the large models (MMC, PV, WT3, WT4, cable, overhead line, transformers) are
copied from the bundled JSON examples so a dropped block is a working default.

Run from the repository root after changing examples or component signatures:

    python tools/generate_component_catalog.py
"""
from __future__ import annotations

import copy
import json
from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent))
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "bindings" / "python"))
from harmony.named_blocks import CONTROLLERS, FILTERS, PV_PLANT, REFS, TWOLC_CONVERTER, WT3_PLANT, WT4_PLANT, to_named  # noqa: E402,F401

ROOT = Path(__file__).resolve().parents[1]
EXAMPLES = ROOT / "src" / "examples" / "json"
OUT = ROOT / "schema" / "harmony-components.json"

# The names of the plant blocks come from the harmony package (same lists as src/json/named_blocks.cpp).

TRANSFORMER_CLASSIC = ["transformer_classic", "transformer_yy", "transformer_deltay",
                       "transformer_ydelta", "transformer_deltadelta"]
TRANSFORMER_REAL = ["transformer_real", "transformer_yy_real", "transformer_deltay_real",
                    "transformer_ydelta_real", "transformer_deltadelta_real"]

FIXED_PINS = {"overhead_line": 1, "mmc": None, "2lc": None, "pv_plant": 3,
              "wt4_plant": 3, "wt3_plant": 3, "generator": 3}


LADDER_NOTE = ("DQsym: lumped T-section ladder; optional 'sections' (default automatic) and "
               "'fit_frequency' (Hz, default 50). Cables and overhead lines: 'line_model': 'wideband' fits the "
               "frequency-dependent series impedance ('wideband_max_frequency', default 10 kHz; 'wideband_poles'; 'front_damping' 0.2 for switching transients).")


def entry(label, category, terminals, template, vectors=None, notes="", pins="bus", blocks=None):
    e = {
        "label": label,
        "category": category,
        "terminals": terminals,
        "pins": pins,
        "vectors": vectors or {},
        "notes": notes,
        "template": template,
    }
    if blocks:
        e["blocks"] = blocks
    return e


ARM_LOOPS = {"energy", "zcc", "ccc", "droop"}   # MMC only, not the 2LC (its gfm is the voltage-source GFM, 6 references)


# Optional named values the GUI can add to a block: {block: {name: {"default": value, "with": [names added
# together, because the reader takes them only as a group]}}}. Absent = the built-in default.
_WT3_LOSSES = ["Rconv_ohm", "Imag_pu", "NLL_pu"]
OPTIONAL_VALUES = {
    "pv_plant": {"plant": {
        "G": {"default": 1000.0, "with": [], "note": "irradiance (W/m2) of the module-data form"},
        "diode_ideality": {"default": 1.4, "with": ["G"], "note": "ideality factor per cell (PSCAD array 1.4); "
                           "Rs and Rsh are then fitted for it; 0 = searched together with Rs and Rsh"}}},
    "wt4_plant": {"plant": {
        "pitch_speed_gain": {"default": 1.0, "with": [], "note": "weight of the speed error in the pitch loop (PSCAD example 0.5)"},
        "P_aero_max_pu": {"default": 0.0, "with": [], "note": "limit of the aerodynamic power, pu of the rated power (0 = none; PSCAD example 1.1)"},
        "pitch_rate_deg_s": {"default": 0.0, "with": [], "note": "pitch rate limit in deg/s (0 = none; PSCAD example 5)"}}},
    "wt3_plant": {"plant": {
        "Rconv_ohm": {"default": 0.0005, "with": _WT3_LOSSES, "note": "converter series resistance (ohm)"},
        "Imag_pu": {"default": 0.02, "with": _WT3_LOSSES, "note": "transformer magnetising current (pu)"},
        "NLL_pu": {"default": 0.002, "with": _WT3_LOSSES, "note": "transformer no-load losses (pu)"},
        "Sconv_VA": {"default": 0.0, "with": _WT3_LOSSES, "note": "converter rating (VA), 0 = slip_max Smachine"},
        "control_mode": {"default": 0, "with": _WT3_LOSSES, "note": "1 = the controls of the MHI example "
                         "Type3_Ave_Nov_2018"},
        "Rbrk_ohm": {"default": 0.0, "with": _WT3_LOSSES, "note": "stator breaker on-resistance (ohm)"},
        "Ptorque_base_W": {"default": 0.0, "with": _WT3_LOSSES + ["Sconv_VA", "control_mode", "Rbrk_ohm"],
                           "note": "per-unit base of the aerodynamic torque (W), 0 = Smachine"},
        "Prated_W": {"default": 0.0, "with": _WT3_LOSSES + ["Sconv_VA", "control_mode", "Rbrk_ohm", "Ptorque_base_W"],
                     "note": "per-unit base of the rotor-side P and Q loops (W), 0 = Pref"},
        "gsc_only": {"default": 0, "with": _WT3_LOSSES + ["Sconv_VA", "control_mode", "Rbrk_ohm", "Ptorque_base_W", "Prated_W"],
                     "note": "1 = grid-side converter alone (stator open, rotor-side converter blocked)"},
        "gsc_delay_s": {"default": 0.0, "with": _WT3_LOSSES + ["Sconv_VA", "control_mode", "Rbrk_ohm", "Ptorque_base_W",
                                                              "Prated_W", "gsc_only"],
                        "note": "delay of the grid-side modulation (s), Pade order 2; PSCAD comparison: its time step"}}},
}


def blocks_of(ctype: str) -> dict:
    """Loops and filters a component can switch on: controllers {name: number of references (0 = true/false)},
    filters [names] with their style (mmc: T, zeta, omega_n; wt4: shape, T, zeta, f)."""
    ctrl = {n: REFS[ctype].get(n, 0) for n in CONTROLLERS[ctype] if not (ctype == "2lc" and n in ARM_LOOPS)}
    if ctype == "2lc" and "gfm" in ctrl:
        ctrl["gfm"] = 6   # type, T_r, tau_f, damping, k2, tau_v
    out = {"controllers": ctrl}
    if ctype in OPTIONAL_VALUES:
        out["optional"] = OPTIONAL_VALUES[ctype]
    if ctype in FILTERS:
        out["filters"] = FILTERS[ctype]
        out["filter_style"] = "wt4" if ctype in ("wt4_plant", "2lc", "wt3_plant") else "mmc"
    return out


def example_component(file_name: str, ctype: str) -> dict | None:
    path = EXAMPLES / file_name
    if not path.exists():
        return None
    doc = json.loads(path.read_text(encoding="utf-8"))
    params = doc.get("parameters", {})
    for comp in doc["components"]:
        if comp["type"].lower() == ctype:
            comp = copy.deepcopy(comp)
            # Inline named parameters so the template is self-contained.
            for key, value in list(comp.items()):
                if isinstance(value, list):
                    comp[key] = [params.get(v, v) if isinstance(v, str) else v for v in value]
                elif isinstance(value, str) and value in params and key not in ("id", "type", "location"):
                    comp[key] = params[value]
            for key in ("connected_bus", "connected_buses", "enabled"):
                comp.pop(key, None)
            return comp
    return None


def base(ctype, location="AC1", pins=3, **fields):
    comp = {"id": "", "type": ctype, "location": location, "pins": pins}
    comp.update(fields)
    return comp


def build() -> dict:
    one = [{"index": 1, "name": "bus"}]
    two = [{"index": 1, "name": "from"}, {"index": 2, "name": "to"}]
    acdc = [{"index": 1, "name": "AC"}, {"index": 2, "name": "DC"}]
    # Sources may be wired between a bus (terminal 1) and a ground/return bus (terminal 2).
    src = [{"index": 1, "name": "bus"}, {"index": 2, "name": "return (optional)"}]
    types: dict[str, dict] = {}

    types["load"] = entry("Load (RLC)", "Loads & sources", one,
                          base("load", values=[3859.46, 2.047, 0.0]),
                          {"values": ["R", "L", "C"]}, "Per-phase R, L, C values.")
    types["load_pq"] = entry("Load (PQ)", "Loads & sources", one,
                             base("load_pq", values=[10e6, 2e6]), {"values": ["P", "Q"]})
    types["ac_source"] = entry("AC source", "Loads & sources", src,
                               base("ac_source", voltage=345000.0, values=[0.1]),
                               {"values": ["R_internal"]}, "Optional angle (degrees, DQsym only: phase a = V sin(wt + angle); 90 starts at the phase-a peak) and opf_info for built-network OPF.")
    types["generator"] = example_component("generator.json", "generator") and entry(
        "Synchronous generator", "Loads & sources", one, example_component("generator.json", "generator"),
        notes=("dq machine (field, d damper, 1-2 q dampers, standard data as in PSCAD) with optional "
               "exciter (st1a, sexs, ac1a), governor (tgov1, hygov) and pss (pss1a, pss2b); voltage = LL RMS set-point (OPF Vg); "
               "operating_point P_MW, Q_MVAr, V_pu, angle_deg (opf_info has no Pg, Qg, mBase)."),
        pins="fixed")
    types["dc_source"] = entry("DC source", "Loads & sources", [{"index": 1, "name": "+"}, {"index": 2, "name": "−"}],
                               base("dc_source", location="DC1", pins=2, voltage=400000.0, resistance=0.1),
                               notes="Pole-to-pole source between terminal 1 and 2.")

    types["resistor"] = entry("Resistor", "Passives", two, base("resistor", values=[10.0, 10.0, 10.0]),
                              {"values": ["R_a", "R_b", "R_c"]}, "Numbers or parameter names, e.g. [\"R_ohm\"] with parameters.R_ohm.")
    types["inductor"] = entry("Inductor", "Passives", two, base("inductor", values=[0.01, 0.01, 0.01]),
                              {"values": ["L_a", "L_b", "L_c"]}, "Numbers or parameter names (H).")
    types["capacitor"] = entry("Capacitor", "Passives", two, base("capacitor", values=[1e-6, 1e-6, 1e-6]),
                               {"values": ["C_a", "C_b", "C_c"]}, "Numbers or parameter names (F).")
    types["impedance"] = entry("Impedance", "Passives", two, base("impedance", complex=[1.0, 40.0]),
                               {"complex": ["R", "X"]}, "Use values (real, per phase) or complex [R, X]: R + jX at the network frequency, R in series with L = X/omega_0 (or C if X < 0) in every study.")
    types["admittance"] = entry("Admittance", "Passives", two, base("admittance", values=[0.01, 0.01, 0.01]),
                                notes="Real admittance per phase (S).")
    types["switch"] = entry("Switch", "Passives", two, base("switch", closed=True))

    types["transmission_line"] = entry("Transmission line (RLGC)", "Lines & cables", two,
                                       base("transmission_line", values=[0.03, 1e-3, 0.0, 1.2e-8, 100.0]),
                                       {"values": ["R", "L", "G", "C", "length"]},
                                       notes=LADDER_NOTE)
    types["pi_line"] = entry("Pi line (lumped RLGC)", "Lines & cables", two,
                             base("pi_line", values=[0.03, 1e-3, 0.0, 1.2e-8, 100.0]),
                             {"values": ["R", "L", "G", "C", "length"]},
                             notes="One nominal pi section of a transmission_line (same data, per unit length): series (R + sL) length, "
                                   "(G + sC) length / 2 at each end, in the OPF (r, x, b), the frequency-domain studies and DQsym alike. "
                                   "A branch from per-unit data r, x, b: [r Zbase, x Zbase / omega_0, 0, b / (omega_0 Zbase), 1].")
    cable = example_component("cable.json", "cable")
    if cable:
        types["cable"] = entry("Cable", "Lines & cables", two, cable, pins="optional",
                               notes="Geometry-based cable model (conductors, insulators, positions). " + LADDER_NOTE)
    ohl = example_component("ohl.json", "overhead_line")
    if ohl:
        types["overhead_line"] = entry("Overhead line", "Lines & cables", two, ohl, pins="fixed",
                                       notes="Geometry-based OHL. length (m) or length_km. conductor.gc: shunt conductance (S/m, default 1e-11; PSCAD uses 1e-38). 'transposed': true = ideal transposition (equal self and mutual per-length terms). " + LADDER_NOTE)

    tr_real = example_component("transformer.json", "transformer_real") or base(
        "transformer_real", values={"R_primary": 1.0, "L_primary": 0.04, "R_secondary": 1.0,
                                    "L_secondary": 0.04, "turns_ratio": 1.0, "phase_shift": 0.0})
    for t in TRANSFORMER_REAL:
        tmpl = copy.deepcopy(tr_real)
        tmpl["type"] = t
        types[t] = entry(t.replace("transformer_", "Transformer ").replace("_real", " (real)").replace("_", " "),
                         "Transformers", two, tmpl)
    for t in TRANSFORMER_CLASSIC:
        tmpl = base(t, values={"R_primary": 1.0, "L_primary": 0.04, "R_secondary": 1.0,
                               "L_secondary": 0.04, "M": 0.039})
        types[t] = entry(t.replace("transformer_", "Transformer ").replace("_", " "), "Transformers", two, tmpl)

    # The converters and plants are read only with named blocks (like the generator).
    mmc = example_component("mmc.json", "mmc")
    if mmc:
        types["mmc"] = entry("MMC", "Converters & RES", acdc, to_named(mmc),
                             notes="AC side on terminal 1, DC side on terminal 2. Location e.g. AC1_DC1. "
                                   "Blocks: converter (named values), controllers (loop: {kp, ki, ref}; absent = off), "
                                   "filters ({T, zeta, omega_n}: second order with omega_n in rad/s, or 1/(1 + sT) when omega_n is 0). "
                                   "Optional control_options (JSON editor): decoupling, current limits, and the CIGRE B4 additions "
                                   "outer_voltage_base_V (P/Q loops divided by |V|), measurement_filter_Hz/_zeta, modulation_gain, third_harmonic.",
                             pins="fixed", blocks=blocks_of("mmc"))
    vsc = example_component("2lc.json", "2lc")
    if vsc:
        vsc = to_named(vsc)
        for n in TWOLC_CONVERTER[11:]:   # the LCL and damping values, 0 = off, so the editor shows them
            vsc.setdefault("converter", {}).setdefault(n, 0.0)
        types["2lc"] = entry("Two-level VSC (2LC)", "Converters & RES", acdc, vsc,
                             notes="AC side on terminal 1, DC side on terminal 2. Same controller blocks as the MMC "
                                   "(no energy, circulating-current or DC-droop loops). Optional extras: converter C_f, L_f2, R_f2 "
                                   "(LCL filter) and R_damp, L_damp, C_damp (damping branch at the terminal); controllers "
                                   "frequency_droop ({type: P, kp: W per rad/s, ref: rad/s}), cf_compensation (true/false) and voltage_droop "
                                   "({type: P, kp: V per var, ref: Q in var}: Q-V droop inside the ac_voltage loop); gfm ({kp: P-f droop in rad/s per W, "
                                   "ki: Q-V droop in V per var, ref: [type 1 droop | 2 VSM | 3 dVOC, T_r, tau_f, damping, k2, tau_v]}: "
                                   "voltage-source grid forming, with ac_voltage as the PI of the d and q voltage loops and occ; no power loops); filters "
                                   "pll_voltage, ff_voltage, power_meter, voltage_meter ({shape: low_pass | butterworth3, T, zeta, f}).",
                             pins="fixed", blocks=blocks_of("2lc"))
    plant_notes = {
        "wt4_plant": "PSCAD-aligned averaged plant. Blocks: plant (named values; the last nine are optional), "
                     "controllers (loop: {kp, ki, ref}; absent = off; decoupling: true/false), filters "
                     "(name: {shape, T, zeta, f}; none = the f_meas filters). ",
        "pv_plant": "PSCAD-aligned averaged plant. Blocks: plant (named values; then either Rsr/Rsh or the module data "
                    "modules_series ... Tcell_C [, G [, diode_ideality]]; diode_ideality = ideality factor per cell, e.g. 1.4 as in the PSCAD array, Rs and Rsh are then fitted for it; absent or 0 = searched together with Rs and Rsh), controllers (loop: {kp, ki, ref}; absent = off; decoupling: true/false). ",
        "wt3_plant": "PSCAD-aligned averaged plant. Blocks: plant (named values; Rconv_ohm, Imag_pu, NLL_pu optional, all "
                     "three or none; then Sconv_VA (converter rating, 0 = slip_max Smachine) and control_mode (1 = the "
                     "controls of the MHI example Type3_Ave_Nov_2018), then Rbrk_ohm (stator breaker on-resistance, ohm; "
                     "absent = 0) and Ptorque_base_W (per-unit base of the aerodynamic torque, absent = Smachine) and Prated_W (per-unit base of the rotor-side P and Q loops, absent = Pref), gsc_only (1 = grid-side converter alone) and gsc_delay_s (delay of the grid-side modulation, absent = 0)), controllers (loop: {kp, ki, ref}; absent = off; decoupling: true/false), filters "
                     "({shape, T, zeta, f}; none given = the built-in filters: gsc_voltage and gsc_current 600 Hz, rotor_current "
                     "500 Hz, gsc_reactive_power 0.02 s, dc_voltage 5 ms; rsc_power and rsc_voltage only when given). Both converters use the shared converter core. ",
    }
    for ctype, file_name, label, labels in [
        ("pv_plant", "pv_plant.json", "PV plant", PV_PLANT),
        ("wt4_plant", "wt4_plant.json", "Wind turbine type 4", WT4_PLANT),
        ("wt3_plant", "wt3_plant.json", "Wind turbine type 3", WT3_PLANT),
    ]:
        comp = example_component(file_name, ctype)
        if comp:
            comp = to_named({k: v for k, v in comp.items() if k != "grid_voltage"})
            if ctype == "wt4_plant":
                for name in labels:   # show the optional tail in the GUI, all 0 (off)
                    comp["plant"].setdefault(name, 0.0)
                comp.setdefault("filters", {})   # no filter on: the f_meas filters
            comp = {**comp, "units": comp.get("units", 1), "ideal_transformer": comp.get("ideal_transformer", {"grid_voltage": comp.get("grid_voltage", 0)})}
            types[ctype] = entry(label, "Converters & RES", one, comp, {},
                                 plant_notes[ctype] +
                                 "units = number of identical units in parallel (park); the plant block describes one unit. "
                                 "ideal_transformer.grid_voltage = nominal line-to-line RMS voltage (V) of the bus when it differs from the unit "
                                 "terminal voltage (ideal unit transformer); 0 = the unit sits directly on the bus.",
                                 pins="fixed", blocks=blocks_of(ctype))

    types = {k: v for k, v in types.items() if v}
    computations = {
        "y_matrix": {"label": "Y-matrix sweep", "fields": ["component_id", "frequency_range", "plot"],
                     "outputs": "files/<component_id>.csv"},
        "stability_assessment": {"label": "Stability assessment",
                                 "fields": ["converter_id", "location", "cuts", "name", "frequency_range", "quantity",
                                            "yeff", "park_per_component", "periodic_linearisation", "periodic_operating_point", "hss_order",
                                            "skip_opf", "operating_point", "plot", "plot_type"],
                                 "outputs": "files/<converter_id>_<location>*.csv (one port), <name>*.csv (cuts, system)"},
        "opf": {"label": "Optimal power flow", "fields": ["case_name", "dc_case_name", "vsc_control", "include_dc", "misocp", "solver",
                                                           "write_txt", "print_info", "plot_result"]},
        "time_domain": {"label": "Time domain (DQsym)",
                        "fields": ["dt", "t_start", "t_end", "frequency", "n_keep", "output_bus_ids",
                                   "snapshot_time", "frequency_range", "csv_file", "plot",
                                   "initial_state", "res_operating_point", "measurement_filter_hz", "mmc_start_ramp", "mmc_pll_release",
                                   "mmc_precharge_voltage_V", "coupling_order", "output_step", "setpoint_events", "switch_events",
                                   "signals_file", "signal_bus_ids", "signal_element_ids", "store_history"]},
        "equivalent_impedance": {"label": "Equivalent impedance (area)",
                                 "fields": ["location", "frequency_range", "park_per_component", "yeff"],
                                 "outputs": "files/<area>_Yeq.csv, files/<area>_Zeq.csv"},
        "state_space": {"label": "Network state-space model",
                        "fields": ["output_bus_ids", "file_prefix"],
                        "outputs": "files/state_space_A.csv ... _D.csv"},
        "eigen_analysis": {"label": "Eigenvalues & participation",
                           "fields": ["component_id", "operating_point"],
                           "outputs": "files/<id>_eig.csv, files/<id>_participation.csv"},
        "certificate": {"label": "Device certificates",
                        "fields": ["component_id", "location", "frequency_range", "system_check",
                                   "phase_limit_deg", "passivity_eps", "require_passivity", "require_phase",
                                   "require_nr_phase", "require_small_gain", "gain_limit", "operating_point"],
                        "outputs": "files/certificates.json, files/<id>_certificate.csv"},
        "network_summary": {"label": "Network summary", "fields": []},
        "print_connections": {"label": "Print connections", "fields": []},
    }
    return {
        "version": 1,
        "generated_by": "tools/generate_component_catalog.py",
        "component_types": types,
        "computation_types": computations,
    }


def main() -> None:
    OUT.parent.mkdir(parents=True, exist_ok=True)
    OUT.write_text(json.dumps(build(), indent=2) + "\n", encoding="utf-8")
    print(f"wrote {OUT.relative_to(ROOT)}")


if __name__ == "__main__":
    main()
