"""Generate editable Phoenix brush studies and their previews with the native tools."""
from math import cos, pi, sin
from pathlib import Path
from random import Random
import sys

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "python"))
import phoenix
from phoenix.illustration import PaintLayer, drawing

INK, TEAL, ORANGE, PAPER = "#202B39", "#176672", "#D8522E", "#FBF8EF"
DRY = "Dry Bristle"


def curve(points, pressure=lambda t: .9, tilt=lambda t: (0, 0), count=44):
    """Sample a Bezier with pressure and two-axis tilt."""
    for i in range(count + 1):
        t = i / count
        row = points
        while len(row) > 1:
            row = [(x + t*(u-x), y + t*(v-y)) for (x, y), (u, v) in zip(row, row[1:])]
        yield (*row[0], pressure(t), *tilt(t))


def page(api, width, height):
    api.call("new_document", width=width, height=height)
    base = PaintLayer(api, "Ivory paper", "vector")
    base.polygon([(0, 0), (width, 0), (width, height), (0, height)], PAPER)


def sampler(api):
    page(api, 1400, 1080)
    with drawing(api, "Brush studies"):
        type_layer = PaintLayer(api, "Labels", "vector")

        def text(x, y, value, size=18, color=INK, bold=False):
            api.call("add_text", **type_layer.target, text=value, x=x, y=y, size=size,
                     font="Arial", color=color, bold=bold)

        text(60, 39, "Graphite & dry paint", 48, bold=True)
        text(1040, 63, "PHOENIX    /    BRUSH STUDIES", 18, TEAL, True)
        for x, label in [(62, "GRADE"), (235, "LIGHT TO FIRM"), (830, "UPRIGHT TO SIDE"), (1160, "1  /  2  /  4 PASSES")]:
            text(x, 140, label, 16, TEAL, True)
        for y in [114, 175, 792]:
            type_layer.polygon([(60,y), (1340,y), (1340,y+1), (60,y+1)], "#BCBEB2")
        labels = ["4H", "2H", "HB", "2B", "4B", "6B", "8B", "Mechanical", "Blue", "Red"]
        for i, label in enumerate(labels):
            preset = "Animation " + label if i >= 8 else label + " Pencil"
            layer = PaintLayer(api, preset, "vector")
            color = {} if i >= 8 else {"color": INK}

            def pencil(points, size):
                api.call("paint_stroke", **layer.target, points=list(points), size=size, preset=preset, **color)

            y = 212 + 60*i
            text(62, y-15, label, 23, bold=True)
            pencil(curve([(238,y+6),(414,y-39),(558,y+42),(749,y-7)],lambda t: .06+.94*t), 10)
            pencil(curve([(835,y+3),(967,y-7),(1087,y)],lambda t: .68, lambda t: (0,56*t)), 9)
            for j, times in enumerate([1, 2, 4]):
                x = 1163 + j*65
                for k in range(times):
                    pencil([(x,y+4+k*.32,.53),(x+35,y-4+k*.32,.53)], 18)

        for i, mode in enumerate(["vector", "bitmap"]):
            x = 60 + 660*i
            text(x, 830, "VECTOR" if not i else "BITMAP", 17, TEAL, True)
            text(x+117, 830, "Dry Bristle  +  6B Pencil", 17)
            paint = PaintLayer(api, mode.title() + " bristle comparison", mode)
            for j, color in enumerate([TEAL, ORANGE]):
                y = 936 + 55*j
                paint.stroke(curve([(x+28,y+7),(x+234,y-144),(x+370,y+124),(x+590,y-31)],
                                   lambda t: .53+.47*sin(t*pi)), color, 59, preset=DRY)
            paint.stroke(curve([(x+6,1017),(x+260,874),(x+391,1044),(x+595,910)],lambda t: .11+.88*t),
                         INK, 8, preset="6B Pencil")


