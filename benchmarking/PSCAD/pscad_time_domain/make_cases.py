"""Writes harmony/<device>_<pstep|vstep>.json: the device of its scan benchmark (../pscad_<device>/harmony) behind the
grid source and network of the PSCAD time-domain model, in DQsym, steady-state start, event at 0.5 s, 3 s after it.

    python benchmarking/PSCAD/pscad_time_domain/make_cases.py

Nothing is fitted: the networks are those of the PSCAD models (data/*.json, the structure documents of the device
benchmarks), the devices are the benchmark cases unchanged except for the values listed below.
"""
import copy
import json
import math
from pathlib import Path

HERE = Path(__file__).resolve().parent
B = str(HERE.parent) + '/'
T0, TA = 0.5, 3.0
def bus(i, loc='AC1', pins=3): return {'id': i, 'location': loc, 'pins': pins, 'enabled': True}
def comp(i, t, a, b, **kw):
    c = {'id': i, 'location': 'AC1', 'type': t, 'pins': 3, 'connected_buses': [{'bus_id': a, 'terminal': 1}, {'bus_id': b, 'terminal': 2}], 'enabled': True}
    c.update(kw); return c
def src(V, a='b0'): return comp('Vs', 'ac_source', a, 'gnd', voltage=V, values=[0.0])
def rl(name, R, L, a, b):
    out = []
    if R > 0: out.append(comp('R' + name, 'resistor', a, b + '_r' if L > 0 else b, values=[R] * 3))
    if L > 0: out.append(comp('L' + name, 'inductor', b + '_r' if R > 0 else a, b, values=[L] * 3))
    return out
def rrl(Z, phi_deg, f, n=2.0):
    """PSCAD source3 type 4 (R-R//L), impedance format: the branch R2 + (R1 // L1) with |Z| at angle phi at f and the
    same angle at harmonic n (RN). Closed form of data/td_sources.md; returns R2, R1, L1."""
    t = math.tan(math.radians(phi_deg))
    x = (-(n + 1) * t + math.sqrt(((n + 1) * t) ** 2 + 4 * n)) / (2 * n)      # x = w L1 / R1
    r2 = n * x * x / (1 - n * x * x)                                          # R2 / R1
    R1 = Z / abs(r2 + 1j * x / (1 + 1j * x))
    return r2 * R1, R1, x * R1 / (2 * math.pi * f)
def source_branch(R2, R1, L1, a, b, mid):
    """R2 from a to mid, R1 // L1 from mid to b."""
    return [comp('Rs2', 'resistor', a, mid, values=[R2] * 3), comp('Rs1', 'resistor', mid, b, values=[R1] * 3),
            comp('Ls1', 'inductor', mid, b, values=[L1] * 3)]
def thevenin(Z, phi_deg, f, V, dev_bus='b1'):
    """Grid source of the PSCAD model: voltage behind R2 + (R1 // L1)."""
    cs = [src(V)] + source_branch(*rrl(Z, phi_deg, f), 'b0', dev_bus, 'bs')
    bs = [bus('gnd', 'GND', 1), bus('b0'), bus('bs'), bus(dev_bus)]
    return bs, cs
def dq(f, t_end, events, out='b1', dt=5e-6, op=None):
    # PSCAD's events are u(t - t0): its sample at t0 already has the new value. A DQsym event at time t acts in the
    # step from t (the source voltage of that step, the controllers with the new reference), so the events are at T0.
    d = {'type': 'dqsym', 'dt': dt, 't_start': 0.0, 't_end': t_end, 'frequency': f, 'n_keep': 2, 'switch_count': 0,
            'switch_on_resistance': [], 'switch_off_resistance': [], 'switch_types': [], 'output_bus_ids': [out],
            'initial_state': 'steady_state', 'plot': False, 'output_step': 1e-4,
            'setpoint_events': events}
    if op: d['res_operating_point'] = op   # 'parameters': the plant's own operating point (it fits the network)
    return d
def write(name, title, buses, comps, calc):
    d = {'simulation': {'title': name, 'description': title, 'output_directory': './files'}, 'buses': buses,
         'components': comps, 'computations': [calc]}
    json.dump(d, open(HERE / 'harmony' / f'{name}.json', 'w'), indent=1)

def device(path):
    c = copy.deepcopy(json.load(open(B + path))['components'][0])
    c.pop('connected_buses', None); c['connected_bus'] = {'bus_id': 'b1', 'terminal': 1}
    return c

PK = lambda vll: vll * math.sqrt(2 / 3)
# PV: imposed terminal voltage (315 V, 50 Hz); 1 nH so that DQsym has a network state
pv = device('pscad_pv/harmony/pv_plant.json')
for run, ev in [('pstep', {'component': 'PV1', 'quantity': 'P', 'time': T0, 'value': 908643.31}),
                ('vstep', {'component': 'Vs', 'quantity': 'V', 'time': T0, 'value': 0.95 * PK(315)})]:
    write(f'pv_{run}', 'PV plant of pscad_pv on its imposed terminal voltage (1 nH added)',
          [bus('gnd', 'GND', 1), bus('b0'), bus('b1')], [src(PK(315)), comp('Ls', 'inductor', 'b0', 'b1', values=[1e-9] * 3), pv],
          dq(50.0, T0 + TA, [ev], op='parameters'))
