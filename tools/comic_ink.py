"""Phoenix command. Use selected artwork as a bounding box for a new drawing."""
from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1]/"python"/"phoenix"))
try:
    from illustration import Embedded, PaintLayer, drawing
finally:
    sys.path.pop(0)


def decorate(doc, command):
    bounds = doc.getSelectionRect()
    left, top, right, bottom = (bounds[k] for k in ("left", "top", "right", "bottom"))
    w, h = right-left, bottom-top
    if w < 2 or h < 2:
        raise ValueError("Select an area at least two pixels wide and high.")
    timeline = doc.getTimeline()
    symbol = timeline.libraryItem.name if timeline.libraryItem else None
    current = timeline.currentFrame + 1
    api = Embedded(fl)
    parts = command.lower().split()
    tool = parts[0] if parts else ""
    if tool not in ("facade", "hatch", "cable", "tone"):
        raise ValueError("Choose facade, hatch, cable or tone.")
    options = [float(v) for v in parts[1:]]
    label = "Comic " + tool
    scope = {"symbol": symbol} if symbol else {}
    names = {layer["name"] for layer in api.call("get_timeline", **scope)["layers"]}
    name = label
    index = 1
    while name in names:
        index += 1
        name = f"{label} {index}"
    box = [(left,top),(right,top),(right,bottom),(left,bottom)]

    if tool == "facade":
        floors, windows, slope = (options+[5,3,16][len(options):])[:3]
        if not (1 <= floors <= 32 and 1 <= windows <= 16 and -45 <= slope <= 45):
            raise ValueError("Use 1–32 floors, 1–16 windows and a roof slope from -45 to 45 percent.")
        box = [(left+.09*w, top+h*max(0,-slope)/100),
               (right-.09*w, top+h*max(0,slope)/100), *box[2:]]
    elif tool == "hatch":
        angle, space = (options+[45,8][len(options):])[:2]
        if space < 1:
            raise ValueError("Use at least one pixel between strokes.")
    elif tool == "cable":
        sag = options[0] if options else h*.46

    with drawing(api, label):
        art = PaintLayer(api, name, "bitmap" if tool=="tone" else "vector", symbol=symbol, frame=current)
        if current > 1:
            api.call("insert_keyframe", **art.target, blank=True)
        if tool == "facade":
            art.building(box, floors=int(floors), windows=int(windows), seed=index)
        elif tool == "hatch":
            art.hatch(box, angle=angle, spacing=space, color="#211034A8", width=2, preset="Dry India Ink")
        elif tool == "tone":
            art.stroke(box+[box[0]], "#59134778", 2, preset="Dot Shading", fill=True)
        else:
            art.cable((left,top), (right,top+h*.28), sag=sag, width=3)


def run():
    doc = fl.getDocumentDOM()
    if not doc or not doc.selection:
        alert("Select a drawing to set the bounds. Comic Ink draws on a new layer above it.")
        return
    command = prompt("Enter a tool and optional numbers.\n"
                     "facade 5 3 16   (floors, windows, slope %)\n"
                     "hatch 45 8   (angle, spacing)\n"
                     "cable 50   (sag)\ntone   (bitmap shading)", "facade 5 3 16")
    if command:
        try:
            decorate(doc, command)
        except ValueError as problem:
            alert(str(problem))


if __name__ == "__main__":
    run()
