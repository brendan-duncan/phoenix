"""Run from Phoenix's Commands menu or python tools/paint_city.py output.phx."""
from math import sin, cos, pi
from pathlib import Path
from random import Random
import sys

ROOT = Path(__file__).resolve().parents[1]
if "fl" in globals():
    # Embedded Phoenix has its own module named phoenix.
    sys.path.insert(0, str(ROOT/"python"/"phoenix"))
    try:
        from illustration import Embedded, PaintLayer, drawing
    finally:
        sys.path.pop(0)
else:
    sys.path.insert(0, str(ROOT/"python"))
    import phoenix
    from phoenix.illustration import PaintLayer, drawing


def paint(api):
    """Build an original city from editable drawings and two native paint canvases."""
    rng = Random(267)
    ink, rose, sun, plum = "#180F29", "#EA3C62", "#FFDA53", "#4A2154"
    api.call("new_document", width=1280, height=560)
    with drawing(api, "Paint sunset over the viaduct"):
        sky = PaintLayer(api, "Amber sky")
        sky.polygon([(0,0), (1280,0), (1280,560), (0,560)], "#FFDE80")
        for i in range(6):
            y = 41*i-84
            sky.stroke([(-20,y+140), (420,y), (880,y-50), (1290,y-260)],
                       "#F34B7060", 162, preset="Newsprint Wash")
        for i in range(17):
            x, y = rng.randrange(1220), rng.randrange(20,275)
            sky.stroke([(x-190,y+54,.1), (x,y,.8), (x+150,y-47,.2)],
                       "#F2526860", rng.randrange(8,36), preset="Chalk")
        sun_layer = PaintLayer(api, "Sun and distant roofs", "vector")
        sun_layer.polygon([(694+152*cos(i*pi/50), 235+152*sin(i*pi/50)) for i in range(100)],
                          "#FFF9C9")
        for i in range(38):
            x = 256+i*21
            y = rng.randrange(284,397)+35*sin(i*.4)
            w = rng.randrange(18,61)
            sun_layer.polygon([(x,y),(x+w,y-4),(x+w+21,490),(x+11,490)],
                              rng.choice(["#EA7770","#F7A56A","#DF6573"]), "#84345C", 1)
            sun_layer.polygon([(x,y),(x+6,y-1),(x+16,449),(x+11,450)], "#FFCF76")
            if i%3:
                sun_layer.cable((x+9,y-27),(x+11,y),0,color=plum,width=1.4)
        mist = PaintLayer(api, "Salt air", "bitmap")
        mist.stroke([(310,390), (760,325), (1040,351)], "#FFEE86AD",130,preset="Newsprint Wash")
        viaduct = PaintLayer(api,"Elevated railway","vector")
        for i in range(10):
            x = 155+i*97
            y = 345+x*.07
            arch = [(x,y),(x+98,y+7),(x+98,591),(x+87,591)]
            arch += [(x+49+38*cos(j*pi/18), y+93-49*sin(j*pi/18)) for j in range(19)]
            arch.extend([(x+11,591),(x,591)])
            viaduct.polygon(arch,"#C14B65",ink,3)
            viaduct.polygon([(x,y+13),(x+96,y+20),(x+96,y+26),(x,y+20)],plum)
        viaduct.cable((110,348),(1160,422),0,color=ink,width=8)
        viaduct.cable((110,346),(1160,420),0,color=sun,width=2)
        for i in range(3):
            x=438+i*108
            y=335+x*.07
            viaduct.polygon([(x,y-29),(x+102,y-22),(x+102,y+14),(x,y+7)],rose,ink,2)
            for j in range(6):
                left=x+5+16*j
                top=y-25+1.12*j
                viaduct.polygon([(left,top),(left+12,top+1),(left+12,top+16),(left,top+15)],
                                 sun if j%3 else "#7EFFDC",ink,1.6)
        for side, label in [(False,"West"),(True,"East")]:
            walls = PaintLayer(api, label+" balconies", "vector")
            def face(coords):
                return [(1280-x if side else x,y) for x,y in coords]
            walls.building(face([(315,124),(405,181),(467,580),(275,594)]),
                           floors=6,windows=3,wall="#F37B58",shadow="#803B5B",seed=13+side)
            walls.building(face([(73,-75),(312,78),(342,600),(-55,588)]),
                           floors=6,windows=4,wall="#46B3AE" if side else rose,
                           shadow="#3F2956",seed=45+side)
            walls.building(face([(-70,-97),(159,26),(152,610),(-90,611)]),
                           floors=4,windows=2,wall="#8C315B",shadow=plum,light="#FC775A")
            walls.hatch(face([(13,3),(146,67),(146,574),(4,574)]),spacing=7,
                        angle=56 if side else 124,width=2,color="#190D2A99")
            walls.stroke(face([(328,168),(348,313),(373,505)]),"#FC346996",68,preset="Screen Tone")
        wires=PaintLayer(api,"Catenary","vector")
        for j in range(4):
            wires.cable((-57,106+j*12),(1310,-111+j*7),113+j*6,color=ink,width=2.4 if j!=2 else 5)
        wires.cable((0,-123),(1250,263),94,color=ink,width=3)
        wires.cable((0,-110),(1250,270),94,color=ink,width=1.8)
        api.call("add_layer",name="Newsprint")
        api.call("set_layer_compositing",layer="Newsprint",adjustment=True,
                 effects=[dict(type="comicPrint",settings=dict(pitch=5,gain=10,grain=23,hatch=28,amount=27))])


if __name__ == "__main__":
    if "fl" in globals():
        paint(Embedded(fl))
    else:
        if len(sys.argv) != 2:
            raise SystemExit("Usage: python tools/paint_city.py output.phx")
        dest = Path(sys.argv[1]).resolve()
        with phoenix.Session() as session:
            paint(session)
            session.save(session.document, dest)
            session.export_png(session.document, dest.with_suffix(".png"), 0)
