# prep.py RECORDS_PREFIX OUT_DIR : reads recorded games (RECORDS_PREFIX_0.bin to _6.bin, from cube_record_test.c),
# fits win probabilities, writes arrays for the solver.
#  public: lead, bag.  mover: + own best play (score, leave value).  other: + own best play now.
import numpy as np, sys, glob, time
L,OUT=sys.argv[1:3]; t0=time.time()
T=np.dtype([('lead','<i2'),('xs','<i2'),('xl','<i2'),('xe','<i2'),('ys','<i2'),('yl','<i2'),('ye','<i2'),('bag','u1'),('mover','u1'),('xt','u1'),('yt','u1')])
rows=[];nt=[];sp=[]
for i in range(7):
    b=np.fromfile(f'{L}_{i}.bin',dtype=np.uint8); o=0; n=len(b); hdr=[]
    while o<n:
        k=int.from_bytes(b[o+8:o+12].tobytes(),'little'); hdr.append((o,k)); o+=16+T.itemsize*k
    h=np.array(hdr); 
    s=np.stack([b[h[:,0]+12+j].astype(np.uint32)<<(8*j) for j in range(4)]).sum(0).astype(np.uint32).view(np.int32)
    keep=np.ones(n,bool)
    for j in range(16): keep[h[:,0]+j]=False
    rows.append(b[keep].view(T).copy()); nt.append(h[:,1]); sp.append(s)
R=np.concatenate(rows); nt=np.concatenate(nt); sp=np.concatenate(sp)
G=len(nt); start=np.concatenate([[0],np.cumsum(nt)]); gid=np.repeat(np.arange(G),nt)
print(G,'games',len(R),'turns',round(len(R)/G,2),'per game; spread sd',sp.std().round(1),'first wins',(sp>0).mean().round(4),'ties',(sp==0).mean().round(5),round(time.time()-t0),'s')
m=R['mover']; assert (m[start[:-1]]==0).all()
sm=np.where(m==0,sp[gid],-sp[gid]); win=(sm>0)+.5*(sm==0)
# interleave shards: train = game index mod 3 != 0
test=(np.arange(G)%3==0); tr=~test[gid]
lead=R['lead'].astype(np.float32)/100; bag=R['bag']
xs=R['xs'].astype(np.float32)/100; xl=R['xl'].astype(np.float32)/1000; y=(R['ys']+R['yl']/10.).astype(np.float32)/100
bx,by=R['xt']>>3&3,R['yt']>>3&3; gx,gy=R['xt']>>5&1,R['yt']>>5&1
def feats(kind,i):
    f=[np.ones(len(i),np.float32),lead[i],lead[i]**3/10]
    if kind=='x':
        t=lead[i]+xs[i]; f+= [xs[i],xl[i],xs[i]**2,t**3/10,xl[i]**2*np.sign(xl[i]),(bx[i]>0)*1.,(bx[i]>1)*1.,gx[i]*1.,(bx[i]>0)*lead[i]]
    if kind=='y': f+= [y[i],y[i]**2,(lead[i]-y[i])**3/10,(by[i]>0)*1.,(by[i]>1)*1.,gy[i]*1.,(by[i]>0)*lead[i]]
    return np.stack(f,1).astype(np.float64)
P={k:np.zeros(len(R),np.float32) for k in 'pxy'}
KN=np.array([1,2,3,4,5,6,7,8,10,14,20,28,40,54,70,86.])
rng=np.random.default_rng(1); W={}
k0=np.clip(np.searchsorted(KN,bag,side='right')-1,0,len(KN)-2); fr=np.clip((bag-KN[k0])/(KN[k0+1]-KN[k0]),0,1)
nz=np.where(tr&(bag>0))[0]
# equal weight a knot, so that the few turns at small bags count: at most 250k turns a segment
sel=np.concatenate([(lambda v: v if len(v)<=250000 else rng.choice(v,250000,replace=False))(nz[k0[nz]==k]) for k in range(len(KN)-1)])
def fitk(kind):
    X=feats(kind,sel); F=X.shape[1]; K=len(KN); t=win[sel]; w=np.zeros((K,F)); k=k0[sel]; f=fr[sel][:,None]; ks=[np.where(k==q)[0] for q in range(K-1)]
    for _ in range(15):
        eta=((1-f)*w[k]+f*w[k+1])*X; eta=np.clip(eta.sum(1),-30,30); p=1/(1+np.exp(-eta)); g=-1e-3*w; H=1e-3*np.eye(K*F); v=p*(1-p)
        for q in range(K-1):
            I=ks[q]; A=np.concatenate([X[I]*(1-f[I]),X[I]*f[I]],1); s_=slice(q*F,(q+2)*F); g.reshape(-1)[s_]+=A.T@(t[I]-p[I]); H[s_,s_]+=(A*v[I][:,None]).T@A
        d=np.linalg.solve(H,g.reshape(-1)).reshape(K,F); w+=d
        if abs(d).max()<1e-6: break
    return w
