"""MATPOWER / CGMES import into Harmony cases."""
import math
import sys
from pathlib import Path

import pytest

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from harmony.importers import import_network, read_matpower  # noqa: E402
from harmony.schema import schema_errors  # noqa: E402

CASE9 = Path(__file__).resolve().parent / "data" / "case9.m"


def by_id(doc, cid):
    return next(c for c in doc["components"] if c["id"] == cid)


def test_read_matpower_text():
    mpc = read_matpower(CASE9)
    assert mpc["baseMVA"] == 100
    assert mpc["bus"].shape == (9, 13) and mpc["gen"].shape == (3, 21) and mpc["branch"].shape == (9, 13)
    assert mpc["gencost"][0, 4] == pytest.approx(0.11)


def test_case9_to_harmony():
    doc = import_network(CASE9)
    # the three generator branches with r = 0 stay lossless, as in the file (reported); lossless_xr=40 gives them R = X/40
    assert len(doc.warnings) == 1 and "r = 0" in doc.warnings[0] and "lossless" in doc.warnings[0]
    assert by_id(doc, "BR1_1_4")["complex"] == pytest.approx([1e-9, 0.0576 * 345.0 ** 2 / 100.0])
    damped = import_network(CASE9, lossless_xr=40)
    assert len(damped.warnings) == 1 and "X/40" in damped.warnings[0]
    assert by_id(damped, "BR1_1_4")["complex"] == pytest.approx([0.0576 * 345.0 ** 2 / 100.0 / 40, 0.0576 * 345.0 ** 2 / 100.0])
    assert schema_errors(dict(doc)) == []
    assert len(doc["buses"]) == 9
    kinds = [c["type"] for c in doc["components"]]
    # the three generator branches have no charging (series impedance); the six lines are pi lines
    assert kinds.count("generator") == 3 and kinds.count("load") == 3
    assert kinds.count("impedance") == 3 and kinds.count("pi_line") == 6
    zb = 345.0 ** 2 / 100.0
    w = 2 * math.pi * 50
    br = by_id(doc, "BR2_4_5")
    # R, L = X/w, G, C = b/(w Zb), length 1: the OPF reads r, x, b back from the element
    assert br["type"] == "pi_line"
    assert br["values"] == pytest.approx([0.017 * zb, 0.092 * zb / w, 0.0, 0.158 / (w * zb), 1.0])
    assert all("b" not in c.get("opf_info", {}) for c in doc["components"])
    # load draws Pd + jQd at nominal voltage
    r, L, C = by_id(doc, "LD5")["values"]
    z = complex(r, 2 * math.pi * 50 * L)
    s = 345.0 ** 2 / z.conjugate()
    assert (s.real, s.imag) == pytest.approx((90, 30))
    g1 = by_id(doc, "G1")["opf_info"]
    assert g1["Ref"] == 1.0 and (g1["c2"], g1["c1"], g1["c0"]) == pytest.approx((0.11, 5, 150))


def test_bus_shunts_are_elements():
    from harmony.importers import matpower_to_harmony
    mpc = read_matpower(CASE9)
    mpc["bus"][4, 4:6] = [4.0, 19.0]               # bus 5: Gs = 4 MW, Bs = 19 Mvar
    mpc["bus"][5, 5] = -40.0                       # bus 6: reactor of 40 Mvar
    mpc["bus"][6, 4] = -1.0                        # bus 7: negative conductance
    doc = matpower_to_harmony(mpc)
    assert schema_errors(dict(doc)) == []
    assert all("Gs" not in b["opf_info"] and "Bs" not in b["opf_info"] for b in doc["buses"])
    vn, w = 345.0, 2 * math.pi * 50
    r, c, l = by_id(doc, "SHR5"), by_id(doc, "SHC5"), by_id(doc, "SHL6")
    assert (r["type"], c["type"], l["type"]) == ("resistor", "capacitor", "inductor")
    assert r["connected_bus"]["bus_id"] == "ACBUS5" and l["connected_bus"]["bus_id"] == "ACBUS6"
    # MW and Mvar at 1 pu
    assert vn ** 2 / r["values"][0] == pytest.approx(4.0)
    assert w * c["values"][0] * vn ** 2 == pytest.approx(19.0)
    assert vn ** 2 / (w * l["values"][0]) == pytest.approx(40.0)
    assert any("bus 7" in m and "Gs" in m for m in doc.warnings)
    assert not any(k["id"].startswith("SH") and k["id"].endswith("7") for k in doc["components"])
    # a bus opf_info with Gs or Bs is refused by the schema
    bad = dict(doc)
    bad["buses"] = [dict(b, opf_info=dict(b["opf_info"], Bs=19.0)) if b["id"] == "ACBUS5" else b for b in doc["buses"]]
    assert schema_errors(bad)


