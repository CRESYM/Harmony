"""Closed-loop eigenvalues of opf_all_components with a shunt capacitor C_sh at ACBUS02, from the
exported converter dq models and the passive network written by hand in the converters' mirrored dq
frame (L di/dt = dv - R i + w0 L J i, C dv/dt = i + w0 C J v). Independent of the Nyquist count.

Usage:  python closed_loop_eigs_opf_all_components.py <folder> <C_sh in F> [mmc_open|vsc_open]
<folder> holds MMC1_ss_A/B/C/D.csv, VSC2_ss_A/B/C/D.csv and opf_dc_buses.csv: run opf_all_components
with the computations [opf, {"type": "eigen_analysis"}]. The line br1_ac is R + L (X / w0). The
constant-power DC load LoadDC is the conductance -P / V0^2 between the poles of DCBUS03, V0 its OPF voltage.

Three nodes have only inductive branches: ACBUS03 (transformer TR1, MMC1), ACBUS04 (VSC2, transformer TR2)
and ACBUS05/07 (TR2, R2, L2). Their voltages z are not states. The currents meeting there are equal,
K x = 0, and z follows from K dx/dt = -alpha K x (alpha = 1e3 1/s: K x decays instead of drifting; it adds
six eigenvalues at -alpha that are not modes of the system)."""
import csv, numpy as np, sys
d=sys.argv[1]; Csh=float(sys.argv[2]); mode=sys.argv[3] if len(sys.argv)>3 else ''
w0=2*np.pi*50; J=np.array([[0,-1],[1,0]]); I2=np.eye(2)
def ld(n,m): return np.loadtxt(f'{d}/{n}_ss_{m}.csv',delimiter=',',ndmin=2)
Am,Bm,Cm,Dm=[ld('MMC1',m) for m in 'ABCD']; Av,Bv,Cv,Dv=[ld('VSC2',m) for m in 'ABCD']
nm,nv=Am.shape[0],Av.shape[0]
Lbr,Rbr=35/w0,1.25+0.025
Lt=np.array([[1000,999.9525],[999.9525,1000]]); Rt=0.125
L2=0.11140846016432686; R2=1.25; Rsw=1e-4; Rsrc=0.025; Rld,Lld=2280.0,1.457
Rdc=10.0; Rload=2e5; Pcpl=5e6; VdcBase=640e3; alpha=1e3
with open(f'{d}/opf_dc_buses.csv',newline='') as fh:
    V0=next(float(r['vdc_pu']) for r in csv.DictReader(fh) if r['bus']=='3')*VdcBase
Gdc3=1/Rload-Pcpl/V0**2   # resistive load and constant-power load at DCBUS03
# state layout
idx={};n=0
for name,k in [('ibr',2),('v02',2),('tr1',4),('mmc',nm),('vsc',nv),('tr2',4),('iL2',2),('ild',2)]:
    idx[name]=slice(n,n+k); n+=k
def parts(x):
    g=lambda s:x[idx[s]]
    ibr,v02,tr1,xm,xv,tr2,iL2,ild=[g(s) for s in ['ibr','v02','tr1','mmc','vsc','tr2','iL2','ild']]
    imm=Cm[1:3]@xm; ivs_ac=Cv[1:3]@xv
    if mode=='mmc_open': imm=0*imm
    if mode=='vsc_open': ivs_ac=0*ivs_ac
    return ibr,v02,tr1,xm,xv,tr2,iL2,ild,imm,ivs_ac
def constraint(x):
    """Currents meeting at the nodes with only inductive branches: ACBUS03, ACBUS04, ACBUS05/07."""
    ibr,v02,tr1,xm,xv,tr2,iL2,ild,imm,ivs_ac=parts(x)
    return np.concatenate([imm-tr1[2:], ivs_ac-tr2[:2], tr2[2:]+iL2])
