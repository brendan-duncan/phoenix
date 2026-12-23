"""LIVEWIRE. Build the animation as XFL, then convert and render with Phoenix."""
from pathlib import Path
import math, os, sys, random, shutil, subprocess
from math import sin, cos, radians, pi, sqrt

SRC = Path(__file__).resolve().parent
OUT = SRC.parent
ROOT = OUT.parent
TEMP = ROOT/'build'/'livewire'
TEMP.mkdir(parents=True,exist_ok=True)
sys.path.insert(0, str(ROOT/'tools'))
import build_templates as x
PHX = ROOT/'build/Release/Phoenix.exe'
os.environ['QT_QPA_PLATFORM']='offscreen'
W,H,F = 1920,816,384
K,N,V,B,C,T,M,R,D,O,Y,P = ('#100D21','#1F193A','#493361','#185368','#00D3C8','#8CFFF1',
                           '#FF3281','#FF233E','#A20C48','#FF8622','#FFE43D','#FFF7D6')
symbols=[]
def art(name,*pieces):
    x.write_symbol(TEMP,name,x.art(name,pieces)[1])
    symbols.append(name)

def path(data):
    it=iter(data.split())
    p=x.Path(float(next(it)),float(next(it)))
    for a in it:
        if a=='q':
            p.curve(*[float(next(it)) for _ in range(4)])
        else:
            p.line(float(a),float(next(it)))
    if p.points()[-1]!=p.start:p.line(*p.start)
    return p

def poly(c,data,stroke=None,w=2):
    return x.shape(path(data) if isinstance(data,str) else x.polygon(data),c,stroke,w)

def oval(c,a,b,r,s=None,stroke=None,w=2):
    return x.shape(x.ellipse(a,b,r,s if s is not None else r),c,stroke,w)

def draw(c,w,*points):
    return x.line_shape(list(zip(points[::2],points[1::2])),c,w)

def dots(a,b,n,m,c,step=4):
    edges=[]
    for j in range(m):
        for i in range(n):
            r=step*.39*(1-j/m)
            edges.append(x.circle(a+step*(i+(j%2)*.5),b+j*step,r).edges())
    return ('<DOMShape isDrawingObject="true"><fills><FillStyle index="1">'+x.color_xml(c)+
            '</FillStyle></fills><edges><Edge fillStyle1="1" edges="'+''.join(edges)+'"/></edges></DOMShape>')

def point(o,r,d):
    return (o[0]+r*cos(radians(d)),o[1]+r*sin(radians(d)))

def rot(o,p,d,s=1):
    a,b=cos(radians(d))*s,sin(radians(d))*s
    return o[0]+p[0]*a-p[1]*b,o[1]+p[0]*b+p[1]*a

def put(name,p=(0,0),r=0,s=1,h=None,alpha=None):
    return x.instance(name,*p,r,s,s if h is None else h,alpha)

def head():
    outline='-60 -1 -82 -77 q -81 -84 -73 -80 -21 -50 -32 -63 -5 -53 10 -60 8 -51 31 -47 65 -81 q 71 -84 70 -73 61 -14 69 11 61 8 75 22 58 23 67 30 35 44 19 54 -19 48 -55 33 -70 33 -62 25 -79 21 -62 11 -69 9'
    art('Jinx',
        poly(C,'-65 -1 -87 -86 -30 -54 -49 33 -77 36 -67 26 -84 22 -67 9',C),
        poly(M,'29 -48 73 -87 66 -12 79 25 65 25 70 32 21 55 27 -23',M),
        poly(K,outline,K,2.5),
        poly(V,'-78 -76 -28 -45 -54 -26'),poly(M,'-71 -66 -40 -43 -53 -39 -52 -34 -60 -37 -59 -31'),
        poly(D,'40 -42 64 -72 58 -25 54 -34 49 -32 50 -37'),poly(O,'44 -44 66 -75 57 -52 59 -57'),
        poly(N,'-63 -7 q -38 -68 25 -44 13 -42 37 -33 16 -34 25 -25 -9 -31 -34 -17 -38 13 -50 9 -59 17 -55 3'),
        poly(B,'-64 -15 -54 -29 -57 -21 q -39 -42 -20 -43 -34 -36 -27 -37 -52 -19 -45 -21 -58 -6'),
        poly(V,'-24 -42 -8 -47 0 -44 10 -47 0 -41 13 -40 -13 -31 -7 -40 -22 -37'),
        dots(-34,-29,8,6,B,3.1),
        poly(Y,'-13 -49 -6 -50 -1 -45 -7 -45 2 -35 -16 -46 -10 -46'),
        poly(N,'-24 19 7 23 18 15 29 22 51 20 43 34 24 45 -1 38 7 39'),
        poly(M,'9 17 27 16 19 24'),poly(P,'12 17 20 17 15 19'),
        draw(V,1.5,19,24,15,28,9,27),draw(V,1.5,19,24,24,28,29,26),
        poly(P,'1 30 q 22 40 39 26 33 36 32 32 q 25 39 10 36 8 40 5 34'),
        poly(T,'-60 24 -91 10 -96 8 -57 20'),poly(C,'-53 28 -92 30 -65 25'),
        poly(Y,'52 19 88 5 83 9'),poly(R,'56 24 91 28 63 27'),
        *[draw(M,1,i,17,i-5,22) for i in (-24,-20,-16,44,48,52)],
        oval(K,-56,0,23,27),oval(B,-59,0,19,24,C,2),
        oval(N,-61,1,15,20,K,2),oval(D,-63,1,12,16),
        poly(Y,'-62 -12 -73 2 -65 2 -69 12 -54 -3 -62 -3'),
        draw(P,2,-70,-15,-66,-18,-60,-19),
        draw(O,3,-77,-46,-72,-48),draw(Y,3,-75,-39,-70,-41))
    eyes=[poly(O,'-24 -15 q 12 -19 22 10 -3 17 q -22 20 -24 -15',K,2),
        poly(Y,'-23 -13 q 10 -13 21 10 -3 14 q -21 14 -23 -13'),
        poly(P,'-22 -13 q 0 -12 10 -3 -16 -5')]
    art('Iris',*eyes,
        poly(K,'4 -6 q 12 3 6 12 2 13 q -2 2 4 -6'),oval(P,8,0,3.1),oval(P,0,7,1.4))
    art('Far iris',*eyes,
        poly(K,'-9 -12 q -1 -1 -7 13 -10 12 q -15 4 -9 -12'),oval(P,-12,-5,3.1),oval(P,-5,5,1.4))
    art('Scarf',poly(R,'-59 -17 -31 -12 -51 -27 18 -11 58 -18 49 10 58 11 27 30 -28 19 -51 10',K,3),
        poly(D,'-51 -12 6 1 -24 0 26 16 51 6 27 26 -31 14 -44 7 -20 9'),
        poly(O,'-50 -24 22 -9 54 -16 48 -10 22 -3'),poly(M,'-51 -14 -29 -8 -38 -2 -48 -6'),
        draw(P,1,3,-10,22,-7,38,-11),dots(-26,6,10,3,K,3))
    art('Knot',poly(D,'-27 -16 -5 -13 9 4 -8 17 -25 7',K,2),poly(R,'-25 -14 -9 -11 4 3 -20 -1'))