def test_negative_load_is_a_fixed_injection():
    from harmony.importers import matpower_to_harmony
    mpc = read_matpower(CASE9)
    mpc["bus"][3, 2:4] = [-25.0, 4.0]              # bus 4: 25 MW of injection, 4 Mvar of demand
    doc = matpower_to_harmony(mpc)
    assert schema_errors(dict(doc)) == []
    ld = by_id(doc, "LD4")
    # constant power for the OPF (W, var); no R-L-C element, which would need a negative resistance
    assert ld["type"] == "load_pq" and ld["values"] == pytest.approx([-25e6, 4e6])
    assert any("1 negative load(s) (25 MW" in m and "load_pq" in m for m in doc.warnings)


def test_transformer_charging_is_elements_to_ground():
    from harmony.importers import matpower_to_harmony
    mpc = read_matpower(CASE9)
    mpc["branch"][0, 4], mpc["branch"][0, 8] = 0.04, 1.05      # branch 1 (1-4): tap 1.05, b = 0.04 pu
    mpc["branch"][3, 4], mpc["branch"][3, 8] = -0.02, 1.0      # branch 4 (3-6): ratio 1, b = -0.02 pu
    doc = matpower_to_harmony(mpc)
    assert schema_errors(dict(doc)) == []
    assert not any("charging" in m for m in doc.warnings)
    vn, w = 345.0, 2 * math.pi * 50
    # pi model of the MATPOWER branch: b / (2 t^2) at the from bus, b / 2 at the to bus (Mvar at 1 pu, base 100 MVA)
    cf, ct = by_id(doc, "TRB1F_1"), by_id(doc, "TRB1T_4")
    assert (cf["type"], ct["type"]) == ("capacitor", "capacitor")
    assert cf["connected_bus"]["bus_id"] == "ACBUS1" and ct["connected_bus"]["bus_id"] == "ACBUS4"
    assert w * cf["values"][0] * vn ** 2 == pytest.approx(100 * 0.04 / (2 * 1.05 ** 2))
    assert w * ct["values"][0] * vn ** 2 == pytest.approx(100 * 0.04 / 2)
    lf, lt = by_id(doc, "TRB4F_3"), by_id(doc, "TRB4T_6")
    assert (lf["type"], lt["type"]) == ("inductor", "inductor")
    assert vn ** 2 / (w * lf["values"][0]) == pytest.approx(1.0) and vn ** 2 / (w * lt["values"][0]) == pytest.approx(1.0)


def test_capacitive_load_and_mat_file(tmp_path):
    sio = pytest.importorskip("scipy.io")
    mpc = read_matpower(CASE9)
    mpc["bus"][4, 3] = -30.0                       # Qd < 0 -> R-C load
    mpc["bus"][0, 9] = 20.0                        # second voltage level -> warning
    mat = tmp_path / "c9.mat"
    sio.savemat(mat, {"mpc": {k: v for k, v in mpc.items() if k != "name"}})
    doc = import_network(mat)
    r, L, C = by_id(doc, "LD5")["values"]
    assert L == 0 and C > 0
    assert any("voltage levels" in w for w in doc.warnings)


def test_unknown_format(tmp_path):
    f = tmp_path / "x.raw"
    f.write_text("")
    with pytest.raises(ValueError):
        import_network(f)


def test_cgmes_via_pypowsybl(tmp_path):
    pp = pytest.importorskip("pypowsybl")
    net = pp.network.create_ieee14()
    net.save(str(tmp_path / "ieee14"), format="CGMES")
    import zipfile
    z = tmp_path / "ieee14.zip"
    with zipfile.ZipFile(z, "w") as zf:
        for f in tmp_path.glob("ieee14_*.xml"):
            zf.write(f, f.name)
    doc = import_network(z)
    assert schema_errors(dict(doc)) == []
    assert len(doc["buses"]) == 14
    types = [c["type"] for c in doc["components"]]
    assert types.count("impedance") + types.count("pi_line") + types.count("transformer_classic") == 20
    assert types.count("transformer_classic") >= 3


