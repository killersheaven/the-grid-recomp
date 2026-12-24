"""Letters in the style of The Grid's in-game text (square, slanted, one stroke width), drawn by us
from strokes, so they are sharp at any size and nothing of the game's font is in the repository.
Only the letters our credit line needs: add others to G. Used by make_title_text.py."""
import math
from PIL import Image, ImageDraw
T = 0.15; a, z, m = T/2, 1-T/2, 0.5; W = 0.67; L, R = T/2, W-T/2
r = 0.11                        # round corners
# each stroke: points (x, y[, corner radius])
G = {
 'A': (W, [[(L,1),(L,a,r+.03),(R,a,r),(R,1)], [(L,.62),(R,.62)]]),
 'B': (W, [[(L,0),(L,1)], [(0,a),(R-.03,a,r),(R-.03,m-.02,.08),(L,m-.02)], [(L,m-.02),(R,m-.02,.09),(R,z,r),(0,z)]]),
 'C': (W-.02, [[(W-.02,a),(L,a,r),(L,z,r),(W-.05,z)]]),
 'D': (W, [[(L,0),(L,1)], [(0,a),(R,a,r+.05),(R,z,r+.05),(0,z)]]),
 'E': (W-.04, [[(W-.04,a),(L,a,.05),(L,z,.05),(W-.06,z)], [(L,m),(W-.10,m)]]),
 'H': (W, [[(L,0),(L,1)], [(R,0),(R,1)], [(L,m),(R,m)]]),
 'I': (T, [[(L,0),(L,1)]]),
 'K': (W, [[(L,0),(L,1)], [(L,m+.02),(.22,m+.02),(R+.0,-.03)], [(.20,m-.02),(R+.03,1.03)]]),
 'L': (W-.08, [[(L,0),(L,z,.05),(W-.08,z)]]),
 'M': (.80, [[(L,1),(L,.0)], [(.80-L,0),(.80-L,1)], [(L-.01,0),(.40,.60),(.81-L,0)]]),
 'N': (.66, [[(L,1),(L,0)], [(.66-L,0),(.66-L,1)], [(L-.01,-.02),(.67-L,1.02)]]),
 'O': (W, [[(W/2,a),(R,a,r),(R,z,r),(L,z,r),(L,a,r),(W/2,a)]]),
 'P': (W, [[(L,1),(L,0)], [(0,a),(R,a,r),(R,.60,r),(L,.60)]]),
 'R': (W, [[(L,1),(L,0)], [(0,a),(R,a,r),(R,.56,r),(L,.56)], [(.26,.54),(R+.01,1.03)]]),
 'S': (W, [[(W-.01,a),(L,a,r),(L,m,r),(R,m,r),(R,z,r),(.0,z)]]),
 'V': (W, [[(L-.02,-.02),(W/2-.02,.96),(R+.05,-.02)]]),
 'Y': (W, [[(L-.02,-.02),(W/2,m+.03),(R+.04,-.02)], [(W/2,m),(W/2,1)]]),
 '0': (W, [[(W/2,a),(R,a,r),(R,z,r),(L,z,r),(L,a,r),(W/2,a)]]),
 '2': (W, [[(.02,a),(R,a,r),(R,m,r),(L,m,r),(L,z,.05),(W,z)]]),
 '6': (W, [[(W-.04,a),(L,a,r),(L,z,r),(R,z,r),(R,m-.03,r),(L,m-.03)]]),
 "'": (T, [[(L,0),(L,.26)]]),
 ',': (T, [[(L,.86),(L,1.0),(L-.05,1.11)]]),
}
GAP, SPACE, SLANT = 0.17, 0.56, 0.22
def path(st):
    pts = [(p+(0,))[:3] for p in st]; out = [pts[0][:2]]
    for i in range(1, len(pts)-1):
        (x0,y0,_),(x,y,rad),(x1,y1,_) = pts[i-1],pts[i],pts[i+1]
        d0,d1 = math.hypot(x0-x,y0-y),math.hypot(x1-x,y1-y); q = min(rad,d0*.5,d1*.5)
        if q <= 0: out.append((x,y)); continue
        p0=(x+(x0-x)*q/d0,y+(y0-y)*q/d0); p1=(x+(x1-x)*q/d1,y+(y1-y)*q/d1)
        for k in range(13):
            t=k/12; out.append(((1-t)**2*p0[0]+2*t*(1-t)*x+t*t*p1[0],(1-t)**2*p0[1]+2*t*(1-t)*y+t*t*p1[1]))
    return out+[pts[-1][:2]]
def length(s): return sum(SPACE if c==' ' else G[c][0]+GAP for c in s)-GAP+SLANT
def draw(s, H=240, bold=1.0):
    """mask of the line, H px capitals; baseline at row 1.25 H"""
    im = Image.new('L',(int((length(s)+.2)*H),int(1.55*H)))
    d = ImageDraw.Draw(im); x=.05
    def tr(p, x): return ((x+p[0]+SLANT*(1-p[1]))*H,(p[1]+.25)*H)
    for c in s:
        if c==' ': x+=SPACE; continue
        w,sts=G[c]
        lay=Image.new('L',im.size); ld=ImageDraw.Draw(lay)
        for st in sts:
            ps=path(st)
            # each piece of the stroke as a slanted slab, so its width is even before the slant
            hw=T/2*bold
            for (x0,y0),(x1,y1) in zip(ps,ps[1:]):
                n=math.hypot(x1-x0,y1-y0) or 1; ux,uy=(x1-x0)/n*hw,(y1-y0)/n*hw
                ld.polygon([tr(p,x) for p in ((x0-uy,y0+ux),(x1-uy,y1+ux),(x1+uy,y1-ux),(x0+uy,y0-ux))],fill=255)
            for (px,py) in ps[1:-1]:
                ld.polygon([tr((px+hw*math.cos(k*math.pi/16),py+hw*math.sin(k*math.pi/16)),x) for k in range(32)],fill=255)
        # letters end flat at the capital line and the baseline (not the comma)
        if c!=',':
            ld.rectangle([0,0,im.width,.25*H-1],fill=0); ld.rectangle([0,1.25*H,im.width,im.height],fill=0)
        im.paste(255,(0,0),lay); x+=w+GAP
    return im