P={}
for kind in 'pxy':
    W[kind]=fitk(kind).astype(np.float32); o=np.zeros(len(R),np.float32)
    for c in range(0,len(R),4000000):
        i=np.arange(c,min(c+4000000,len(R))); a=fr[i][:,None]; o[i]=(((1-a)*W[kind][k0[i]]+a*W[kind][k0[i]+1])*feats(kind,i)).sum(1)
    P[kind]=1/(1+np.exp(-np.clip(o,-30,30)))
np.savez(f'{OUT}/fit.npz',KN=KN,**W); print('fit',round(time.time()-t0),'s')
z=bag==0
for k in 'xy': P[k][z]=win[z]            # bag empty: both racks known, result taken as known
P['p'][z]=win[z]
te=~tr&~z
for k in 'pxy':
    e=np.clip((P[k][te]*10).astype(int),0,9); a=win[te]
    print(k,'logloss',round(float(-(a*np.log(P[k][te]+1e-9)+(1-a)*np.log(1-P[k][te]+1e-9)).mean()),4),'calibration',[ (round(float(P[k][te][e==i].mean()),3),round(float(a[e==i].mean()),3)) for i in range(10)])
q=lambda a:np.round(a*65535).astype('<u2')
out=np.zeros(len(R),dtype=[('p','<u2'),('x','<u2'),('y','<u2'),('bag','u1'),('m','u1'),('fx','u1'),('fy','u1'),('qx','u1'),('qy','u1')])
out['p'],out['x'],out['y'],out['bag'],out['m']=q(P['p']),q(P['x']),q(P['y']),bag,m
EP=np.array([0,.1,.2,.3,.4,.5,.55,.6,.65,.7,.75,.8,.85,.9,.95,1.01]); PH=np.digitize(bag,[1,8,15,25,35,45,55,65,75])
cell=PH*15+np.digitize(P['p'],EP[1:-1])
out['fx'],out['fy']=R['xt'],R['yt']
for k,n in (('x','qx'),('y','qy')):      # rank of the rack among those seen in the same public cell, 255 = best for its holder
    v=P[k] if k=='x' else 1-P[k]; o=np.lexsort((v,cell)); c=cell[o]; st=np.flatnonzero(np.r_[True,c[1:]!=c[:-1]]); ln=np.diff(np.r_[st,len(c)])
    out[n][o]=((np.arange(len(c))-np.repeat(st,ln))*256//np.repeat(ln,ln)).astype('u1')
for name,gs in (('train',np.where(~test)[0]),('test',np.where(test)[0])):
    k=np.isin(gid,gs) if False else (test[gid] if name=='test' else tr)
    out[k].tofile(f'{OUT}/{name}.turns'); np.stack([nt[gs].astype('<i4'),np.sign(sp[gs]).astype('<i4')],1).tofile(f'{OUT}/{name}.games')

for nm,f,k in (('x',bx,'x'),('y',by,'y')): print(nm,'by blanks',[(b,round(float(P[k][te][f[te]==b].mean()),4),round(float(win[te][f[te]==b].mean()),4)) for b in (0,1,2)])
d=np.abs(P['x']-P['p'])[te]; print('rack moves the mover win chance by (sd, 90%)',(P['x']-P['p'])[te].std().round(4),np.quantile(d,.9).round(3),' other',(P['y']-P['p'])[te].std().round(4)); print(round(time.time()-t0),'s')