def test_matacdc_dc_grid_and_transformers():
    doc = import_network(CASE9.with_name("case9_acdc.m"))
    assert schema_errors(dict(doc)) == []
    types = [c["type"] for c in doc["components"]]
    assert types.count("transformer_classic") == 6 and types.count("mmc") == 3      # three branches, three stations
    assert sum(1 for b in doc["buses"] if b["location"] == "DC1") == 3
    tr = by_id(doc, "TR1_1_4")["values"]
    zb, w = 345.0 ** 2 / 100.0, 2 * math.pi * 50
    assert (tr["L_primary"] + tr["L_secondary"] - 2 * tr["M"]) * w == pytest.approx(0.0576 * zb)
    # basekVdc = 500 kV is the pole voltage: 1000 kV pole to pole (pol = 2), and R is the conductor resistance r Zb
    assert by_id(doc, "DCBR1_1_2")["values"][0] == pytest.approx(0.004 * 500.0 ** 2 / 100.0)
    # the pole count under its PowerModelsACDC name (mpc.dcpol) gives the same DC resistances
    from harmony.importers import matpower_to_harmony
    mpc = read_matpower(CASE9.with_name("case9_acdc.m"))
    mpc["dcpol"] = mpc.pop("pol")
    assert by_id(matpower_to_harmony(mpc), "DCBR1_1_2")["values"][0] == by_id(doc, "DCBR1_1_2")["values"][0]
    # P and Q ranges of the station (PowerModelsACDC columns Pacmax ... Qacmin)
    import numpy as np
    mpc["convdc"] = np.hstack([mpc["convdc"], np.tile([0.0, 0.0, 1.0, 0.0, 100.0, -100.0, 50.0, -50.0], (3, 1))])
    info = by_id(matpower_to_harmony(mpc), "MMC1")["opf_info"]
    assert (info["Pacmax"], info["Pacmin"], info["Qacmax"], info["Qacmin"]) == (100.0, -100.0, 50.0, -50.0)
    m1, m2 = by_id(doc, "MMC1"), by_id(doc, "MMC2")
    assert m1["converter"]["P_nom"] == -40e6 and m1["controllers"]["reactive_power"]["ref"] == -10e6
    # the OPF takes the control types from the loops: no type_dc / type_ac in opf_info, which holds the limits of the
    # file and its constant and current-proportional converter loss (MW, MW/kA)
    assert m1["opf_info"] == m2["opf_info"] == {"Imax": 1.1, "Vmmax": 1.1, "Vmmin": 0.9, "LossA": 1.103, "LossB": 0.887}
    old_info = by_id(matpower_to_harmony(read_matpower(CASE9.with_name("case9_acdc.m")), station_transformers=False), "MMC1")["opf_info"]
    assert old_info == {"Imax": 1.1, "Vmmax": 1.1, "Vmmin": 0.9}
    assert by_id(doc, "DCBR1_1_2")["opf_info"] == {"rateA": 100.0}
    assert m2["controllers"]["dc_voltage"]["ref"] == 1000e3
    assert "active_power" not in m2["controllers"] and "converter_params" not in m1
    assert doc["simulation"]["dc_nominal_voltage"] == 1000.0
    # station: AC bus - transformer TRC1 (rtf, xtf of the file) - converter bus CONVBUS1 with the filter - MMC1
    assert m1["connected_buses"][0]["bus_id"] == "CONVBUS1"
    conv_bus = next(b for b in doc["buses"] if b["id"] == "CONVBUS1")
    # its voltage limits are those of the converter voltage of the file (Vmmax, Vmmin), not those of the AC bus
    assert conv_bus["opf_info"] == {"Vmax": 1.1, "Vmin": 0.9, "baseKV": 345.0} and conv_bus["location"] == "AC1"
    mpc["convdc"][0, 18:20] = [1.2, 0.85]
    assert next(b for b in matpower_to_harmony(mpc)["buses"] if b["id"] == "CONVBUS1")["opf_info"]["Vmax"] == 1.2
    trc = by_id(doc, "TRC1")
    assert [e["bus_id"] for e in trc["connected_buses"]] == ["ACBUS5", "CONVBUS1"]
    tv = trc["values"]
    assert (tv["L_primary"] + tv["L_secondary"] - 2 * tv["M"]) * w == pytest.approx(0.1121 * zb)
    assert tv["R_primary"] + tv["R_secondary"] == pytest.approx(0.0015 * zb)
    flt = by_id(doc, "FLT1")
    assert flt["type"] == "capacitor" and flt["connected_bus"]["bus_id"] == "CONVBUS1"
    assert flt["values"][0] * w * 345.0 ** 2 == pytest.approx(0.0887 * 100.0)          # bf (pu) in Mvar at 1 pu
    # the model of before: the converter at the AC bus, the DC voltage raised to index 0.9 at 345 kV AC (10 kV steps)
    before = import_network(CASE9.with_name("case9_acdc.m"), station_transformers=False)
    assert schema_errors(dict(before)) == []
    assert [c["type"] for c in before["components"]].count("transformer_classic") == 3
    assert by_id(before, "MMC1")["connected_buses"][0]["bus_id"] == "ACBUS5" and before["simulation"]["dc_nominal_voltage"] == 630.0
    assert by_id(before, "DCBR1_1_2")["values"][0] == pytest.approx(0.004 * 630.0 ** 2 / 100.0 / 4.0)  # R = r Zb / (2 pol)
    assert not any(b["id"].startswith("CONVBUS") for b in before["buses"])
    assert doc["computations"][0]["include_dc"] is True
    assert all("ratio" not in c.get("opf_info", {}) and "angle" not in c.get("opf_info", {}) for c in doc["components"])
    # ratio-1 transformer branches as series impedances (the three station transformers stay)
    old = import_network(CASE9.with_name("case9_acdc.m"), transformers="branch")
    assert [c["id"] for c in old["components"] if c["type"] == "transformer_classic"] == ["TRC1", "TRC2", "TRC3"]


