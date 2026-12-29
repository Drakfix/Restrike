# original artwork for the menus: ink, paint and an inked skyline. No game pictures are used.
import numpy as np, random, math
from PIL import Image, ImageDraw, ImageFilter
BONE=(237,235,230); AMB=(242,168,29); INK=(9,9,10); BLUE=(150,215,255)
def noise(h,w,cy,cx,seed):
    r=np.random.default_rng(seed); a=r.random((max(2,int(h/cy)+2),max(2,int(w/cx)+2)),dtype=np.float32)
    return np.asarray(Image.fromarray(a).resize((w,h),Image.BICUBIC))
def ss(a,b,x): t=np.clip((x-a)/(b-a),0,1); return t*t*(3-2*t)
def splat(d,x,y,n,rng,K,spread,big=3.2,ang=0.0):
    for _ in range(n):
        q=rng.random(); a=rng.gauss(ang,.55); r=spread*q**1.4; s=big*(1-q)**1.5*rng.random()+.35
        px,py=x+math.cos(a)*r,y+math.sin(a)*r; l=s*(1+rng.random()*1.6)
        d.ellipse([(px-l)*K,(py-s)*K,(px+l)*K,(py+s)*K],fill=255)
def blot(d,x,y,r,rng,K,rays=9):
    """an ink drop that burst: a wobbly body, a few arms, drops flying off to the right"""
    pts=[]; n=64; ph=[rng.random()*6.3 for _ in range(4)]
    for i in range(n):
        a=i/n*2*math.pi; q=r*(1+.10*math.sin(3*a+ph[0])+.08*math.sin(5*a+ph[1])+.05*math.sin(9*a+ph[2])); pts.append(((x+math.cos(a)*q)*K,(y+math.sin(a)*q)*K))
    d.polygon(pts,fill=255)
    for _ in range(rays):
        a=rng.gauss(0,.75); L=r*rng.uniform(1.25,2.3); wd=r*rng.uniform(.08,.2); ex,ey=x+math.cos(a)*L,y+math.sin(a)*L; nx,ny=-math.sin(a),math.cos(a); b=r*.8
        d.polygon([((x+math.cos(a)*b+nx*wd*1.7)*K,(y+math.sin(a)*b+ny*wd*1.7)*K),((ex+nx*wd*.35)*K,(ey+ny*wd*.35)*K),((ex-nx*wd*.35)*K,(ey-ny*wd*.35)*K),((x+math.cos(a)*b-nx*wd*1.7)*K,(y+math.sin(a)*b-ny*wd*1.7)*K)],fill=255)
        q=wd*rng.uniform(.6,1.2); d.ellipse([(ex-q)*K,(ey-q)*K,(ex+q)*K,(ey+q)*K],fill=255)
        for _ in range(2):
            f=rng.uniform(1.15,1.9); q=wd*rng.uniform(.25,.7); px,py=x+math.cos(a)*L*f,y+math.sin(a)*L*f; d.ellipse([(px-q)*K,(py-q)*K,(px+q)*K,(py+q)*K],fill=255)
