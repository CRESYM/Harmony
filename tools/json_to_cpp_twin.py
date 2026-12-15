"""Write the C++ twin of an imported network case (python -m harmony import).

Handles the component types the importers write: bus, load, bus shunt (resistor, capacitor, inductor to ground),
generator, impedance, pi_line, transformer_classic, mmc, and
the type-3 wind turbine wt3_plant (named blocks plant / controllers / filters, units, ideal_transformer); the first
opf computation (optional), the y_matrix computations and the first stability_assessment of the case.

    python tools/json_to_cpp_twin.py <case.json> <example_X.cpp> <function name> <case name> "<brief>"

Then declare the function in src/examples/Examples.h, register it in src/examples/example_registry.cpp
(same name as the JSON file) and add the .cpp to cmake/sources.cmake.
"""
import json, sys, re
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "bindings" / "python"))
from harmony.named_blocks import to_vectors  # noqa: E402

def ident(s): return re.sub(r'[^0-9a-zA-Z_]', '_', s).lower()
def num(x):
    x = float(x)
    r = repr(x)
    return r if ('e' in r or '.' in r or 'inf' in r or 'nan' in r) else r + ".0"
def vec(v): return "std::vector<double>{ " + ", ".join(num(x) for x in v) + " }"
def info(m): return "{ " + ", ".join('{"%s", %s}' % (k, num(v)) for k, v in m.items()) + " }"