def test_generator_rating_and_dispatch_are_element_data():
    mpc = read_matpower(CASE9)
    doc = import_network(CASE9)
    for k, gid in enumerate(("G1", "G2", "G3")):
        g, row = by_id(doc, gid), mpc["gen"][k]
        assert not {"Pg", "Qg", "mBase"} & set(g["opf_info"])
        assert g["operating_point"] == {"P_MW": row[1], "Q_MVAr": row[2]}
        # the larger of mBase and 1.1 x the largest limit (Pmax, |Qmax|, |Qmin|)
        assert g["machine"]["S_MVA"] == pytest.approx(max(row[6], 1.1 * max(row[8], abs(row[3]), abs(row[4]))))
    bad = dict(doc)
    bad["components"] = [dict(c, opf_info=dict(c["opf_info"], Pg=10.0)) if c["id"] == "G1" else c for c in doc["components"]]
    assert schema_errors(bad)


def test_out_of_service_is_not_enabled():
    from harmony.importers import matpower_to_harmony
    mpc = read_matpower(CASE9)
    mpc["branch"][4, 10] = 0                       # branch 5-6 out of service
    mpc["gen"][2, 7] = 0                           # generator at bus 3 out of service
    doc = matpower_to_harmony(mpc)
    assert schema_errors(dict(doc)) == []
    assert by_id(doc, "BR5_6_7")["enabled"] is False and by_id(doc, "G3")["enabled"] is False
    assert "enabled" not in by_id(doc, "BR2_4_5") and "enabled" not in by_id(doc, "G1")
    assert all("status" not in c.get("opf_info", {}) for c in doc["components"])
    bad = dict(doc)
    bad["components"] = [dict(c, opf_info=dict(c["opf_info"], status=0.0)) if c["id"] == "G1" else c for c in doc["components"]]
    assert schema_errors(bad)


def test_tap_ratio_is_in_the_windings():
    from harmony.importers import matpower_to_harmony
    mpc = read_matpower(CASE9)
    mpc["branch"][0, 8] = 0.978                    # branch 1-4: off-nominal tap at the from side
    mpc["branch"][3, 8:10] = [1.0, 5.0]            # branch 3-6: phase shifter
    zb, w = 345.0 ** 2 / 100.0, 2 * math.pi * 50
    for mode in ("classic", "branch"):
        doc = matpower_to_harmony(mpc, transformers=mode)
        assert schema_errors(dict(doc)) == []
        tr = by_id(doc, "TR1_1_4")
        v = tr["values"]
        assert tr["type"] == "transformer_classic" and "ratio" not in tr["opf_info"]
        # ratio of the windings and the leakage reactance referred to the secondary (to) side
        assert math.sqrt(v["L_primary"] / v["L_secondary"]) == pytest.approx(0.978)
        assert v["R_primary"] / v["R_secondary"] == pytest.approx(0.978 ** 2)
        assert (v["L_primary"] / 0.978 ** 2 + v["L_secondary"] - 2 * v["M"] / 0.978) * w == pytest.approx(0.0576 * zb)
        # the phase shifter is a transformer_real with the shift in its windings (ratio and series impedance kept)
        ps = by_id(doc, "TR4_3_6")
        pv = ps["values"]
        assert ps["type"] == "transformer_real" and "angle" not in ps["opf_info"]
        assert pv["phase_shift"] == pytest.approx(math.radians(5.0)) and pv["turns_ratio"] == 1.0
        assert (pv["L_primary"] + pv["L_secondary"]) * w == pytest.approx(mpc["branch"][3, 3] * zb)
        assert not any("phase shift" in m for m in doc.warnings)
    # an element opf_info with ratio or angle is refused by the schema
    bad = dict(doc)
    bad["components"] = [dict(c, opf_info=dict(c["opf_info"], ratio=0.978)) if c["id"] == "TR1_1_4" else c for c in doc["components"]]
    assert schema_errors(bad)


