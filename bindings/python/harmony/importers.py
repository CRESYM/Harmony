"""Import networks from other tools into Harmony JSON cases.

* **MATPOWER** cases (``.m`` text files or ``.mat`` files with an ``mpc`` struct)
* **CGMES** (IEC 61970-552 CIM: a ``.zip`` of EQ/SSH/TP/SV profiles, or the ``.xml`` files)
  through `pypowsybl <https://pypi.org/project/pypowsybl/>`_ (``pip install pypowsybl``)

The AC network is built from Harmony components, so the case opens as a diagram in
the web GUI and runs the built-network OPF:

=================  ==========================================================
MATPOWER           Harmony
=================  ==========================================================
bus                bus ``ACBUS<n>`` (``opf_info``: Vmax, Vmin)
bus Gs, Bs         shunt elements to ground: ``resistor`` (Gs > 0), ``capacitor`` (Bs > 0), ``inductor`` (Bs < 0)
gen + gencost      ``generator`` with ``opf_info`` (P/Q limits, c2, c1, c0, Ref); Pg, Qg are its
                   ``operating_point``, the rating ``machine.S_MVA`` is the larger of mBase and
                   1.1 x the largest limit
bus Pd, Qd         ``load``: series R-L (Q > 0) or R-C (Q < 0) drawing Pd + jQd at 1 p.u.
branch             ``pi_line`` (charging b > 0) or ``impedance`` [R, X], with ``opf_info`` (ratings, angle limits)
branch with a tap  ``transformer_classic`` (winding resistances, leakage and magnetizing
                   inductance; the tap ratio is in the windings), with a phase shift a
                   ``transformer_real`` (turns ratio and phase shift of the windings)
busdc              bus ``DCBUS<n>`` in ``DC<grid>``
branchdc           ``impedance`` [R] between the DC buses, with ``opf_info`` (rating rateA in MW)
convdc             converter station: the station transformer as a ``transformer_classic`` from the AC bus to a
                   converter bus ``CONVBUS<n>`` (its own voltage base, ``opf_info.baseKV``), the filter as a
                   ``capacitor`` at that bus, and an ``mmc`` from the Harmony template with the case's P, Q, V_dc,
                   control modes (DC voltage, power, DC droop; reactive power or AC voltage) and the phase
                   reactor as its series impedance; ``opf_info``: the limits of the file (Imax, Vmmax, Vmmin,
                   Pacmin/Pacmax, Qacmin/Qacmax) and its converter loss terms LossA and LossB (the quadratic
                   term LossC is a resistance of LossC / 3 per phase in the series impedance)
dcline             point-to-point link: two ``mmc`` and one DC resistance (from the losses; a CGMES HVDC line
                   keeps its DC voltage and resistance, with station transformers when that voltage is too low
                   for converters at the AC voltage)
=================  ==========================================================

Generator set-point voltages (``Vg``) are not imported: as in a MATPOWER OPF the bus
voltages are free within [Vmin, Vmax] (add ``opf_info.Vg`` in kV to pin one).
Branches with r = 0 stay lossless (``lossless_xr=40`` gives them R = X/40).
All impedances are referred to one base voltage (``simulation.nominal_voltage``), so the
per-unit data of the case are reproduced exactly, also for multi-voltage cases.
DC grids: MatACDC ``busdc`` / ``branchdc`` / ``convdc`` (standard column order), MATPOWER
``dcline`` and CGMES HVDC links. The converter and control parameters come from the Harmony MMC
template (the source formats carry no arm, energy or control data).

Converter stations (``station_transformers=True``, the default). The DC voltage of the file is kept:
MatACDC ``basekVdc`` is the pole voltage, so a DC bus is at ``pol x basekVdc`` pole to pole, and each
DC bus has its own voltage base. The converter sits at the converter-side AC voltage of the file
(``basekVac`` of ``convdc``) behind the station transformer of the file (``rtf``, ``xtf``, ``tm``), which
is an element of its own between the AC bus and the converter bus; filter and phase reactor are at
that bus. The set-points and limits of the station (P, Q, AC voltage target) are then those of the
``mmc`` at the converter bus, not at the AC bus. Where the converter-side voltage is too high for the
DC voltage (modulation index 2 V_m / V_dc above 1) the converter bus is put at an index of 0.9, and
where the source gives no transformer for such a station (CGMES HVDC links) one with a leakage
reactance of ``station_transformer_x`` (0.15 pu of the station power, an assumption) is added; both
are reported as warnings.
``station_transformers=False`` gives the model of before: transformer and reactor as the series impedance of the
``mmc`` at the AC bus, no filter, and a DC voltage too low for the AC voltage of the case raised to an index
of about 0.9 with the DC resistances scaled so the per-unit data are kept.

    python -m harmony import case39.m -o case39.json
    python -m harmony import grid_CGMES.zip -o grid.json
"""
from __future__ import annotations

import math
import re
from pathlib import Path

import numpy as np

from .named_blocks import to_named

# MATPOWER column indices (0-based)
BUS_I, BUS_TYPE, PD, QD, GS, BS, BUS_AREA, VM, VA, BASE_KV, ZONE, VMAX, VMIN = range(13)
GEN_BUS, PG, QG, QMAX, QMIN, VG, MBASE, GEN_STATUS, PMAX, PMIN = range(10)
F_BUS, T_BUS, BR_R, BR_X, BR_B, RATE_A, RATE_B, RATE_C, TAP, SHIFT, BR_STATUS, ANGMIN, ANGMAX = range(13)


class ImportResult(dict):
    """A Harmony case document (``dict``) with ``.warnings``."""

    def __init__(self, doc: dict, warnings: list[str]):
        super().__init__(doc)
        self.warnings = warnings


# --------------------------------------------------------------------------- DC grids
# Harmony MMC template (8 ohm series impedance at 345 kV, 500 kV DC; the 345 kV converters of the shipped examples
# now use 640 kV DC, or 800 kV in opf_single_area, because 500 kV over-modulates them)
_MMC_CONVERTER = [314.159265358979, 0.0, 0.0, 0.0, 281691.3786616803, 0.0, 500000.0, 0.05, 1.07, 0.01, 400, 0.0005, 0.0001, 0.0]
_MMC_CONTROL_PQ = [1, 0, 0.001103374, 0.00073, 1, 0, 0, 1, 0, 6.6667e-07, 0.00033333, 1, 0.0, 0, 1, 0, 6.6667e-07, 0.00033333,
                   1, 0.0, 1, 0, 120, 400, 1, 0, 1, 0, 19.93, 4500, 1, 200.0, 1, 0, 117.93, 85000.0, 2, 800.0, 0, 1, 0, 19.93,
                   4500, 2, 0, 0, 0]
_MMC_CONTROL_VDC = [1, 0, 0.001103374, 0.00073, 1, 0, 1, 0, 0.05, 2.0, 1, 500000.0, 0, 0, 1, 0, 6.6667e-07, 0.00033333,
                    1, 0.0, 1, 0, 120, 400, 1, 0, 1, 0, 19.93, 4500, 1, 0.0, 1, 0, 117.93, 85000.0, 2, 0.0, 0, 1, 0, 19.93,
                    4500, 2, 0, 0, 0]


