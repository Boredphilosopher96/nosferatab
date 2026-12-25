import json,re
from fontTools.ttLib import TTFont
from PIL import Image
import uharfbuzz as hb
D='/tmp/probe/'
F={}
for w in (400,700):
    f=TTFont(f'{D}inter-{w}.woff2'); f.flavor=None; f.save(f'{D}inter-{w}.ttf')
    F[w]=hb.Font(hb.Face(open(f'{D}inter-{w}.ttf','rb').read())); print(w,F[w].face.upem,f['hhea'].ascent,f['hhea'].descent,'fvar' in f)
def shape(w,text,size):
    b=hb.Buffer(); b.add_str(text); b.guess_segment_properties(); hb.shape(F[w],b,{})
    x=0;o=[];u=F[w].face.upem
    for i,p in zip(b.glyph_infos,b.glyph_positions): o.append((i.codepoint,(x+p.x_offset)*size/u)); x+=p.x_advance
    return o,x*size/u
lines=[]
def add(img,w,size,x,top,color,text,want):
    g,adv=shape(w,text,size); print(img,size,text[:20],round(adv,4),want)
    asc=round(size*.96875); lines.append((img,w,size,x,top+asc,color,adv,g))
for img in ('paragraph','sizes-weights'):
    im=Image.open(f'{D}{img}-screenshot.png').convert('RGB'); print(im.size); open(f'{D}{img}.rgb','wb').write(im.tobytes())
P=json.load(open(D+'paragraph-geometry.json'))
add('paragraph',400,16,20,22,0x1d1d1fff,'The quick brown fox jumps over the lazy dog. Rendering text means',513.9375)
add('paragraph',400,16,20,46,0x1d1d1fff,'shaping runs, breaking lines and placing glyphs on a baseline.',468.77)
S=json.load(open(D+'sizes-weights-geometry.json'))
for e in S['elements']:
    m=re.search(r'div\[\d+\](>b\[1\])?$',e['path'])
    if not m or 'text' not in e: continue
    t=e['text'][0]; r=t['rects'][0]
    i=int(re.search(r'div\[(\d+)\]',e['path']).group(1))-1; size=[9,11,12,13.5,16,18,24,36,56][i]
    add('sizes-weights',700 if m.group(1) else 400,size,r[0],r[1],0xff,t['text'],r[2])
with open(D+'lines.txt','w') as f:
    for img,w,size,x,y,c,adv,g in lines:
        f.write(f'{img} {w} {size} {x} {y} {c} {adv} {len(g)} '+' '.join(f'{a} {b}' for a,b in g)+'\n')