def test_converter_ac_voltage_control_is_the_voltage_loop():
    from harmony.importers import matpower_to_harmony
    mpc = read_matpower(CASE9.with_name("case9_acdc.m"))
    mpc["convdc"][2, 3] = 2                        # third converter: AC voltage control in the source
    doc = matpower_to_harmony(mpc)
    assert schema_errors(dict(doc)) == []
    mpc["convdc"][2, 7] = 1.02                     # its voltage target, pu
    doc = matpower_to_harmony(mpc)
    assert schema_errors(dict(doc)) == []
    assert any("AC voltage control at 1.02 pu" in m and "governor" in m for m in doc.warnings)
    m3 = by_id(doc, "MMC3")
    loop = m3["controllers"]["ac_voltage"]
    vb = m3["converter"]["V_ac"]
    assert "reactive_power" not in m3["controllers"] and "Vtar" not in m3["opf_info"] and "type_ac" not in m3["opf_info"]
    assert loop["ref"] == pytest.approx(1.02 * vb) and loop["ki"] / loop["kp"] == pytest.approx(10.0 / 0.3)
    assert loop["kp"] == pytest.approx(0.3 * 100e6 / (1.5 * vb) / vb)       # station below 100 MVA: 100 MVA base
    assert m3["filters"]["ac_voltage_dq"] == {"T": 0.01}
    assert "ac_voltage" not in by_id(doc, "MMC1")["controllers"] and "filters" not in by_id(doc, "MMC1")
    bad = dict(doc)
    bad["components"] = [dict(c, opf_info={"type_ac": 2}) if c["id"] == "MMC3" else c for c in doc["components"]]
    assert schema_errors(bad)


def test_converter_station_impedance_and_droop():
    import numpy as np
    from harmony.importers import matpower_to_harmony
    mpc = read_matpower(CASE9.with_name("case9_acdc.m"))
    zb, w = 345.0 ** 2 / 100.0, 2 * math.pi * 50
    doc = matpower_to_harmony(mpc)
    cv = by_id(doc, "MMC1")["converter"]           # rectifier: the phase reactor rc, xc and LossCrec / 3 per phase
    assert (cv["L_arm"] / 2 + cv["L_reactor"]) * w == pytest.approx(0.16428 * zb)
    assert cv["R_arm"] / 2 + cv["R_reactor"] == pytest.approx(0.0001 * zb + 2.885 / 3)
    assert by_id(doc, "MMC3")["converter"]["R_arm"] / 2 + by_id(doc, "MMC3")["converter"]["R_reactor"] == \
        pytest.approx(0.0001 * zb + 4.371 / 3)                     # inverter: LossCinv
    # the current controller keeps its bandwidth: gains scaled with the series inductance
    occ = by_id(doc, "MMC1")["controllers"]["occ"]
    assert occ["kp"] == pytest.approx(117.93 * (cv["L_arm"] / 2 + cv["L_reactor"]) / 0.0255)
    # the whole station of the file is imported: nothing is reported as left out
    assert not any("LossA" in m or "rtf" in m or "filter bf" in m or "phase reactor" in m for m in doc.warnings)
    # a station without a phase reactor: the reactance of the MMC template (reported), the resistance LossC / 3 only
    bare = read_matpower(CASE9.with_name("case9_acdc.m"))
    bare["convdc"][:, 16] = 0
    bare["convdc"][0, 24] = 1.2                    # LossCrec / 3 = 0.4 ohm, below the arm resistance of the template
    doc_bare = matpower_to_harmony(bare)
    cb = by_id(doc_bare, "MMC1")["converter"]
    assert cb["R_arm"] / 2 + cb["R_reactor"] == pytest.approx(1.2 / 3) and cb["R_arm"] == pytest.approx(0.8)
    assert (cb["L_arm"] / 2 + cb["L_reactor"]) * w == pytest.approx(0.0255 * w)
    c3 = by_id(doc_bare, "MMC3")["converter"]
    assert c3["R_arm"] / 2 + c3["R_reactor"] == pytest.approx(4.371 / 3)
    assert sum("without a phase reactor" in m and "No resistance is added" in m for m in doc_bare.warnings) == 1
    assert "droop" not in by_id(doc, "MMC3")["controllers"]
    # without station transformers: transformer and reactor in the series impedance of the MMC, the filter left out
    before = matpower_to_harmony(mpc, station_transformers=False)
    cb = by_id(before, "MMC1")["converter"]
    assert (cb["L_arm"] / 2 + cb["L_reactor"]) * w == pytest.approx((0.1121 + 0.16428) * zb)
    assert cb["R_arm"] / 2 + cb["R_reactor"] == pytest.approx((0.0015 + 0.0001) * zb + 2.885 / 3)
    assert any("filter bf" in m and "LossA" in m for m in before.warnings)
    # DC droop of the file: P = P* + k (V_dc - V_ref), k = 1 / (droop V_dc) in MW/kV
    conv = np.hstack([mpc["convdc"], np.zeros((3, 3))])
    conv[2, 2] = 3
    conv[2, 26:29] = [0.005, 25.5, 1.01]
    mpc["convdc"] = conv
    doc = matpower_to_harmony(mpc)
    assert schema_errors(dict(doc)) == []
    m3 = by_id(doc, "MMC3")
    assert m3["controllers"]["droop"] == {"type": "P", "kp": pytest.approx(1e3 / (0.005 * 1000.0)), "ref": pytest.approx(1.01 * 1000e3)}
    assert m3["controllers"]["active_power"]["ref"] == 25.5e6 and m3["converter"]["P_nom"] == 25.5e6
    assert not any("droop" in m for m in doc.warnings)