def _mmc(cid: str, ac_bus: str, dc_bus: str, p_mw: float, q_mvar: float, vn_kv: float, vdc_v: float, w: float,
         dc_slack: bool, series: tuple[float, float] | None = None, v_target_pu: float = 0.0,
         droop: tuple[float, float, float] | None = None) -> dict:
    """MMC component from the template; P, Q in MW / MVAr injected into the AC grid.

    ``series``: (R, X) in ohm between the AC bus and the converter voltage (station transformer and reactor of
    the source file) in place of the template's R_arm/2 + R_reactor and w (L_arm/2 + L_reactor); the arm values
    stay and the reactor takes the rest (a resistance below R_arm/2 lowers the arm resistance to it), and the
    current controller gains follow the inductance (same bandwidth).
    ``v_target_pu`` > 0: AC voltage control (``ac_voltage`` loop and a 10 ms voltage filter) instead of the
    reactive-power loop.
    ``droop``: (k in W/V, P* in W, V_ref in V) of P = P* + k (V_dc - V_ref), on the active-power loop."""
    p, q = p_mw * 1e6, q_mvar * 1e6
    conv = list(_MMC_CONVERTER)
    conv[0], conv[4], conv[6] = w, vn_kv * 1e3 * math.sqrt(2.0 / 3.0), vdc_v
    ctrl = list(_MMC_CONTROL_VDC if dc_slack else _MMC_CONTROL_PQ)
    if dc_slack:
        ctrl[11] = vdc_v
        p = 0.0                                   # set by the DC voltage control
    else:
        ctrl[12] = p
    conv[1], conv[2], conv[5] = p, q, p
    ctrl[19] = q
    comp = to_named({"id": cid, "location": "AC1", "type": "mmc", "converter_params": conv, "controller_params": ctrl,
                     "connected_buses": [{"bus_id": ac_bus, "terminal": 1}, {"bus_id": dc_bus, "terminal": 2}]})
    cv, loops = comp["converter"], comp["controllers"]
    if series is not None:
        l_old = cv["L_arm"] / 2.0 + cv["L_reactor"]
        if series[0] < cv["R_arm"] / 2.0:          # less resistance than the arms of the template: the arms take it
            cv["R_arm"] = 2.0 * series[0]
        cv["R_reactor"] = max(series[0] - cv["R_arm"] / 2.0, 0.0)
        cv["L_reactor"] = max(series[1] / w - cv["L_arm"] / 2.0, 0.0)
        gain = (cv["L_arm"] / 2.0 + cv["L_reactor"]) / l_old
        loops["occ"]["kp"] *= gain
        loops["occ"]["ki"] *= gain
    if v_target_pu > 0.0:
        # Voltage regulator, integral-dominant, in per unit of the station: kp = 0.3, ki = 10 /s on I_b / V_b (I_b the
        # current of the station at its power, at least 100 MVA, V_b the peak phase voltage), on the voltage after a
        # 10 ms filter: an unfiltered proportional path feeds the line resonances of the network (some 100 Hz) into
        # the current reference.
        vb = cv["V_ac"]
        ib = max(math.hypot(p, q), 100e6) / (1.5 * vb)
        loops.pop("reactive_power", None)
        loops["ac_voltage"] = {"kp": 0.3 * ib / vb, "ki": 10.0 * ib / vb, "ref": v_target_pu * vb}
        ordered = {k: loops[k] for k in ("pll", "dc_voltage", "active_power", "ac_voltage") if k in loops}
        ordered.update({k: v for k, v in loops.items() if k not in ordered})
        comp["controllers"] = loops = ordered
        comp.setdefault("filters", {})["ac_voltage_dq"] = {"T": 0.01}
    if droop is not None and not dc_slack:
        cv["P_nom"] = cv["P_dc"] = loops["active_power"]["ref"] = droop[1]
        loops["droop"] = {"type": "P", "kp": droop[0], "ref": droop[2]}
    return comp