def jacket():
    art('Flight',poly(N,'-38 -111 q -4 -141 40 -112 45 -83 31 -42 43 -28 34 -13 35 4 9 23 -26 19 -41 6 -35 -12 -50 -23 -42 -50 -48 -88',K,4),
        poly(C,'-41 -93 -28 -114 17 -122 42 -104 39 -81 31 -46 39 -32 -10 -19 -44 -24 -39 -54'),
        poly(B,'-39 -100 -7 -102 -1 -94 -15 -75 -12 -50 11 -44 -8 -36 28 -41 -12 -20 -44 -24 -36 -50'),
        poly(T,'-7 -106 18 -111 41 -101 38 -86 34 -95 24 -92 17 -101'),
        dots(-4,-93,9,8,B,4),poly(K,'22 -97 26 -91 18 -40 15 -39'),
        poly(K,'4 -92 -16 -66 0 -67 -11 -42 16 -73 2 -72',K,4),
        poly(Y,'4 -92 -16 -66 0 -67 -11 -42 16 -73 2 -72'),
        draw(K,2,-42,-30,-14,-27,37,-37),draw(T,2,12,-26,31,-30),
        poly(K,'-39 -16 3 -11 34 -20 34 -6 -1 3 -38 -3'),
        poly(O,'11 -15 28 -18 29 -7 12 -4'),draw(K,2,17,-11,24,-12),
        *[draw(V,1.5,i,-17,i+2,-12) for i in range(-34,0,5)])
    art('Sleeve',poly(B,'-16 -9 -6 -23 20 -25 45 -19 51 -22 80 -16 88 -4 84 14 66 22 55 19 50 23 10 23 -12 16',K,3),
        poly(C,'-14 -10 -4 -21 21 -23 43 -17 54 -19 78 -14 81 4 60 6 69 12 36 8 39 14 6 6'),
        poly(T,'-15 -10 -5 -22 19 -24 39 -18 15 -18 -4 -15 -12 -4'),
        poly(N,'14 15 52 19 51 21 20 21'),poly(K,'41 8 61 -11 51 7 64 2 52 14'),
        dots(7,0,9,4,B),poly(K,'13 -24 34 -21 25 12 7 7'),
        poly(Y,'15 -21 30 -19 23 7 10 4'),poly(R,'20 -20 24 -19 18 6 14 5'))
    art('Cuff',poly(N,'-10 -14 11 -19 26 -15 67 -11 74 11 26 17 7 19 -6 15',K,3),
        poly(B,'-10 -13 8 -18 27 -13 62 -10 62 -6 24 -7 10 4'),
        poly(C,'-10 -13 10 -18 32 -13 13 -12 20 -9'),
        poly(R,'48 -15 70 -14 70 14 49 15',K,2),draw(Y,3,54,-13,55,13),draw(M,2,62,-12,63,12))
    art('Reach',poly(K,'-6 -10 6 -13 18 -24 33 -26 36 -22 24 -15 47 -17 53 -13 51 -9 32 -7 57 -5 59 0 54 3 30 1 49 8 48 14 41 14 25 8 36 17 33 21 12 13 -4 11',K),
        poly(V,'-2 -9 11 -12 22 -22 32 -24 18 -13 48 -15 30 -10 21 -5 28 -1 13 0 6 7'),
        poly(C,'-3 -10 6 -13 18 -24 33 -26 21 -21 11 -9'),draw(M,1.5,33,-5,54,-4,57,-2),
        draw(R,1.5,32,4,47,10),poly(Y,'3 -7 11 -8 16 -3 7 0'))
    art('Fist',poly(K,'-5 -10 11 -18 28 -16 34 -11 31 8 23 15 7 15 -4 10',K,2),
        poly(V,'0 -10 11 -16 28 -14 30 -11 18 -8 16 1 7 1'),draw(C,2,-3,-10,13,-17,24,-15),
        draw(M,2,18,6,30,4),draw(R,2,20,0,30,-2))