def test_low_dc_voltage_keeps_its_value_behind_the_station_transformer():
    from harmony.importers import matpower_to_harmony
    mpc = read_matpower(CASE9.with_name("case9_acdc.m"))
    mpc["busdc"][:, 4] = 100.0                     # +-100 kV: 200 kV pole to pole, too low for converters at 345 kV AC
    doc = matpower_to_harmony(mpc)
    assert schema_errors(dict(doc)) == []
    assert doc["simulation"]["dc_nominal_voltage"] == 200.0 and by_id(doc, "MMC1")["converter"]["V_dc"] == 200e3
    assert by_id(doc, "DCBR1_1_2")["values"][0] == pytest.approx(0.004 * 100.0 ** 2 / 100.0)
    # converter bus at modulation index 0.9 (whole kV): 0.9 x 200 / (2 sqrt(2/3)) = 110.2 -> 110 kV
    assert sum("too high for 200 kV DC" in m and "110 kV" in m for m in doc.warnings) == 3
    assert next(b for b in doc["buses"] if b["id"] == "CONVBUS1")["opf_info"]["baseKV"] == 110.0
    assert by_id(doc, "MMC1")["converter"]["V_ac"] == pytest.approx(110e3 * math.sqrt(2.0 / 3.0))
    tv = by_id(doc, "TRC1")["values"]              # ratio 345 / 110 in the windings, xtf in pu on the 110 kV side
    assert math.sqrt(tv["L_primary"] / tv["L_secondary"]) == pytest.approx(345.0 / 110.0)
    t, w = 345.0 / 110.0, 2 * math.pi * 50
    assert (tv["L_primary"] / t ** 2 + tv["L_secondary"] - 2 * tv["M"] / t) * w == pytest.approx(0.1121 * 110.0 ** 2 / 100.0)
    # DC grids at different voltages: a DC bus at another voltage than the first has its own base
    mpc["busdc"][2, 4] = 150.0
    kv = {b["id"]: b.get("opf_info", {}).get("baseKV") for b in matpower_to_harmony(mpc)["buses"] if b["id"].startswith("DCBUS")}
    assert kv == {"DCBUS1": None, "DCBUS2": None, "DCBUS3": 300.0}
    # the model of before: the DC grid referred to a higher voltage, per-unit data kept
    mpc["busdc"][:, 4] = 345.0
    before = matpower_to_harmony(mpc, station_transformers=False)
    assert before["simulation"]["dc_nominal_voltage"] == 630.0   # modulation index 0.9 at 345 kV AC, rounded up to 10 kV
    assert any("too low" in w for w in before.warnings)
    assert by_id(before, "DCBR1_1_2")["values"][0] == pytest.approx(0.004 * 630.0 ** 2 / 100.0 / 4.0)  # R = r Zb / (2 pol), pol = 2