def main(src, fn, cpp_name, brief, case_name):
    d = json.load(open(src))
    sim = d["simulation"]
    out = []
    w = out.append
    w("/**")
    w(f" * @file {cpp_name}.cpp")
    w(f" * @brief {brief}")
    w(" *")
    w(f" * C++ twin of src/examples/json/{case_name}.json (written from the imported case, one component at a time).")
    w(" */")
    w('#include "Examples.h"\n')
    w('#include "network/network.h"')
    w('#include "network/Bus.h"')
    w('#include "core/Include_components.h"')
    w('#include "Solver/OPF/Powerflow.h"\n')
    for h in ("cmath", "complex", "map", "string", "vector"): w(f"#include <{h}>")
    w("")
    w(f"void {fn}(bool plotting_enabled /*=true*/)")
    w("{")
    w("    Network net;\n")
    base_mva = sim.get("nominal_power", 100.0); base_kv = sim.get("nominal_voltage", 345.0)
    dc_kv = sim.get("dc_nominal_voltage", 0.0); omega = sim.get("omega", 314.1592653589793)
    w(f"    const double base_mva = {num(base_mva)};")
    w(f"    const double base_kv = {num(base_kv)};")
    w(f"    const double omega = {num(omega)};")
    w("    const double z_base = base_kv * base_kv / base_mva;\n")
    w("    /* ---------- buses ---------- */")
    for b in d["buses"]:
        v = "bus_" + ident(b["id"])
        w(f'    Bus* {v} = new Bus("{b["id"]}", "{b["location"]}", {b["pins"]});')
        if b.get("opf_info"):
            w(f"    std::map<std::string, double> {v}_info = {info(b['opf_info'])};")
            w(f"    {v}->setOPFInfo({v}_info);")
    comps = d["components"]
    def conn(c, var):
        if "connected_bus" in c:
            cb = c["connected_bus"]; w(f'    net.connectElementToBus({var}, {cb.get("terminal", 1)}, bus_{ident(cb["bus_id"])});')
        for cb in c.get("connected_buses", []):
            w(f'    net.connectElementToBus({var}, {cb["terminal"]}, bus_{ident(cb["bus_id"])});')
    def opf(c, var, indent="    "):
        if c.get("opf_info"):
            w(f"{indent}std::map<std::string, double> {var}_info = {info(c['opf_info'])};")
            w(f"{indent}{var}->setOPFInfo({var}_info);")
    w("\n    /* ---------- loads (series R-L-C to ground) ---------- */")
    for c in comps:
        if c["type"] != "load": continue
        v = ident(c["id"])
        w(f'    Load* {v} = new Load("{c["id"]}", "{c["location"]}", {c["pins"]}, {vec(c["values"])});')
        opf(c, v); conn(c, v)
    shunt_class = {"resistor": "Resistor", "capacitor": "Capacitor", "inductor": "Inductor"}
    if any(c["type"] in shunt_class for c in comps):
        w("\n    /* ---------- bus shunts (to ground) ---------- */")
        for c in comps:
            if c["type"] not in shunt_class: continue
            v = ident(c["id"]); k = shunt_class[c["type"]]
            w(f'    {k}* {v} = new {k}("{c["id"]}", "{c["location"]}", {c["pins"]}, {vec(c["values"])});')
            opf(c, v); conn(c, v)
    w("\n    /* ---------- generators ---------- */")
    for c in comps:
        if c["type"] != "generator": continue
        v = ident(c["id"]); oi = c.get("opf_info", {}); voltage = c["voltage"]
        lim = max(abs(oi.get("Pmax", 0.0)), abs(oi.get("Qmax", 0.0)), abs(oi.get("Qmin", 0.0)))
        S = 1.1 * lim if lim > 0 else 100.0
        S = c.get("machine", {}).get("S_MVA", S)
        vkv = c.get("machine", {}).get("V_kV", voltage / 1e3)
        opp = c.get("operating_point", {})
        w("    {")
        w("        // rating: machine.S_MVA, else 1.1 x the largest OPF limit, as the JSON builder does")
        w("        SgMachineData m;")
        w(f"        m.S = {num(S)} * 1e6;")
        w(f"        m.V_ll = {num(vkv)} * 1e3;")
        w("        SgOperatingPoint op;")
        w(f"        op.P = {num(opp.get('P_MW', 0.0))} * 1e6;")
        w(f"        op.Q = {num(opp.get('Q_MVAr', 0.0))} * 1e6;")
        w(f"        op.Vm = {num(voltage)} * std::sqrt(2.0 / 3.0);")
        w(f'        Generator* {v} = new Generator("{c["id"]}", "{c["location"]}", {num(voltage)}, m, SgExciterData{{}}, SgGovernorData{{}}, op);')
        opf(c, v, "        ")
        cb = c["connected_bus"]; w(f'        net.connectElementToBus({v}, {cb.get("terminal", 1)}, bus_{ident(cb["bus_id"])});')
        w("    }")
    w("\n    /* ---------- branches ---------- */")
    for c in comps:
        if c["type"] == "pi_line":   # line with charging: R', L', G', C', length
            v = ident(c["id"])
            w(f'    PiLine* {v} = new PiLine("{c["id"]}", "{c["location"]}", {c["pins"]}, {vec(c["values"])});')
            opf(c, v); conn(c, v)
            continue
        if c["type"] != "impedance": continue
        v = ident(c["id"])
        if "complex" in c:
            r, x = c["complex"]
            w(f'    Impedance* {v} = new Impedance("{c["id"]}", "{c["location"]}", {c["pins"]}, std::complex<double>({num(r)}, {num(x)}));')
        else:
            vals = c["values"]
            arg = num(vals[0]) if len(vals) == 1 else vec(vals)
            w(f'    Impedance* {v} = new Impedance("{c["id"]}", "{c["location"]}", {c["pins"]}, {arg});')
        opf(c, v); conn(c, v)
    w("\n    /* ---------- transformers (two coupled windings) ---------- */")
    for c in comps:
        if c["type"] != "transformer_classic": continue
        v = ident(c["id"]); t = c["values"]
        vals = [t["R_primary"], t["L_primary"], t["R_secondary"], t["L_secondary"], t["M"]]
        w(f'    Transformer_classic* {v} = new Transformer_classic("{c["id"]}", "{c["location"]}", {c["pins"]}, {vec(vals)});')
        opf(c, v); conn(c, v)
    mmcs = [c for c in comps if c["type"] == "mmc"]
    if mmcs:
        w("\n    /* ---------- converters ---------- */")
        for c in mmcs:
            v = ident(c["id"])
            w(f'    MMC* {v} = new MMC("{c["id"]}", "{c["location"]}",')
            vv = to_vectors(c)   # the named blocks as the constructor vectors
            w(f'        {vec(vv["converter"])},')
            w(f'        {vec(vv["controllers"])});')
            co = c.get("control_options")
            if co:   # the same keys as src/json/component_builder.cpp
                w("    {")
                w("        MMC::ControlOptions o;")
                df = co.get("decoupling_frequency", "pll")
                if df == "nominal":
                    w("        o.decoupling_at_pll_frequency = false;")
                keys = [("decoupling_reactance_ohm", "decoupling_reactance"), ("id_ref_max_A", "id_ref_max"),
                        ("iq_ref_max_A", "iq_ref_max"), ("i_ref_max_A", "i_ref_max"), ("freeze_above_A", "freeze_above"),
                        ("outer_voltage_base_V", "outer_voltage_base"), ("measurement_filter_Hz", "measurement_filter_f"),
                        ("measurement_filter_zeta", "measurement_filter_zeta"), ("modulation_gain", "modulation_gain"),
                        ("third_harmonic", "third_harmonic"), ("modulation_max", "modulation_max"), ("occ_pi_max_V", "occ_pi_max"), ("occ_aw_gain_S", "occ_aw_gain"), ("outer_aw_kaw", "outer_aw_kaw"), ("outer_pi_max_A", "outer_pi_max"),
                        ("outer_q_pi_max_A", "outer_q_pi_max"), ("outer_i_base_A", "outer_i_base"), ("pll_dw_max_pu", "pll_dw_max")]
                for k, m in keys:
                    if k in co:
                        w(f"        o.{m} = {num(co[k])};")
                for bk in ("ccc_all_components", "measurement_step_delay", "instantaneous_measurement", "dqsym_modulation_delay"):
                    if bk in co:
                        w(f"        o.{bk} = {'true' if co[bk] else 'false'};")
                if co.get("ccc_h3_on_base"):
                    w("        o.ccc_h3_on_base = true;")
                if co.get("i_ref_priority") == "d":
                    w("        o.i_ref_d_priority = true;")
                if "ccc_decoupling" in co:
                    w(f"        o.ccc_decoupling = {'true' if co['ccc_decoupling'] else 'false'};")
                if "island_voltage_loop" in co:   # Addition (Nov 2026)
                    il = co["island_voltage_loop"]
                    for k, m in [("kp", "isl_kp"), ("ti_s", "isl_ti"), ("gain", "isl_gain"), ("limit_pu", "isl_limit"),
                                 ("meter_T_s", "isl_meter_T"), ("V_base_V", "isl_v_base"), ("Vdc_base_V", "isl_vdc_base"),
                                 ("feedforward", "isl_ff"), ("r_ohm", "isl_r"), ("x_ohm", "isl_x")]:
                        if k in il:
                            w(f"        o.{m} = {num(il[k])};")
                if "ac_zero_sequence" in co:
                    w(f"        o.ac_zero_sequence = {'true' if co['ac_zero_sequence'] else 'false'};")
                w(f"        {v}->setControlOptions(o);")
                w("    }")
            opf(c, v); conn(c, v)
    wt3s = [c for c in comps if c["type"] == "wt3_plant"]
    if wt3s:
        w("\n    /* ---------- type-3 wind turbines (named blocks as the constructor vectors) ---------- */")
        for c in wt3s:
            v = ident(c["id"])
            vv = to_vectors(c)
            w(f'    WT3plant* {v} = new WT3plant("{c["id"]}", "{c["location"]}",')
            w(f'        {vec(vv["plant"])},')
            w(f'        {vec(vv["controllers"])},')
            w(f'        {vec(vv.get("filters", []))});')
            if "units" in c:
                w(f"    {v}->setUnits({num(c['units'])});")
            gv = (c.get("ideal_transformer") or {}).get("grid_voltage", c.get("grid_voltage"))
            if gv is not None:
                w(f"    {v}->setGridVoltage({num(gv)});")
            if "connected_bus" in c or c.get("connected_buses"):
                conn(c, v)
            else:
                w(f'    net.addElement("{c["id"]}", std::unique_ptr<Element>({v}));   // no bus: the plant alone')
    known = {"load", "resistor", "capacitor", "inductor", "generator", "impedance", "pi_line", "transformer_classic", "mmc", "wt3_plant"}
    other = [c["type"] for c in comps if c["type"] not in known]
    if other: raise SystemExit("unsupported component types: %s" % sorted(set(other)))
    opf_calc = next((c for c in d["computations"] if c["type"] in ("opf", "power_flow")), None)
    if opf_calc is not None:
        write_opf(w, opf_calc, omega, base_mva, base_kv, dc_kv, mmcs)
    for yc in (c for c in d["computations"] if c["type"] == "y_matrix"):
        fr = yc.get("frequency_range", sim.get("frequency_range", {"start": 1, "end": 1000, "points": 200}))
        ids = [yc["component_id"]] if "component_id" in yc else [c["id"] for c in wt3s]
        for cid in ids:
            v = ident(cid)
            w(f"\n    // y_matrix of {cid}, as in {case_name}.json")
            w(f"    {v}->solveEquilibrium();")
            w(f"    {v}->computeABCD();")
            if "frequencies" in fr:
                w(f"    {v}->writeFile({vec(fr['frequencies'])});")
            else:
                w(f"    {v}->writeFile({num(fr['start'])}, {num(fr['end'])}, {int(fr['points'])});")
                if yc.get("plot", False):
                    w(f"    if (plotting_enabled) {v}->plotYParameters({num(fr['start'])}, {num(fr['end'])}, {int(fr['points'])});")
    stab = [c for c in d["computations"] if c["type"] == "stability_assessment"]
    if stab:
        s = stab[0]; fr = s.get("frequency_range", {"start": 1, "end": 1000, "points": 200})
        w(f"\n    // Same stability cut as {case_name}.json")
        w(f'    runExampleStability(net, {{ {{"{s.get("converter_id", "")}", "{s.get("location", "system")}", "{s.get("plot_type", "nyquist")}"}} }}, {num(fr["start"])}, {num(fr["end"])}, {int(fr["points"])}, plotting_enabled);')
    w("}")
    return "\n".join(out) + "\n"


