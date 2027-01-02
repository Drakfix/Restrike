"""pack.py: ui/menu_art.bin = the pictures and letters of the settings and cheats menus, for ps3recomp/libs/video/rsx_ui_art.h.
All of it is our own drawing (art.py, gamepad.py, shapes.py) and the font Libre Franklin (tools/fonts, SIL Open Font License). No game data.
usage: python art.py   (~2 min, draws into art/)   then   python pack.py <logo.png> <out>"""
import sys, struct, zlib, numpy as np
from PIL import Image, ImageDraw, ImageFont, ImageOps
import os
HERE=os.path.dirname(os.path.abspath(__file__)); FONT=os.path.join(HERE,'..','fonts','LibreFranklin_wght.ttf')
W=2048; PAD=8
def rgba(p): return Image.open(p).convert('RGBA')
spr=[]                                                  # name, picture, fixed place
for i,n in enumerate(('tv','city','pad','pages','cans','pylons')): spr.append((n,rgba(f'art/{n}.png').resize((1200,292),Image.LANCZOS),(0,i*304)))
pan=rgba('art/panel.png'); assert pan.size==(1440,1440); spr.append(('panel',pan.crop((860,0,1440,1440)),(1216,0)))   # its left part is this one's first column, stretched
spr+= [('note',rgba('art/note.png').resize((720,429),Image.LANCZOS),None),('sel',rgba('art/sel.png').resize((940,68),Image.LANCZOS),None),('tab',rgba('art/tab.png').resize((236,76),Image.LANCZOS),None),('on',rgba('art/on.png').resize((92,44),Image.LANCZOS),None)]
l=rgba(sys.argv[1]); l=l.crop(l.getbbox()); spr.append(('logo',l.resize((round(l.width*108/l.height),108),Image.LANCZOS),None))
k=Image.new('L',(160,160),0); ImageDraw.Draw(k).rounded_rectangle((0,0,159,159),14,fill=255); k=k.resize((40,40),Image.LANCZOS); key=Image.new('RGBA',(40,40),(255,255,255,0)); key.putalpha(k); spr.append(('key',key,None))
r,g,b,a=rgba('art/pylons.png').resize((1200,292),Image.LANCZOS).split(); dim=lambda c:c.point(lambda v:int(v*.42)); spr.append(('pylred',Image.merge('RGBA',(b,dim(g),dim(r),a)),None))   # the storm in red, for an evil Cole's saves
# buttons of seven controllers, from the script that draws the game's own prompts; 72 points for its 256
sys.path.insert(0,os.path.join(HERE,'..')); import pad_icons_draw as pid
def button(p,n):
    if isinstance(n,tuple):                             # two directions of the d-pad lit at once
        b=pid.icon(p,'dpad'); a=pid.icon(p,n[0]).copy(); c=pid.icon(p,n[1]); m=np.abs(c-b).max(2)>.02; a[m]=c[m]
    else: a=pid.icon(p,n)
    im=Image.fromarray(np.rint(np.clip(a,0,1)*255).astype(np.uint8),'RGBA'); k=72/a.shape[0]; im=im.resize((round(im.width*k),72),Image.LANCZOS); return im.crop(im.getchannel('A').point(lambda v:255 if v>8 else 0).getbbox())
for p in ('ds3','ds4','ds5','x360','xone','xser','swpro'):
    for n in ('top','right','bottom','left','l1','r1','select',('up','down'),('dleft','dright'),'l2','r2','ls','rs','l3'): spr.append((p,button(p,n),None))