def _import_dc(mpc: dict, vn: float, base_mva: float, w: float, live: set, bid, buses: list, comps: list,
               warnings: list[str], station_transformers: bool = True, station_transformer_x: float = 0.15) -> float:
    """MatACDC busdc/branchdc/convdc and MATPOWER dcline -> DC buses, resistances, station transformers and MMCs.
    Returns V_dc (kV) of the first DC bus, 0 = none."""
    def mat(*names):
        for n in names:
            if n in mpc and np.size(mpc[n]):
                return np.atleast_2d(np.asarray(mpc[n], float))
        return np.zeros((0, 0))
    busdc, convdc, branchdc, dcline = mat("busdc", "dcbus"), mat("convdc", "dcconv"), mat("branchdc", "dcbranch"), mat("dcline")
    link_data = mat("dcline_link")                # per dcline row: DC voltage (kV) and loop resistance (ohm) of the source file
    # kV. The converters sit at the AC voltage of the case: modulation index m = 2 V_m / V_dc with V_m the peak phase
    # voltage. A given DC voltage is kept up to m = 1 (the arms insert between none and all of their submodules; the
    # template has no third harmonic); a replaced one gives m = 0.9, rounded up to 10 kV (room for the reactor drop).
    k_m = 2.0 * math.sqrt(2.0 / 3.0)              # V_dc at modulation index 1 per kV of AC voltage
    vdc_min = k_m * vn
    vdc_new = math.ceil(vdc_min / 0.9 / 10.0) * 10.0
    vdc_out = 0.0
    n_conv = 0
    dc_kv: dict[str, float] = {}                  # voltage of every DC bus (kV)
    v_limits = {b["id"]: b.get("opf_info", {}) for b in buses}
    acbus = np.atleast_2d(np.asarray(mpc["bus"], float))
    bus_kv = {int(r[BUS_I]): float(r[BASE_KV]) for r in acbus if r[BASE_KV] > 0}
    n_assumed = 0
    no_reactor: list[tuple[int, float, float]] = []   # (DC bus, series reactance in ohm and in pu) of stations without a reactor

    def converter_voltage(kv_c: float, vdc: float, what: str) -> float:
        """Converter-side AC voltage (kV): the given one up to modulation index 1, else index 0.9 (whole kV)."""
        if k_m * kv_c <= vdc * (1.0 + 1e-9):
            return kv_c
        new = float(math.floor(0.9 * vdc / k_m)) if 0.9 * vdc / k_m >= 2.0 else 0.9 * vdc / k_m
        warnings.append(f"{what}: {kv_c:g} kV AC is too high for {vdc:g} kV DC (modulation index "
                        f"{k_m * kv_c / vdc:.3g}); the converter bus is at {new:g} kV (index {k_m * new / vdc:.3g}).")
        return new

    def station_transformer(n: int, grid_bus: str, kv_c: float, r_ohm: float, x_ohm: float, tm: float = 1.0,
                            v_range: tuple[float, float] | None = None) -> str:
        """Converter bus CONVBUS<n> at kv_c and the station transformer TRC<n> from the AC bus to it. r_ohm, x_ohm:
        series impedance on the converter side; tm: off-nominal tap at the AC side. The windings as in a transformer
        branch: leakage split over both, magnetizing reactance 500 pu, ratio in the primary values.
        v_range: (Vmin, Vmax) of the converter bus in pu, the limits of the converter voltage of the file (the file
        has none for this bus, and the limits of the AC bus are those of the grid); without it those of the AC bus."""
        cb = f"CONVBUS{n}"
        lim = v_limits.get(grid_bus, {})
        v_min, v_max = v_range if v_range else (lim.get("Vmin", 0.9), lim.get("Vmax", 1.1))
        buses.append({"id": cb, "location": "AC1", "pins": 3, "opf_info": {"Vmax": v_max, "Vmin": v_min, "baseKV": kv_c}})
        t = vn / kv_c * tm
        lk, lm = x_ohm / w, 500.0 * kv_c * kv_c / base_mva / w
        rw = max(r_ohm / 2.0, 1e-9)
        comps.append({"id": f"TRC{n}", "location": "AC1", "type": "transformer_classic", "pins": 3,
                      "values": {"R_primary": t * t * rw, "L_primary": t * t * (lm + lk / 2),
                                 "R_secondary": rw, "L_secondary": lm + lk / 2, "M": t * lm},
                      "connected_buses": [{"bus_id": grid_bus, "terminal": 1}, {"bus_id": cb, "terminal": 2}]})
        return cb

    def assumed_transformer(n: int, grid_bus: str, kv_c: float, s_mva: float, what: str) -> str:
        """Station transformer the source has no data for: lossless, leakage station_transformer_x pu of s_mva."""
        nonlocal n_assumed
        n_assumed += 1
        warnings.append(f"{what}: station transformer {vn:g} / {kv_c:g} kV with an assumed leakage reactance of "
                        f"{station_transformer_x:g} pu on {s_mva:g} MVA (the source gives none). Check it.")
        return station_transformer(n, grid_bus, kv_c, 0.0, station_transformer_x * kv_c * kv_c / s_mva)

    def dc_level(kv: float) -> tuple[float, float]:
        """(V_dc in kV, factor on the DC resistances)."""
        if kv >= vdc_min:
            return kv, 1.0
        new = vdc_new
        warnings.append(f"DC voltage {kv:g} kV is too low for converters at {vn:g} kV AC: the DC grid is referred to "
                        f"{new:g} kV (DC resistances x {(new / kv) ** 2:.3g}, per-unit data kept).")
        return new, (new / kv) ** 2

    if busdc.size and convdc.size:
        grids = {int(r[0]): (int(r[1]) if len(r) > 1 and r[1] > 0 else 1) for r in busdc}
        # MatACDC: P = pol V I and the branch loss pol r I^2 (pu), V the pole voltage (basekVdc). Harmony's DC bus is
        # the pole pair with the pole-to-pole voltage (pol = 1), and a 2-pin resistor R is one conductor per pole,
        # the loop 2R. The same per-unit equations on a pole-to-pole voltage of f x basekVdc: R = r Zb f^2 / (2 pol).
        # With station transformers f = pol (the pole-to-pole voltage of the file: R is the conductor resistance of
        # the file for pol = 2); without them the pole voltage is read as pole to pole and raised where it is too
        # low for the AC voltage of the case.
        pol = float(mpc.get("pol", mpc.get("dcpol", 1.0))) or 1.0
        kv_in = {int(r[0]): (float(r[4]) if len(r) > 4 and r[4] > 0 else vn) for r in busdc}
        if station_transformers:
            level = {n: (pol * kv, pol * pol) for n, kv in kv_in.items()}
        else:
            kv_in = {n: float(next(iter(kv_in.values()))) for n in kv_in}
            first = dc_level(next(iter(kv_in.values())))
            level = {n: first for n in kv_in}
        vdc_out = level[int(busdc[0, 0])][0]
        dcid = lambda n: f"DCBUS{int(n)}"
        for r in busdc:
            buses.append({"id": dcid(r[0]), "location": f"DC{grids[int(r[0])]}", "pins": 2})
            dc_kv[dcid(r[0])] = level[int(r[0])][0]
            if len(r) > 2 and r[2]:
                warnings.append(f"DC bus {int(r[0])}: DC load Pdc = {r[2]:g} MW is not represented.")
        base_dc = float(mpc.get("baseMVAdc", base_mva))
        for k, r in enumerate(branchdc):
            if len(r) > 8 and r[8] <= 0:
                continue
            if (len(r) > 3 and r[3]) or (len(r) > 4 and r[4]):
                warnings.append(f"DC branch {int(r[0])}-{int(r[1])}: l and c are not imported (resistance only).")
            zb_dc, scale = kv_in.get(int(r[0]), vn) ** 2 / base_dc, level.get(int(r[0]), (0.0, 1.0))[1]
            comps.append({"id": f"DCBR{k + 1}_{int(r[0])}_{int(r[1])}", "location": f"DC{grids.get(int(r[0]), 1)}",
                          "type": "impedance", "pins": 2, "values": [max(float(r[2]) * zb_dc * scale / (2.0 * pol), 1e-6)],
                          "connected_buses": [{"bus_id": dcid(r[0]), "terminal": 1}, {"bus_id": dcid(r[1]), "terminal": 2}]})
            if len(r) > 5 and r[5] > 0:
                comps[-1]["opf_info"] = {"rateA": float(r[5])}          # rating of the branch (MW)
        slack_seen: set[int] = set()
        for r in convdc:
            dcb, acb = int(r[0]), int(r[1])
            if len(r) > 21 and r[21] <= 0:
                continue
            if acb not in live:
                warnings.append(f"converter at DC bus {dcb}: AC bus {acb} is not in the case; skipped.")
                continue
            type_dc, type_ac = int(r[2]), int(r[3])
            if len(r) > 6 and r[6]:
                warnings.append(f"converter at DC bus {dcb} is an LCC: imported as an MMC (Harmony has no LCC model).")
            g = grids.get(dcb, 1)
            slack = type_dc == 2 and g not in slack_seen
            if slack:
                slack_seen.add(g)
            n_conv += 1
            col = lambda c: float(r[c]) if len(r) > c else 0.0
            vdc_kv = level.get(dcb, (vdc_out, 1.0))[0]
            # AC voltage control: the ac_voltage loop with the target of the file (Vtar, pu).
            v_target = (col(7) or 1.0) if type_ac == 2 else 0.0
            if v_target:
                warnings.append(f"converter at DC bus {dcb}: AC voltage control at {v_target:g} pu; the regulator gains "
                                "(kp = 0.3, ki = 10 /s in per unit, 10 ms voltage filter) are defaults, the source "
                                "format has none. Check them. The imported machines have no governor: without one "
                                "a voltage regulator removes the frequency support of the voltage-dependent loads "
                                "and the stability studies report a slow unstable mode.")
            # DC droop (columns droop [pu/MW], Pdcset [MW], Vdcset [pu]): P = P* + k (V_dc - V_ref) with the
            # stiffness of the file, k = 1 / (|droop| V_dc) in MW/kV, raising the power to the AC side with V_dc.
            droop = None
            if type_dc == 3:
                if col(26) and not slack:
                    v_ref = (col(28) or 1.0) * vdc_kv * 1e3
                    droop = (1e3 / (abs(col(26)) * vdc_kv), (col(27) if len(r) > 27 else float(r[4])) * 1e6, v_ref)
                else:
                    warnings.append(f"converter at DC bus {dcb}: DC droop without a droop gain in the file; "
                                    "constant power used.")
            # Station: AC bus - transformer - converter bus (filter) - phase reactor - converter (MatACDC), all in pu on
            # the AC base. The transformer is an element between the AC bus and the converter bus, the filter a
            # capacitor at that bus, the reactor the series impedance of the MMC; the quadratic loss term LossC
            # [ohm, on the line current] is a resistance of LossC / 3 per phase. Without station transformers the
            # transformer is part of the series impedance and the filter is left out.
            series = None
            has_tf, has_filter = bool(col(10)) and col(9) > 0.0, bool(col(12)) and bool(col(13))
            kv_file = col(17) or bus_kv.get(acb, vn)              # converter-side AC voltage of the file
            kv_c = vn
            conv_bus = bid(acb)
            if station_transformers:
                # behind a transformer the converter is at its own voltage; without one it is at the voltage of its AC
                # bus, which the import refers to vn with the rest of the AC grid
                kv_c = kv_file if has_tf else kv_file * vn / bus_kv.get(acb, vn)
                kv_c = converter_voltage(kv_c, vdc_kv, f"converter at DC bus {dcb}")
                zb_c = kv_c * kv_c / base_mva
                if has_tf:
                    conv_bus = station_transformer(n_conv, bid(acb), kv_c, col(8) * zb_c, col(9) * zb_c, col(11) or 1.0,
                                                   (col(19), col(18)) if 0.0 < col(19) < col(18) else None)
                elif abs(kv_c / vn - 1.0) > 1e-9:
                    conv_bus = assumed_transformer(n_conv, bid(acb), kv_c, max(math.hypot(float(r[4]), float(r[5])), base_mva),
                                                   f"converter at DC bus {dcb}")
                if has_filter:
                    comps.append({"id": f"FLT{n_conv}", "location": "AC1", "type": "capacitor", "pins": 3,
                                  "values": [col(12) * base_mva / (w * kv_c * kv_c)],
                                  "connected_bus": {"bus_id": conv_bus, "terminal": 1}})
                r_pu, x_pu = (col(14), col(15)) if col(16) else (0.0, 0.0)
            else:
                r_pu = (col(8) if col(10) else 0.0) + (col(14) if col(16) else 0.0)
                x_pu = (col(9) if col(10) else 0.0) + (col(15) if col(16) else 0.0)
            # converter loss a + b I + c I^2 of the file (MatACDC: MW, MW/kA, MW/kA^2 on the phase current at kv_file);
            # at another converter voltage the same loss at the same power: b x k, c x k^2 with k = kv_c / kv_file
            k_loss = kv_c / (kv_file if station_transformers else col(17) or vn)
            loss_c = col(24) if float(r[4]) < 0 else col(25) if float(r[4]) > 0 else 0.5 * (col(24) + col(25))
            if x_pu > 0.0:
                zb_ac = kv_c * kv_c / base_mva
                series = (r_pu * zb_ac + loss_c / 3.0 * k_loss ** 2, x_pu * zb_ac)
                if series[1] / w < _MMC_CONVERTER[7] / 2.0:
                    warnings.append(f"converter at DC bus {dcb}: the series reactance of the file ({series[1]:.3g} ohm) "
                                    "is below the arm inductance of the MMC template; the arm inductance is kept.")
            elif station_transformers:
                # no phase reactor in the file: an MMC has its arms, so the reactance of the template stays (reported);
                # the resistance is the quadratic loss of the file, not the arm resistance of the template
                x_arm = w * (_MMC_CONVERTER[7] / 2.0 + _MMC_CONVERTER[11])
                series = (loss_c / 3.0 * k_loss ** 2, x_arm)
                no_reactor.append((dcb, x_arm, x_arm / (kv_c * kv_c / base_mva)))
            loss_info = {}
            if station_transformers:
                # constant and current-proportional loss: OPF data of the converter (the MMC model has no such loss)
                loss_info = {name: v for name, v in (("LossA", col(22)), ("LossB", col(23) * k_loss)) if v > 0.0}
            else:
                dropped = [name for c, name in ((12, "filter bf"), (22, "loss LossA"), (23, "loss LossB"))
                           if (col(c) and (c != 12 or col(13)))]
                if dropped:
                    warnings.append(f"converter at DC bus {dcb}: {', '.join(dropped)} not imported (the MMC has no "
                                    "filter node and no constant or current-proportional loss).")
            comps.append(_mmc(f"MMC{n_conv}", conv_bus, dcid(dcb), float(r[4]), float(r[5]), kv_c, vdc_kv * 1e3, w, slack,
                              series=series, v_target_pu=v_target, droop=droop))
            # Limits of the station for the OPF: current (pu of the system base), converter voltage (pu), and the
            # P and Q ranges at the AC bus (MW / Mvar), each where the file gives one.
            limits = {name: col(c) for c, name in ((20, "Imax"), (18, "Vmmax"), (19, "Vmmin")) if col(c) > 0.0}
            limits.update(loss_info)
            for hi, lo, c in (("Pacmax", "Pacmin", 30), ("Qacmax", "Qacmin", 32)):
                if col(c) > col(c + 1):
                    limits[hi], limits[lo] = col(c), col(c + 1)
            if limits:
                comps[-1]["opf_info"] = limits
        for g in sorted(set(grids.values()) - slack_seen):
            warnings.append(f"DC grid {g} has no DC-voltage-controlling converter (type_dc = 2): set one before a run.")
        if no_reactor:
            warnings.append(f"{len(no_reactor)} converter(s) without a phase reactor in the file (DC bus "
                            f"{', '.join(str(d) for d, _, _ in no_reactor)}): an MMC has arm inductances, so the series "
                            f"reactance of the template ({no_reactor[0][1]:.3g} ohm, "
                            f"{min(x for _, _, x in no_reactor):.3g} to {max(x for _, _, x in no_reactor):.3g} pu) is "
                            "used; the file has none there. No resistance is added.")
    elif busdc.size or convdc.size or branchdc.size:
        warnings.append("incomplete MatACDC data (busdc and convdc are both needed): DC grid not imported.")

    for k, r in enumerate(dcline):
        f, t = int(r[0]), int(r[1])
        if (len(r) > 2 and r[2] <= 0) or f not in live or t not in live:
            continue
        pf, pt = float(r[3]), float(r[4])
        qf, qt = (float(r[5]), float(r[6])) if len(r) > 6 else (0.0, 0.0)
        # DC voltage and resistance of the link as the source file gives them (CGMES), when that voltage is high
        # enough for converters at this AC voltage; else one voltage from the AC voltage and the resistance from the losses.
        kv_file = float(link_data[k, 0]) if k < len(link_data) and link_data.shape[1] > 0 else 0.0
        r_file = float(link_data[k, 1]) if k < len(link_data) and link_data.shape[1] > 1 else 0.0
        from_file = math.isfinite(kv_file) and kv_file >= vdc_min
        kv_c = vn                                      # AC voltage of the two converters
        if kv_file > 0.0 and not from_file and station_transformers:
            # the link keeps its DC voltage and resistance; the converters sit behind station transformers
            from_file = True
            kv_c = converter_voltage(vn, kv_file, f"DC link {k + 1}")
        elif kv_file > 0.0 and not from_file:
            warnings.append(f"DC link {k + 1}: its DC voltage of {kv_file:g} kV is too low for converters at {vn:g} kV AC "
                            f"(at least {vdc_min:.4g} kV, modulation index 1); a DC voltage from the AC voltage and a resistance from the losses are used.")
        if from_file:
            vdc_kv = kv_file
        else:
            vdc_kv = vdc_out if vdc_out else vdc_new
        vdc_out = vdc_out if vdc_out else vdc_kv
        current = abs(pf) * 1e6 / (vdc_kv * 1e3)
        if from_file and math.isfinite(r_file) and r_file > 0.0:
            res = r_file
        else:
            res = max((abs(pf) - abs(pt)) * 1e6 / (current * current), 0.0) if current > 0 else 0.0
        if res <= 0.0:
            res = 0.01 * vdc_kv * vdc_kv / max(abs(pf), base_mva)      # 1 % at the transfer (or base) power
        a, b = f"DCBUS_L{k + 1}A", f"DCBUS_L{k + 1}B"
        loc = f"DC{9 - (k % 9)}" if busdc.size else f"DC{k + 1}"
        buses += [{"id": a, "location": loc, "pins": 2}, {"id": b, "location": loc, "pins": 2}]
        dc_kv[a] = dc_kv[b] = vdc_kv
        # res is the loop resistance; a 2-pin DC resistor is one conductor per pole (loop 2R)
        comps.append({"id": f"DCLINE{k + 1}", "location": loc, "type": "impedance", "pins": 2, "values": [res / 2.0],
                      "connected_buses": [{"bus_id": a, "terminal": 1}, {"bus_id": b, "terminal": 2}]})
        n_conv += 2
        ends = [(n_conv - 1, f, a, -pf, qf, False), (n_conv, t, b, pt, qt, True)]
        # rating of the stations for an assumed transformer: PMAX of the link, else its transfer (at least the base power)
        s_mva = float(r[10]) if len(r) > 10 and r[10] > 0 else max(math.hypot(pf, qf), math.hypot(pt, qt), base_mva)
        for n, ac, dc, p, q, dc_slack in ends:
            conv_bus = bid(ac)
            if abs(kv_c / vn - 1.0) > 1e-9:
                conv_bus = assumed_transformer(n, bid(ac), kv_c, s_mva, f"DC link {k + 1}, converter at bus {ac}")
            comps.append(_mmc(f"MMC{n}", conv_bus, dc, p, q, kv_c, vdc_kv * 1e3, w, dc_slack))
    if n_conv:
        warnings.append(f"{n_conv} converter(s): arm, energy and control parameters are the Harmony MMC template "
                        "(8 ohm series impedance where the source gives no reactor); the "
                        "source format has none. Check ratings and gains.")
        # a DC bus at another voltage than the first one has its own voltage base in the OPF
        for bus_row in buses:
            kv = dc_kv.get(bus_row["id"], 0.0)
            if kv > 0.0 and abs(kv / vdc_out - 1.0) > 1e-9:
                bus_row.setdefault("opf_info", {})["baseKV"] = kv
    return vdc_out if n_conv else 0.0


