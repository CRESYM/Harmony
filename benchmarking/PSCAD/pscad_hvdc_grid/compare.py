"""CIGRE B4 DCS2 four-terminal grid: Harmony (DQsym) against PSCAD for D1 (steady state), D3 (power step at F1)
and D4 (droop gain of B3). D2 (AC scan at B3) is compose_scan.py.

    python compare.py                 run every case in harmony/ (7-15 min each, in parallel up to --jobs) and compare
    python compare.py --runs DIR      compare existing results: DIR/<case>/<station>_converter.csv

Needs the harmony Python package and Harmony (HARMONY_EXE or on PATH). Writes results/d3_step.svg|pdf,
results/d4_limit.svg|pdf and results/metrics_dcs2.json.
"""
import argparse, json, os, subprocess, sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import numpy as np

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parents[2] / "bindings" / "python"))
from harmony import plotting   # noqa: E402

CASES = ["d1_steady", "d3_step"] + [f"d4_gain_x{k}" for k in (1, 2, 4, 8, 16)]


def run_cases(work, jobs):
    exe = os.environ.get("HARMONY_EXE", "Harmony")
    def one(name):
        case = json.load(open(HERE / "harmony" / f"{name}.json"))
        d = work / name
        d.mkdir(parents=True, exist_ok=True)
        case["simulation"]["output_directory"] = str(d)
        json.dump(case, open(d / "case.json", "w"))
        subprocess.run([exe, "--json", str(d / "case.json"), "--no-plot"], check=True, capture_output=True, cwd=d)
    with ThreadPoolExecutor(jobs) as ex:
        list(ex.map(one, CASES))


ap = argparse.ArgumentParser()
ap.add_argument("--runs", help="folder with existing DQsym results")
ap.add_argument("--jobs", type=int, default=3)
args = ap.parse_args()
if args.runs:
    RUN = args.runs
else:
    RUN = str(HERE / ".work")
    run_cases(Path(RUN), args.jobs)
plt = plotting._plt()
R = str(HERE) + "/"
ST=['B2','B3','F1','E1']; RAT={'B2':800e6,'B3':1200e6,'F1':800e6,'E1':200e6}
NAME={'B2':'B2 (droop)','B3':'B3 (droop)','F1':'F1 (P control)','E1':'E1 (V/f)'}
def rd(p):
    d=np.genfromtxt(p,delimiter=',',skip_header=1); h=open(p).readline().strip().split(','); return {k:d[:,i] for i,k in enumerate(h)},d[:,0]
def H(run,s):
    a=np.genfromtxt(f'{RUN}/{run}/{s}_converter.csv',delimiter=',',names=True)
    return a['t'],{'P':-a['P']/RAT[s],'Vdc':a['Vdc']/1e3,'Idc':-a['idc']/1e3}
def mavg(x,n): return np.convolve(x,np.ones(n),mode='same')/np.convolve(np.ones_like(x),np.ones(n),mode='same')   # edge-normalised
out={}
# ---- D1
T=json.load(open(R+'data/d1/steady_test.json'))['stations']; d1={}
for s in ST:
    t,h=H('d1_steady',s); m=t>0.4
    d1[s]={'Vdc_kV':[float(h['Vdc'][m].mean()),T[s]['dc']['Vdc_kV']],'Idc_kA':[float(h['Idc'][m].mean()),T[s]['dc']['Idc_kA_out_of_DCplus']],
           'P_MW':[float(h['P'][m].mean()*RAT[s]/1e6),T[s]['valve']['P_MW_into_converter']]}
out['D1']=d1
# ---- D3
c,tp=rd(R+'data/d3/step.csv'); n=int(round(0.02/(tp[1]-tp[0])))
# E1 (V/f): PSCAD's P channel is the controller's P = v_d i_d + v_q i_q with the voltage in the PLL frame and the current
# in the VCO frame (VSCControl1, idmode 2), i.e. the valve-side complex power rotated by the angle between the frames.
# The rotation is taken from PSCAD's own D1 snapshot (controller P, Q against valve-side P, Q; 1.74 deg at equal
# magnitude) and undone, so that both programs are compared on the valve-side power.
_e1 = T['E1']
_dl = np.angle(complex(_e1['controller']['P_pu'], _e1['controller']['Q_pu'])
               / (complex(_e1['valve']['P_MW_into_converter'], _e1['valve']['Q_MVAr_into_converter']) / (RAT['E1'] / 1e6)))