def legs():
    art('Denim',poly(N,'-14 -16 6 -27 39 -26 66 -17 73 -21 99 -16 110 -7 109 13 88 21 72 18 38 26 12 27 -15 17',K,4),
        poly(V,'-5 -19 18 -25 38 -24 65 -15 83 -17 101 -12 93 -9 71 -7 46 -14 51 -9 11 -10'),
        poly(C,'-5 -20 16 -26 41 -25 70 -15 39 -20 12 -20'),
        poly(K,'-10 12 21 20 45 14 35 21 80 12 103 3 109 13 88 21 72 18 38 26 12 27 -15 17'),
        dots(30,-9,12,5,V,3),draw(B,1,22,-4,22,11,47,9,51,-4,24,-9),
        draw(Y,2,28,-5,40,-3),draw(M,2,3,23,26,24,53,19))
    art('Shin',poly(K,'-11 -13 5 -19 36 -20 50 -15 94 -9 95 11 59 13 20 18 4 19 -12 13',K,3),
        poly(N,'-10 -10 6 -18 36 -19 55 -12 86 -9 85 -4 31 6 11 3 23 10 3 8'),
        poly(B,'-10 -11 4 -19 37 -20 62 -12 27 -14 6 -9 15 -15'),
        poly(M,'16 18 70 10 61 13'),poly(Y,'60 -13 67 -12 62 13 55 14'),draw(R,3,73,-11,69,13))
    art('High top',poly(R,'-24 -17 -3 -12 16 -18 23 -4 33 1 53 5 59 14 58 25 -23 26 -28 15',K,4),
        poly(D,'-24 -11 -8 -7 -17 2 5 -4 15 12 40 12 26 18 -25 18'),
        poly(K,'-23 -7 3 -3 2 2 -24 1'),poly(P,'-26 14 -3 14 0 17 24 17 56 12 57 22 -23 25',K,2),
        poly(C,'-23 21 16 20 0 24 -21 24'),poly(Y,'-16 6 4 7 21 0 9 11 -3 12'),
        draw(O,3,-22,-15,-3,-10,14,-16),draw(P,3,13,-5,22,-8),draw(P,3,20,0,28,-2),
        draw(P,2,28,4,33,2),draw(P,2,40,4,50,6,54,10),
        *[draw(K,1.4,i,20,i-2,23) for i in range(24,53,5)])

def strip(pts,widths,color,edge=None,w=1):
    a,b=[],[]
    for i,p in enumerate(pts):
        l,r=pts[max(i-1,0)],pts[min(i+1,len(pts)-1)]
        t=math.degrees(math.atan2(r[1]-l[1],r[0]-l[0]))
        a.append(point(p,widths[i],t-90))
        b.append(point(p,widths[i],t+90))
    return poly(color,a+b[::-1],edge,w)

# Chest and gaze rotation, then paired thigh/shin/shoe and sleeve/forearm angles.
glide=[49,8, 144,198,49, 41,116,2, -8,-31, 163,187]
dive=[60,14, 165,210,74, 93,159,25, 12,-8, 184,214]
coil=[36,0, -2,125,0, -28,100,0, 58,12, 109,36]
reach=[55,2, 156,191,57, 54,136,-2, -6,-12, 140,164]
def hero(t,base,scale,roll,pose,blink=1,opened=True,wind=0):
    chest,gaze,*angles=pose
    group=[[] for _ in range(5)]
    def world(p):
        return rot(base,p,roll,scale)
    def add(i,n,p,r=0,s=1,h=None):
        group[i].append(put(n,world(p),r+roll,s*scale,(h if h!=None else s)*scale))
    def band(i,pts,widths,c,e=None,w=1):
        group[i].append(strip(list(map(world,pts)),[a*scale for a in widths],c,e,w*scale))
    # Sweeping tail with a hooked tip. Phase travels from the root outward.
    pts=[(-20,0)]
    for j in range(32):
        pts.append(point(pts[-1],7,173+38*sin(j*.175-t*.17)+max(0,j-20)*10+wind))
    band(0,pts,[10-.13*j for j in range(33)],K,C,1.6)
    band(0,pts[24:27],[7]*3,R)
    band(0,pts[28:],[7,7,6,5,1],Y)
    neck=point((0,0),119,chest-90)
    for b in range(2):
        pts=[]
        for j in range(40):
            u=j/39
            p=(-u*(390-98*b),u*(38*sin(u*7.6-t*.36+b*2)+23*sin(u*13-t*.25)+55*b-33))
            pts.append(rot(neck,p,wind))
        widths=[(14-4*b)*(1+.27*sin(j*.46-t*.32)) for j in range(40)]
        widths[-2:]=[6,0]
        band(0,pts,widths,D if b else R,K,2)
        band(0,[(a,v-6) for a,v in pts],[1+q*.11 for q in widths],M if b else O)
        if not b:band(0,pts[27:],[4]*12+[0],Y)
    add(2,'Flight',(0,0),chest)
    feet=[]
    hands=[]
    for j in range(2):
        a,b,c=angles[3*j:3*j+3]
        hip=(13-26*j,0)
        knee=point(hip,97,a)
        foot=point(knee,92,b)
        i=1+j*2
        add(i,'Denim',hip,a)
        add(i,'Shin',knee,b)
        add(i,'High top',foot,c)
        feet.append(world(point(foot,25,c+90)))
        a,b=angles[6+2*j:8+2*j]
        shoulder=rot((0,0),(25-j*50,-93),chest)
        elbow=point(shoulder,77,a)
        wrist=point(elbow,69,b)
        add(i,'Sleeve',shoulder,a)
        add(i,'Cuff',elbow,b)
        add(i,'Reach' if opened else 'Fist',wrist,b)
        hands.append(world(point(wrist,49,b)))
    add(4,'Scarf',neck,chest*.54)
    add(4,'Knot',rot(neck,(-40,-4),chest*.54),chest)
    face=point(neck,45,gaze-82)
    add(4,'Jinx',face,gaze)
    for j in range(2):
        pos=rot(face,(-10+54*j,0),gaze)
        add(4,'Far iris' if j else 'Iris',pos,gaze-5+j*8,1 if not j else -.8,blink*(1-.04*j))
    return group,feet,hands

