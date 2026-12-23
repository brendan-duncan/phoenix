"""Rebuild Livewire with native classic tweens, graphic cycles, behaviors and effects."""
from math import sin, degrees, atan2, hypot, pi, log, exp
from xml.etree import ElementTree as ET
from xml.sax.saxutils import quoteattr
from urllib.parse import urlencode, quote
import subprocess
import sys

import film as f
from film import x, put, art, poly, draw, point, rot, W, H, F, K, V, B, R, D, C, T, O, M, Y, P
from score import compose

f.TEMP = f.ROOT/'build'/'livewire-edit'
f.TEMP.mkdir(exist_ok=True)
sys.path.insert(0, str(f.ROOT/'python'))
import phoenix
from phoenix.illustration import PaintLayer, drawing

project = f.OUT/'Livewire.phx'
movie = f.TEMP/'Livewire.mp4'
cuts = list(f.marks)[:-1]+[F]


def symbol(name, tracks):
    x.write_symbol(f.TEMP, name, tracks)
    f.symbols.append(name)
    return name


def behavior(name, **params):
    return name+'?'+urlencode(params, quote_via=quote)


def live(item, stack):
    if not stack:
        return item
    return item.replace('<DOMSymbolInstance ', '<DOMSymbolInstance phoenixBehaviors='+quoteattr(stack)+' ', 1)


def single(name, n, *items, start=0, end=None, color=C):
    last = n if end is None else end
    keys = [x.frame(0,start,[])] if start else []
    keys.append(x.frame(start,last-start,items))
    if last < n:
        keys.append(x.frame(last,n-last,[]))
    return x.layer(name,keys,color)


def read(xml):
    obj = ET.fromstring(xml)
    m = obj.find('matrix/Matrix')
    a,b,c,d,tx,ty = [float(m.get(k,v)) for k,v in zip(('a','b','c','d','tx','ty'),(1,0,0,1,0,0))]
    sx = max(.0001,hypot(a,b))
    return (obj.get('libraryItemName'),tx,ty,degrees(atan2(b,a)),sx,(a*d-b*c)/sx)


def simplify(values, errors):
    """Split at the largest normalized channel error. Limit turn per segment for classic tweens."""
    def split(a,b):
        if b-a<2:
            return [a]
        def error(i):
            k = (i-a)/(b-a)
            return max(abs(z-(u+(v-u)*k))/tol
                       for u,v,z,tol in zip(values[a],values[b],values[i],errors))
        i = max(range(a+1,b),key=error)
        if error(i)<=1:
            if abs(values[b][2]-values[a][2])<165:
                return [a]
            i = (a+b)//2
        return split(a,i)+split(i,b)
    return split(0,len(values)-1)+[len(values)-1] if len(values)>1 else [0]


def tween(label, samples, errors=(4,4,3,.035,.035), stack='', color=C):
    """Holds for empty/static intervals, one symbol per transform channel."""
    frames=[]
    start=0
    while start<len(samples):
        row=samples[start]
        end=start+1
        while end<len(samples) and ((samples[end] is None and row is None) or
                (row and samples[end] and row[0]==samples[end][0])):
            end+=1
        if row is None:
            frames.append(x.frame(start,end-start,[]))
        else:
            data=[]
            for _,px,py,r,s,h in samples[start:end]:
                if data:
                    r+=360*round((data[-1][2]-r)/360)
                data.append((px,py,r,s,h))
            indices=simplify(data,errors)
            if len(indices)>1 and data[indices[-2]]==data[-1]:
                indices.pop()
            for k,i in enumerate(indices):
                nxt=indices[k+1] if k+1<len(indices) else len(data)
                item=x.instance(row[0],*data[i],first_frame=start+i)
                moving=k+1<len(indices) and nxt-i>1 and data[i]!=data[nxt]
                frames.append(x.frame(start+i,nxt-i,[live(item,stack)],tween=moving))
        start=end
    return x.layer(label,frames,color)


def linear(label, n, name, keys, start=0, stop=None, stack='', color=C):
    """A local track, with optional leading and trailing blank spans."""
    end=n if stop is None else stop
    spans=[x.frame(0,start,[])] if start else []
    for j,(at,params) in enumerate(keys):
        after=keys[j+1][0] if j+1<len(keys) else end
        item=x.instance(name,*params,first_frame=at-start)
        spans.append(x.frame(at,after-at,[live(item,stack)],tween=j+1<len(keys)))
    if end<n:
        spans.append(x.frame(end,n-end,[]))
    return x.layer(label,spans,color)


