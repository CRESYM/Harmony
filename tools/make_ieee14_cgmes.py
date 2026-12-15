"""CGMES versions of IEEE 14 (with and without one HVDC link) for the Harmony examples.

The network is rebuilt from pypowsybl's IEEE 14 so that it exports to clean CGMES:
- 7-8 and 7-9 are windings of the three-winding transformer at bus 7 (14 kV / 20 kV / 12 kV). In
  pypowsybl's IEEE 14 they are lines between voltage levels of different nominal voltage, which CGMES
  cannot express: the export compensates with negative line charging (-150 MVAr) and an OPF of the
  imported network is infeasible. Here they are two-winding transformers (bus 8 moves into substation
  S4 with buses 4, 7 and 9).
- voltage levels are created in bus order, so the imported buses keep the IEEE numbers;
- limits as in MATPOWER case14: bus voltages 0.94 - 1.06 pu, generator P and Q limits.
Usage: python tools/make_ieee14_cgmes.py <output folder>      (needs pypowsybl)
Then: python -m harmony import <output folder>/ieee14_cgmes.zip -o src/examples/json/ieee14_cgmes.json
"""
import sys, shutil, pathlib, pypowsybl as pp

BASE_MVA = 100.0
SUBST = {1: "S1", 2: "S2", 3: "S3", 4: "S4", 5: "S5", 6: "S5", 7: "S4", 8: "S4", 9: "S4",
         10: "S10", 11: "S11", 12: "S12", 13: "S13", 14: "S14"}
GEN_LIMITS = {1: (332.4, 0.0, 10.0), 2: (140.0, -40.0, 50.0), 3: (100.0, 0.0, 40.0),
              6: (100.0, -6.0, 24.0), 8: (100.0, -6.0, 24.0)}