# --------------------------------------------------------------------------- MATPOWER
def _strip_comments(text: str) -> str:
    out = []
    for line in text.splitlines():
        cut = line.find("%")
        out.append(line if cut < 0 else line[:cut])
    return "\n".join(out)


def _parse_matrix(body: str) -> np.ndarray:
    rows = []
    for chunk in re.split(r"[;\n]", body):
        vals = [v for v in re.split(r"[\s,]+", chunk.strip()) if v]
        if vals:
            rows.append([float(eval(v, {"__builtins__": {}}, {"Inf": math.inf, "inf": math.inf, "NaN": math.nan, "pi": math.pi}))
                         for v in vals])
    if not rows:
        return np.zeros((0, 0))
    width = max(len(r) for r in rows)
    return np.array([r + [0.0] * (width - len(r)) for r in rows])


def read_matpower(path: str | Path) -> dict:
    """MATPOWER case as a dict of numpy arrays: baseMVA, bus, gen, branch, gencost (+ DC fields)."""
    path = Path(path)
    if path.suffix.lower() == ".mat":
        import scipy.io as sio
        m = sio.loadmat(path, squeeze_me=True, struct_as_record=False)
        key = "mpc" if "mpc" in m else next(k for k in m if not k.startswith("__"))
        mpc = m[key]
        out = {"name": path.stem}
        for f in mpc._fieldnames:
            v = getattr(mpc, f)
            out[f] = float(v) if f == "baseMVA" else (np.atleast_2d(np.asarray(v, float)) if isinstance(v, np.ndarray) else v)
        return out
    text = _strip_comments(path.read_text(encoding="utf-8", errors="replace"))
    out = {"name": path.stem}
    m = re.search(r"function\s+\w+\s*=\s*(\w+)", text)
    if m:
        out["name"] = m.group(1)
    bm = re.search(r"\.baseMVA\s*=\s*([0-9.eE+-]+)", text)
    out["baseMVA"] = float(bm.group(1)) if bm else 100.0
    for key in ("baseMVAdc", "pol", "dcpol"):         # MatACDC scalars (dcpol: the PowerModelsACDC name of pol)
        sm = re.search(r"\." + key + r"\s*=\s*([0-9.eE+-]+)\s*;", text)
        if sm:
            out[key] = float(sm.group(1))
    for mm in re.finditer(r"\.(\w+)\s*=\s*\[(.*?)\]\s*;", text, re.S):
        out[mm.group(1)] = _parse_matrix(mm.group(2))
    for need in ("bus", "gen", "branch"):
        if need not in out:
            raise ValueError(f"{path.name}: no mpc.{need} matrix found (is this a MATPOWER case?)")
    return out