def city(z,ang,dx=0,dy=0,plate='sunrise'):
    p=rot((960+dx,408+dy),(-960,-409),ang,z)
    return f'<DOMBitmapInstance libraryItemName="{plate}.png">{x.matrix(*p,ang,z,z)}</DOMBitmapInstance>'

def build(layers,length,pcm=None,target=None):
    media=''
    for name in ['sunrise','drop','print']:
        file=name+'.png'
        if name!='print':
            shutil.copyfile(SRC/file,TEMP/'LIBRARY'/file)
        media+=f'<DOMBitmapItem name="{file}" href="{file}" allowSmoothing="true" frameRight="38400" frameBottom="16380"/>'
    if pcm:
        (TEMP/'bin').mkdir(exist_ok=True)
        (TEMP/'bin'/'score.dat').write_bytes(pcm)
        media+=f'<DOMSoundItem name="Livewire.wav" soundDataHRef="score.dat" format="44kHz 16bit Stereo" sampleCount="{len(pcm)//4}" dataLength="{len(pcm)}"/>'
        layers.append(x.layer('Score and Foley',[x.frame(0,length,[],extra=' soundName="Livewire.wav" soundSync="stream"')],M))
    x.write_document(TEMP,symbols,layers,K,W,H,24)
    dom=TEMP/'DOMDocument.xml'
    dom.write_text(dom.read_text(encoding='utf8').replace('<symbols>',f'<media>{media}</media><symbols>'),encoding='utf8')
    if target is None:
        # Keep the dense reference build separate from the editable project.
        target=TEMP/'Livewire.phx' if length==F else TEMP/'test.phx'
    subprocess.run([PHX,'--convert',dom,target],check=True)
    return target

if __name__=='__main__':
    head()
    jacket()
    legs()
    if 'test' in sys.argv:
        parts,_,_=hero(10,(945,495),1.95,-7,glide)
        el=[city(1.17,3)]+sum(parts,[])
        target=build([x.layer('Art',[x.frame(0,1,el)])],1)
        subprocess.run([PHX,'--export-image',target,TEMP/'test.png'],check=True)
        sys.exit()


# Hand-cut display alphabet. Each second contour is an ink counter.
letters={
'L':'5 0 33 0 26 74 61 69 57 100 0 100',
'I':'4 1 34 0 30 98 0 100',
'V':'0 0 29 2 34 69 47 0 76 0 47 99 15 100',
'E':'3 2 65 0 60 24 30 25 29 40 55 37 52 60 28 61 27 77 61 72 57 99 0 100',
'W':'0 0 27 2 25 69 42 13 60 10 64 65 79 0 107 2 78 100 51 100 46 60 34 98 6 100',
'R':'3 2 52 0 68 13 66 42 50 56 67 97 37 100 29 64 26 99 0 99|30 22 42 21 43 36 29 43',
'Z':'2 2 72 0 68 22 29 76 65 71 61 100 0 99 0 78 39 22 4 28',
'P':'3 1 52 0 69 12 67 46 49 62 28 64 27 99 0 100|31 21 44 22 42 39 29 43',
'K':'3 0 31 0 28 40 52 0 84 0 48 49 73 100 40 99 27 63 27 100 0 99',
'A':'0 101 27 0 59 0 77 99 49 99 46 79 32 80 28 99|35 60 43 31 45 60',
'!':'4 0 40 0 27 67 5 70|0 78 28 76 25 100 1 100',
'?':'0 11 12 0 56 0 66 10 65 41 34 58 32 69 11 70 14 46 39 32 40 20 26 20 24 30 0 34|7 80 33 78 31 100 6 100'
}

def lettering(word,main,shadow):
    xpos=0
    paths=[]
    for i,c in enumerate(word):
        corners=[]
        for j,shape in enumerate(letters[c].split('|')):
            nums=list(map(int,shape.split()))
            pts=[(xpos+a-.17*b,b*(1+.055*sin(i*4))+4*sin(i*2)) for a,b in zip(nums[::2],nums[1::2])]
            corners.extend(pts)
            paths.append((pts,j and c in 'RPA'))
        xpos=max(a for a,b in corners)+6
    items=[]
    for color,dx,dy,width in [(K,-5,13,12),(shadow,-4,8,10),(K,0,0,8),(main,0,0,0)]:
        for pts,counter in paths:
            items.append(poly(K if counter else color,[(a+dx-xpos/2,b+dy-50) for a,b in pts],
                              color if width else None,width))
    for pts,counter in paths:
        if not counter:
            a,b=pts[0]
            c,d=pts[1]
            items.append(poly(P,[(a+1-xpos/2,b-49),(c-xpos/2-1,d-49),(a+2-xpos/2,b-45)]))
    art(word.replace('?', 'Query'),*items)