def prepare():
    f.head()
    f.jacket()
    f.legs()
    f.props()
    f.print_screen()
    # Global background registration at the center for shot-scale and roll keys.
    for plate in ('sunrise','drop'):
        image=f'<DOMBitmapInstance libraryItemName="{plate}.png" phoenixPaint="1">{x.matrix(-960,-409)}</DOMBitmapInstance>'
        symbol(plate,[single('Hand painted light',1),single('Base paint',1,image)])
        symbol(plate+' ink',[single('Architectural ink',1)])
    art('Tram wire',draw(K,16,-2550,0,2550,0),draw(V,4,-2550,-4,2550,-4),
        draw(R,1.7,-2550,-7,2550,-7),draw(B,2,-2550,5,2550,5))
    art('Tram array',*[put('Tram wire',(0,i*53)) for i in range(3)])
    art('Cable set',*[draw(K,2+j,-500,-67+j*17,2500,202+j*20) for j in range(4)])
    art('Dash',poly(P,'0 0 760 -4 760 5'))
    art('Live current',poly(C,'0 -5 100 -5 100 5 0 5'),draw(P,4,0,0,100,0))
    art('Ember',poly(Y,'-108 0 0 -3 8 0 0 3',O,1),poly(P,'-51 0 0 -2 7 0 0 2'))
    art('Red silk',poly(R,'0 -12 100 -12 100 12 0 12'),draw(O,4,0,7,100,7))
    art('Crimson silk',poly(D,'0 -10 100 -10 100 10 0 10'),draw(M,3,0,6,100,6))
    art('Flash',f.oval(P,0,0,100))
    art('Shadow',poly((K,.63),'0 0 1920 0 1920 816 0 816'))
    art('Spot',put('Blam1',(0,0),4,.92,.75),put('!Query',(0,-4),-14,.84))
    art('Tail',*f.hero(7,(0,0),1,0,f.glide)[0][0][:3])
    # A graphic cycle with four wing extremes; negative height is represented
    # by a mirrored transform rather than a second drawing.
    def wing(back):
        keys=[]
        for i in (0,3,6,9,12):
            h=sin(i*pi/6)
            keys.append((i,(0,0,16 if back else -5,.89 if back else 1,
                            .27-.77*h if back else .21+.93*h)))
        return linear('Far wing' if back else 'Near wing',13,'Wing',keys)
    symbol('Goldfinch',[single('Glint',13,live(put('Gleam',(65,-61),0,.45),behavior('pulse',rate=2,amount=60))),
                          wing(False),single('Body',13,put('Fold')),wing(True)])
    art('Whorl',*[f.strip([point((0,0),239+12*k+i*.84,-77*k-i*6) for i in range(29)],
                          [(7-k)*sin(i*pi/28) for i in range(29)],color)
                   for k,color in enumerate([C,P,M,Y])])