def _cost(gencost: np.ndarray | None, k: int, ngen: int) -> tuple[float, float, float]:
    if gencost is None or len(gencost) == 0 or k >= len(gencost):
        return 0.0, 1.0, 0.0
    row = gencost[k]
    if int(row[0]) == 2:                     # polynomial: model, startup, shutdown, n, c(n-1) ... c0
        n = int(row[3])
        c = list(row[4:4 + n])
        c = [0.0] * (3 - len(c)) + c[-3:]
        return float(c[0]), float(c[1]), float(c[2])
    # piecewise linear: average slope of the segments
    n = int(row[3])
    pts = row[4:4 + 2 * n].reshape(-1, 2)
    slope = float((pts[-1, 1] - pts[0, 1]) / max(pts[-1, 0] - pts[0, 0], 1e-9)) if n >= 2 else 1.0
    return 0.0, slope, 0.0


def matpower_to_harmony(mpc: dict, title: str | None = None, frequency: float = 50.0,
                        base_kv: float | None = None, transformers: str = "classic",
                        lossless_xr: float | None = None, station_transformers: bool = True,
                        station_transformer_x: float = 0.15) -> ImportResult:
    """Build a Harmony case from a MATPOWER case dict (see :func:`read_matpower`).

    ``station_transformers``: ``True`` (default) imports the station transformer of a converter as an element between
    the AC bus and a converter bus at the converter-side voltage, and keeps the DC voltage of the file (see the
    module text); ``False`` gives the converter at the AC bus with the transformer in its series impedance.
    ``station_transformer_x``: leakage reactance (pu of the station power) of a station transformer the source has
    no data for.

    ``transformers``: ``"classic"`` (default) imports branches with a tap ratio as ``transformer_classic``
    so frequency scans see the winding model; ``"branch"`` keeps those with ratio 1 as series impedances.
    The tap ratio is in the windings (the OPF reads it from the element); a branch with an off-nominal ratio is
    always a ``transformer_classic``. A branch with a phase shift is a ``transformer_real`` with that shift
    (positive sequence; the same element in the OPF and in the dynamic studies).
    ``lossless_xr``: ``None`` (default) keeps a branch with r = 0 as in the file. A lossless branch leaves an
    undamped mode at the network frequency in the dynamic studies (reported as a warning); a number gives such
    branches R = X / ``lossless_xr`` (40 was the default before). On a large grid the conic solver can fail with
    lossless branches (the automatic order then goes on to Ipopt); ``lossless_xr=1000`` is enough for it and changes
    the cost by about 1e-4.
    The charging b of a transformer branch (MATPOWER: b/2 at the to side, b/(2 t^2) at the from side) is imported as
    two elements to ground, a ``capacitor`` for b > 0 and an ``inductor`` for b < 0 (the magnetizing susceptance).
    """
    warnings: list[str] = []
    base_mva = float(mpc.get("baseMVA", 100.0))
    bus = np.atleast_2d(np.asarray(mpc["bus"], float))
    gen = np.atleast_2d(np.asarray(mpc.get("gen", np.zeros((0, 10))), float))
    branch = np.atleast_2d(np.asarray(mpc.get("branch", np.zeros((0, 13))), float))
    gencost = mpc.get("gencost")
    gencost = np.atleast_2d(np.asarray(gencost, float)) if gencost is not None and np.size(gencost) else None
    kv_values = sorted({float(k) for k in bus[:, BASE_KV] if k > 0})
    vn = float(base_kv or (max(kv_values) if kv_values else 345.0))
    if len(kv_values) > 1:
        warnings.append(f"{len(kv_values)} voltage levels ({', '.join(f'{k:g}' for k in kv_values)} kV): "
                        f"impedances are referred to {vn:g} kV so the per-unit data are kept.")
    zb = vn * vn / base_mva
    w = 2 * math.pi * frequency
    name = title or str(mpc.get("name", "matpower_case"))
    bid = lambda n: f"ACBUS{int(n)}"
    buses, comps, shunts = [], [], []
    live = set()
    no_vlimits = []
    n_negative_loads, negative_load_mw = 0, 0.0
    for row in bus:
        if int(row[BUS_TYPE]) == 4:
            warnings.append(f"bus {int(row[BUS_I])} is isolated (type 4): skipped.")
            continue
        info = {"Vmax": float(row[VMAX]) if len(row) > VMAX else 1.1, "Vmin": float(row[VMIN]) if len(row) > VMIN else 0.9}
        if not (0.0 < info["Vmin"] < info["Vmax"] < 10.0):
            # limits not given (CGMES through pypowsybl: 0 and 0): the OPF would be infeasible
            if not no_vlimits:
                warnings.append("bus voltage limits missing or inconsistent: 0.9 and 1.1 pu are used.")
                no_vlimits.append(True)
            info["Vmax"], info["Vmin"] = 1.1, 0.9
        buses.append({"id": bid(row[BUS_I]), "location": "AC1", "pins": 3, "opf_info": info})
        live.add(int(row[BUS_I]))
        # bus shunt (MW and Mvar at 1 pu): elements to ground, so the OPF and the dynamic studies see the same shunt
        gs, bs = float(row[GS]), float(row[BS])
        shunt = lambda kind, tag, value, row=row: shunts.append(
            {"id": f"{tag}{int(row[BUS_I])}", "location": "AC1", "type": kind, "pins": 3, "values": [value],
             "connected_bus": {"bus_id": bid(row[BUS_I]), "terminal": 1}})
        if gs > 0:
            shunt("resistor", "SHR", vn * vn / gs)
        elif gs < 0:
            warnings.append(f"bus {int(row[BUS_I])}: negative shunt conductance Gs = {gs:g} MW is not represented.")
        if bs > 0:
            shunt("capacitor", "SHC", bs / (w * vn * vn))
        elif bs < 0:
            shunt("inductor", "SHL", vn * vn / (w * -bs))
        p, q = float(row[PD]), float(row[QD])
        if p == 0 and q == 0:
            continue
        if p < 0:
            # a negative load is a fixed injection: a constant-power element, which the OPF takes as it is. An R-L-C
            # load would need a negative resistance, which is an unstable element behind the inductance of the grid.
            comps.append({"id": f"LD{int(row[BUS_I])}", "location": "AC1", "type": "load_pq", "pins": 3,
                          "values": [p * 1e6, q * 1e6], "connected_bus": {"bus_id": bid(row[BUS_I]), "terminal": 1}})
            n_negative_loads += 1
            negative_load_mw += -p
            continue
        s2 = p * p + q * q
        r = vn * vn * p / s2                       # Ω (kV²/MVA)
        x = vn * vn * q / s2
        L = x / w if x > 0 else 0.0
        C = 1.0 / (w * -x) if x < 0 else 0.0
        comps.append({"id": f"LD{int(row[BUS_I])}", "location": "AC1", "type": "load", "pins": 3,
                      "values": [r, L, C], "connected_bus": {"bus_id": bid(row[BUS_I]), "terminal": 1}})
    if n_negative_loads:
        warnings.append(f"{n_negative_loads} negative load(s) ({negative_load_mw:g} MW of injection in total) are imported as "
                        "load_pq: a fixed P and Q in the OPF, without a circuit model. The dynamic studies do not see them: "
                        "the power flow of the dynamic network is not solved with such an element, and a study after the OPF "
                        "uses the OPF point without these injections. Replace them by sources or machines for dynamic studies.")
    comps.extend(shunts)
    ref_buses = {int(r[BUS_I]) for r in bus if int(r[BUS_TYPE]) == 3}
    count: dict[int, int] = {}
    n_unlimited = 0
    for k, row in enumerate(gen):
        b = int(row[GEN_BUS])
        if b not in live:
            continue
        count[b] = count.get(b, 0) + 1
        c2, c1, c0 = _cost(gencost, k, len(gen))
        vg = float(row[VG]) if row[VG] > 0 else 1.0
        # Sources without limits (CGMES through pypowsybl) carry placeholders: Pmax = 9999 MW, Q = +-10000 Mvar,
        # mBase = 1.8e308. The machine is rated from these values, which gave NaN in the dynamic model.
        row = row.copy()
        placeholder = lambda v: not math.isfinite(v) or abs(v) >= 9999.0
        if placeholder(row[PMAX]):
            row[PMAX] = max(1.5 * abs(row[PG]), 1.5 * abs(row[QG]), 0.1 * base_mva)
            row[PMIN] = 0.0 if placeholder(row[PMIN]) else row[PMIN]
            n_unlimited += 1
        if placeholder(row[PMIN]):
            row[PMIN] = 0.0
        if placeholder(row[QMAX]):
            row[QMAX] = max(0.6 * row[PMAX], 1.5 * abs(row[QG]))
        if placeholder(row[QMIN]):
            row[QMIN] = -max(0.6 * row[PMAX], 1.5 * abs(row[QG]))
        if placeholder(row[MBASE]):
            row[MBASE] = base_mva
        info = {"Qmax": float(row[QMAX]), "Qmin": float(row[QMIN]),
                "Pmax": float(row[PMAX]), "Pmin": float(row[PMIN]), "c2": c2, "c1": c1, "c0": c0}
        if b in ref_buses:
            info["Ref"] = 1.0
        # rating of the machine: mBase is often left at the system base, so at least 1.1 x the largest limit
        lim = max(abs(float(row[PMAX])), abs(float(row[QMAX])), abs(float(row[QMIN])))
        mbase = abs(float(row[MBASE])) or base_mva
        s_mva = max(mbase, 1.1 * lim) if lim > 0 else mbase
        comps.append({"id": f"G{b}" + (f"_{count[b]}" if count[b] > 1 else ""), "location": "AC1", "type": "generator",
                      "pins": 3, "voltage": vg * vn * 1e3, "machine": {"S_MVA": s_mva, "V_kV": vn},
                      "operating_point": {"P_MW": float(row[PG]), "Q_MVAr": float(row[QG])}, "opf_info": info,
                      "connected_bus": {"bus_id": bid(b), "terminal": 1},
                      **({"enabled": False} if row[GEN_STATUS] <= 0 else {})})
    n_lossless = n_kept_lossless = 0

    def charging_to_ground(k: int, f: int, t: int, b: float, tap: float, in_service: bool) -> None:
        """Charging b (pu) of transformer branch k as elements to ground: b/(2 tap^2) at the from bus, b/2 at the
        to bus (the pi model of the MATPOWER branch), so the OPF and the dynamic studies see the same susceptance."""
        for bus_no, tag, b_end in ((f, "F", b / (2.0 * tap * tap)), (t, "T", b / 2.0)):
            mvar = b_end * base_mva                     # at 1 pu, as a bus shunt Bs
            kind, value = ("capacitor", mvar / (w * vn * vn)) if mvar > 0 else ("inductor", vn * vn / (w * -mvar))
            comps.append({"id": f"TRB{k + 1}{tag}_{bus_no}", "location": "AC1", "type": kind, "pins": 3, "values": [value],
                          "connected_bus": {"bus_id": bid(bus_no), "terminal": 1},
                          **({} if in_service else {"enabled": False})})

    for k, row in enumerate(branch):
        f, t = int(row[F_BUS]), int(row[T_BUS])
        if f not in live or t not in live:
            continue
        if row[BR_R] == 0 and row[BR_X] > 0:
            if lossless_xr:
                row = row.copy()
                row[BR_R] = row[BR_X] / lossless_xr
                n_lossless += 1
            else:
                n_kept_lossless += 1
        rate = lambda v: float(v) if v > 0 else 0.0     # 0 = unlimited (MATPOWER and the Harmony OPF)
        info = {"rateA": rate(row[RATE_A]), "rateB": rate(row[RATE_B]), "rateC": rate(row[RATE_C]),
                "angmin": float(row[ANGMIN]) if len(row) > ANGMIN and row[ANGMIN] else -360.0,
                "angmax": float(row[ANGMAX]) if len(row) > ANGMAX and row[ANGMAX] else 360.0}
        b = float(row[BR_B])
        tap = float(row[TAP]) or 1.0                    # MATPOWER: 0 = no transformer (ratio 1)
        if tap < 0:
            warnings.append(f"branch {f}-{t}: negative tap ratio {tap:g}; ratio 1 is used.")
            tap = 1.0
        shift = float(row[SHIFT]) if len(row) > SHIFT else 0.0
        if shift and not row[BR_X] > 0:
            warnings.append(f"branch {f}-{t}: the phase shift of {shift:g} deg is not represented (no series reactance).")
            shift = 0.0
        if tap != 1.0 and not row[BR_X] > 0:
            warnings.append(f"branch {f}-{t}: the tap ratio {tap:g} is not represented (no series reactance).")
            tap = 1.0
        if shift:
            # phase-shifting transformer: ideal stage t exp(j shift) at the from side (MATPOWER), the series impedance
            # split over the two windings (primary values x t^2). No magnetizing branch, as in the MATPOWER branch.
            if b:
                charging_to_ground(k, f, t, b, tap, row[BR_STATUS] > 0)
            rw, lw = max(float(row[BR_R]) * zb / 2, 1e-9), float(row[BR_X]) * zb / w / 2
            comps.append({"id": f"TR{k + 1}_{f}_{t}", "location": "AC1", "type": "transformer_real", "pins": 3,
                          "values": {"R_primary": tap * tap * rw, "L_primary": tap * tap * lw,
                                     "R_secondary": rw, "L_secondary": lw, "turns_ratio": tap,
                                     "phase_shift": math.radians(shift)},
                          "opf_info": info,
                          "connected_buses": [{"bus_id": bid(f), "terminal": 1}, {"bus_id": bid(t), "terminal": 2}],
                          **({"enabled": False} if row[BR_STATUS] <= 0 else {})})
            continue
        if row[BR_X] > 0 and ((transformers == "classic" and row[TAP] != 0) or tap != 1.0):
            # two coupled windings on the common base: leakage = X, magnetizing reactance 500 p.u. of the branch base.
            # Ratio t at the from side (MATPOWER: the series impedance is on the to side): primary values x t^2, M x t,
            # so the OPF and the dynamic studies read the same ratio from the element.
            lk, lm = float(row[BR_X]) * zb / w, 500.0 * zb / w
            if b:
                charging_to_ground(k, f, t, b, tap, row[BR_STATUS] > 0)
            rw = max(float(row[BR_R]) * zb / 2, 1e-9)
            comps.append({"id": f"TR{k + 1}_{f}_{t}", "location": "AC1", "type": "transformer_classic", "pins": 3,
                          "values": {"R_primary": tap * tap * rw, "L_primary": tap * tap * (lm + lk / 2),
                                     "R_secondary": rw, "L_secondary": lm + lk / 2, "M": tap * lm},
                          "opf_info": info,
                          "connected_buses": [{"bus_id": bid(f), "terminal": 1}, {"bus_id": bid(t), "terminal": 2}],
                          **({"enabled": False} if row[BR_STATUS] <= 0 else {})})
            continue
        if b > 0 and row[BR_X] > 0:
            # line with charging: nominal pi section (R, L = X/w, C = b/(w Zb) as totals of a line of length 1);
            # the OPF takes r, x and b from the element, the dynamic studies have the same capacitance
            comps.append({"id": f"BR{k + 1}_{f}_{t}", "location": "AC1", "type": "pi_line", "pins": 3,
                          "values": [max(float(row[BR_R]) * zb, 1e-9), float(row[BR_X]) * zb / w, 0.0, b / (w * zb), 1.0],
                          "opf_info": info,
                          "connected_buses": [{"bus_id": bid(f), "terminal": 1}, {"bus_id": bid(t), "terminal": 2}],
                          **({"enabled": False} if row[BR_STATUS] <= 0 else {})})
            continue
        if b:
            warnings.append(f"branch {f}-{t}: the charging b = {b:g} pu is not represented "
                            f"({'negative charging' if b < 0 else 'no series reactance'}; series R + jX only).")
        comps.append({"id": f"BR{k + 1}_{f}_{t}", "location": "AC1", "type": "impedance", "pins": 3,
                      "complex": [max(float(row[BR_R]) * zb, 1e-9), float(row[BR_X]) * zb], "opf_info": info,
                      "connected_buses": [{"bus_id": bid(f), "terminal": 1}, {"bus_id": bid(t), "terminal": 2}],
                      **({"enabled": False} if row[BR_STATUS] <= 0 else {})})
    if n_unlimited:
        warnings.append(f"{n_unlimited} generator(s) without power limits in the source: Pmax = 1.5 x the dispatch "
                        "(at least 10 % of the base power), Q limits 0.6 x Pmax. The machines are rated from these; check them.")
    if n_lossless:
        warnings.append(f"{n_lossless} branch(es) with r = 0 got R = X/{lossless_xr:g} (lossless_xr).")
    if n_kept_lossless:
        warnings.append(f"{n_kept_lossless} branch(es) with r = 0 are lossless, as in the file: a lossless branch leaves an "
                        f"undamped {frequency:g} Hz mode in the dynamic studies (stability verdict marginal), and the cone "
                        "relaxation of the OPF can lose reactive power on it (exact_ac gives an AC-feasible point). "
                        "lossless_xr=40 gives such branches R = X/40.")
    vdc_kv = _import_dc(mpc, vn, base_mva, w, live, bid, buses, comps, warnings,
                        station_transformers=station_transformers, station_transformer_x=station_transformer_x)
    doc = {
        "simulation": {"title": re.sub(r"\W+", "_", name).strip("_") or "imported",
                       "description": f"Imported from {name}: {len(buses)} buses, {len(gen)} generators, "
                                      f"{len(branch)} branches (base {base_mva:g} MVA, {vn:g} kV).",
                       "nominal_power": base_mva, "nominal_voltage": vn, "omega": w,
                       **({"dc_nominal_voltage": vdc_kv} if vdc_kv else {}),
                       "output_directory": "./files"},
        "buses": buses,
        "components": comps,
        "computations": [{"type": "opf", "vsc_control": bool(vdc_kv), "write_txt": True, "plot_result": True,
                          "print_info": False, "include_dc": bool(vdc_kv)}],
    }
    return ImportResult(doc, warnings)