def write_opf(w, opf_calc, omega, base_mva, base_kv, dc_kv, mmcs):
    w("\n    /* ---------- OPF ---------- */")
    w("    std::map<std::string, double> global_parameters = {")
    w(f'        {{"omega", omega}}, {{"baseMVA", base_mva}}, {{"ACbaseKV", base_kv}}, {{"DCbaseKV", {num(dc_kv)}}},')
    w(f'        {{"ACZbase", z_base}}, {{"DCZbase", {num(dc_kv)} * {num(dc_kv)} / base_mva}}')
    w("    };")
    w("    PowerFlow pf;")
    vsc = "true" if opf_calc.get("vsc_control", True) else "false"
    pi = "true" if opf_calc.get("print_info", True) else "false"
    if opf_calc.get("include_dc", True) and mmcs:
        w(f"    pf.make_OPF(&net, global_parameters, /*vscControl=*/{vsc}, /*writeTxt=*/false, /*plotResult=*/plotting_enabled, /*print_info=*/{pi});")
    else:
        w(f"    pf.make_AC_OPF(&net, global_parameters, /*writeTxt=*/false, /*plotResult=*/plotting_enabled, /*print_info=*/{pi});")

if __name__ == "__main__":
    src, dst, fn, case_name, brief = sys.argv[1:6]
    cpp_name = dst.rsplit("/", 1)[-1].rsplit(".", 1)[0]
    open(dst, "w", newline="\r\n").write(main(src, fn, cpp_name, brief, case_name))