def props():
    art('Fold',poly(Y,'-113 -38 -22 -12 7 -21 65 -65 99 -43 70 -46 40 15 1 29 -31 15',K,4),
        poly(O,'-108 -36 -10 3 -29 12'),poly(P,'-76 -27 -14 -9 14 -15 -10 -1'),
        poly(R,'-31 14 21 -12 40 14 0 28'),poly(O,'15 -8 65 -62 38 11 2 25'),
        poly(P,'62 -59 36 -3 69 -47 94 -45'),poly(D,'61 -60 96 -45 71 -47'),
        draw(K,1.5,1,26,15,-8,61,-59),oval(K,64,-52,2.7))
    art('Wing',poly(Y,'-31 8 -106 -109 42 -28 10 20',K,3),
        poly(P,'-101 -104 38 -28 24 -24'),poly(O,'-100 -103 -30 6 10 18'),
        poly(R,'-98 -99 -31 7 -16 10'),draw(K,1,-91,-95,10,18,17,-6),dots(-33,-30,6,4,D,5))
    art('Gleam',poly(P,'0 -65 5 -7 48 0 7 5 0 60 -5 7 -58 0 -6 -5'),
        poly(P,'-20 -25 5 -1 20 24 -2 4'))
    art('Bolt',poly(Y,'-6 -52 21 -52 -2 -9 18 -12 -20 53 -10 6 -27 9',K,3))
    art('Roof',poly(N,'-1600 0 0 0 -3 33 -23 49 -23 960 -1600 960',K,7),
        poly(B,'-1550 60 -33 60 -34 900 -1550 900'),poly(V,'-1600 1 1 1 -4 32 -1600 32',K,4),
        draw(O,6,-1600,0,0,0),draw(M,5,-1444,29,-5,29),draw(K,9,-1560,142,-37,142),
        *[draw(K,6,i,61,i,142) for i in range(-1550,0,153)],
        *[draw(V,3,i,62,i-25,91) for i in range(-1550,-30,9)],
        *[oval(N,i,98,14,14,K,3) for i in range(-1470,0,153)],
        *[draw(K,3,i,2,i-29,29) for i in range(-1600,-20,111)])
    art('Pylon',poly(N,'-67 -1600 37 -1600 42 1400 -80 1400',K,10),
        draw(D,12,21,-1600,26,1400),draw(M,6,35,-1600,39,1400),
        *[poly(K, [(-115,i), (97,i-3),(101,i+35),(-111,i+38)]) for i in range(-1400,1400,277)],
        *[draw(V,3,-102,i+3,93,i) for i in range(-1400,1400,277)],
        poly(K,'-440 -22 330 -22 337 27 -440 27'),draw(R,5,-435,-19,330,-19),
        *[oval(N,i,-33,29,61,K,7) for i in [-382,-237,173,273]])
    rng=random.Random(75)
    for n,col in enumerate([R,Y,C,P,K]):
        art('Shard'+str(n),poly(col,'-9 0 4 -5 11 1 -5 4'))
    for n in range(3):
        pts=[]
        for j in range(48):
            d=j*7.5
            r=rng.uniform(88,165) if j%2==0 else rng.uniform(56,77)
            pts.append(point((0,0),r,d))
        art('Blam'+str(n),poly([Y,R,K][n],pts,K,3))
    for label,main,shadow in [('LIVEWIRE',Y,R),('ZIP!',P,R),('KRRR!',Y,M),('!?',P,K),('PAK!',P,C)]:
        lettering(label,main,shadow)
    # Reusable speed hatching in two depths.
    for idx in range(4):
        strokes=[]
        for j in range(92):
            a=rng.random()*2*pi
            width=rng.uniform(1,6.3)
            d=rng.uniform(.36,.99)
            u,v=cos(a)*1350,sin(a)*590
            b,c=sin(a)*width,cos(a)*width
            strokes.append(poly(rng.choice([P,K,K,R,P]),[(u*1.14-b,v*1.14+c),(u*d,v*d),(u*1.14+b,v*1.14-c)]))
        art('Rush'+str(idx),*strokes)

def clamp(a):
    return max(0,min(1,a))

def ease(t):
    u=clamp(t)
    return u*u*(3-2*u)

def mix(a,b,t):
    if isinstance(a,(list,tuple)):return [mix(i,j,t) for i,j in zip(a,b)]
    return a+(b-a)*t

def keys(t,*pairs):
    for (a,p),(b,q) in zip(pairs,pairs[1:]):
        if t<b:return mix(p,q,ease((t-a)/(b-a)))
    return pairs[-1][1]

def pulse(t,span=12):
    return keys(t,(0,.24),(3,1.17),(5,1),(span-3,1.03),(span,.01))

def bird(t,p,s,d,layer,phase=0):
    flap=sin(t*.52+phase)
    layer.extend([put('Wing',p,d+16,s*.89,s*(.27-.77*flap)),put('Fold',p,d,s),
                  put('Wing',p,d-5,s,s*(.21+flap*.93))])
    if flap>.48:layer.append(put('Gleam',rot(p,(66,-61),d,s),t*4,s*(flap-.48)*1.3))

def wire(out,p,angle,s=1):
    for off,color,w in [(0,K,16),(-4,V,4),(-7,R,1.7),(5,B,2)]:
        a=rot(p,(-2600,off*s),angle)
        b=rot(p,(2600,off*s),angle)
        out.append(draw(color,w*s,*a,*b))

def sparks(out,t,p,size=1,count=40,burst=False):
    rng=random.Random(38)
    for i in range(count):
        angle=rng.uniform(-180,180) if burst else rng.uniform(159,220)
        speed=rng.uniform(18,76)
        age=t if burst else (t+rng.random()*11)%11
        dist=age*speed
        tail=max(0,dist-rng.uniform(40,250))
        col=rng.choice([Y,R,P,O,Y])
        a=point(p,dist*size,angle)
        b=point(p,tail*size,angle)
        wid=rng.uniform(.5,6)*size
        out.append(poly(col,[a,point(b,wid,angle+90),point(b,wid,angle-90)]))
        if i%6==0:out.append(put('Gleam',a,t*5,size*.35))

def flyby(f,start,out,back):
    u=(f-start)/10
    if 0<=u<1:
        p=(2370-3150*u,390)
        out.append(put('Pylon',p,11,1.45))
        for j in (-1,1):back.append(draw(K,7,p[0]+j*330,p[1]-28,p[0]+j*330-2530,p[1]-375+j*189))

