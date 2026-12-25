"""wtl_lanes.py file.wtl [examples]: who runs while the PPU waits, and what the job lists look like"""
import sys,struct,collections as C
import numpy as np
EV=np.dtype([('t','<u8'),('type','<u4'),('slot','<u4'),('wid','<u4'),('ovl','<u4'),('x','<u4',(16,))])
def load(p):
    b=open(p,'rb').read(); m,hz,n,l=struct.unpack_from('<4Q',b,0); assert m==0x314C5457
    e=np.frombuffer(b,EV,int(n),32); e=e[np.argsort(e['t'],kind='stable')]
    L=np.frombuffer(b,'>u4',int(l)*1056,32+int(n)*EV.itemsize).reshape(int(l),1056)
    return hz,e,L
def analyse(p,nex=2):
    hz,e,L=load(p); us=1e6/hz; t=(e['t']-e['t'][0]).astype(float)*us
    W=[(t[i]-e['x'][i][0],t[i],int(e['wid'][i]),int(e['x'][i][1]),int(e['ovl'][i]),int(e['slot'][i])) for i in np.nonzero(e['type']==3)[0]]
    tid=C.Counter(); 
    for a,b,w,lr,o,s in W: tid[s]+=b-a if lr in(0x2CF004,0x116568,0x287530) else 0
    main=tid.most_common(1)[0][0]; W=[w for w in W if w[5]==main and w[1]-w[0]>=100]
    span=t[-1]/1000; print('%s: %.1f s, %d events, main thread %d, %d waits'%(p.split('/')[-1],span/1000,len(e),main,len(W)))
    la=[i for i in np.nonzero(e['type']==1)[0]]
    # lane state as intervals: slot -> list of (t0,t1,active,wid,ovl,injob,w)
    seg=C.defaultdict(list); cur={}
    for i in la:
        s=int(e['slot'][i]); x=e['x'][i]; st=(int(x[0]),int(e['wid'][i]),int(e['ovl'][i]),int(x[1]),tuple(int(v) for v in x[2:6]))
        if s in cur: seg[s].append((cur[s][0],t[i])+cur[s][1])
        cur[s]=(t[i],st)
    for s,(a,st) in cur.items(): seg[s].append((a,t[-1])+st)
    byw=C.defaultdict(lambda:[0,0.0,C.Counter(),C.Counter(),C.Counter(),C.Counter()])
    import bisect
    starts={s:[q[0] for q in v] for s,v in seg.items()}
    def at(x):
        r=[]
        for s,v in seg.items():
            k=bisect.bisect_right(starts[s],x)-1
            if k>=0 and v[k][1]>=x and v[k][2]: r.append((s,v[k][3],v[k][4],v[k][5]))
        return r
    ex=C.defaultdict(list)
    for a,b,w,lr,o,_ in W:
        k=(w,lr); B=byw[k]; B[0]+=1; B[1]+=b-a; step=20.0; x=a+step/2
        while x<b:
            r=at(x); own=[q for q in r if q[1]==(2 if w==16 else w)]; job=[q for q in own if q[3]]
            B[2][len(job)]+=step; B[3][len({q[0] for q in r if q[3]})]+=step
            if len(job)==1: B[4][job[0][2]]+=step; B[5][tuple(sorted((q[1],q[2] if q[3] else 0) for q in r if q not in job))]+=step
            x+=step
        ex[k].append((b-a,a,b,o))
    for k,B in sorted(byw.items(),key=lambda q:-q[1][1])[:6]:
        T=sum(B[2].values()) or 1
        print('\nwait w%d lr %08X: %d waits, %.0f ms = %.2f ms per 25 ms'%(k[0],k[1],B[0],B[1]/1000,B[1]/1000/span*25))
        print('  lanes in a job of it :',' '.join('%d:%.0f%%'%(n,100*v/T) for n,v in sorted(B[2].items())))
        print('  lanes in any job     :',' '.join('%d:%.0f%%'%(n,100*v/T) for n,v in sorted(B[3].items())))
        print('  alone, which module  :',' '.join('%d:%.0f%%'%(n,100*v/T) for n,v in B[4].most_common(6)))
        print('  alone, others are in :',' | '.join('%s %.0f%%'%(' '.join('w%d/%d'%q for q in n) or 'nothing',100*v/T) for n,v in B[5].most_common(6)))
        for d,a,b,o in sorted(ex[k],reverse=True)[len(ex[k])//4:][:nex]:   # typical long ones
            print('  -- example %.0f us'%d)
            for s in sorted(seg):
                m=[]
                for q in seg[s]:
                    if q[1]<a or q[0]>b: continue
                    key=(q[3],q[4]) if q[2] and q[5] else ('idle' if not q[2] else 'pm w%d'%q[3])
                    if m and m[-1][2]==key: m[-1][1]=q[1]
                    else: m.append([q[0],q[1],key])
                m=[q for q in m if q[1]-q[0]>25]
                if m: print('     lane %d: '%s+' '.join('%.0f-%.0f:%s'%(max(q[0]-a,-999),min(q[1]-a,d+999),'w%d/%d'%q[2] if isinstance(q[2],tuple) else q[2]) for q in m)[:420])
            if o<len(L):
                h=L[o]; print('     header '+' '.join('%08X'%v for v in h[:32])); c=C.Counter(); out=[]
                for j in range(512):
                    x,y=int(h[32+2*j]),int(h[33+2*j])
                    if x==0 and y==0: break
                    out.append('J' if x==0x300001 else '%X,%X'%(x,y))
                s=[]; 
                for q in out:
                    if s and s[-1][0]==q: s[-1][1]+=1
                    else: s.append([q,1])
                print('     list '+' '.join(q if n==1 else '%dx%s'%(n,q) for q,n in s)[:700])
if __name__=='__main__': analyse(sys.argv[1],int(sys.argv[2]) if len(sys.argv)>2 else 2)