def test_hvdc_link_from_powsybl():
    pp = pytest.importorskip("pypowsybl")
    from harmony.importers import matpower_to_harmony, powsybl_to_matpower
    # embedded link: IEEE 14 with a VSC link between buses 2 and 5
    net = pp.network.create_ieee14()
    net.create_vsc_converter_stations(id=["VSC_A", "VSC_B"], voltage_level_id=["VL2", "VL5"], bus_id=["B2", "B5"],
                                      loss_factor=[1.0, 1.0], voltage_regulator_on=[False, False],
                                      target_v=[135.0, 135.0], target_q=[5.0, -5.0])
    net.create_hvdc_lines(id="HVDC_2_5", converter_station1_id="VSC_A", converter_station2_id="VSC_B", r=1.0,
                          nominal_v=320.0, converters_mode="SIDE_1_RECTIFIER_SIDE_2_INVERTER", max_p=100.0, target_p=30.0)
    warnings = []
    mpc = powsybl_to_matpower(net, warnings)
    assert len(mpc["dcline"]) == 1 and list(mpc["dcline"][0][:2]) == [2, 5]
    doc = matpower_to_harmony(mpc, "ieee14_hvdc")
    assert schema_errors(dict(doc)) == []
    mmcs = {c["id"]: c for c in doc["components"] if c["type"] == "mmc"}
    assert mmcs["MMC1"]["connected_buses"][0]["bus_id"] == "ACBUS2"
    assert mmcs["MMC1"]["converter"]["P_nom"] == pytest.approx(-30e6)      # rectifier: 30 MW out of the AC grid
    assert mmcs["MMC2"]["connected_buses"][0]["bus_id"] == "ACBUS5" and "dc_voltage" in mmcs["MMC2"]["controllers"]
    # the link keeps its DC voltage and resistance (320 kV is enough for 135 kV AC): R = r / 2 per pole
    assert list(mpc["dcline_link"][0]) == [320.0, 1.0]
    assert mmcs["MMC1"]["converter"]["V_dc"] == 320e3 and mmcs["MMC2"]["controllers"]["dc_voltage"]["ref"] == 320e3
    assert doc["simulation"]["dc_nominal_voltage"] == 320.0
    assert by_id(doc, "DCLINE1")["values"][0] == pytest.approx(0.5)
    assert mmcs["MMC1"]["converter"]["Q_nom"] == pytest.approx(5e6) and mmcs["MMC2"]["converter"]["Q_nom"] == pytest.approx(-5e6)
    assert not any(b["id"].startswith("CONVBUS") for b in doc["buses"])
    # a DC voltage that needs a modulation index above 1 (below 1.633 x the AC voltage): the link keeps its voltage
    # and resistance, and the converters sit behind station transformers (index 0.9: 82 kV) with an assumed reactance
    low = dict(mpc)
    low["dcline_link"] = mpc["dcline_link"] * [[150.0 / 320.0, 1.0]]
    doc_low = matpower_to_harmony(low, "ieee14_hvdc_low")
    assert schema_errors(dict(doc_low)) == []
    assert doc_low["simulation"]["dc_nominal_voltage"] == 150.0 and by_id(doc_low, "DCLINE1")["values"][0] == pytest.approx(0.5)
    assert sum("assumed leakage reactance of 0.15 pu on 100 MVA" in w for w in doc_low.warnings) == 2
    low_mmc = by_id(doc_low, "MMC1")
    assert low_mmc["connected_buses"][0]["bus_id"] == "CONVBUS1" and low_mmc["converter"]["V_ac"] == pytest.approx(82e3 * math.sqrt(2.0 / 3.0))
    assert next(b for b in doc_low["buses"] if b["id"] == "CONVBUS2")["opf_info"]["baseKV"] == 82.0
    tl = by_id(doc_low, "TRC1")["values"]
    assert (tl["L_primary"] / (135.0 / 82.0) ** 2 + tl["L_secondary"] - 2 * tl["M"] / (135.0 / 82.0)) * 2 * math.pi * 50 == \
        pytest.approx(0.15 * 82.0 ** 2 / 100.0)
    # the model of before: a DC voltage from the AC voltage, the resistance from the losses
    doc_ref = matpower_to_harmony(low, "ieee14_hvdc_low", station_transformers=False)
    assert doc_ref["simulation"]["dc_nominal_voltage"] == 250.0 and any("too low" in w for w in doc_ref.warnings)
    assert by_id(doc_ref, "DCLINE1")["values"][0] != pytest.approx(0.5)
    # links to an AC island that is not connected by AC lines: only the main island is exported, links skipped
    warnings = []
    mpc = powsybl_to_matpower(pp.network.create_four_substations_node_breaker_network(), warnings)
    assert "dcline" not in mpc and sum("only the main island" in w for w in warnings) == 2


def test_case300_exact_ac_opf(tmp_path):
    """IEEE 300-bus case (411 branches, meshed): the exact AC OPF after the relaxation reaches the MATPOWER optimum,
    719725.10 $/h (also PowerModels 0.21.7, acp with Ipopt, in benchmarking/opf_acdc); the cone relaxation gives
    718654.29 $/h there. The eight negative loads of the file are load_pq elements (fixed injections)."""
    import csv
    import json
    import os
    from harmony import runner
    if not os.environ.get("HARMONY_EXE"):
        pytest.skip("HARMONY_EXE is not set")
    solvers = runner.opf_solvers()
    if "ipopt" not in solvers or "clarabel" not in solvers:
        pytest.skip("the exact AC OPF needs Ipopt, the relaxation of this test Clarabel")
    doc = import_network(Path(__file__).resolve().parents[3] / "benchmarking" / "opf_acdc" / "cases" / "case300.m")
    assert sum("8 negative load(s)" in m for m in doc.warnings) == 1
    assert sum(c["type"] == "load_pq" for c in doc["components"]) == 8
    case = dict(doc)
    for c in case["computations"]:
        c.update({k: False for k in ("plot_result", "plot") if k in c})
        if c["type"] == "opf":
            c["exact_ac"] = True
    path = tmp_path / "case300.json"
    path.write_text(json.dumps(case))
    r = runner.run(path, workdir=tmp_path, opf_solver="clarabel", timeout=600)
    assert r.returncode == 0, r.stdout[-2000:]
    ex = {row[0]: float(row[1]) for row in csv.reader(open(tmp_path / "files" / "opf_exactness.csv")) if len(row) == 2 and row[0] != "quantity"}
    assert ex["relaxation_cost"] == pytest.approx(718654.29, rel=2e-6)
    assert ex["exact_ac_applied"] == 1
    assert ex["exact_ac_cost"] == pytest.approx(719725.10, rel=2e-6)
    assert ex["exact_ac_max_p_mismatch_mw"] < 1e-5 and ex["exact_ac_max_q_mismatch_mvar"] < 1e-5