def rig(name, samples):
    data={}
    for motion in samples:
        pose,blink,opened,wind=motion['pose']
        pieces,_,_=f.hero(0,(0,0),1,0,pose,blink,opened,wind)
        parts={}
        for i,prefix in [(4,'Head'),(3,'Near'),(2,'Body'),(1,'Far')]:
            for xml in reversed(pieces[i]):
                item=read(xml)
                part='Hand' if item[0] in ('Reach','Fist') else item[0]
                parts[prefix+' / '+part]=item
        neck=point((0,0),119,pose[0]-90)
        parts['Scarf / hem']=('Red silk',*neck,0,1,1)
        parts['Scarf / fold']=('Crimson silk',*neck,0,1,1)
        for label,value in parts.items():
            data.setdefault(label,[]).append(value)
    parents={'Head / Iris':'Head / Jinx','Head / Far iris':'Head / Jinx',
             'Head / Jinx':'Body / Flight','Head / Scarf':'Body / Flight','Head / Knot':'Head / Scarf'}
    for side in ('Near / ','Far / '):
        parents[side+'Sleeve']='Body / Flight'
        for child,parent in [('Cuff','Sleeve'),('Hand','Cuff'),('Shin','Denim'),('High top','Shin')]:
            parents[side+child]=side+parent
    tracks=[]
    for label,values in data.items():
        stack=''
        if label.startswith('Scarf'):
            hem=label.endswith('hem')
            end=rot((0,0),(-361,-41) if hem else (-264,32),wind)
            stack=behavior('inkRibbon',dx=round(end[0]),dy=round(end[1]),rate=1.37 if hem else 1.57,
                           amplitude=54 if hem else 45,segments=32,taper=34)
        # Phoenix multiplies the entire parent chain. Store the child's rest
        # offset and angle in its immediate parent's coordinates.
        parent=parents.get(label)
        if parent:
            values=[(part,*rot((0,0),(px-x0,py-y0),-turn),angle-turn,s,h)
                    for (part,px,py,angle,s,h),(_,x0,y0,turn,_,_) in zip(values,data[parent])]
        layer=tween(label,values,(1.8,1.8,2.4,.035,.065),stack,M if 'Head' in label else C)
        if label in parents.values():
            layer=layer.replace('<DOMLayer ',f'<DOMLayer layerRiggingIndex="{list(data).index(label)}" ')
        if parent:
            layer=layer.replace('<DOMFrame ',f'<DOMFrame parentLayerIndex="{list(data).index(parent)}" ')
        tracks.append(layer)
    tracks.append(single('Tail',len(samples),live(put('Tail'),behavior('oscillate',motion='Turn',amount=22,period=1.25))))
    return symbol(name,tracks)


def particles(**changes):
    params=dict(rate=44,life=.53,direction=176,spread=41,speed=1190,gravity=140,
                speedRandom=35,turn='true',spin=0,fade='true',startSize=135,
                endSize=15,seed=415)
    return behavior('particles',**dict(params,**changes))


