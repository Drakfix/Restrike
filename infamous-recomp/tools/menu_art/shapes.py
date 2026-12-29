# more inked things: an old television, spray cans, comic pages. Same light and hatching as gamepad.py.
import numpy as np, math, random
from PIL import Image, ImageDraw, ImageFilter, ImageChops
from art import noise, ss, bolt, Pen, BLUE
from gamepad import spline
INKc=(9,9,10)
WARMT=(INKc,(46,25,16),(104,52,22),(190,104,32),(248,178,74)); DARKT=(INKc,(24,17,15),(52,31,22),(112,64,30),(236,160,62)); BONET=(INKc,(66,58,52),(128,116,104),(196,186,172),(242,238,230))
BLUET=(INKc,(12,36,56),(24,82,120),(70,160,214),(176,230,255)); REDT=(INKc,(58,14,14),(130,32,26),(226,78,58),(255,170,140))
class Ink:
    def __init__(s,W,H,K,cx,cy):
        s.W,s.H,s.K,s.cx,s.cy=W,H,K,cx,cy; s.w,s.h=W*K,H*K; s.rgb=np.zeros((s.h,s.w,3),np.float32); s.A=np.zeros((s.h,s.w),np.float32)
        yy,xx=np.mgrid[0:s.h,0:s.w].astype(np.float32); s.u,s.v=xx/K-cx,yy/K-cy; wob=noise(s.h,s.w,9*K,9*K,3)*2.2
        s.ht=(((s.u*.80+s.v*.60)+wob)/2.5)%1; s.ht2=(((s.u*.80-s.v*.60)+wob)/2.5)%1; L=np.array((.50,-.62,.60)); s.L=L/np.linalg.norm(L)
    def X(s,p): return [((s.cx+x)*s.K,(s.cy+y)*s.K) for x,y in p]
    def poly(s,p): m=Image.new('L',(s.w,s.h),0); ImageDraw.Draw(m).polygon(s.X(p),fill=255); return m
    def disc(s,x,y,r,ry=None): ry=ry or r; m=Image.new('L',(s.w,s.h),0); ImageDraw.Draw(m).ellipse(sum(map(list,s.X([(x-r,y-ry),(x+r,y+ry)])),[]),fill=255); return m
    def rr(s,x0,y0,x1,y1,r): m=Image.new('L',(s.w,s.h),0); ImageDraw.Draw(m).rounded_rectangle(sum(map(list,s.X([(x0,y0),(x1,y1)])),[]),radius=r*s.K,fill=255); return m
    f=staticmethod(lambda m:np.asarray(m,np.float32)/255)
    def blur(s,m,r):
        q=4; a=s.f(m).reshape(s.h//q,q,s.w//q,q).mean((1,3)); z=r*s.K/q; n=int(z*3)+1; g=np.exp(-.5*(np.arange(-n,n+1)/z)**2); g/=g.sum()
        for ax in (1,0): a=np.apply_along_axis(lambda l:np.convolve(np.pad(l,n),g,'valid'),ax,a)
        return np.asarray(Image.fromarray(a.astype(np.float32)).resize((s.w,s.h),Image.BICUBIC))
    def shade(s,hf,m,tones,k=12.,bias=0.):
        gy,gx=np.gradient(hf*k*s.K); n=np.sqrt(gx*gx+gy*gy+1); l=(-gx*s.L[0]-gy*s.L[1]+s.L[2])/n+bias; th=(.20,.44,.72,.90); w=(.13,.15,.08); i=sum((l>t).astype(int) for t in th)
        for j in range(3): z=(l>th[j])&(l<th[j]+w[j]); i=np.where(z&((s.ht if j<2 else s.ht2)<np.clip((th[j]+w[j]-l)/.15,0,1)*.62),j,i)
        a=s.f(m)[...,None]; s.rgb=np.array(tones,np.float32)[i]*a+s.rgb*(1-a)
    def ink(s,m,wd,off=(0,0)):
        b=m.filter(ImageFilter.MaxFilter(2*int(wd*s.K/2)+1)); a=np.maximum(s.f(b),s.f(ImageChops.offset(b,int(off[0]*s.K),int(off[1]*s.K)))); s.fill(a,INKc); s.A=np.maximum(s.A,a)
    def fill(s,a,c): a=(s.f(a) if isinstance(a,Image.Image) else a)[...,None]; s.rgb=s.rgb*(1-a)+np.array(c,np.float32)*a
    def show(s,m): s.A=np.maximum(s.A,s.f(m))
    def out(s): return Image.fromarray(np.dstack([np.clip(s.rgb,0,255),s.A*255]).astype(np.uint8),'RGBA')
def tv(K=8):
    s=Ink(200,150,K,100,86); im0=Image.new('RGBA',(s.w,s.h)); 
    for x0,y0,x1,y1 in ((-6,-46,-46,-82),(4,-46,38,-80)):
        L=math.hypot(x1-x0,y1-y0); nx,ny=-(y1-y0)/L,(x1-x0)/L; m=s.poly([(x0+nx*1.3,y0+ny*1.3),(x1+nx*.7,y1+ny*.7),(x1-nx*.7,y1-ny*.7),(x0-nx*1.3,y0-ny*1.3)]); s.ink(m,1.5); s.fill(m,(190,104,32)); m=s.disc(x1,y1,2.6); s.ink(m,1.3); s.shade(s.blur(m,.9),m,WARMT,5)
    m=s.disc(-1,-45,15,8); s.ink(m,1.6); s.shade(s.blur(m,2.5),m,DARKT,9)
    for sg in (-1,1): m=s.poly([(sg*50,40),(sg*60,40),(sg*70,60),(sg*65,60)]); s.ink(m,1.6); s.shade(s.blur(m,1.6),m,DARKT,6)
    b=s.poly(spline([(-76,-36),(-40,-41),(0,-42),(40,-41),(76,-36),(80,0),(76,40),(40,44),(0,45),(-40,44),(-76,40),(-80,0)],10)); s.ink(b,2.8,(-1.4,1.6)); s.shade(s.blur(b,2)*.5+s.blur(b,7)*1.1,b,WARMT,13)
    p=s.poly(spline([(-66,-29),(-12,-33),(32,-29),(37,2),(32,34),(-12,38),(-66,34),(-71,2)],10)); s.ink(p,1.4); s.shade(1-s.blur(p,3),p,DARKT,9,-.2)
    c=spline([(-60,-23),(-14,-27),(26,-23),(30,2),(26,28),(-14,32),(-60,28),(-64,2)],10); m=s.poly(c); s.ink(m,1.8)
    d=np.hypot((s.u+17)/50,(s.v-2)/32); t=np.clip(1.12-d*.85+noise(s.h,s.w,3*K,60*K,4)*.12,0,1); i=np.clip((t*4.2).astype(int),0,4); r=np.array(((10,30,48),(18,62,92),(44,128,176),(108,196,236),(190,236,255)),np.float32)[i]; r=np.where(((s.v/2.1)%1<.34)[...,None],r*.62,r); a=s.f(m)[...,None]; s.rgb=s.rgb*(1-a)+r*a
    q=lambda z,o=0:[(-17+x*z+o,2+y*z) for x,y in ((.30,-1),(-.62,.16),(-.08,.16),(-.34,1),(.64,-.26),(.08,-.26))]; m2=s.poly(q(23)); s.ink(m2,3.0,(-1,1)); s.fill(m2,(255,206,96))
    gl=s.poly([(6,-24),(20,-23),(2,29),(-8,30)]); s.rgb=np.where((s.f(gl)*s.f(m)>.5)[...,None]&(s.f(m2)<.5)[...,None],np.minimum(255,s.rgb*1.15+18),s.rgb)
    for y in (-20,2): m=s.disc(57,y,9); s.ink(m,1.6,(-.6,.8)); s.shade(s.blur(m,2),m,DARKT,9); m=s.poly([(55.6,y-7),(58.4,y-7),(58.4,y+1),(55.6,y+1)]); s.fill(m,(248,178,74))
    for y in range(18,36,4): m=s.rr(47,y,67,y+1.7,.8); s.fill(m,INKc)
    s.show(b); return s.out()
def can(tones,K=8,nozzle=WARMT):
    s=Ink(80,150,K,40,82)
    m=s.rr(-5,-66,6,-54,2); s.ink(m,1.6); s.shade(s.blur(m,2),m,nozzle,8); s.fill(s.disc(-3.4,-61,1.3),INKc)
    d=s.poly(spline([(-9,-54),(9,-54),(18,-46),(20,-38),(-20,-38),(-18,-46)],8)); s.ink(d,2,(-.8,1)); s.shade(s.blur(d,3),d,BONET,11)
    m=s.rr(-22,-41,22,-35,2.6); s.ink(m,1.8,(-1,1)); s.shade(s.blur(m,2.2),m,BONET,8)
    b=s.rr(-21,-36,21,58,4); s.ink(b,2.4,(-1.4,1.6)); cyl=np.sqrt(np.clip(1-(s.u/21.8)**2,0,1))*1.5+s.blur(b,2)*.2; s.shade(cyl,b,tones,12)
    lab=s.f(b)*(np.abs(s.v-10-.004*s.u**2)<19); z=Image.fromarray((lab*255).astype(np.uint8)); s.shade(cyl,z,BONET,12,-.06)
    for y in (-9,29): s.fill(s.f(b)*(np.abs(s.v-y-.004*s.u**2)<.8),INKc)
    sk=lambda a,e:(a*13,10+e*13)
    m=s.poly([sk(*p) for p in ((.30,-1.1),(-.62,.16),(-.08,.16),(-.34,1.1),(.64,-.26),(.08,-.26))]); s.fill(m,INKc)
    m=s.rr(-22,55,22,61,2.6); s.ink(m,1.8,(-1,1)); s.shade(s.blur(m,2.2),m,BONET,8); s.show(b); return s.out()
def page(imgs,K=8,seed=1):
    """one comic page: four panels cut from our own drawings"""
    W,H=112,150; w,h=W*K,H*K; r=random.Random(seed); im=Image.new('RGBA',(w,h)); d=ImageDraw.Draw(im); R=lambda a:[int(q*K) for q in a]
    d.rectangle(R((8,8,104,142)),fill=INKc+(255,)); d.rectangle(R((10,10,102,140)),fill=(226,218,200,255))
    for (x0,y0,x1,y1),src in zip(((15,15,97,58),(15,62,53,98),(57,62,97,98),(15,102,97,135)),imgs):
        s=src.convert('RGB'); a=(x1-x0)/(y1-y0); H0=s.height; W0=int(H0*a); x=int((s.width-W0)*(.72 if W0<s.width else 0)); q=s.crop((max(x,0),0,max(x,0)+min(W0,s.width),H0)).resize((int((x1-x0)*K),int((y1-y0)*K)),Image.LANCZOS)
        d.rectangle(R((x0-1,y0-1,x1+1,y1+1)),fill=INKc+(255,)); im.paste(q,(int(x0*K),int(y0*K)))
    return im
