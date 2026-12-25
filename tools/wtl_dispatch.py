"""wtl_dispatch.py file.wtl [examples]: what the dispatcher threads did while the PPU waited and all workers of that list were idle"""
import sys,os; sys.path.insert(0,os.path.dirname(os.path.abspath(__file__)))
import wtl_lanes as wtl, numpy as np, collections as C
f=sys.argv[1]; nex=int(sys.argv[2]) if len(sys.argv)>2 else 2; hz,e,L=wtl.load(f); us=1e6/hz; t=(e['t']-e['t'][0]).astype(float)*us; T=e['type']
print(f,'%.1f s'%(t[-1]/1e6),dict(C.Counter(T.tolist())))
part={}
for i in np.nonzero(T==5)[0]: part[int(e['wid'][i])]=int(e['x'][i][3])
print('dispatcher of each list',part)
sl=C.defaultdict(list)
for i in np.nonzero(T==4)[0]: sl[int(e['x'][i][3])].append(int(e['x'][i][0]))
for p in sorted(sl): v=np.array(sl[p]); print('  dispatcher %d: %d naps, p50 %d p90 %d p99 %d max %d us | over 1 ms: %.1f%% of the nap time'%(p,len(v),*np.percentile(v,[50,90,99]),v.max(),100*v[v>1000].sum()/v.sum()))
cur={}; act=C.defaultdict(list)
for i in np.nonzero(T==1)[0]:
    s=int(e['slot'][i]); x=e['x'][i]
    if s in cur and cur[s][1]: act[cur[s][2]].append((cur[s][0],t[i]))
    cur[s]=(t[i],int(x[0]),int(e['wid'][i]))
def merge(v):
    r=[]
    for a,b in sorted(v):
        if r and a<=r[-1][1]: r[-1][1]=max(r[-1][1],b)
        else: r.append([a,b])
    return r
for w in (5,6,7,8,9):
    if w not in part: continue
    p=part[w]; W=[(t[i]-e['x'][i][0],t[i]) for i in np.nonzero(T==3)[0] if e['wid'][i]==w and e['x'][i][0]>300 and e['x'][i][1] in(0x2CF004,0x41FC70)]
    if not W: continue
    M=merge(act[w])
    # dispatcher timeline: state intervals
    ev=sorted([(t[i],int(T[i]),int(e['wid'][i]),[int(v) for v in e['x'][i][:4]],int(e['ovl'][i])) for i in np.nonzero((T>=4)&(T<=6))[0] if e['x'][i][3]==p])
    iv=[]; last=None
    for q in ev:
        if q[1]==4: iv.append((q[0]-q[3][0],q[0],'nap>1ms' if q[3][0]>1000 else 'nap'))
        elif q[1]==5: last=q
        elif last and last[2]==q[2]: iv.append((last[0],q[0],('run w%d '%q[2])+('found' if q[3][0] else 'empty'))); last=None
    cls=C.Counter(); tot=0; ex=[]
    for a,b in W:
        tot+=b-a; idle=[]; x=a
        for c,d in M:
            if d<a or c>b: continue
            if c>x: idle.append((x,c))
            x=max(x,d)
        if x<b: idle.append((x,b))
        for c,d in idle:
            cov=0
            for g,h,k in iv:
                o=min(d,h)-max(c,g)
                if o>0: cls[k]+=o; cov+=o
            cls['other']+=max(0,(d-c)-cov); cls['IDLE']+=d-c
            if d-c>800: ex.append((d-c,a,b,c,d))
    I=cls.pop('IDLE',0) or 1
    print('w%d: %d waits %.1f ms, workers all idle %.0f%% | dispatcher meanwhile:'%(w,len(W),tot/1000,100*I/tot),' '.join('%s %.0f%%'%(k,100*v/I) for k,v in cls.most_common()))
    for d0,a,b,c,d in sorted(ex,reverse=True)[:nex]:
        print('   wait %.0f us, idle from %.0f to %.0f:'%(b-a,c-a,d-a),' '.join('%.0f-%.0f:%s'%(g-a,h-a,k) for g,h,k in iv if h>c-600 and g<d+100)[:420])