def shots(start,finish):
    n=finish-start
    samples=[]
    for i in range(start,finish):
        channels={}
        channels['board']=f.scene(i,channels)
        samples.append(channels)
    def channel(label,key,**opts):
        return tween(label,[s.get(key) for s in samples],**opts)
    def find(label,idx,name,occurrence=0,**opts):
        def get(s):
            items=[read(it) for it in s['board'][idx] if it.startswith('<DOMSymbolInstance') and
                   f'libraryItemName="{name}"' in it]
            return items[occurrence] if len(items)>occurrence else None
        return tween(label,[get(s) for s in samples],**opts)
    tracks={key:[] for key in root}
    close=tracks['Foreground']
    letters=tracks['Lettering']
    hero=tracks['Jinx']
    fx=tracks['Contact']
    lines=tracks['Tramway']
    rush=tracks['Motion accents']
    if 'pose' in samples[0]:
        actor=rig('Poses '+str(start+1),samples)
        hero.append(tween('Flight path',[(actor,*s['actor']) for s in samples],(4,4,3,.026,.026)))
    if 'bird' in samples[0]:
        tracks['Goldfinch'].append(channel('Flight path','bird',errors=(6,6,4,.05,.05)))
    camera_keys(start,[s['camera'] for s in samples])
    if start==0:
        lines.extend([find('Roof',12,'Roof'),linear('Telephone lines',n,'Cable set',
                       [(0,(0,189,-13)),(47,(0,112,-13))])])
        letters.append(single('Alert',n,live(put('Spot',(995,169)),behavior('comicImpact',duration=9)),start=22,end=38))
    if start==48:
        hero.extend([find('Near eye',6,'Iris'),find('Far eye',6,'Far iris'),find('Face',6,'Jinx')])
        for j in range(2):
            fx.append(find('Light '+str(j+1),4,'Gleam',j,errors=(8,8,8,.22,.22)))
        close.append(single('Borders',n,*[e for e in samples[0]['board'][2] if e.startswith('<DOMShape')]))
    if start in (72,192):
        close.append(find('Passing pylons',2,'Pylon'))
    if start==72:
        lines.append(find('Takeoff',12,'Roof'))
        fx.append(single('Dust',n,live(put('Shard1',(519,732)),particles(emitFor=.12,spread=140))))
    if start==120:
        lines.append(linear('Three rails',n,'Tram array',[(0,(960,1341,-19,.49,.49)),(47,(960,590,-5,.49,.49))]))
        for i in (2,25,41):
            close.append(linear('Rail '+str(i),n,'Tram wire',[(i,(960,1200,-13+i*.9,1.9,1.9)),
                         (i+5,(960,-290,-13+i*.9,1.9,1.9))],start=i,stop=i+6))
    if start in (168,192):
        detail=start==168
        a=-7 if detail else -4
        scale=4 if detail else 1.12
        contact=[(915,583),(1022,583)] if detail else [(756,694),(1035,615)]
        def slide(label,item,scale,angle=0,stack=''):
            return linear(label,n,item,[(j*(n-1),(*p,angle,scale,scale)) for j,p in enumerate(contact)],stack=stack)
        lines.append(slide('Grind','Tram wire',scale,a))
        fx.extend([slide('Glint','Gleam',2 if detail else 1.1,stack=behavior('spin',speed=151)),
                   slide('Scrape','Ember',1,stack=particles(warm=.46,rate=136 if detail else 74,
                         speed=1930 if detail else 1020,spread=39,direction=178)),
                   slide('Electricity','Live current',1,stack=behavior('inkRibbon',style='Electric',
                         dx=-610 if detail else -310,dy=75 if detail else 21,amplitude=26,rate=3.5,segments=19))])
        if detail:
            hero.extend([find('Trainer',7,'High top',errors=(5,5,4,.1,.1)),
                         find('Leg',9,'Shin',errors=(8,8,5,.1,.1))])
            fx.append(find('Contact',4,'Blam0'))
        else:
            lines.append(linear('Power lines',n,'Cable set',[(0,(0,57,2)),(47,(0,3,-2))]))
    if start==240:
        lines.append(linear('Takeoff',n,'Tram wire',[(0,(975,756,-4)),(10,(975,1030,-4))]))
        rush.append(linear('Turn',n,'Whorl',[(8,(800,457,-25,.1,.1)),(14,(830,377,58,1,1)),
                            (20,(870,354,187,1,1)),(26,(910,345,325,1,1)),(33,(960,398,372,.04,.04))],start=8,stop=34))
    if start==288:
        hero.extend([find('Glove',7,'Reach'),find('Sleeve',7,'Cuff')])
        lines.append(single('Shade',n,put('Shadow')))
        fx.extend([find('Impact',4,'Blam0'),find('Light',4,'Gleam'),
            linear('Arc',n,'Live current',[(5,(846,443,0,1,1)),(13,(1066,393,0,1,1))],
                   start=5,stop=14,stack=behavior('inkRibbon',style='Electric',dx='@5=394;13=30',dy=-57,rate=3.4)),
            single('Sparks',n,live(put('Ember',(1070,390)),particles(emitFor=.1,rate=420,spread=360)),start=13)])
        close.append(linear('White out',n,'Flash',[(20,(1070,390,0,1,1)),(23,(1070,390,0,15,15))],start=20))
    if start==312:
        close.append(linear('Release',n,'Flash',[(0,(1090,396,0,15,15,1)),(10,(1090,396,0,15,15,0))],stop=11))
        for j in range(2):
            target=tracks['Flock'] if j else rush
            target.append(single('Paper birds',n,live(put('Goldfinch',(1360,313)),particles(
                rate=92,emitFor=.15,speed=1010 if j else 704,speedRandom=62,seed=41+j,life=2.85,
                startSize=52,endSize=310,gravity=0,spread=360,spin=15,turn='true'))))
        letters.extend([find('Glint',1,'Gleam',errors=(12,12,10,.19,.19)),
                        find('Title',1,'LIVEWIRE'),find('Splash',1,'Blam2')])
    if start in (72,168,288):
        title={72:'ZIP!',168:'KRRR!',288:'PAK!'}[start]
        letters.append(find('Lettering',1,title,errors=(10,17,8,.12,.12)))
    if start not in (0,312):
        rush.append(single('Focus rays',n,live(put('Dash',(960,408),alpha=.64),
            behavior('speedLines',count=63,radius=545,drift=564,speed=1.3,seed=574))))
    for key,layers in tracks.items():
        instances=[]
        if layers:
            name=symbol(key+' '+str(start+1),layers)
            instances=[put(name)]
        root[key].append(x.frame(start,n,instances))


root={name:[] for name in ('Lettering','Foreground','Flock','Contact','Goldfinch','Jinx','Motion accents','Tramway')}
camera=[]


