# the inked controller: a height field lit from the upper right, cut into flat tones with hatching between them
import numpy as np, math
from PIL import Image, ImageDraw, ImageFilter, ImageChops
from art import noise, ss
W,H=300,190; INKc=(9,9,10)
HALF=[(0,-33),(18,-33),(32,-36),(44,-44),(62,-50),(82,-48),(97,-38),(106,-18),(114,10),(121,38),(121,57),(112,67),(101,64),(91,49),(80,31),(68,24),(55,28),(43,33),(30,34),(18,30),(10,22),(0,21)]
def spline(p,k=14):
    n=len(p); o=[]
    for i in range(n):
        a,b,c,d=[np.array(p[(i+q)%n],float) for q in (-1,0,1,2)]
        for t in np.arange(k)/k: o.append(tuple(.5*(2*b+(c-a)*t+(2*a-5*b+4*c-d)*t*t+(3*b-a-3*c+d)*t**3)))
    return o
def sprite(K=6):
    w,h=W*K,H*K; cx,cy=W/2,84
    X=lambda p:[((cx+x)*K,(cy+y)*K) for x,y in p]
    new=lambda:Image.new('L',(w,h),0)
    def poly(p): m=new(); ImageDraw.Draw(m).polygon(X(p),fill=255); return m
    def disc(x,y,r): m=new(); ImageDraw.Draw(m).ellipse([(cx+x-r)*K,(cy+y-r)*K,(cx+x+r)*K,(cy+y+r)*K],fill=255); return m
    f=lambda m:np.asarray(m,np.float32)/255
    def blur(m,r):     # in floating point: 8 bits leave steps that show up as noise in the light
        s=4; q=f(m).reshape(h//s,s,w//s,s).mean((1,3)); z=r*K/s; n=int(z*3)+1; g=np.exp(-.5*(np.arange(-n,n+1)/z)**2); g/=g.sum()
        q=np.apply_along_axis(lambda l:np.convolve(np.pad(l,n),g,'valid'),1,q); q=np.apply_along_axis(lambda l:np.convolve(np.pad(l,n),g,'valid'),0,q)
        return np.asarray(Image.fromarray(q.astype(np.float32)).resize((w,h),Image.BICUBIC))
    rgb=np.zeros((h,w,3),np.float32); A=np.zeros((h,w),np.float32)
    yy,xx=np.mgrid[0:h,0:w].astype(np.float32); u,v=xx/K,yy/K
    wob=noise(h,w,9*K,9*K,3)*2.2; ht=(((u*.80+v*.60)+wob)/2.5)%1; ht2=(((u*.80-v*.60)+wob)/2.5)%1
    L=np.array((.50,-.62,.60)); L/=np.linalg.norm(L)
    T=[np.array(c,np.float32) for c in (INKc,(46,25,16),(104,52,22),(190,104,32),(248,178,74))]
    def shade(hf,m,tones=T,k=16.,bias=0.):
        gy,gx=np.gradient(hf*k*K); n=np.sqrt(gx*gx+gy*gy+1); l=(-gx*L[0]-gy*L[1]+L[2])/n+bias
        th=(.20,.44,.72,.90); i=sum((l>t).astype(int) for t in th)
        for j,t in enumerate(th[:3]):           # hatching just above the two dark steps
            z=(l>t)&(l<t+(.13,.15,.08)[j]); line=(ht if j<2 else ht2)<np.clip((t+(.13,.15,.08)[j]-l)/.15,0,1)*.62; i=np.where(z&line,j,i)
        c=np.stack(tones)[i]; a=f(m)[...,None]; return c*a+rgb*(1-a)
    def ink(m,wd,off=(0,0)):   # outline, heavier away from the light
        nonlocal rgb,A
        big=f(m.filter(ImageFilter.MaxFilter(2*int(wd*K/2)+1))); s=ImageChops.offset(m.filter(ImageFilter.MaxFilter(2*int(wd*K/2)+1)),int(off[0]*K),int(off[1]*K)); a=np.maximum(big,f(s))
        rgb=rgb*(1-a[...,None])+np.array(INKc,np.float32)*a[...,None]; A=np.maximum(A,a)
    body=poly(spline(HALF+[(-x,y) for x,y in HALF[::-1]][1:-1]))
    # shoulder buttons behind the body
    for sg in (-1,1):
        for p,k in (([(48,-42),(52,-58),(60,-62),(80,-61),(90,-55),(95,-38)],9),([(46,-40),(49,-51),(57,-54),(84,-52),(93,-46),(98,-32)],8)):
            m=poly(spline([(sg*x,y) for x,y in p],8)); ink(m,2.0,(-.6,.6)); rgb=shade(blur(m,2.2)*.8+blur(m,5)*.6,m,k=k)
    ink(body,2.6,(-1.3,1.5))
    hf=blur(body,2.2)*.35+blur(body,6)*.7+blur(body,13)*1.2
    for sg in (-1,1): hf=hf+blur(disc(sg*74,-13,26),1.6)*.10+blur(disc(sg*33,13,17.5),1.5)*.12
    # finger grips fall away towards the ends
    rgb=shade(hf,body,k=15)
    def ring(x,y,r,wd=.9):
        nonlocal rgb
        a=ss(wd*.5+.25,wd*.5-.25,np.abs(np.hypot(u-cx-x,v-cy-y)-r))[...,None]*f(body)[...,None]; rgb=rgb*(1-a)+np.array(INKc,np.float32)*a
    for sg in (-1,1): ring(sg*74,-13,26.5,1.0)
    # sticks
    dark=[np.array(c,np.float32) for c in (INKc,(24,17,15),(52,31,22),(112,64,30),(236,160,62))]
    for sg in (-1,1):
        x=sg*33; m=disc(x,13,16.6); ink(m,1.0); rgb=shade(1-blur(m,3),m,T,k=8,bias=-.32)
        m=disc(x+.8,11.4,12.6); ink(m,1.2,(-1.2,1.6)); d=np.hypot(u-cx-x-.8,v-cy-11.4)/12.6
        rgb=shade(np.where(d<.70,.25+.35*d*d,.42*np.clip(1-((d-.84)/.17)**2,0,1)+.12).astype(np.float32),m,dark,k=11)
        a=((np.abs(d-.93)<.05)&((np.arctan2(v-cy-11.4,u-cx-x)*14/math.pi)%1<.45))[...,None]; rgb=np.where(a,np.array(INKc,np.float32),rgb)
    # direction buttons: four separate keys
    for ax,ay in ((0,-1),(1,0),(0,1),(-1,0)):
        q=[(-4.6,-17),(4.6,-17),(4.6,-8.4),(0,-3.4),(-4.6,-8.4)]
        p=[(-74+(-ay*a if ax==0 else 0)+(ax*-b if ax else 0),-13+(-ay*b if ax==0 else 0)+(a if ax else 0)) for a,b in q]
        m=poly(p); ink(m,1.5,(-.5,.7)); rgb=shade(blur(m,1.1),m,dark,k=5,bias=.05)
    # four buttons, each with a painted sign: bolt, skull, shockwave, blast
    def sign(kind,x,y,r):
        m=new(); d=ImageDraw.Draw(m); P=lambda p:[((cx+x+a*r)*K,(cy+y+b*r)*K) for a,b in p]; el=lambda a,b,q,c,z=None:d.ellipse(P([(a-q,b-(z or q)),(a+q,b+(z or q))]),fill=c)
        if kind=='bolt': d.polygon(P([(.30,-1),(-.62,.16),(-.08,.16),(-.34,1),(.64,-.26),(.08,-.26)]),fill=255)
        if kind=='skull':
            el(0,-.22,.80,255,.70); d.rounded_rectangle(P([(-.46,.10),(.46,.88)]),radius=.12*r*K,fill=255)
            for q in (-1,1): el(q*.35,-.12,.25,0)
            d.polygon(P([(0,.12),(-.12,.36),(.12,.36)]),fill=0)
            for q in (-.2,.0,.2): d.line(P([(q,.58),(q,.95)]),fill=0,width=max(1,int(.09*r*K)))
        if kind=='bomb':
            el(-.16,.26,.70,255); d.polygon(P([(.12,-.52),(.50,-.16),(.68,-.34),(.30,-.70)]),fill=255)
            d.arc(P([(.30,-1.02),(.98,-.34)]),185,300,fill=255,width=int(.17*r*K)); el(.98,-.86,.20,255); el(-.40,.02,.17,0)
        if kind=='blast':
            z=[]
            for n in range(16):
                a=n/16*2*math.pi-.35; q=(1.05,.86,1.0,.80,1.08,.9,.98,.84)[n//2] if n%2==0 else .50; z.append((math.cos(a)*q,math.sin(a)*q))
            d.polygon(P(z),fill=255); el(0,0,.24,0)
        return m
    for (dx,dy),kind,c in (((0,-14),'bolt',(120,206,240)),((14,0),'skull',(255,96,72)),((0,14),'bomb',(120,206,240)),((-14,0),'blast',(242,168,29))):
        m=disc(74+dx,-13+dy,7.9); ink(m,1.3,(-.5,.8)); rgb=shade(blur(m,1.8),m,dark,k=7,bias=-.18)
        a=f(sign(kind,74+dx,-13+dy,5.5))[...,None]; rgb=rgb*(1-a)+np.array(c,np.float32)*a
    # middle: two small keys and a bolt
    for p in ([(-17,-12),(-9,-12),(-9,-8),(-17,-8)],[(9,-13),(17,-10),(9,-7)]):
        m=poly(p); ink(m,.9); rgb=shade(blur(m,.8),m,dark,k=4)
    m=poly([(2.6,-9),(-4.2,2.4),(-.6,2.4),(-2.8,11),(4.6,-1),(.9,-1)]); ink(m,1.6); a=f(m)[...,None]; rgb=rgb*(1-a)+np.array((255,206,96),np.float32)*a
    # seam and screws
    for sg in (-1,1):
        for x,y in ((sg*108,42),): ring(x,y,2.2,.8)
    # bright rim on the lit side
    e=f(body)-f(ImageChops.offset(body.filter(ImageFilter.MinFilter(3)),int(-1.0*K),int(1.2*K))); e=np.clip(e,0,1)*ss(cy-60,cy-30,-v+2*cy-60+10)*0
    A=np.maximum(A,f(body)); return Image.fromarray(np.dstack([np.clip(rgb,0,255),A*255]).astype(np.uint8),'RGBA')
if __name__=='__main__':
    s=sprite(); b=Image.new('RGBA',s.size,(120,60,24,255)); b.alpha_composite(s); b.convert('RGB').resize((1200,760),Image.LANCZOS).save('art/t.png')