def f(x,z):
    ibr,v02,tr1,xm,xv,tr2,iL2,ild,imm,ivs_ac=parts(x)
    ip,is_=tr1[:2],tr1[2:]; ip2,is2=tr2[:2],tr2[2:]
    v03,v04,v07=z[0:2],z[2:4],z[4:6]
    v05=v07-R2*is2                       # R2 carries the current of TR2's secondary
    # AC2 resistive nodes 08, 06: SW_closed between them, source resistance at 06
    G=np.array([[1/Rsw,-1/Rsw],[-1/Rsw,1/Rsw+1/Rsrc]])
    v08,v06=np.linalg.solve(G,np.array([iL2,-ild]))
    # DC: idc_mmc = Cm0 xm ; idc_v = a + D0 v02dc
    imdc=Cm[0]@xm
    if mode=='mmc_vdc_fixed': imdc=0*imdc
    a=Cv[0]@xv+Dv[0,1]*v04[0]+Dv[0,2]*v04[1]; D0=Dv[0,0]
    # unknowns v03dc, v02dc: v02dc(1+Rdc D0) - v03dc = -Rdc a ; D0 v02dc + Gdc3 v03dc = -imdc - a
    M=np.array([[1+Rdc*D0,-1.0],[D0,Gdc3]]); rhs=np.array([-Rdc*a,-imdc-a])
    v02dc,v03dc=np.linalg.solve(M,rhs); v01dc=v03dc-Rdc*imdc
    dx=np.zeros_like(x)
    dx[idx['ibr']]=(-v02-Rbr*ibr+w0*Lbr*J@ibr)/Lbr
    dx[idx['v02']]=(ibr-ip+w0*Csh*J@v02)/Csh
    vt=np.concatenate([v02,v03]); it=np.concatenate([ip,is_])
    LL=np.kron(Lt,I2); JJ=np.kron(np.eye(2),J)
    dx[idx['tr1']]=np.linalg.solve(LL,vt-Rt*it+w0*LL@JJ@it)
    dx[idx['mmc']]=Am@xm+Bm@np.array([0 if mode=='mmc_vdc_fixed' else v01dc,v03[0],v03[1]])
    dx[idx['vsc']]=Av@xv+Bv@np.array([v02dc,v04[0],v04[1]])
    vt2=np.concatenate([v04,v05]); it2=np.concatenate([ip2,is2])
    dx[idx['tr2']]=np.linalg.solve(LL,vt2-Rt*it2+w0*LL@JJ@it2)
    dx[idx['iL2']]=(v07-v08+w0*L2*J@iL2)/L2
    dx[idx['ild']]=(v06-Rld*ild+w0*Lld*J@ild)/Lld
    return dx
z0=np.zeros(6)
F=np.column_stack([f(e,z0) for e in np.eye(n)])
Gz=np.column_stack([f(np.zeros(n),e) for e in np.eye(6)])
K=np.column_stack([constraint(e) for e in np.eye(n)])
Z=-np.linalg.solve(K@Gz,K@F+alpha*K)     # z = Z x
A=F+Gz@Z
ev,W=np.linalg.eig(A)
keep=[k for k in range(len(ev)) if abs(ev[k]+alpha)>1e-6*alpha]   # without the six constraint eigenvalues
ev,W=ev[keep],W[:,keep]
o=np.argsort(-ev.real)
print(f'C_sh={Csh:g}: {n} states, {n-len(keep)} constraint eigenvalues removed; eigenvalues with the largest real part:')
names={}
for s,sl in idx.items():
    for k in range(sl.start,sl.stop): names[k]=f'{s}[{k-sl.start}]'
for k in o[:8]:
    p=np.abs(W[:,k]); p=p/p.sum(); top=np.argsort(-p)[:3]
    print('  %+10.3f %+12.2f j  (%8.1f Hz)  '%(ev[k].real,ev[k].imag,abs(ev[k].imag)/2/np.pi)+', '.join(f'{names[t]} {p[t]:.2f}' for t in top))
print('  RHP:',int((ev.real>1e-6).sum()))
hf=[k for k in range(len(ev)) if abs(ev[k].imag)/2/np.pi>2000 and ev[k].imag>0]
for k in sorted(hf,key=lambda k:ev[k].imag)[:12]:
    print('   HF %+12.4f %+14.2f j (%10.1f Hz)'%(ev[k].real,ev[k].imag,ev[k].imag/2/np.pi))