def electric(out,f,a,b,power):
    rng=random.Random(f//2+801)
    d=math.dist(a,b)
    theta=math.degrees(math.atan2(b[1]-a[1],b[0]-a[0]))
    path=[a]
    for i in range(1,10):
        p=rot(a,(d*(i+rng.uniform(-.45,.45))/10,rng.uniform(-1,1)*min(d*.18,57)),theta)
        path.append(p)
        if i in (3,7):
            fork=point(p,d*.15,theta+rng.choice([-57,64]))
            out.append(poly(T,[point(p,3*power,theta+90),fork,point(fork,12,theta+14),
                               point(fork,d*.12,theta+32),point(fork,17,theta),p]))
    path.append(b)
    for color,w in [((C,.54),13),(T,6),(P,3)]:
        out.append(strip(path,[w*power*sin(i*pi/10)**.5 for i in range(11)],color))


layers=['Ink and light','Lettering','Near field','Paper flock','Sparks','Goldfinch',
        'Jinx - face','Jinx - near limbs','Jinx - jacket','Jinx - far limbs','Jinx - tails',
        'Velocity','Tram lines','Sunrise']
marks={0:'On the prowl',48:'Lock on',72:'Launch',120:'Freefall',168:'Contact',192:'Rail slide',
       240:'Somersault',288:'Catch',312:'Release',336:'Livewire'}
squat=[30,0, 17,123,0, -10,92,0, 38,64, 104,55]
push=[60,10, 133,129,39, 46,119,5, -20,-27, 166,186]
tuck=[53,34, 41,165,18, 12,150,5, 48,128, 60,12]
surf=[36,4, 30,87,-4, 97,141,-4, -5,-22, 174,192]
stand=[18,-6, 47,79,-4, 114,129,-4, 3,26, 163,166]

def plant(pose,back,dx):
    # Solve the second knee from the other shoe's contact and the rail slope.
    ref=2 if back else 5
    dst=5 if back else 2
    d=pose[ref+2]
    a,b=point(point((26 if back else -26,0),97,pose[ref]),92,pose[ref+1])
    a,b=point((a,b),dx,d)
    angle=math.degrees(math.atan2(b,a))
    bend=math.degrees(math.acos(max(-1,min(1,(a*a+b*b-97**2-92**2)/(2*97*92)))))
    pose[dst:dst+3]=[angle-math.degrees(math.atan2(92*sin(radians(bend)),97+92*cos(radians(bend)))),0,d]
    pose[dst+1]=pose[dst]+bend

def scene(f, motion=None):
    artboard=[[] for _ in layers]
    grain,words,near,flock,fx,gold,face,limb,coat,far,tails,speed,lines,bg=artboard
    def camera(z,tilt,dx=0,dy=0,plate='sunrise'):
        # Include the corners after rotation and translation.
        a=abs(radians(tilt))
        z=max(z,((960+abs(dx))*sin(a)+(408+abs(dy))*cos(a))/408,
                 ((960+abs(dx))*cos(a)+(408+abs(dy))*sin(a))/960)
        bg.append(city(z+.006,tilt,dx,dy,plate))
        if motion is not None:
            motion['camera']=(plate,960+dx,408+dy,tilt,z+.012,z+.012)
    def cat(base,s,r,pose,blink=1,opened=True,wind=0,anchor=None):
        if anchor:
            idx,pt=anchor
            _,feet,hands=hero(f,(0,0),s,r,pose,blink,opened,wind)
            pos=(feet+hands)[idx]
            base=(pt[0]-pos[0],pt[1]-pos[1])
        group,feet,hands=hero(f,base,s,r,pose,blink,opened,wind)
        if motion is not None:
            motion['actor']=(*base,r,s,s)
            motion['pose']=(pose,blink,opened,wind)
        for output,items in zip((tails,far,coat,limb,face),group):
            output.extend(items)
        return feet,hands
    def rush(strength):
        if strength>.02:speed.append(put('Rush'+str((f//2)%4),(960,408),0,1,alpha=clamp(strength)))
    def zipword(w,p,r,s):
        if s>.01:words.append(put(w,p,r,s))
    def hero_bird(p,s,d):
        if motion is not None:
            motion['bird']=('Goldfinch',*p,d,s,s)
        bird(f,p,s,d,gold)
        for i in range(1,15):
            q=rot(p,(-98-i*16, -30+14*sin(f*.3+i*.54)),d,s)
            speed.append(put('Shard'+str(i%2),q,i*39+f*7,s*(1-i/15)))
    if f<48:
        u=f/48
        camera(1.42+.34*u,-4+3*u,-145-94*u,16)
        for j in range(3):
            lines.append(draw(K,2+j,0,182+j*19-u*63,1920,-91+j*12-u*75))
        s=1.74+.53*u
        p=(755-82*u,663+114*u)
        lines.append(put('Roof',(p[0]+90*s,p[1]-3),0,s))
        pose=mix(squat,coil,.2+.19*sin(f*.17)+.59*ease((f-27)/17))
        pose[1]=keys(f,(0,-10),(22,4),(34,-9),(47,-5))
        plant(pose,False,57)
        cat(None,s,0,pose,keys(f,(0,.74),(12,.93),(16,.1),(18,1),(43,1)),False,0,(1,p))
        q=keys(f,(0,(1830,170)),(19,(1390,330)),(31,(1280,228)),(47,(1620,170)))
        hero_bird((q[0],q[1]+17*sin(f*.26)),.72+.39*u,-3+9*cos(f*.32))
        if 22<=f<=37:
            a=pulse(f-22,16)
            words.append(put('Blam1',(995,169),4,.92*a,.75*a))
            zipword('!Query',(995,165),-14,.84*a)
    elif f<72:
        t=f-48
        u=t/24
        camera(1.5,2)
        s=8.4+u*1.9+.55*cos(t*.6)*math.exp(-t*.3)
        p=(810-110*u,415)
        r=-9+3*u
        face.append(put('Jinx',p,r,s))
        h=keys(t,(0,.92),(6,.86),(9,.08),(11,1.22),(15,1),(24,.8))
        for j in range(2):
            pos=rot(p,(-10+54*j,0),r,s)
            face.append(put('Far iris' if j else 'Iris',pos,r-5+j*8,s if not j else -.8*s,s*h))
            if 11<=t<=22:
                fx.append(put('Gleam',rot(pos,(-17+3*(t-11),-6),r,s),t*6,2.7*sin(pi*(t-11)/12)))
        rush(.7)
        for j in [0,1]:
            k=1 if not j else -1
            b=j*816
            near.extend([poly(K,[(0,b),(1920,b),(1920,b+k*(32+110*j)),(0,b+k*(142-110*j))]),
                         draw(Y,7,0,b+k*(144-110*j),1920,b+k*(34+110*j))])
    elif f<120:
        t=f-72
        u=t/48
        camera(1.79-.46*u,-6+10*u,333-517*u,32)
        s=keys(t,(0,2.1),(17,1.52),(33,1.58),(48,1.04))
        p=(521+912*u,625-288*4*u*(1-u)+156*u*u)
        pose=keys(t,(0,coil),(5,push),(17,glide),(29,glide),(47,dive))
        cat(p,s,-10+u*u*41,pose,1,t>3,-12)
        lines.append(put('Roof',(800-3210*u,747+641*u),2,2))
        if t<15:
            sparks(fx,t,(552-3210*u,735+641*u),1.1,35,True)
        if 4<=t<22:zipword('ZIP!',(1409+191*u,546-382*u),-19,1.66*pulse(t-4,18))
        hero_bird((1260+481*u,265-91*sin(u*pi)+398*u**3),.93-.3*u,2+49*u*u)
        rush(.9-.7*sin(pi*u))
        flyby(f,112,near,lines)
    elif f<168:
        t=f-120
        u=t/48
        camera(1.54+u*.93,-12+37*u,20+97*u,0,'drop')
        p=(720+321*u,206+162*u)
        s=keys(t,(0,1.87),(19,.82),(32,.86),(47,1.49))
        pose=keys(t,(0,glide),(10,dive),(31,reach),(42,tuck),(48,surf))
        r=keys(t,(0,39),(18,61),(31,55),(45,-9),(48,0))
        cat(p,s,r,pose,1,True,14)
        hero_bird((1210+218*u,523+162*u+47*sin(t*.21)),.63+.23*u,54-70*u)
        rush(.95)
        for j in range(3):
            wire(lines,(960,1341-766*u+j*26),-19+14*u,.49)
        for j in (2,25,41):
            if j<=t<j+6:wire(near,(960,1200-(t-j)*298),-13+j*.9,1.9)
    elif f<192:
        t=f-168
        u=t/24
        camera(2.4+u*.23,6,-299+702*u,91)
        a=-7
        p=(915+112*u,583+31*math.exp(-.22*t)*sin(t*2))
        wire(lines,p,a,4)
        foot=point(p,179,a-90)
        far.append(put('Shin',point(foot,690,-109+13*u),71+13*u,7.5))
        limb.append(put('High top',foot,a,7.5))
        sparks(fx,t,p,1.85,77)
        electric(fx,f,point(p,640,173),p,.7+.26*sin(t*2))
        rush(.9)
        fx.append(put('Gleam',p,7*t,2+.52*sin(t)))
        if t<5:fx.insert(0,put('Blam0',p,t*7,3.3*(1-t/5)))
        zipword('KRRR!',(514-62*u,245+16*sin(t*2)),-11,1.95*pulse(t,24))
    elif f<240:
        t=f-192
        u=t/48
        camera(1.85-.37*u,3-6*u,681-1104*u,42)
        p=(756+285*u,694-81*u)
        s=1.64-.44*u+.14*cos(u*pi*2)
        pose=keys(t,(0,surf),(13,stand),(31,surf),(42,coil),(47,[54,5,42,96,-4,90,130,-4,-13,-26,157,201]))
        pose[4]=-4
        plant(pose,True,-118)
        pose[1]-=6+6*sin(t*.21)
        feet,_=cat(None,s,0,pose,1,t<42,0,(0,p))
        wire(lines,p,-4,1.12)
        sparks(fx,t,p,.88,36)
        if t<11 or t>35:electric(fx,f,point(p,350+86*sin(t),176),p,.47)
        fx.append(put('Gleam',p,t*6,1.2))
        for j in range(4):
            lines.append(draw(N,3-j*.4,0,90+j*19-64*u,1920,317+j*11-193*u))
        hero_bird((1487+127*sin(u*5),383+101*sin(t*.145)-150*u),1.05,-8+12*cos(t*.3))
        flyby(f,199,near,lines)
        flyby(f,230,near,lines)
        rush(.46)
    elif f<288:
        t=f-240
        u=t/48
        camera(1.59-.31*u,6-12*u,248-392*u,-15)
        p=(738+311*u,588-246*4*u*(1-u))
        s=keys(t,(0,1.44),(15,1.01),(27,1.31),(47,1.92))
        pose=keys(t,(0,push),(7,glide),(14,tuck),(23,tuck),(31,glide),(46,reach))
        r=keys(t,(0,-8),(7,-26),(29,352),(47,355))
        _,hands=cat(p,s,r,pose,1,not 10<t<25,-4)
        if 8<=t<34:
            # Two tapered brush arcs describe the travel of the spinning sneakers.
            a=ease((t-8)/7)*(1-ease((t-26)/8))
            for k,color in enumerate([C,P,M,Y]):
                arc=[point(p,239+12*k+i*.84,r-77*k-i*a*6) for i in range(29)]
                speed.append(strip(arc,[a*(7-k)*sin(i*pi/28) for i in range(29)],color))
            speed.append(put('Gleam',point(p,255,r),r,.95*a))
        wire(lines,(975,756+1140*u),-4,1.3)
        if t<11:sparks(fx,t,(970-66*t,744+24*t),1,36,True)
        q=mix((1490+130*sin(t*.18),263+87*sin(t*.23)),point(hands[0],94,-9),ease((t-32)/16))
        hero_bird(q,.94+.27*u,-14+10*sin(t*.3))
        rush(.42+.44*sin(u*pi))
    elif f<312:
        t=f-288
        u=t/24
        camera(2.08,6,-213,208)
        bg.append(poly((K,.63),'0 0 1920 0 1920 816 0 816'))
        wrist=(279+313*ease(t/15),605-60*ease(t/15))
        limb.append(put('Cuff',point(wrist,611,163),-17,9))
        limb.append(put('Reach',wrist,-17,9))
        dest=point(wrist,513,-17)
        p=mix((1505,311),point(dest,213,6),ease(t/15))
        hero_bird(p,2.99,-11+sin(t*.42)*6)
        if 4<t<15:
            electric(fx,f,dest,rot(p,(-74,-22),-11,2.99),.52+.05*(t-5))
            fx.append(put('Gleam',dest,t*8,.13*(t-4)))
        rush(.88)
        if t>=13:
            k=t-13
            fx.append(put('Blam0',dest,k*7,.7+.4*k))
            sparks(fx,k,dest,1.5,62,True)
            fx.append(put('Gleam',dest,k*2,1.3+k*.92))
            zipword('PAK!',(1291,248),-11,2.04*pulse(k,11))
            if k>=7:near.append(oval(P,*dest,102+160*(k-7)**2))
    else:
        t=f-312
        u=t/72
        camera(1.39-.22*u,-4+6*u,175-199*u,14)
        p=keys(t,(0,(990,544)),(19,(1050,493)),(33,(1235,482)),(72,(1248,482)))
        s=keys(t,(0,2.47),(15,1.54),(34,1.4),(72,1.49))
        pose=keys(t,(0,reach),(18,glide),(39,glide),(72,glide))
        pose[1]=2.9*sin(.17*t)
        _,hands=cat(p,s,-7+3*sin(t*.11),pose,keys(t,(0,1),(42,1),(44,.08),(46,1)),True,-5)
        if t<11:near.append(poly((P,round(1-ease(t/10),3)),'0 0 1920 0 1920 816 0 816'))
        if t<23:
            sparks(fx,t,(1330,314),1.56,84,True)
            rush(.9-t*.038)
        rng=random.Random(172)
        for j in range(22):
            a=rng.uniform(0,360)
            dist=rng.uniform(12,76)*t
            q=point((1360,313),dist,a)
            sz=rng.uniform(.36,1.5)*(.55+t/23)
            if -380<q[0]<2290 and -320<q[1]<1110:
                bird(t,q,sz,a+15*sin(t*.12+j),flock if j%3==0 else speed,j)
        q=point(hands[0],114+19*sin(t*.19),-16+12*sin(t*.16))
        hero_bird(q,.88,-14)
        if t>=24:
            k=t-24
            z=keys(k,(0,.15),(4,1.09),(8,.98),(12,1),(48,1.05))
            p=(538,422)
            words.append(put('Blam2',p,-9,3.68*z,1.94*z))
            words.append(put('LIVEWIRE',p,-9,1.54*z,2.12*z))
            if k<13:sparks(fx,k,p,1.44,43,True)
            if 9<k<31:words.append(put('Gleam',(104+42*(k-10),384-6*(k-10)),k*6,1.5*sin((k-10)*pi/21)))
    # Confetti moves at independent speeds, across cuts.
    rng=random.Random(739)
    for i in range(41):
        d=rng.uniform(.24,1.22)
        p=((rng.uniform(0,2010)-f*d*29)%2010-45,(rng.uniform(0,910)+d*f*7+54*sin(i+f*.08))%910-45)
        (near if i%4==0 else speed).append(put('Shard'+str(i%5),p,f*(i%7+1)+i*31,d,d*cos(i+f*.17)))
    return artboard

def print_screen():
    # An original two-ink screen, with a 6 px dot pitch, on transparent film.
    import numpy as np
    from PIL import Image
    y,a=np.indices((H,W))
    rng=np.random.default_rng(71)
    film=np.zeros((H,W,4),dtype=np.uint8)
    fibers=rng.normal(0,13,(H,W))
    cells=(np.cos((a*.92+y*.38)*1.04)+np.cos((y*.92-a*.38)*1.04))>1.14
    v=19*((a-960)/960)**6+9*((y-408)/408)**6
    ink=fibers+cells*24+v
    film[:,:,:3]=np.where((ink>0)[:,:,None],[19,7,38],[255,235,180])
    film[:,:,3]=np.abs(ink).astype('uint8')
    Image.fromarray(film).save(TEMP/'LIBRARY'/'print.png')

def cut(frames,pcm=None):
    props()
    print_screen()
    content=[[] for name in layers]
    for i,f in enumerate(frames):
        board=scene(f)
        for j,els in enumerate(board):
            content[j].append(x.frame(i,1,els,label=marks.get(f) if j==0 else None))
    paper='<DOMBitmapInstance libraryItemName="print.png"/>'
    tracks=[x.layer('Press texture',[x.frame(0,len(frames),[paper])],B)]
    tracks.extend(x.layer(name,data,[R,O,C,M][i%4]) for i,(name,data) in enumerate(zip(layers,content)))
    return build(tracks,len(frames),pcm)

if __name__=='__main__':
    if 'sample' in sys.argv:
        frames=[0,26,45,59,74,87,107,122,139,159,173,202,217,233,249,260,276,286,297,305,319,329,345,378]
        target=cut(frames)
        subprocess.run([PHX,'render',target,'--size','768x326','--out',TEMP/'check'],check=True)
    else:
        from score import compose
        target=cut(range(F),compose())
        subprocess.run([PHX,'render',target,'--out',target.with_suffix('.mp4')],check=True)