def camera_keys(start, frames):
    # Invert the shot transforms about the stage center. Phoenix interpolates
    # camera zoom as a ratio, so measure zoom error in log space.
    values=[]
    for _,px,py,angle,zoom,_ in frames:
        pos=rot((960,408),(960-px,408-py),-angle,1/zoom)
        values.append((*pos,-angle,log(zoom)))
    keys=simplify(values,(4,4,.5,.012)) if values[0]!=values[-1] else [0]
    for i,j in enumerate(keys):
        px,py,a,z=values[j]
        end=keys[i+1] if i+1<len(keys) else len(values)
        attr=(f' phoenixCameraX="{px:.4f}" phoenixCameraY="{py:.4f}"'
              f' phoenixCameraRotation="{a:.4f}" phoenixCameraZoom="{100*exp(z):.5f}"')
        camera.append(x.frame(start+j,end-j,[],tween=i+1<len(keys),extra=attr))


def plane(label, suffix, depth):
    return x.layer(label,[x.frame(start,end-start,[put(name+suffix,(960,408))])
                          for name,start,end in [('sunrise',0,120),('drop',120,168),('sunrise',168,F)]],
                   C,extra=f' phoenixDepth="{depth}"')

def backdrop(session):
    with drawing(session,'Ink the market district'):
        # The panoramas are registered by their centers. Keep the middle clear for action.
        for plate in ('sunrise','drop'):
            ink=PaintLayer(session,'Architectural ink','vector',symbol=plate+' ink',create=False)
            light=PaintLayer(session,'Hand painted light','bitmap',symbol=plate,create=False)
            if plate=='sunrise':
                ink.building([(-910,-345),(-803,-222),(-678,460),(-1050,455)],
                             floors=6,windows=3,wall='#B84268',shadow='#542557',light='#FFBA48')
                ink.hatch([(-906,-318),(-871,-288),(-904,401),(-1040,415)],angle=31,
                          spacing=9,color=K,width=2,preset='Dry India Ink')
                for j in range(3):
                    ink.cable((-965,-343+j*17),(969,-468+j*7),152+j*11,color=K,width=2+j*.45)
                light.stroke([(-401,-294),(-222,-315),(61,-370)],'#FFF8A080',119,preset='Newsprint Wash')
                light.stroke([(651,-383),(707,-186),(765,48)],'#FF4A5860',160,preset='Dot Shading')
            else:
                for j in range(2):
                    ink.cable((-975,264-j*21),(973,-317-j*19),42,color=K,width=4-j)
                light.stroke([(-250,250),(-66,150),(253,-49)],'#FFFFA85B',160,preset='Newsprint Wash')


def produce():
    prepare()
    for a,b in zip(cuts,cuts[1:]):
        shots(a,b)
    labels=[x.frame(a,b-a,[],label=f.marks[a]) for a,b in zip(f.marks,list(f.marks)[1:]+[F])]
    press=behavior('comicPrint',pitch=6,angle=23,gain=5,grain=11,register=1.7,edge=45,hatch=18,amount=14)
    adjustment=x.layer('Comic Print',[x.frame(0,F,[])],M,
                       ' phoenixAdjustmentLayer="true" phoenixAdjustments='+quoteattr(press))
    tracks=[x.layer('Shots',labels,Y),adjustment,
            single('Fibers',F,'<DOMBitmapInstance libraryItemName="print.png"/>'),
            single('Loose ink',F,live(put('Shard1',(960,408)),particles(warm=3.6,rate=19,life=3,
                   width=2210,height=1060,direction=169,speed=394,spread=18,gravity=6,spin=200,
                   startSize=115,endSize=28,turn='false')))]
    tracks.extend(x.layer(key,keys,[M,C,O,Y][i%4]) for i,(key,keys) in enumerate(root.items()))
    # The character motion and type are composed in screen space.
    tracks=[track.replace('<DOMLayer ','<DOMLayer attachedToCamera="true" ') for track in tracks]
    tracks.insert(1,x.layer('Camera',camera,C,extra=' layerType="guide" phoenixCamera="true"'))
    tracks.extend([plane('Ink balconies and wires',' ink',-47),plane('Painted city','',0)])
    source=f.build(tracks,F,compose(),target=f.TEMP/'animation.phx')
    with phoenix.Session(str(f.PHX)) as session:
        doc=session.open(source)
        backdrop(session)
        session.save(doc,project)
    subprocess.run([f.PHX,'render',project,'--out',movie],check=True)


if __name__=='__main__':
    produce()
