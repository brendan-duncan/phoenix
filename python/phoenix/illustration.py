"""Procedural illustration for a Phoenix Session or an embedded Phoenix script."""
from contextlib import contextmanager
import json
from math import cos, sin, radians, hypot, ceil
from random import Random


class Embedded:
    """Adapt the embedded fl object to the Session.call interface."""
    def __init__(self, fl):
        self.fl = fl

    def call(self, operation, **arguments):
        return json.loads(self.fl.phoenixCall(operation, json.dumps(arguments)))


@contextmanager
def drawing(api, name="Paint illustration"):
    """Group a sequence of ordinary Phoenix edits into one undo step."""
    api.call("begin_edit", label=name)
    try:
        yield
    finally:
        api.call("end_edit")


def project(corners):
    """Map the unit square to a facade in TL, TR, BR, BL order."""
    if len(corners) != 4:
        raise ValueError("Give four corners in perimeter order")
    (x, y), (r, t), (u, v), (l, b) = corners
    a, c, e = r-u, l-u, x-r+u-l
    d, f, k = t-v, b-v, y-t+v-b
    det = a*f-c*d
    if abs(det) < 1e-8:
        raise ValueError("Degenerate perspective plane")
    g, h = (e*f-c*k)/det, (a*k-e*d)/det
    if min(1+g, 1+h, 1+g+h) <= 1e-8:
        raise ValueError("Use a convex perspective plane")

    def at(s, z):
        w = 1 + g*s + h*z
        return ((x+(r*(1+g)-x)*s+(l*(1+h)-x)*z)/w,
                (y+(t*(1+g)-y)*s+(b*(1+h)-y)*z)/w)
    return at


class PaintLayer:
    """Target a new or existing layer. Hybrid uses vector shapes and bitmap strokes."""
    def __init__(self, api, name, mode="hybrid", *, symbol=None, frame=1, create=True):
        if mode not in ("vector", "bitmap", "hybrid"):
            raise ValueError("Expected vector, bitmap or hybrid")
        self.api, self.mode = api, mode
        scope = {} if symbol is None else {"symbol": symbol}
        if create:
            api.call("add_layer", name=name, **scope)
        self.target = dict(scope, layer=name, frame=frame)

    def stroke(self, points, color, size, *, mode=None, **brush):
        medium = mode or ("vector" if self.mode == "vector" else "bitmap")
        return self.api.call("paint_stroke", points=[list(p) for p in points], mode=medium,
                             color=color, size=size, **brush, **self.target)

    def polygon(self, points, fill, stroke="none", width=1):
        pts = list(points)
        if len(pts) < 3:
            raise ValueError("A polygon needs at least three vertices")
        if self.mode == "bitmap":
            self.stroke(pts+[pts[0]], fill, 1, fill=True, softness=0)
            if stroke != "none":
                self.stroke(pts+[pts[0]], stroke, width, softness=0)
        else:
            data = "M" + " L".join(f"{x:.3f} {y:.3f}" for x, y in pts) + " Z"
            self.api.call("add_shape", path=data, fill=fill, stroke=stroke, strokeWidth=width,
                          **self.target)

    def hatch(self, region, *, angle=42, spacing=7, color="#180E32", width=1, **brush):
        """Even-odd intersections also handle concave polygons and horizontal edges."""
        if spacing <= 0 or len(region) < 3:
            raise ValueError("Hatching needs a polygon and positive spacing")
        c, s = cos(radians(angle)), sin(radians(angle))
        pts = [(x*c+y*s, y*c-x*s) for x,y in region]
        low, high = min(y for x,y in pts), max(y for x,y in pts)
        if (high-low)/spacing > 2048:
            raise ValueError("Increase spacing to stay within 2048 scanlines")
        for j in range(ceil((high-low)/spacing)):
            y = low + (j+.5)*spacing
            hits = sorted(a+(x-a)*(y-b)/(z-b) for (a,b),(x,z) in zip(pts,pts[1:]+pts[:1])
                          if min(b,z) <= y < max(b,z))
            for a,b in zip(hits[::2],hits[1::2]):
                if b-a > .2:
                    self.stroke([(a*c-y*s, a*s+y*c), (b*c-y*s, b*s+y*c)], color, width, **brush)

    def cable(self, start, end, sag=50, color="#130C28", width=3, **brush):
        """Sag is the midpoint drop in pixels relative to a taut line."""
        x,y = start
        dx,dy = end[0]-x,end[1]-y
        steps = min(256,max(12,ceil(hypot(dx,dy)/24)))
        return self.stroke([(x+t*dx, y+t*dy+4*t*(1-t)*sag)
                            for t in (i/steps for i in range(steps+1))], color, width, **brush)

    def building(self, corners, *, floors=4, windows=3, seed=1, wall="#EC7468",
                 shadow="#873B68", ink="#221531", light="#FFDE76", balcony=True):
        """Project cornices, inset windows, balconies and shadows onto one plane."""
        p = project(corners)
        if not (1 <= floors <= 64 and 1 <= windows <= 64 and floors*windows <= 512):
            raise ValueError("Use 1 to 64 rows and columns, at most 512 windows")
        rng = Random(seed)

        def panel(x,y,w,h,fill,edge="none",weight=1):
            self.polygon([p(x,y),p(x+w,y),p(x+w,y+h),p(x,y+h)],fill,edge,weight)

        panel(0,0,1,1,wall,ink,3)
        panel(0,0,.05,1,shadow)
        panel(.96,0,.035,1,light)
        for j in range(floors):
            y,h = j/floors,1/floors
            panel(0,y,1,.11*h,shadow)
            panel(-.018,y,1.036,.049*h,light,ink,1.4)
            for i in range(windows):
                w = .89/windows
                x = .055 + i*w
                panel(x+.07*w,y+.23*h,.75*w,.64*h,shadow)
                panel(x+.13*w,y+.18*h,.68*w,.61*h,ink,ink,1.4)
                paint = light if rng.random() < .3 else shadow
                for side in [.19,.48]:
                    panel(x+side*w,y+.28*h,.24*w,.44*h,paint)
                panel(x+.105*w,y+.16*h,.73*w,.054*h,light,ink)
            if balcony and j%2:
                panel(-.03,y+.81*h,1.06,.15*h,shadow,ink,2)
                panel(-.03,y+.66*h,1.06,.035*h,light,ink)
                for i in range(windows*4+1):
                    panel(i/(windows*4),y+.68*h,.009,.15*h,ink)
        return p