def panel(W,H,solid,reach,seed,out,K=2,strokes=None):
    """black ink in broad strokes from the left; everything left of 'solid' is fully covered"""
    rng=random.Random(seed); w,h=W*K,H*K; yy,xx=np.mgrid[0:h,0:w].astype(np.float32); A=np.zeros((h,w),np.float32); u=xx/K
    y=-46; n=0
    while y<H+20:
        th=rng.uniform(96,150); end=solid+(.35 if n%2 else .8)*reach+rng.uniform(-.15,.2)*reach; tilt=-rng.uniform(.05,.10); cy=y+th/2; n+=1
        v=yy/K-(cy+tilt*(u-solid)); k=rng.randrange(1<<30)
        # noise that follows the stroke
        def nv(cy_,k_): 
            a=noise(h+400,60,cy_*K,30,k_)[:,30]; return np.interp((v+th)*K,np.arange(len(a)),a).astype(np.float32)
        b1=nv(9,k); b2=nv(3.2,k+1); sh=np.clip(1-(np.abs(v)/(th/2))**3,0,1)
        e=end-(1-sh)*reach*.38+(b1-.5)*62+(b2-.5)*30
        a=ss(-1.2,1.2,e-u)*ss(-1,1,th/2-np.abs(v))
        dry=ss(solid+4,end,u); a*=1-ss(.0,.10,dry*.80-b2*.75-b1*.35+.10)          # hard gaps between the bristles
        A=np.maximum(A,a); y+=th*.62
    e=solid+(noise(h,60,26*K,30,seed+77)[:,30][:,None]-.5)*22; A=np.maximum(A,ss(-1.2,1.2,e-u))
    sp=Image.new('L',(w*2,h*2),0); d=ImageDraw.Draw(sp)
    for yy_ in (.16,.44,.63,.90): blot(d,solid+rng.uniform(.45,.8)*reach,H*yy_+rng.uniform(-20,20),rng.uniform(6,14),rng,K*2)
    for _ in range(7): splat(d,solid+rng.uniform(.4,.9)*reach,rng.uniform(0,H),rng.randint(5,13),rng,K*2,rng.uniform(40,90),2.6)
    A=np.maximum(A,np.asarray(sp.resize((w,h),Image.LANCZOS),np.float32)/255)
    tone=noise(h,w,4*K,240*K,seed+5)*.6+noise(h,w,60*K,260*K,seed+6)*.6
    g=(tone-.6)*11; rgb=np.stack([np.clip(c+g,3,40) for c in INK],-1)
    o=np.dstack([rgb,A*255*.985]).astype(np.uint8); Image.fromarray(o,'RGBA').save(out)
def stroke(W,H,col,seed,out,K=4,dryfrom=.62,sk=.0):
    """one loaded brush stroke, left to right"""
    w,h=W*K,H*K; yy,xx=np.mgrid[0:h,0:w].astype(np.float32); u=xx/K; v=yy/K
    f=noise(h,w,1.3*K,120*K,seed); m=noise(h,w,5*K,150*K,seed+1); b=noise(h,w,30*K,26*K,seed+2); b2=noise(h,w,30*K,30*K,seed+3)
    top=1.5+b*3.2; bot=H-1.5-b2*3.4; e=W-4-(m*.55+f*.45)*W*.13; s=3+(m*.6+f*.4)*9
    a=ss(-.6,.6,v-top)*ss(-.6,.6,bot-v)*ss(-1.5,1.5,e-u)*ss(-1,1,u-s)
    a*=1-ss(W*dryfrom,W,u)*ss(.5,.72,f*.7+m*.4)*.9
    g=(noise(h,w,2*K,140*K,seed+4)-.5)*34
    rgb=np.stack([np.clip(c+g*(.6+.4*(c/255)),0,255) for c in col],-1); Image.fromarray(np.dstack([rgb,a*255]).astype(np.uint8),'RGBA').save(out)
class Pen:
    def __init__(s,img,K,seed): s.d=ImageDraw.Draw(img); s.K=K; s.r=random.Random(seed)
    def line(s,pts,wd,c,j=.35):
        K=s.K
        for (x0,y0),(x1,y1) in zip(pts,pts[1:]):
            L=math.hypot(x1-x0,y1-y0); n=max(2,int(L/5)); ph=s.r.random()*6; P=[]
            for i in range(n+1):
                t=i/n; q=math.sin(t*3.1+ph)*j+s.r.uniform(-j,j)*.45; nx,ny=-(y1-y0)/(L+.01),(x1-x0)/(L+.01)
                P.append((x0+(x1-x0)*t+nx*q,y0+(y1-y0)*t+ny*q,wd*(.65+.5*math.sin(t*math.pi))*s.r.uniform(.85,1.15)))
            for a,b in zip(P,P[1:]):
                s.d.line([a[0]*K,a[1]*K,b[0]*K,b[1]*K],fill=c,width=max(1,int((a[2]+b[2])/2*K)))
                q=a[2]/2*K; s.d.ellipse([a[0]*K-q,a[1]*K-q,a[0]*K+q,a[1]*K+q],fill=c)
    def poly(s,p,c): s.d.polygon([(x*s.K,y*s.K) for x,y in p],fill=c)
    def hatch(s,x0,y0,x1,y1,step,wd,c,sl=.6):
        y=y0-(x1-x0)*sl
        while y<y1:
            a=(x0,y+(x1-x0)*sl); b=(x1,y)
            if a[1]>y0 and b[1]<y1:
                if a[1]>y1: a=(x0+(a[1]-y1)/sl,y1)
                if b[1]<y0: b=(x1-(y0-b[1])/sl,y0)
                s.line([a,b],wd,c,.25)
            y+=step*s.r.uniform(.75,1.3)