# --------------------------------------------------------------------------- CGMES
def read_cgmes(path: str | Path, run_loadflow: bool = True) -> tuple[dict, list[str]]:
    """CGMES model -> MATPOWER case dict, via pypowsybl's MATPOWER exporter."""
    try:
        import pypowsybl as pp
    except ImportError as exc:  # pragma: no cover - optional dependency
        raise RuntimeError("CGMES import needs pypowsybl: pip install pypowsybl") from exc
    import tempfile
    warnings = []
    net = pp.network.load(str(path))
    mpc = powsybl_to_matpower(net, warnings, run_loadflow)
    mpc["name"] = Path(path).stem
    if mpc.get("gencost") is None:
        warnings.append("CGMES has no generator costs: linear cost c1 = 1 per MWh used for every generator.")
    return mpc, warnings


def powsybl_to_matpower(net, warnings: list[str], run_loadflow: bool = True) -> dict:
    """pypowsybl network -> MATPOWER case dict; HVDC links become ``dcline`` rows (two MMCs and a DC resistance)."""
    import tempfile
    if run_loadflow:
        try:                       # a solved state gives MATPOWER Vm/Va and generator set points
            import pypowsybl as pp
            pp.loadflow.run_ac(net)
        except Exception as exc:
            warnings.append(f"pypowsybl load flow failed ({exc}); using the SSH/SV values.")
    links = []
    try:
        hv = net.get_hvdc_lines()
        if len(hv):
            st = {}
            for kind, df in (("VSC", net.get_vsc_converter_stations()), ("LCC", net.get_lcc_converter_stations())):
                for sid, r in df.iterrows():
                    st[sid] = (kind, r["bus_id"], float(r["p"]), float(r["q"]) if "q" in r else 0.0)
            bv = net.get_buses()
            for lid, r in hv.iterrows():
                a, b = st.get(r["converter_station1_id"]), st.get(r["converter_station2_id"])
                if not a or not b or not r.get("connected1", True) or not r.get("connected2", True):
                    warnings.append(f"HVDC line {lid}: not connected; skipped.")
                    continue
                if "LCC" in (a[0], b[0]):
                    warnings.append(f"HVDC line {lid} is an LCC link: imported as an MMC link (Harmony has no LCC model).")
                sig = lambda bus: (float(bv.loc[bus, "v_mag"]), float(bv.loc[bus, "v_angle"]))
                # station p, q: load convention at the AC terminal (p > 0 draws from the AC grid)
                links.append({"id": lid, "sig": (sig(a[1]), sig(b[1])), "bus": (a[1], b[1]), "p": (a[2], b[2]), "q": (a[3], b[3]),
                              "target": float(r["target_p"]),
                              "vdc": float(r["nominal_v"]) if "nominal_v" in r else 0.0, "r": float(r["r"]) if "r" in r else 0.0})
            net.remove_elements(list(hv.index))
            net.remove_elements([s for s in st])
    except Exception as exc:
        warnings.append(f"HVDC links could not be read ({exc}); they are not imported.")
        links = []
    with tempfile.TemporaryDirectory() as tmp:
        out = Path(tmp) / "case"
        net.save(str(out), format="MATPOWER")
        mat = next(Path(tmp).glob("case*"))
        mpc = read_matpower(mat)
    if links:
        bus = np.atleast_2d(np.asarray(mpc["bus"], float))
        # The exporter keeps the main connected component and numbers its buses in the order of the bus table.
        # Without the HVDC links an AC island fed only through a link is no longer part of it.
        order = {}
        try:
            bv2 = net.get_buses()
            main = [b for b, r in bv2.iterrows() if int(r.get("connected_component", 0)) == 0]
            if len(main) == len(bus):
                order = {b: int(bus[k, BUS_I]) for k, b in enumerate(main)}
        except Exception:
            order = {}
        def find(sig, bus_id):
            def miss(r):
                return abs(r[VM] * r[BASE_KV] - sig[0]) / max(sig[0], 1.0) + abs(r[VA] - sig[1]) / 180.0
            if order:
                n = order.get(bus_id)
                return n if n is not None and miss(bus[[int(r[BUS_I]) for r in bus].index(n)]) < 1e-3 else None
            d = [miss(r) for r in bus]                 # fallback: match on the solved voltage (kV, deg)
            k = int(np.argmin(d))
            return int(bus[k, BUS_I]) if d[k] < 1e-3 and sum(1 for x in d if x < 1e-3) == 1 else None
        rows, link_rows = [], []
        for l in links:
            f, t = find(l["sig"][0], l["bus"][0]), find(l["sig"][1], l["bus"][1])
            if order and (f is None or t is None):
                warnings.append(f"HVDC line {l['id']}: a terminal is in an AC island that is connected to the main network "
                                "only through HVDC; only the main island is imported, the link is skipped.")
                continue
            if f is not None and f == t:
                warnings.append(f"HVDC line {l['id']}: both terminals are on bus {f} of the exported case; skipped.")
                continue
            if f is None or t is None or not all(math.isfinite(v) for v in l["p"]):
                warnings.append(f"HVDC line {l['id']}: terminal bus not found in the exported case (no solved state?); skipped.")
                continue
            p1, p2 = l["p"]
            q1, q2 = (v if math.isfinite(v) else 0.0 for v in l["q"])
            if p1 < 0:                              # side 2 is the rectifier: swap so that power flows f -> t
                f, t, p1, p2, q1, q2 = t, f, p2, p1, q2, q1
            rows.append([f, t, 1, p1, -p2, -q1, -q2])
            link_rows.append([l["vdc"], l["r"]])
        if rows:
            mpc["dcline"] = np.array(rows, float)
            mpc["dcline_link"] = np.array(link_rows, float)   # DC voltage (kV) and resistance (ohm) of each link
    return mpc


def import_network(path: str | Path, title: str | None = None, frequency: float = 50.0,
                   transformers: str = "classic", lossless_xr: float | None = None,
                   station_transformers: bool = True, station_transformer_x: float = 0.15) -> ImportResult:
    """Import a MATPOWER (.m, .mat) or CGMES (.zip, .xml) network as a Harmony case."""
    path = Path(path)
    ext = path.suffix.lower()
    options = dict(transformers=transformers, lossless_xr=lossless_xr, station_transformers=station_transformers,
                   station_transformer_x=station_transformer_x)
    if ext in (".m", ".mat"):
        return matpower_to_harmony(read_matpower(path), title, frequency, **options)
    if ext in (".zip", ".xml"):
        mpc, warns = read_cgmes(path)
        res = matpower_to_harmony(mpc, title or path.stem, frequency, **options)
        res.warnings[:0] = warns
        return res
    raise ValueError(f"unknown network format '{ext}' (MATPOWER .m/.mat or CGMES .zip/.xml)")