def base():
    src = pp.network.create_ieee14()
    vl = src.get_voltage_levels()
    net = pp.network.create_empty("ieee14")
    for s in sorted(set(SUBST.values()), key=lambda x: int(x[1:])):
        net.create_substations(id=s)
    for k in range(1, 15):
        v = float(vl.loc[f"VL{k}", "nominal_v"])
        net.create_voltage_levels(id=f"VL{k}", substation_id=SUBST[k], topology_kind="BUS_BREAKER", nominal_v=v,
                                  low_voltage_limit=0.94 * v, high_voltage_limit=1.06 * v)
        net.create_buses(id=f"B{k}", voltage_level_id=f"VL{k}", name=f"Bus {k}")
    for lid, r in src.get_loads().iterrows():
        k = int(r.voltage_level_id[2:])
        net.create_loads(id=lid, voltage_level_id=f"VL{k}", bus_id=f"B{k}", p0=float(r.p0), q0=float(r.q0))
    for gid, r in src.get_generators().iterrows():
        k = int(r.voltage_level_id[2:])
        pmax, qmin, qmax = GEN_LIMITS[k]
        net.create_generators(id=gid, voltage_level_id=f"VL{k}", bus_id=f"B{k}", energy_source="OTHER",
                              target_p=float(r.target_p), min_p=0.0, max_p=pmax, target_v=float(r.target_v),
                              target_q=float(r.target_q), voltage_regulator_on=True)
        net.create_minmax_reactive_limits(id=gid, min_q=qmin, max_q=qmax)
    for sid, r in src.get_shunt_compensators(all_attributes=True).iterrows():
        k = int(r.voltage_level_id[2:])
        net.create_shunt_compensators(
            shunt_df=__import__("pandas").DataFrame.from_records(index="id", data=[{
                "id": sid, "voltage_level_id": f"VL{k}", "bus_id": f"B{k}", "model_type": "LINEAR",
                # not regulating; pypowsybl 1.17 needs a regulation target and mode to export the shunt to CGMES
                "section_count": 1,
                "target_v": float(vl.loc[f"VL{k}", "nominal_v"]), "target_deadband": 0.0}]),
            linear_model_df=__import__("pandas").DataFrame.from_records(index="id", data=[{
                "id": sid, "g_per_section": 0.0, "b_per_section": float(r.b), "max_section_count": 1}]))
        net.update_shunt_compensators(id=sid, voltage_regulation_on=False)   # sets the regulation mode the export asks for
    lines = src.get_lines()
    for lid, r in lines.iterrows():
        a, b = int(r.voltage_level1_id[2:]), int(r.voltage_level2_id[2:])
        if (a, b) in ((7, 8), (7, 9)):
            continue
        net.create_lines(id=lid, voltage_level1_id=f"VL{a}", bus1_id=f"B{a}", voltage_level2_id=f"VL{b}", bus2_id=f"B{b}",
                         r=float(r.r), x=float(r.x), g1=float(r.g1), b1=float(r.b1), g2=float(r.g2), b2=float(r.b2))
    for tid, r in src.get_2_windings_transformers().iterrows():
        a, b = int(r.voltage_level1_id[2:]), int(r.voltage_level2_id[2:])
        net.create_2_windings_transformers(id=tid, voltage_level1_id=f"VL{a}", bus1_id=f"B{a}", voltage_level2_id=f"VL{b}",
                                           bus2_id=f"B{b}", rated_u1=float(r.rated_u1), rated_u2=float(r.rated_u2),
                                           r=float(r.r), x=float(r.x), g=float(r.g), b=float(r.b))
    # case14: x(7-8) = 0.17615 pu, x(7-9) = 0.11001 pu on 100 MVA; in ohm at side 2 (nominal ratio)
    net.create_2_windings_transformers(id="T7-8-1", voltage_level1_id="VL7", bus1_id="B7", voltage_level2_id="VL8",
                                       bus2_id="B8", rated_u1=14.0, rated_u2=20.0, r=0.0, x=0.17615 * 20.0 ** 2 / BASE_MVA, g=0.0, b=0.0)
    net.create_2_windings_transformers(id="T7-9-1", voltage_level1_id="VL7", bus1_id="B7", voltage_level2_id="VL9",
                                       bus2_id="B9", rated_u1=14.0, rated_u2=12.0, r=0.0, x=0.11001 * 12.0 ** 2 / BASE_MVA, g=0.0, b=0.0)
    return net

def with_hvdc(net):
    # one 30 MW VSC link from bus 2 to bus 5 (250 kV DC: a modulation index of about 0.9 at the 135 kV buses)
    net.create_vsc_converter_stations(id=["VSC1", "VSC2"], voltage_level_id=["VL2", "VL5"], bus_id=["B2", "B5"],
                                      loss_factor=[1.0, 1.0], voltage_regulator_on=[False, False],
                                      target_v=[135.0, 135.0], target_q=[5.0, -5.0])   # imported: MMC1 +5 Mvar, MMC2 -5 Mvar
    net.create_hvdc_lines(id="HVDC1", converter_station1_id="VSC1", converter_station2_id="VSC2", r=26.91235638020828,
                          nominal_v=250.0, converters_mode="SIDE_1_RECTIFIER_SIDE_2_INVERTER", max_p=100.0, target_p=30.0)
    return net

def export(net, name, out):
    out = pathlib.Path(out)
    tmp = out / ("_" + name)
    shutil.rmtree(tmp, ignore_errors=True); tmp.mkdir(parents=True)
    res = pp.loadflow.run_ac(net)
    print(name, "load flow:", res[0].status)
    net.save(str(tmp / name), format="CGMES")
    shutil.make_archive(str(out / name), "zip", tmp)
    shutil.rmtree(tmp)
    return out / (name + ".zip")

if __name__ == "__main__":
    out = sys.argv[1] if len(sys.argv) > 1 else "."
    print(export(base(), "ieee14_cgmes", out))
    print(export(with_hvdc(base()), "ieee14_hvdc_cgmes", out))