def test_case5_acdc_exact_ac_opf_reverses_a_dc_branch(tmp_path):
    """case5_acdc (meshed three-terminal DC grid), converters free: the flow of DC branch 1-3 has opposite directions
    in the relaxed point and in the exact optimum. The exact AC OPF reaches the optimum of PowerModelsACDC on the same
    model, which is the station of the file (transformer and filter as elements, the reactor in the MMC, the converter
    loss a + b I + c I^2): 194.1388 $/h, the optimum of PowerModelsACDC on the file itself (benchmarking/opf_acdc).
    With the bound on the DC branch loss kept in the exact stage it stopped at zero flow on that branch. Without
    station transformers (the station as one series impedance, quadratic loss only) the optimum is 187.2147 $/h."""
    import csv
    import json
    import os
    from harmony import runner
    if not os.environ.get("HARMONY_EXE"):
        pytest.skip("HARMONY_EXE is not set")
    solvers = runner.opf_solvers()
    if "ipopt" not in solvers or "clarabel" not in solvers:
        pytest.skip("the exact AC OPF needs Ipopt, the relaxation of this test Clarabel")
    case = dict(import_network(Path(__file__).resolve().parents[3] / "benchmarking" / "opf_acdc" / "cases" / "case5_acdc.m"))
    for c in case["computations"]:
        c.update({k: False for k in ("plot_result", "plot") if k in c})
        if c["type"] == "opf":
            c["exact_ac"] = True
            c["vsc_control"] = False
    path = tmp_path / "case5_acdc.json"
    path.write_text(json.dumps(case))
    r = runner.run(path, workdir=tmp_path, opf_solver="clarabel", timeout=600)
    assert r.returncode == 0, r.stdout[-2000:]
    files = tmp_path / "files"
    ex = {row[0]: float(row[1]) for row in csv.reader(open(files / "opf_exactness.csv")) if len(row) == 2 and row[0] != "quantity"}
    assert ex["exact_ac_applied"] == 1
    assert ex["exact_ac_cost"] == pytest.approx(194.1388, rel=2e-6)
    flow = {(row["from"], row["to"]): float(row["p_mw"]) for row in csv.DictReader(open(files / "opf_dc_branches.csv"))}
    assert flow[("1", "3")] == pytest.approx(-2.9714, abs=1e-3)


def test_case24_acdc_converter_buses_on_their_own_voltage_base(tmp_path):
    """case24_3zones_acdc: the AC grid on 230 kV, three converters at 138 kV with +-150 kV DC (300 kV pole to pole) and
    four at 345 kV with +-300 kV DC, behind the station transformers of the file: each converter bus and each DC bus
    has its own voltage base in the OPF. The exact AC OPF reaches the optimum of PowerModelsACDC on the same per-unit
    model, 150159.08 $/h (benchmarking/opf_acdc); the stations of this file have no phase reactor."""
    import csv
    import json
    import os
    from harmony import runner
    if not os.environ.get("HARMONY_EXE"):
        pytest.skip("HARMONY_EXE is not set")
    solvers = runner.opf_solvers()
    if "ipopt" not in solvers or "clarabel" not in solvers:
        pytest.skip("the exact AC OPF needs Ipopt, the relaxation of this test Clarabel")
    doc = import_network(Path(__file__).resolve().parents[3] / "benchmarking" / "opf_acdc" / "cases" / "case24_3zones_acdc.m")
    conv_buses = [b for b in doc["buses"] if b["id"].startswith("CONVBUS")]
    assert [b["opf_info"]["baseKV"] for b in conv_buses] == [138.0] * 3 + [345.0] * 4
    assert not any("too high" in m or "assumed" in m for m in doc.warnings)
    assert doc["simulation"]["nominal_voltage"] == 230.0 and doc["simulation"]["dc_nominal_voltage"] == 300.0
    assert [b.get("opf_info", {}).get("baseKV") for b in doc["buses"] if b["id"].startswith("DCBUS")] == [None] * 3 + [600.0] * 4
    case = dict(doc)
    for c in case["computations"]:
        c.update({k: False for k in ("plot_result", "plot") if k in c})
        if c["type"] == "opf":
            c["exact_ac"] = True
            c["vsc_control"] = False
    path = tmp_path / "case24.json"
    path.write_text(json.dumps(case))
    r = runner.run(path, workdir=tmp_path, opf_solver="clarabel", timeout=600)
    assert r.returncode == 0, r.stdout[-2000:]
    files = tmp_path / "files"
    ex = {row[0]: float(row[1]) for row in csv.reader(open(files / "opf_exactness.csv")) if len(row) == 2 and row[0] != "quantity"}
    assert ex["exact_ac_applied"] == 1
    assert ex["exact_ac_cost"] == pytest.approx(150159.08, rel=2e-6)
    vm = [float(row["vm_pu"]) for row in csv.DictReader(open(files / "opf_ac_buses.csv"))]
    assert len(vm) == 57 and all(0.9 <= v <= 1.2 for v in vm)       # per unit of each bus's own base