# WT4: Grid690, Z1 = 0.035707 ohm at 84.29 deg (0.15 pu on 2 MVA)
wt4 = device('pscad_wt4/harmony/w1.json')
wt4['plant']['pitch_speed_gain'] = 0.5   # PSCAD pitch error (PG/Pbase - 1) + 0.5 (Wpu - 1) (td_step_points.md)
wt4['plant']['P_aero_max_pu'] = 1.1     # PSCAD: Pwind_pu clipped at 1.1 (Tmech x speed = 1.1000 in the P-step run)
wt4['plant']['pitch_rate_deg_s'] = 5.0  # PSCAD: the pitch falls at exactly 5 deg/s in the P-step run
bs, cs = thevenin(0.035707, 84.29, 60.0, PK(690))
def wt4_start(run):
    """The PSCAD run has not settled when the event comes (pitch-speed mode, 0.156 Hz, about 5 % damping, 30 s after the
    cold start): Harmony is put in the PSCAD state 0.1 s before the event (first row of data/wt4_<run>.csv): speed,
    pitch angle and the pitch integrator (angle minus the proportional part). States x6, x7, x242 of WT4_states.csv."""
    row = dict(zip(*[l.strip().split(',') for l in open(HERE / 'data' / f'wt4_{run}.csv').readlines()[:2]]))
    w, beta, pg = float(row['speed_pu']), float(row['pitch_deg']), float(row['P_MW']) * 1e6
    pl = wt4['plant']
    err = pl['pitch_speed_gain'] * (w - 1.0) + pg / pl['Pref'] - 1.0
    t = T0 - (json.load(open(HERE / 'data' / f'wt4_{run}.json'))['t0_s'] - float(row['t_s']))
    pi = wt4['controllers']['pitch']
    st = {'x6': w * pl['omega_m'], 'x7': (beta - pi['kp'] * err) / pi['ki'], 'x242': beta}
    # led there over 0.3 s (a ramp of the three states), so that the electrical states follow without a jump
    return [{'component': 'WT4', 'quantity': q, 'time': round(t - 0.3, 6), 'value': v, 'ramp': 0.3} for q, v in st.items()]
for run, ev in [('pstep', {'component': 'WT4', 'quantity': 'P', 'time': T0, 'value': 1.8e6}),
                ('vstep', {'component': 'Vs', 'quantity': 'V', 'time': T0, 'value': 0.95 * PK(690)})]:
    write(f'wt4_{run}', 'WT4 of pscad_wt4 (w1) behind the 690 V source of the PSCAD model, from the PSCAD speed and pitch 0.1 s before the event',
          bs, cs + [wt4], dq(60.0, T0 + TA, wt4_start(run) + [ev]))
# WT3: Grid33, Z1 = 65.34 ohm at 84.29 deg (0.15 pu on 2.5 MVA)
wt3 = device('pscad_wt3/harmony/t1.json')
bs, cs = thevenin(65.34, 84.29, 60.0, PK(33000))
for run, ev in [('pstep', {'component': 'WT3', 'quantity': 'P', 'time': T0, 'value': 0.9 * wt3['plant']['Pref']}),
                ('vstep', {'component': 'Vs', 'quantity': 'V', 'time': T0, 'value': 0.95 * PK(33000)})]:
    write(f'wt3_{run}', 'WT3 of pscad_wt3 (t1) behind the 33 kV source of the PSCAD model', bs, cs + [wt3], dq(60.0, T0 + TA, [ev]))
# SG: infinite bus 13.8 kV behind 0.01 ohm (10 nH added, 4e-4 of the 0.01 ohm at 60 Hz); pstep on the governor case, vstep on the exciter case (motor)
# Operating point: the machine's own monitors (P_gen, Q_gen of data/sg_*.json), not the DLIA-point values of the scan
# cases: PSCAD has 0.46 MVAr (proportional to V^2) between the two that the documented model does not contain; the
# field voltage follows the machine's own reactive power. Terminal voltage: the network solution for that power.
def sg_point(run):
    ss = json.load(open(HERE / 'data' / f'sg_{run}.json'))['steady_state_before_t0']
    S = complex(ss['P_gen_MW'], ss['Q_gen_MVAr']) * 1e6
    Z, Vs, V = complex(0.01, 2 * math.pi * 60 * 1e-8), 13800.0, 13800.0 + 0j
    for _ in range(50): V = Vs + Z * (S / V).conjugate()
    return {'P_MW': S.real / 1e6, 'Q_MVAr': S.imag / 1e6, 'V_pu': abs(V) / Vs, 'angle_deg': math.degrees(math.atan2(V.imag, V.real))}