def kingfisher(api):
    """Layered field sketch. Broad dry strokes carry the color, graphite defines the edges."""
    page(api, 1280, 960)
    rng = Random(531)
    sea, blue, navy, ice = "#04868B", "#175485", "#142D44", "#59CED0"
    gold, rust, dark = "#FFAB39", "#A43B24", "#162332"
    with drawing(api, "Kingfisher on a willow"):
        def layer(name):
            return PaintLayer(api, name, "vector")

        def shape(path, color):
            api.call("add_shape", **art.target, path=path, fill=color)

        def mark(points, color, size, preset=DRY, power=.9, side=0):
            art.stroke(curve(points, lambda t: power*(.32+.68*sin(pi*t)**.6),
                             lambda t: (side*.3, side*sin(pi*t)), 24),
                       color, size, preset=preset)

        def line(points, color=dark, size=3, grade="4B", power=.87, side=0):
            mark(points, color, size, grade+" Pencil", power, side)

        def dot(x, y, r, color):
            art.polygon([(x+r*cos(t*pi/18), y+r*sin(t*pi/18)) for t in range(36)], color)

        art = layer("Willow and water")
        for j in range(11):
            x, y = rng.uniform(36, 840), rng.uniform(676, 932)
            mark([(x,y),(x+126,y-4),(x+rng.uniform(177,415),y-12)], "#75ABAA45", rng.uniform(6,23))
        for x, y, sign in [(97,618,1),(258,736,-1),(1000,254,1),(1140,500,-1)]:
            line([(x,y+375),(x+124*sign,y+124),(x,y)], "#547B67", 3, "2B")
            for j in range(6):
                t = .1 + j*.12
                a, b = x+2*t*(1-t)*124*sign, y+375*t*t+248*t*(1-t)
                dx = (1 if j%2 else -1)*rng.uniform(42,99)
                mark([(a,b),(a+.22*dx,b-47),(a+dx,b-78)], rng.choice(["#428273AA","#92AA51AB"]), 23)
                line([(a,b),(a+.38*dx,b-48),(a+dx,b-78)], "#316554", 2, "HB")
        art = layer("Branch and talons")
        shape("M195 901 Q450 775 812 738 L1280 640 L1280 761 Q947 763 680 799 Q477 804 195 901Z", "#674838")
        for j in range(26):
            y = 650 + j*4
            mark([(1280,y),(785,y+84),(455,743+j*2),(170,913)], rng.choice(
                ["#9F623F", "#C39868", "#492F34", "#3D3332", "#6F463A"]), rng.uniform(5,19))
        for x in [563,696]:
            line([(x+26,668),(x,738),(x-13,765)], rust, 20,"8B")
            for j in range(3):
                a=x-20+j*16
                line([(x,742),(a-25,746),(a-28,778),(a-17,795)],dark,7,"6B")
                line([(x,742),(a-25,746),(a-28,778),(a-17,788)],ORANGE,5,"8B")
        art = layer("Tail and breast")
        shape("M742 525 L1112 724 L1045 728 L1090 769 L805 685Z", navy)
        for i in range(8):
            mark([(766,553+9*i),(903,615+10*i),(1110-i*6,720+i*6)], [ice,blue,TEAL,navy][i%4], 24)
        shape("M485 260 C314 463 406 714 655 735 Q782 737 918 631 L725 318Z", "#ED722B")
        for i in range(24):
            t = i/23
            mark([(484+154*t,310),(292+311*t,520),(494+152*t,769),(690+195*t,696-85*t)],
                 rng.choice([gold,"#F8982D","#FFC158"] if t<.4 else [ORANGE,"#F77D1F",rust]), 44)
        for i in range(14):
            x,y=rng.uniform(437,580), rng.uniform(434,589)
            line([(x,y),(x+5,y+23),(x+27,y+39)],gold if i%2 else rust,4,"2B",.75,22)
        line([(466,294),(287,531),(474,762),(687,734)], rust,5,"6B")
        art = layer("Crown and throat")
        shape("M355 255 C371 91 623 33 738 201 L824 377 L693 394 L481 338Z", TEAL)
        for i in range(14):
            t = i/13
            mark([(367+32*t,241+14*t),(397+71*t,81+92*t),(641,46+170*t),(759+28*t,259+98*t)],
                 rng.choice([blue,TEAL,sea,navy]), 40)
        for row in range(4):
            for j in range(12):
                x=421+j*23+row*6
                y=126+.0037*(x-548)**2+row*17
                line([(x,y),(x+9,y-6),(x+17,y+(x-550)/15)], ice, 6, "6B",rng.uniform(.52,1))
        shape("M368 245 Q538 165 770 305 L572 327 L421 292Z",navy)
        shape("M395 285 Q475 323 589 279 Q534 383 410 445 Q449 347 395 285Z", "#F6E7CB")
        mark([(416,301),(471,324),(422,421)], PAPER, 34)
        line([(395,289),(451,334),(405,458)], "#805F46", 3, "HB")
        for i in range(7):
            line([(435+i*14,302),(450+i*13,352),(424+i*12,410-i*6)],PAPER,6,"6B",.91,31)
        mark([(456,291),(561,269),(618,296),(533,348)],gold,47)
        mark([(475,282),(552,280),(579,293)], ORANGE,27)
        mark([(584,298),(638,274),(712,312)], PAPER,42)
        line([(411,435),(484,416),(557,342)],rust,5,"4B",.8,42)
        art = layer("Wing and flight feathers")
        shape("M579 403 C624 231 829 314 915 516 L1018 704 C772 682 557 609 579 403Z", navy)
        for i in range(15):
            t=i/14
            end=(1010-195*t,694-37*t)
            mark([(676-64*t,338+103*t),(853-212*t,345+242*t),end],
                 [sea,blue,TEAL,"#197E99",navy][i%5],42)
            line([(676-64*t,339+103*t),(854-212*t,345+242*t),end],ice if i%3==0 else navy,4,"4B")
        for i in range(9):
            x,y=604+14*i, 385-31*sin(i*.39)
            mark([(x,y),(x-27,y+100),(x+82,y+163)], [blue,sea,TEAL][i%3],50)
        for row in range(4):
            for i in range(7):
                x=617+row*26+i*24
                y=367+row*47+(.0028*(x-668)**2)
                line([(x,y),(x-6,y+16),(x+16,y+24)], ice if i%4 else "#F7E4B6", 6, "6B",.85)
        line([(580,396),(550,605),(843,689),(1021,705)], navy,5,"6B")
        line([(612,356),(703,243),(911,438),(1022,697)], blue,6,"4B")
        art = layer("Bill and eye")
        shape("M68 303 L375 219 L460 253 L389 297Z", dark)
        shape("M68 303 L420 265 L389 297Z",rust)
        line([(73,303),(303,266),(421,265)], navy,5,"8B")
        line([(117,291),(329,236),(383,233)],"#9ABDCF",4,"2B")
        line([(66,303),(276,304),(394,297)],dark,3,"6B")
        line([(382,214),(429,187),(524,208)],gold,12,"6B")
        for r,col in [(39,dark),(32,"#C39059"),(29,"#392B26"),(25,"#101729")]:
            dot(462,237,r,col)
        dot(452,226,8,PAPER)
        dot(476,246,3,ice)
        line([(417,242),(434,170),(520,223)],navy,7,"8B")
        line([(393,206),(458,140),(549,185)],ice,4,"2B")
        line([(367,231),(378,91),(594,68),(701,156)],TEAL,3,"HB")
        line([(356,243),(392,93),(559,80),(707,145)],blue,2,"2H")

def save(api, name, destination):
    file = destination / (name + ".phx")
    api.save(api.document, file)
    api.close(api.document)
    reopened = api.open(file)
    api.export_png(reopened, file.with_suffix(".png"), 0)
    api.close(reopened)


if __name__ == "__main__":
    dest = Path(sys.argv[1]) if len(sys.argv) > 1 else ROOT / "samples" / "brushes"
    dest.mkdir(parents=True, exist_ok=True)
    with phoenix.Session() as session:
        sampler(session)
        save(session, "brush-studies", dest)
        kingfisher(session)
        save(session, "kingfisher", dest)
