"""Independent averaged arm model (abc, 6 arms) of one MMC with DC-voltage control, written from the
circuit equations only. AC: Thevenin grid; DC: pi cable into a resistive load. No PLL (grid frame)."""
import numpy as np, sys
from scipy.integrate import solve_ivp
w=2*np.pi*50; Vm=271893.3614489328; Vdcref=640e3
L=0.052945597453551554; R=0.16633350000000005; Ceq=0.001758/36
Rg=1.11; Lg=18.8/w
Cpp=5e-6; Lpp=0.03; Rpp=1.0; Rload=float(sys.argv[1]) if len(sys.argv)>1 else 1e4
Kpv,Kiv=0.03,0.1; Kpc,Kic=66.5334,665.334; Kpq,Kiq=4.086569474112742e-07,2.4519416844676452e-05
ph=np.array([0,-2*np.pi/3,2*np.pi/3])
def park(x,th):   # amplitude invariant, d + j q = (2/3) sum x_k e^{-j(th+ph_k)}
    z=(2/3)*np.sum(x*np.exp(-1j*(th+ph))); return z
def ipark(z,th): return np.real(z*np.exp(1j*(th+ph)))
# states: iu(3), il(3), vcu(3), vcl(3), Va, iL, Vb, xi_v, xi_q, xc_d, xc_q
def rhs(t,x,detail=False):
    iu,il,vcu,vcl=x[0:3],x[3:6],x[6:9],x[9:12]; Va,iLc,Vb,xv,xq,xcd,xcq=x[12:19]
    th=w*t; eg=Vm*np.cos(th+ph); iac=iu-il
    i=park(iac,th)
    # outer loops (need v_ac dq for Q; use previous-iteration-free form: Q loop is very slow -> use e_g frame voltage)
    ev=Vdcref-Va; idref=-(Kpv*ev+xv)
    # algebraic solve for v_ac (3) and v_n: v_ref = (v_ac - mean) + wabc
    def assemble(iqref):
        iref=idref+1j*iqref
        err=iref-i
        wdq=Kpc*err+Kic*(xcd+1j*xcq)+1j*w*(L/2)*i          # PI + decoupling (emf minus feed-forward)
        wabc=ipark(wdq,th)
        s=(vcl+vcu)/Va; d0=(vcl-vcu)/2
        k=Lg/(L+2*Lg)
        # unknowns [vac0,vac1,vac2,vn]
        M=np.zeros((4,4)); b=np.zeros(4)
        for j in range(3):
            # vac_j = eg + Rg iac + vn + k*( d0 + (vac_j - mean(vac) + wabc_j) s_j - (R+2Rg) iac - 2 eg - 2 vn )
            M[j,j]+=1-k*s[j]
            M[j,0:3]+=k*s[j]/3
            M[j,3]+=-1+2*k
            b[j]=eg[j]+Rg*iac[j]+k*(d0[j]+wabc[j]*s[j]-(R+2*Rg)*iac[j]-2*eg[j])
        # constraint: sum d(iac)/dt = 0 -> sum[(d0 + vref s - (R+2Rg) iac - 2 eg - 2 vn)] = 0
        M[3,0:3]=s-np.sum(s)/3; M[3,3]=-6
        b[3]=-np.sum(d0+wabc*s-(R+2*Rg)*iac-2*eg)
        sol=np.linalg.solve(M,b); vac=sol[:3]; vn=sol[3]
        vref=vac-np.mean(vac)+wabc
        return vac,vn,vref,err
    v0=park(eg,th)
    Q=1.5*np.imag(v0*np.conj(i)); iqref=-(Kpq*(0-Q)+xq)*0   # Q loop negligible (gains ~1e-7): off
    vac,vn,vref,err=assemble(0.0)
    nu=0.5-vref/Va; nl=0.5+vref/Va
    vu=nu*vcu; vl=nl*vcl
    diu=(Va/2-vu-R*iu-vac)/L
    dil=(vac+Va/2-vl-R*il)/L
    dvcu=nu*iu/Ceq; dvcl=nl*il/Ceq
    idc=np.sum(iu+il)/2          # current drawn from the DC bus (sum of the phase sum currents)
    dVa=(-idc-iLc)/Cpp; diL=(Va-Vb-Rpp*iLc)/Lpp; dVb=(iLc-Vb/Rload)/Cpp
    return np.concatenate([diu,dil,dvcu,dvcl,[dVa,diL,dVb,Kiv*ev,0.0,err.real,err.imag]])
P=-Vdcref**2/Rload; idc0=P/Vdcref; iS=idc0/3; id0=2/3*P/Vm
x0=np.zeros(19); th0=0
iac0=ipark(id0+0j,0); x0[0:3]=iS+iac0/2; x0[3:6]=iS-iac0/2; x0[6:12]=Vdcref
x0[12]=Vdcref; x0[13]=Vdcref/Rload; x0[14]=Vdcref; x0[15]=-id0
T=float(sys.argv[2]) if len(sys.argv)>2 else 1.5
sol=solve_ivp(rhs,[0,T],x0,method='RK45',max_step=2e-5,rtol=1e-7,atol=1e-6,dense_output=False)
t=sol.t; Va=sol.y[12]
print('steps',len(t),'Va end %.1f'%Va[-1],'idc load end %.2f'%(sol.y[14][-1]/Rload))
tt=np.arange(0,T,2e-5); Vu=np.interp(tt,t,Va)
W=0.25
out=[]
for a in np.arange(0.25,T-W+1e-9,W):
    m=(tt>=a)&(tt<a+W); x=Vu[m]-np.mean(Vu[m])
    S=np.abs(np.fft.rfft(x*np.hanning(len(x))))*4/len(x); fr=np.fft.rfftfreq(len(x),2e-5)
    band=(fr>150)&(fr<400); k=np.argmax(S*band); out.append((a,fr[k],S[k]))
for a,fk,s in out: print('  t=%.2f-%.2f  f=%.0f Hz  amp=%.5g V'%(a,a+W,fk,s))
print('  rate 1/s:',' '.join('%.2f'%(np.log(out[i+1][2]/out[i][2])/W) for i in range(len(out)-1)))