c['P_E1_pu_absorbed'] = c['P_E1_pu_absorbed'] * np.cos(_dl) + mavg(c['Q_E1_pu_absorbed'], n) * np.sin(_dl)   # Q averaged over 20 ms: its ripple is not in P
out['E1_P_frame_rotation_deg'] = float(np.degrees(_dl))
rows=[('P','P_{}_pu_absorbed','$P$ (pu, into converter)'),('Vdc','Vdc_{}_kV','$V_{dc}$ (kV)'),('Idc','Idc_{}_kA_out_of_DCplus','$I_{dc}$ out of DC+ (kA)')]
d3={}
with plotting.style():
    fig,ax=plt.subplots(4,3,figsize=(13,10),sharex=True)
    for i,s in enumerate(ST):
        th,h=H('d3_step',s)
        for j,(q,k,yl) in enumerate(rows):
            p=c[k.format(s)]; a=ax[i,j]
            a.plot(tp,p,color=plotting.series_style(1)['color'],lw=1.0,label='PSCAD',zorder=2)
            a.plot(th,h[q],color=plotting.series_style(0)['color'],lw=1.5,label='Harmony (DQsym)',zorder=3)
            a.set_ylabel(yl if i==0 else yl.split(' (')[0]); a.grid(True,alpha=.4)
            if j==0: a.set_ylabel(NAME[s]+'\n'+yl)
            pi=np.interp(th,tp,mavg(p,n)); w=(th>0.5)&(th<1.5); pre=(th>0.3)&(th<0.5); post=(th>1.3)&(th<1.5)
            sw=pi[w].max()-pi[w].min(); o1=(h[q]-pi)[pre].mean(); o2=(h[q]-pi)[post].mean()
            dyn_raw=np.abs((h[q]-pi)[w]-np.interp(th[w],[0.5,1.5],[o1,o2])).max()
            # Harmony averaged over the same 20 ms as PSCAD (before: raw Harmony, with its ripple, against averaged PSCAD)
            ha=mavg(h[q],int(round(0.02/(th[1]-th[0])))); a1=(ha-pi)[pre].mean(); a2=(ha-pi)[post].mean()
            e=(ha-pi)[w]-np.interp(th[w],[0.5,1.5],[a1,a2]); dyn=np.abs(e).max()
            d3.setdefault(s,{})[q]={'swing':float(sw),'offset_before':float(a1),'offset_after':float(a2),'max_dynamic_diff':float(dyn),'max_dynamic_diff_pct_of_swing':float(100*dyn/max(sw,1e-12)),
                                    'rms_dynamic_diff_pct_of_swing':float(100*np.sqrt(np.mean(e**2))/max(sw,1e-12)),
                                    'max_dynamic_diff_pct_of_swing_raw_harmony':float(100*dyn_raw/max(sw,1e-12))}
            wv=(tp>0.3)&(tp<1.5); lo,hi=min(p[wv].min(),h[q][(th>0.3)].min()),max(p[wv].max(),h[q][(th>0.3)].max()); a.set_ylim(lo-0.1*(hi-lo),hi+0.1*(hi-lo))
    for a in ax[0]: a.set_title(['Active power','DC voltage','DC current'][list(ax[0]).index(a)])
    for a in ax[-1]: a.set_xlabel('$t$ (s)')
    ax[0,0].set_xlim(0.3,1.5)
    hd,lb=ax[0,0].get_legend_handles_labels(); fig.legend(hd[::-1],lb[::-1],loc='lower center',ncol=2,frameon=False)
    fig.suptitle('CIGRE B4 DCS2 D3: F1 power 500 to 420 MW at 0.5 s (800 MW/s), Harmony vs PSCAD')
    fig.tight_layout(rect=(0,0.03,1,1)); plotting.save(fig,R+'results/d3_step',('svg','pdf'))
