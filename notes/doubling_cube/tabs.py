# Hand-made players: double at or above dt, accept when the doubler's chance is below at (own estimate, using own rack)
import numpy as np,sys
L=sys.argv[1]; NPH,NPUB,NPRI=10,15,24
E=np.array([0,.05,.1,.2,.3,.4,.45,.5,.54,.58,.62,.65,.68,.7,.72,.74,.76,.78,.8,.82,.85,.9,.95,.98,1.01])
def mk(name,dt,at,feed=0,never=False):
    d=np.broadcast_to((E[:-1]>=dt-1e-9).astype('f4'),(2,NPH,NPUB,NPRI)).copy(); a=np.broadcast_to((E[:-1]<at-1e-9).astype('f4'),(2,NPH,NPUB,NPRI)).copy()
    if never: d[:]=0
    d[:,0]=0; d[:,0,:,-1]=0 if never else 1; a[:,0]=1; a[:,0,:,-1]=0
    with open(f'{L}/s_{name}.st','wb') as f: np.array([1,feed,0,0],'<i4').tofile(f); d.tofile(f); a.tofile(f)
mk('never',2,.76,never=True); mk('bold',.54,.9); mk('cautious',.85,.62)
