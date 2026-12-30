# Reads recorded games, fits win probabilities, writes arrays for the solver.
#  public: lead, bag.  mover: + own best play (score, leave value).  other: + own best play now.
import numpy as np, sys, glob, time
L=sys.argv[1]; NTR=int(sys.argv[2]); t0=time.time()
T=np.dtype([('lead','<i2'),('x','<i2'),('y','<i2'),('score','<i2'),('bag','u1'),('mover','u1'),('xt','u1'),('yt','u1')])
rows=[];nt=[];sp=[]
for i in range(7):
    b=np.fromfile(f'{L}/d/g_{i}.bin',dtype=np.uint8); o=0; n=len(b); hdr=[]
    while o<n:
        k=int.from_bytes(b[o+8:o+12].tobytes(),'little'); hdr.append((o,k)); o+=16+12*k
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
xs=R['score'].astype(np.float32)/100; xl=(R['x']/10.-R['score']).astype(np.float32)/100; y=(R['y']/10.).astype(np.float32)/100
bx,by=R['xt']>>3&3,R['yt']>>3&3; gx,gy=R['xt']>>5&1,R['yt']>>5&1
def feats(kind,i):
    f=[np.ones(len(i),np.float32),lead[i],lead[i]**3/10]
    if kind=='x':
        t=lead[i]+xs[i]; f+= [xs[i],xl[i],xs[i]**2,t**3/10,xl[i]**2*np.sign(xl[i]),(bx[i]>0)*1.,(bx[i]>1)*1.,gx[i]*1.,(bx[i]>0)*lead[i],(R['xt'][i]&7)/7.]
    if kind=='y': f+= [y[i],y[i]**2,(lead[i]-y[i])**3/10,(by[i]>0)*1.,(by[i]>1)*1.,gy[i]*1.,(by[i]>0)*lead[i],(R['yt'][i]&7)/7.]
    return np.stack(f,1).astype(np.float64)
def fit(X,t):
    w=np.zeros(X.shape[1])
    for _ in range(12):
        p=1/(1+np.exp(-np.clip(X@w,-30,30))); g=X.T@(t-p)-1e-3*w; H=(X*(p*(1-p))[:,None]).T@X+1e-3*np.eye(X.shape[1])
        d=np.linalg.solve(H,g); w+=d
        if abs(d).max()<1e-6: break
    return w
P={k:np.zeros(len(R),np.float32) for k in 'pxy'}
order=np.argsort(bag,kind='stable'); cnt=np.bincount(bag,minlength=101); off=np.concatenate([[0],np.cumsum(cnt)])
rng=np.random.default_rng(1)
for b in range(1,101):
    idx=order[off[b]:off[b+1]]
    if not len(idx): continue
    # small counts share a fit with their neighbours
    lo,hi=b,b
    while (cnt[lo:hi+1].sum()<60000) and (lo>1 or hi<100): lo=max(1,lo-1); hi=min(100,hi+1)
    fi=order[off[lo]:off[hi+1]]; fi=fi[tr[fi]]
    if len(fi)>300000: fi=rng.choice(fi,300000,replace=False)
    for k in 'pxy':
        w=fit(feats(k,fi),win[fi]); P[k][idx]=1/(1+np.exp(-np.clip(feats(k,idx)@w,-30,30)))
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
    out[k].tofile(f'{L}/n/{name}.turns'); np.stack([nt[gs].astype('<i4'),np.sign(sp[gs]).astype('<i4')],1).tofile(f'{L}/n/{name}.games')

for nm,f,k in (('x',bx,'x'),('y',by,'y')): print(nm,'by blanks',[(b,round(float(P[k][te][f[te]==b].mean()),4),round(float(win[te][f[te]==b].mean()),4)) for b in (0,1,2)])
d=np.abs(P['x']-P['p'])[te]; print('rack moves the mover win chance by (sd, 90%)',(P['x']-P['p'])[te].std().round(4),np.quantile(d,.9).round(3),' other',(P['y']-P['p'])[te].std().round(4)); print(round(time.time()-t0),'s')