def bolt(rng,x0,y0,x1,y1,dev,n=6):
    p=[(x0,y0),(x1,y1)]
    for _ in range(n):
        q=[p[0]]
        for a,b in zip(p,p[1:]): q+=[((a[0]+b[0])/2+rng.uniform(-dev,dev),(a[1]+b[1])/2+rng.uniform(-dev,dev)*.35),b]
        p=q; dev*=.52
    return p
WARM=((9,9,10),(92,38,14),(214,118,22),(255,214,120)); STORM=((9,9,10),(16,38,58),(38,92,128),(150,215,245))
def city(W,H,out,seed=7,K=6,pal=WARM,scene='city'):
    rng=random.Random(seed); w,h=W*K,H*K; q=2; yy,xx=np.mgrid[0:h//q,0:w//q].astype(np.float32); u=xx*q/K; v=yy*q/K
    # painted sky: amber wash, stronger to the right, brush marks and halftone
    sun=np.exp(-(((u-W*.74)/(W*.27))**2+((v-H*.80)/(H*.62))**2)); br=noise(h//q,w//q,3*K/q,90*K/q,seed)*.6+noise(h//q,w//q,16*K/q,130*K/q,seed+1)*.7
    t=np.clip(sun*(.55+br*.75),0,1)
    lv=np.floor(t*5+br*.7)/5                             # flat steps like cut paint
    c0,c1,c2,c3=[np.array(c,np.float32) for c in pal]
    lv=np.clip(lv,0,1)[...,None]; rgb=np.where(lv<.4,c0+(c1-c0)*lv/.4,np.where(lv<.75,c1+(c2-c1)*(lv-.4)/.35,c2+(c3-c2)*(lv-.75)/.25))
    p=3.4; ca,sa=math.cos(.5),math.sin(.5); hx=((u*ca+v*sa)/p)%1-.5; hy=((-u*sa+v*ca)/p)%1-.5; dot=np.hypot(hx,hy)<.46*np.sqrt(np.clip(.95-t*1.5,0,1))
    rgb=np.where((dot&(t>.10))[...,None],rgb*.42,rgb)
    im=Image.fromarray(np.clip(rgb,0,255).astype(np.uint8)).resize((w,h),Image.LANCZOS); P=Pen(im,K,seed)
    # far buildings, flat
    x=-10
    while x<W+10:
        bw=rng.uniform(16,38); top=H*rng.uniform(.38,.66); c=((74,33,15) if W*.42<x<W*.98 else (26,16,12)) if pal is WARM else ((15,33,48) if W*.42<x<W*.98 else (13,18,24)); P.poly([(x,H),(x,top),(x+bw*.8,top-rng.uniform(0,4)),(x+bw*.8,H)],c)
        if rng.random()<.35: P.line([(x+bw*.4,top),(x+bw*.4,top-rng.uniform(10,24))],.7,c)
        x+=bw
    if scene=='city':
        # lightning behind the front row
        lx=W*.60; main=bolt(rng,lx-34,-6,lx+8,H*.72,30)
        gl=Image.new('L',im.size,0); g=ImageDraw.Draw(gl); g.line([(a*K,b*K) for a,b in main],fill=255,width=7*K)
        gl=gl.resize((w//4,h//4)).filter(ImageFilter.GaussianBlur(5*K/4)).resize((w,h)); im.paste(Image.new('RGB',im.size,(92,187,255)),(0,0),gl.point(lambda z:int(z*.55))); P=Pen(im,K,seed+1)
        for i in (12,22,34,44):
            a=main[min(i,len(main)-2)]; s=rng.choice((-1,1)); P.line(bolt(rng,a[0],a[1],a[0]+s*rng.uniform(22,50),a[1]+rng.uniform(16,38),9,4),.7,BLUE,.1)
        P.line(main,3.0,BLUE,.1); P.line(main,1.7,(255,255,255),.1)
        # front row: lit left/right side, shadow side in ink
        spec=[(-8,44,.70),(34,30,.56),(66,46,.74),(110,34,.60),(146,52,.78),(196,30,.52),(228,44,.70),(270,40,.60),(312,30,.74),(368,42,.50),(412,54,.68),(464,34,.42),(500,48,.62),(548,40,.52),(590,46,.68),(636,60,.58)]
        for i,(bx,bw,tp) in enumerate(spec):
            bx*=W/690; bw*=W/690; top=H*tp; warm=W*.38<bx; side=bw*.34; lit=bx<W*.70
            face=(58,30,17) if warm else (24,19,17); hi=(238,158,44) if warm else (92,66,38)
            sx=(bx+bw-side) if not lit else bx+0
            P.poly([(bx,H),(bx,top),(bx+bw,top),(bx+bw,H)],face)
            # shadow side away from the sun
            if lit: P.poly([(bx,H),(bx,top),(bx+side,top+3),(bx+side,H)],INK); P.hatch(bx+side,top+2,bx+side+bw*.22,H,4.2,.8,INK); fx0,fx1=bx+side+bw*.08,bx+bw-2
            else: P.poly([(bx+bw-side,H),(bx+bw-side,top+3),(bx+bw,top),(bx+bw,H)],INK); P.hatch(bx+bw-side-bw*.22,top+2,bx+bw-side,H,4.2,.8,INK,-.0+.6); fx0,fx1=bx+2,bx+bw-side-bw*.06
            # windows
            yy0=top+7; ww=3.0
            while yy0<H:
                xx0=fx0+2
                while xx0<fx1-ww:
                    r=rng.random(); c=(255,205,110) if r<(.22 if warm else .10) else INK
                    if r<.9: P.poly([(xx0,yy0),(xx0+ww,yy0+rng.uniform(-.3,.3)),(xx0+ww,yy0+4.4),(xx0,yy0+4.4)],c)
                    xx0+=5.6
                yy0+=8.2
            # cornice, rim of light, outline
            P.poly([(bx-1.6,top+2.6),(bx-1.6,top-1.4),(bx+bw+1.6,top-1.4),(bx+bw+1.6,top+2.6)],INK)
            P.line([(bx-1.4,top-1.6),(bx+bw+1.4,top-1.6)],.9,hi)
            e=bx+bw if lit else bx; P.line([(e,top),(e,H)],1.0,hi); P.line([(bx if lit else bx+bw,top),(bx if lit else bx+bw,H)],1.1,INK)
            k=i%4; m=bx+bw*.5
            if k==1:   # water tower
                for q0 in (-6,6): P.line([(m+q0,top-1),(m+q0*.8,top-13)],1.1,INK)
                P.line([(m-6,top-2),(m+5,top-12)],.7,INK); P.line([(m+6,top-2),(m-5,top-12)],.7,INK)
                P.poly([(m-7,top-12),(m-6.4,top-25),(m+6.4,top-25),(m+7,top-12)],INK); P.poly([(m-8,top-24.5),(m,top-32),(m+8,top-24.5)],INK)
                s=1 if lit else -1; P.line([(m+s*6.6,top-12),(m+s*6,top-24)],.9,hi); P.line([(m+s*7.6,top-25),(m,top-32)],.9,hi)
                for z in (-3,0,3): P.line([(m+z,top-13),(m+z,top-24)],.35,(70,42,22))
            elif k==3: # antenna mast
                mh=rng.uniform(34,48); P.line([(m-4,top-1),(m,top-mh)],.9,INK); P.line([(m+4,top-1),(m,top-mh)],.9,INK)
                for z in range(5): f=z/5; P.line([(m-4*(1-f),top-1-mh*f),(m+4*(1-f-.2),top-1-mh*(f+.2))],.6,INK)
                if bx>W*.4: P.d.ellipse([(m-1.3)*K,(top-mh-1.3)*K,(m+1.3)*K,(top-mh+1.3)*K],fill=(255,80,64))
            elif k==2: # hut and vents
                P.poly([(m-8,top),(m-8,top-8),(m+3,top-8),(m+3,top)],INK); P.line([(m-8,top-8.4),(m+3,top-8.4)],.8,hi); P.line([(m+8,top),(m+8,top-6)],1.8,INK)
        # wires
        for a,b,s in ((60,250,9),(230,390,12),(380,520,10),(505,640,12)):
            ya,yb=H*rng.uniform(.5,.6),H*rng.uniform(.5,.6); L=[(a+(b-a)*t/12,ya+(yb-ya)*t/12+s*4*(t/12)*(1-t/12)) for t in range(13)]; P.line(L,.55,INK,.05)
    elif scene!='pylons': dict(pad=pad,tv=tvs,pages=pages,cans=cans)[scene](im,K,W,H,rng,seed)
    else: pylons(im,K,W,H,rng,seed)
    # alpha: painted bottom edge
    im=im.resize((w//2,h//2),Image.LANCZOS); hh,wwi=h//2,w//2; Y,X=np.mgrid[0:hh,0:wwi].astype(np.float32); k=K/2
    e=H-10+(noise(hh,wwi,40*k,14*k,seed+9)-.5)*13+(noise(hh,wwi,40*k,2.4*k,seed+8)-.5)*8
    a=ss(-1,1,e-Y/k); g=noise(hh,wwi,1.2,1.2,3)*.10+.95
    o=np.asarray(im,np.float32)*g[...,None]; Image.fromarray(np.dstack([np.clip(o,0,255),a*255]).astype(np.uint8),'RGBA').save(out)
def glow(im,K,paths,r=5,s=.55,col=(92,187,255)):
    w,h=im.size; gl=Image.new('L',im.size,0); g=ImageDraw.Draw(gl)
    for p in paths: g.line([(a*K,b*K) for a,b in p],fill=255,width=int(7*K))
    gl=gl.resize((w//4,h//4)).filter(ImageFilter.GaussianBlur(r*K/4)).resize((w,h)); im.paste(Image.new('RGB',im.size,col),(0,0),gl.point(lambda z:int(z*s)))
def arc(P,rng,a,b,dev,wd=2.4,br=3):
    m=bolt(rng,*a,*b,dev)
    for _ in range(br):
        q=m[rng.randrange(6,len(m)-6)]; P.line(bolt(rng,q[0],q[1],q[0]+rng.uniform(-26,26),q[1]+rng.uniform(8,28),7,4),.7,BLUE,.1)
    P.line(m,wd,BLUE,.1); P.line(m,wd*.55,(255,255,255),.1); return m
def pylons(im,K,W,H,rng,seed):
    """power lines in a storm, one of them struck"""
    HI=(120,190,225); X=W*.73; T=[(W*.17,H*.36,.62,(34,56,72)),(W*.43,H*.24,.82,(52,92,116)),(X,H*.06,1.18,HI)]; tips=[]
    m=[(X+40,-6),(X,H*.07)]; glow(im,K,[m,[(X,H*.07),(X,H*.5)]],7,.5); P=Pen(im,K,seed+2)
    for cx,top,s,hi in T:
        base=H+4; hw=21*s; nk=5*s; waist=top+34*s
        L=lambda y: hw+(nk-hw)*(base-y)/(base-waist) if y>waist else nk
        def both(p,wd): 
            P.line([(x+wd*.55,y) for x,y in p],wd*.55,hi); P.line(p,wd,INK)
        for sg in (-1,1): both([(cx+sg*hw,base),(cx+sg*nk,waist),(cx+sg*nk*.8,top+8*s),(cx,top)],2.0*s)
        ys=[waist]; 
        while ys[-1]<base-6: ys.append(ys[-1]+(12+len(ys)*2.6)*s)
        for y0,y1 in zip(ys,ys[1:]):
            y1=min(y1,base); both([(cx-L(y0),y0),(cx+L(y1),y1)],1.05*s); both([(cx+L(y0),y0),(cx-L(y1),y1)],1.05*s); P.line([(cx-L(y1),y1),(cx+L(y1),y1)],.9*s,INK)
        row=[]
        for f,aw in ((10,30),(22,38),(34,30)):
            y=top+f*s; 
            for sg in (-1,1):
                both([(cx+sg*nk*.8,y),(cx+sg*aw*s,y+1*s)],1.6*s); P.line([(cx+sg*nk*.8,y-7*s),(cx+sg*aw*s,y+1*s)],1.0*s,INK); P.line([(cx+sg*aw*s,y),(cx+sg*aw*s,y+7*s)],1.9*s,INK); row.append((cx+sg*aw*s,y+7*s))
        tips.append(row)
    ends=[[(-20,y+12) for _,y in tips[0]]]+tips+[[(x+230,y-26) for x,y in tips[2]]]
    for A,B in zip(ends,ends[1:]):
        for (x0,y0),(x1,y1) in zip(A,B): P.line([(x0+(x1-x0)*t/16,y0+(y1-y0)*t/16+4*13*(t/16)*(1-t/16)) for t in range(17)],.75,INK,.03)
    arc(P,rng,(X+46,-6),(X,H*.06),14,3.2,2)
    a=tips[2]; arc(P,rng,a[2],a[4],7,1.5,0); arc(P,rng,a[3],(a[3][0]+30,H*.86),12,2.0,2); arc(P,rng,(X-6,H*.42),(X-50,H*.95),14,1.8,2)
    # roofs in front
    x=-8
    while x<W+10:
        bw=rng.uniform(26,58); t=H*rng.uniform(.84,.93); P.poly([(x,H+4),(x,t),(x+bw,t),(x+bw,H+4)],INK); P.line([(x,t),(x+bw,t)],.8,(60,110,138) if x>W*.45 else (26,42,54)); x+=bw+rng.uniform(-3,5)
def pad(im,K,W,H,rng,seed):
    """a controller that is live"""
    import gamepad
    s=gamepad.sprite(8); z=.80*K/8; s=s.resize((int(s.width*z),int(s.height*z)),Image.LANCZOS).rotate(8,Image.BICUBIC,expand=True)
    cx,cy=W*.605,H*.54; x0,y0=int(cx*K-s.width/2),int(cy*K-s.height/2)
    m=Image.new('L',im.size,0); m.paste(s.getchannel('A'),(x0,y0)); g=m.resize((W,H)).filter(ImageFilter.GaussianBlur(7)).resize(im.size); im.paste(Image.new('RGB',im.size,(92,187,255)),(0,0),g.point(lambda q:int(q*.42)))
    P=Pen(im,K,seed)
    arc(P,rng,(cx-60,cy-30),(cx-128,-8),15,2.2,3); arc(P,rng,(cx+84,cy-38),(cx+150,cy-76),12,2.0,2)
    im.paste(s,(x0,y0),s); P=Pen(im,K,seed+1)
    arc(P,rng,(cx-88,cy+30),(cx-172,H*.96),15,2.4,3); arc(P,rng,(cx+98,cy+14),(cx+150,cy+46),10,1.6,2)
def put(im,s,cx,cy,z,ang,K,halo=.40,W=600,H=146):
    k=z*K/8; s=s.resize((int(s.width*k),int(s.height*k)),Image.LANCZOS).rotate(ang,Image.BICUBIC,expand=True); x0,y0=int(cx*K-s.width/2),int(cy*K-s.height/2)
    m=Image.new('L',im.size,0); m.paste(s.getchannel('A'),(x0,y0)); g=m.resize((W,H)).filter(ImageFilter.GaussianBlur(7)).resize(im.size)
    if halo: im.paste(Image.new('RGB',im.size,(92,187,255) if halo>0 else INK),(0,0),g.point(lambda q:int(q*abs(halo))))
    im.paste(s,(x0,y0),s)
def tvs(im,K,W,H,rng,seed):
    import shapes
    P=Pen(im,K,seed); put(im,shapes.tv(),W*.60,H*.53,.88,-5,K)
    P=Pen(im,K,seed+1); cx,cy=W*.60,H*.53
    arc(P,rng,(cx-46,cy-64),(cx-130,-8),14,2.0,3); arc(P,rng,(cx+28,cy-68),(cx+118,cy-30),13,2.0,2); arc(P,rng,(cx-74,cy+26),(cx-160,H*.95),14,2.2,3)
def pages(im,K,W,H,rng,seed):
    import shapes
    c,p,d=[Image.open(f'art/{n}0.png') for n in ('city','pylons','pad')]
    put(im,shapes.page([p,d,c,c],8,2),W*.50,H*.62,.88,13,K,-.75); put(im,shapes.page([c,p,d,p],8,1),W*.665,H*.66,.98,-7,K,-.85)
    P=Pen(im,K,seed); cx,cy=W*.60,H*.30   # the bang on top
    q=[]; n=26
    for i in range(n): a=i/n*6.283+.1; r=(1 if i%2==0 else .62)*rng.uniform(.88,1.1); q.append((cx-92+math.cos(a)*38*r,cy+math.sin(a)*27*r))
    P.poly([(x-2,y+2.4) for x,y in q],INK); P.poly([((x-cx+92)*1.10+cx-92,(y-cy)*1.10+cy) for x,y in q],INK); P.poly(q,(255,96,72)); P.poly([((x-cx+92)*.72+cx-92,(y-cy)*.72+cy) for x,y in q],(255,206,96))
    z=[(cx-92+x*17,cy+y*17) for x,y in ((.30,-1),(-.62,.16),(-.08,.16),(-.34,1),(.64,-.26),(.08,-.26))]; P.poly(z,INK)
def cans(im,K,W,H,rng,seed):
    import shapes
    def cloud(x0,y0,ang,c,s):   # paint in the air: flat lumps, then fine drops
        r=random.Random(s); d=ImageDraw.Draw(im)
        for tone,k in ((tuple(int(q*.45) for q in c),1.0),(tuple(int(q*.8) for q in c),.78),(c,.55)):
            r=random.Random(s)
            for i in range(26): t=i/26; L=12+t*112; a=ang+r.gauss(0,.10+.10*t); R=(3+t*17)*k*r.uniform(.7,1.15); x,y=x0+math.cos(a)*L,y0+math.sin(a)*L; d.ellipse([(x-R)*K,(y-R)*K,(x+R)*K,(y+R)*K],fill=tone)
        for i in range(150): L=r.uniform(20,170); a=ang+r.gauss(0,.24); R=r.uniform(.3,1.3); x,y=x0+math.cos(a)*L,y0+math.sin(a)*L; d.ellipse([(x-R)*K,(y-R)*K,(x+R)*K,(y+R)*K],fill=c)
    cloud(W*.555,H*.22,math.pi+.10,(92,187,255),3)
    put(im,shapes.can(shapes.REDT),W*.735,H*.62,.92,-14,K,-.7); put(im,shapes.can(shapes.BLUET),W*.60,H*.60,1.0,9,K,-.8)
def fit(art,pan,x,y,Wp,out,Wa=600):
    """cut a picture along the painted edge of the panel"""
    a=Image.open(art); p=Image.open(pan); k=p.width/Wp; s=a.width/Wa
    m=p.getchannel('A').crop((int(x*k),int(y*k),int((x+Wa)*k),int((y+a.height/s)*k))).resize(a.size,Image.LANCZOS)
    b=np.asarray(a.getchannel('A'),np.float32)*np.asarray(m,np.float32)/255; a.putalpha(Image.fromarray(b.astype(np.uint8))); a.save(out)
if __name__=='__main__':
    import sys
    if len(sys.argv)<2:
        import subprocess; ps=[subprocess.Popen([sys.executable,'art.py',k]) for k in ("city","pad","pylons")]
        panel(720,720,468,118,11,'art/panel.png'); stroke(470,34,AMB,21,'art/sel.png',dryfrom=.94); stroke(118,38,BONE,33,'art/tab.png',dryfrom=.8); stroke(46,22,(92,187,255),35,'art/on.png',dryfrom=.8)
        [p.wait() for p in ps]
        for n in ("city","pad","pylons","tv","pages","cans"): fit(f'art/{n}0.png','art/panel.png',0,0,720,f'art/{n}.png')
    else:
        n=sys.argv[1]; city(600,146,f'art/{n}0.png',**{'city':dict(),'pad':dict(scene='pad',seed=12),'pylons':dict(scene='pylons',pal=STORM,seed=5),'tv':dict(scene='tv',seed=21),'pages':dict(scene='pages',seed=34),'cans':dict(scene='cans',seed=43)}[n])