out['D3']=d3
# ---- D4
L=json.load(open(R+'data/d4/limit.json')); cu,tu=rd(R+'data/d4/limit_up.csv')
d4=[]
levels=[k for k in (1,2,4,8,16) if __import__('os').path.exists(f'{RUN}/d4_gain_x{k}/B3_converter.csv')]
if levels:
  with plotting.style():
    fig,ax=plt.subplots(len(levels),1,figsize=(11,2.1*len(levels)+0.8),sharex=True,squeeze=False); ax=ax[:,0]
    for a,k in zip(ax,levels):
        th,h=H(f'd4_gain_x{k}','B3'); lv=[l for l in L['up'] if l['gain_factor']==k][0]; t0=8+3*[1,2,4,8,16].index(k)
        # the Harmony case raises the gain level by level as PSCAD (0.5 s, then every 0.8 s); the last switch is shown at 0.1 s
        ev = json.load(open(HERE / "harmony" / f"d4_gain_x{k}.json"))["computations"][0].get("setpoint_events", [])
        th = th - ((ev[-1]["time"] if ev else 0.5) - 0.1)
        keep=th>=0.0; th=th[keep]; h={q:v[keep] for q,v in h.items()}
        m=(tu>=t0-0.1)&(tu<t0+0.8); pv=cu['Vdc_B3_kV'][m]; pt=tu[m]-t0+0.1
        a.plot(pt,pv-pv[pt<0.1].mean(),color=plotting.series_style(1)['color'],lw=1.0,label='PSCAD: gain switched at 0.1 s (from the previous level)',zorder=2)
        y=h['Vdc']; a.plot(th,y-y[(th>0.05)&(th<0.1)].mean(),color=plotting.series_style(0)['color'],lw=1.4,label='Harmony (DQsym): gain switched at 0.1 s (from the previous level)',zorder=3)
        a.set_ylabel(r'$\Delta V_{dc}$ at B3 (kV)'); a.grid(True,alpha=.4)
        x=y[th>0.4]-y[th>0.4].mean(); X=abs(np.fft.rfft(x*np.hanning(len(x)))); f=np.fft.rfftfreq(len(x),th[1]-th[0]); fd=float(f[1+np.argmax(X[1:])])
        pp_end=float(y[th>0.6].max()-y[th>0.6].min()); pp_mid=float(y[(th>0.3)&(th<0.45)].max()-y[(th>0.3)&(th<0.45)].min())
        hs = pp_end < 0.01*400
        a.set_title(r'B3 droop gain $\times$%g: PSCAD %s; Harmony %s'%(k,'settled' if lv['settled'] else 'not settled (%.0f Hz)'%lv['f_dom_Vdc_B3_Hz'],
                    'settled' if hs else r'not settled (%.0f Hz, $V_{dc}$ %.1f kV pp at 0.6-0.8 s)'%(fd,pp_end)),fontsize=9)
        d4.append({'gain_factor':k,'pscad_settled':lv['settled'],'pscad_Vdc_B3_pp_kV_last_1s':lv['Vdc_pp_pu_last_1s']['B3']*400,'pscad_f_dom_Hz':lv['f_dom_Vdc_B3_Hz'],
                   'harmony_Vdc_B3_pp_kV_0.3_0.45s':pp_mid,'harmony_Vdc_B3_pp_kV_0.6_0.8s':pp_end,'harmony_f_dom_Hz_after_0.4s':fd})
    ax[-1].set_xlabel('$t$ (s)'); ax[-1].set_xlim(0,0.8)
    hd,lb=ax[0].get_legend_handles_labels(); fig.legend(hd[::-1],lb[::-1],loc='lower center',ncol=1,frameon=False)
    fig.suptitle('CIGRE B4 DCS2 D4: B3 P-$V_{dc}$ droop gain raised, DC voltage at B3')
    fig.tight_layout(rect=(0,0.06,1,1)); plotting.save(fig,R+'results/d4_limit',('svg','pdf'))
out['D4']=d4
json.dump(out,open(R+'results/metrics_dcs2.json','w'),indent=1); print(json.dumps(out,indent=0)[:3000])