EM=44; glyphs=[]
codes=[c for c in list(range(33,127))+list(range(0xA1,0x180))+[0x401,0x451]+list(range(0x410,0x450)) if c!=0xAD]+[0x2013,0x2014,0x2018,0x2019,0x201C,0x201D,0x2026]
for f,wg in enumerate((560,900)):
    ft=ImageFont.truetype(FONT,EM); ft.set_variation_by_axes([wg]); asc=ft.getmetrics()[0]; glyphs.append((32,f,None,0,0,ft.getlength(' ')))
    for c in codes:
        ch=chr(c); b=ft.getbbox(ch,anchor='ls')
        if b[2]<=b[0] or ft.getmask(ch).getbbox() is None: continue
        im=Image.new('L',(b[2]-b[0]+2,b[3]-b[1]+2),0); ImageDraw.Draw(im).text((1-b[0],1-b[1]),ch,font=ft,fill=255,anchor='ls'); glyphs.append((c,f,im,b[0]-1,b[1]-1,ft.getlength(ch)))
    for c,p in ((0x25C2,((.36,.02),(.36,-.68),(.02,-.33))),(0x25B8,((.06,.02),(.06,-.68),(.40,-.33))),(0x2190,None),(0x2191,None),(0x2192,None),(0x2193,None),(0x25BE,((.02,-.56),(.72,-.56),(.37,-.16))),(0x25B4,((.02,-.16),(.72,-.16),(.37,-.56)))):
        z=4; im=Image.new('L',(EM*z,EM*z),0); d=ImageDraw.Draw(im)
        if p: d.polygon([(x*EM*z,(y+.80)*EM*z) for x,y in p],fill=255); adv=.42*EM if c in (0x25C2,0x25B8) else .74*EM
        else:
            t=Image.new('L',im.size,0); e=ImageDraw.Draw(t); q=EM*z; e.rectangle((q*.14,q*.44,q*.62,q*.56),fill=255); e.polygon(((q*.52,q*.26),(q*.86,q*.5),(q*.52,q*.74)),fill=255); im=t.rotate({0x2192:0,0x2191:90,0x2190:180,0x2193:270}[c],Image.BICUBIC); adv=EM
        im=im.resize((EM,EM),Image.LANCZOS); glyphs.append((c,f,im,0,round(-.80*EM) if p else round(-.85*EM),adv))
ft=ImageFont.truetype(FONT,EM*3); ft.set_variation_by_axes([900])                                       # large digits for the save screen
for ch in '0123456789%':
    b=ft.getbbox(ch,anchor='ls'); im=Image.new('L',(b[2]-b[0]+2,b[3]-b[1]+2),0); ImageDraw.Draw(im).text((1-b[0],1-b[1]),ch,font=ft,fill=255,anchor='ls'); glyphs.append((ord(ch),2,im,b[0]-1,b[1]-1,ft.getlength(ch)))
# places: the free pictures and the letters in shelves under the headers
x,y,row=0,6*304,0; at={}
items=[('s',i,s[1].size) for i,s in enumerate(spr) if s[2] is None]+[('g',i,g[2].size) for i,g in enumerate(glyphs) if g[2]]; items.sort(key=lambda t:-t[2][1])
for t,i,(w,h) in items:
    if x+w+PAD>W: x=0; y+=row; row=0
    at[t,i]=(x,y); x+=(w+PAD+7)//8*8; row=max(row,(h+PAD+7)//8*8)
H=(y+row+63)//64*64; A=np.zeros((H,W,4),np.uint8)
def paste(im,x,y): a=np.asarray(im); A[y:y+a.shape[0],x:x+a.shape[1]]=a
so=b''; go=b''
for i,(n,im,p) in enumerate(spr):
    p=p or at['s',i]; paste(im,*p); so+=struct.pack('<8s4H',n.encode(),*p,*im.size)
for i,(c,f,im,xo,yo,adv) in enumerate(glyphs):
    p=(0,0); s=(0,0)
    if im: p=at['g',i]; s=im.size; paste(Image.merge('RGBA',(*[Image.new('L',s,255)]*3,im)),*p)
    go+=struct.pack('<6H3h',c,f,*p,*s,xo,yo,round(adv*16))
# colours next to a transparent edge: the smaller levels average over it
rgb=A[...,:3].astype(np.float32); al=(A[...,3:]>0).astype(np.float32)
for _ in range(6):
    s=sum(np.roll(rgb*al,d,ax) for ax in (0,1) for d in (1,-1)); n=sum(np.roll(al,d,ax) for ax in (0,1) for d in (1,-1)); g=(al==0)&(n>0); rgb=np.where(g,s/np.maximum(n,1),rgb); al=np.where(g,1,al)
A[...,:3]=np.where(A[...,3:]>0,A[...,:3],rgb.astype(np.uint8))
# each colour on its own, as the difference to the point on the left: packs far better
D=np.diff(A,axis=1,prepend=np.zeros((H,1,4),np.uint8)); z=zlib.compress(D.transpose(2,0,1).tobytes(),9)
open(sys.argv[2],'wb').write(b'RSMENU01'+struct.pack('<6I',W,H,len(spr),len(glyphs),EM,len(z))+so+go+z); print(W,H,len(spr),len(glyphs),'%.2f MB'%(len(z)/1e6)); Image.fromarray(A,'RGBA').save('art/atlas.png')