for run, path, ev in [('pstep', 'pscad_sg_controls/harmony/gen_tgov1.json', {'component': 'G1', 'quantity': 'P', 'time': T0, 'value': None}),
                      ('vstep', 'pscad_sg_controls/harmony/st1a.json', {'component': 'Vs', 'quantity': 'V', 'time': T0, 'value': 0.95 * PK(13800)})]:
    g = device(path)
    g['operating_point'] = sg_point(run)
    if ev['value'] is None: ev['value'] = g['operating_point']['P_MW'] * 1e6 - 12e6   # -0.1 pu of 120 MVA
    write(f'sg_{run}', f'SG of {path} on the 13.8 kV infinite bus behind 0.01 ohm (10 nH added)',
          [bus('gnd', 'GND', 1), bus('b0'), bus('b1'), bus('b1_r')],
          [src(PK(13800)), comp('Rs', 'resistor', 'b0', 'b1_r', values=[0.01] * 3), comp('Ls', 'inductor', 'b1_r', 'b1', values=[1e-8] * 3), g],
          dq(60.0, T0 + TA, [ev], op='parameters'))

# 2LC GFL / GFM: one aggregated unit (0.25 MVA, 0.65 kV); the network of the PSCAD plant referred to the unit terminal
# (x400 units: an impedance beyond the scaler counts 400 times, times the square of the voltage ratio).
W = 2 * math.pi * 60
k33, k120 = 400 * (0.65 / 33) ** 2, 400 * (0.65 / 120) ** 2
zb065, zb33 = 0.65e3 ** 2 / 0.25e6, 33e3 ** 2 / 100e6
G_R2, G_R1, G_L1 = (v * k120 for v in rrl(21.6, 84.29, 60.0))   # Grid120: 21.6 ohm at 84.29 deg (0.15 pu on 100 MVA), R2 + (R1 // L1)
CHAIN = [  # (name, R, X) in series from the unit terminal to the grid source, ohm at 0.65 kV
    ('tu', 0.0001 * zb065, 0.025 * zb065),          # unit transformer Xl 0.025, CuL 0.0001 pu on 0.25 MVA
    ('sc', 0.0, 0.025 * zb065),                      # LLTX scaler: 0.025 pu on the unit base
    ('ln', 3.668e-3 * k33, 0.06462 * k33),           # 10 km collector line (series part)
    ('t1a', 0.0, 0.04 * zb33 * k33),                 # T1 leakage 0.08 pu on 100 MVA, half on each side of
    ('t1b', 0.0, 0.04 * zb33 * k33),                 #   the magnetising branch (Im 1 %)
]
XM = 100 * zb33 * k33                                # magnetising reactance of T1 (Im1 = 1 %)
for kind, path in [('gfl', 'pscad_2lc_gfl/harmony/l1.json'), ('gfm', 'pscad_2lc_gfm/harmony/m1.json')]:
    c = copy.deepcopy(json.load(open(B + path))['components'][0])
    c['connected_buses'] = [{'bus_id': 'b1', 'terminal': 1}, {'bus_id': 'dc', 'terminal': 2}]
    buses = [bus('gnd', 'GND', 1), bus('dc', 'DC1', 2), bus('b0'), bus('b1'), bus('nm'), bus('nm_r'), bus('nm2'), bus('bs')]
    # series elements merged into one R-L on each side of the magnetising branch (a node between two inductors
    # alone would make the network equations singular); the line's shunt capacitance (0.02 % of the unit) is left out
    R1 = sum(r for n, r, x in CHAIN[:4]); X1 = sum(x for n, r, x in CHAIN[:4])
    R2 = sum(r for n, r, x in CHAIN[4:]); X2 = sum(x for n, r, x in CHAIN[4:])
    comps = [src(PK(650))] + rl('1', R1, X1 / W, 'b1', 'nm')
    # grid side: T1 half leakage and the source's R1 // L1 on either side of the source's series R2
    comps += [comp('L2', 'inductor', 'nm', 'nm2', values=[X2 / W] * 3)] + source_branch(G_R2, G_R1, G_L1, 'nm2', 'b0', 'bs')
    comps.append(comp('Lm', 'inductor', 'nm', 'gnd', values=[XM / W] * 3))
    comps.append(c)
    pn = c['converter']['P_nom']
    for run, ev in [('pstep', {'component': 'VSC', 'quantity': 'P', 'time': T0, 'value': pn - 25000.0}),
                    ('vstep', {'component': 'Vs', 'quantity': 'V', 'time': T0, 'value': 0.95 * PK(650)})]:
        write(f'2lc_{kind}_{run}', f'2LC {kind.upper()} of {path}: one unit, the PSCAD plant network referred to the unit terminal',
              buses, comps, dq(60.0, T0 + TA, [ev]))
