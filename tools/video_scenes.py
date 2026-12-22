"""Small XFL sets and capture-window scripts for the Phoenix guide."""
from dataclasses import dataclass
import math


@dataclass
class Clip:
    slug: str
    title: str
    tool: str
    page: str
    scene: str
    setup: str
    beats: tuple


clips = []


def demo(slug, title, tool, scene, *beats, setup='', page='selecting'):
    clips.append(Clip(slug, title, tool, page, scene, setup, beats))


def shape(points, fill='', ink='', width=6, obj=True):
    edges = ''.join(('!' if not i else '|') + f'{round(x*20)} {round(y*20)}'
                    for i, (x, y) in enumerate(points))
    styles = attrs = ''
    if fill:
        styles += f'<fills><FillStyle index="1"><SolidColor color="{fill}"/></FillStyle></fills>'
        attrs += ' fillStyle1="1"'
    if ink:
        styles += (f'<strokes><StrokeStyle index="1"><SolidStroke weight="{width}" scaleMode="normal">'
                   f'<fill><SolidColor color="{ink}"/></fill></SolidStroke></StrokeStyle></strokes>')
        attrs += ' strokeStyle="1"'
    drawing = ' isDrawingObject="true"' if obj else ''
    return f'<DOMShape{drawing}>{styles}<edges><Edge{attrs} edges="{edges}"/></edges></DOMShape>'


def disc(x, y, r, fill):
    return shape([(x + r*math.cos(i*math.pi/40), y + r*math.sin(i*math.pi/40))
                  for i in range(81)], fill)


navy = '#22345C'
coral = '#FC6849'
teal = '#19AEAA'
gold = '#FFBD48'
sunset = (disc(574, 148, 76, gold)
          + shape([(0, 230), (124, 136), (346, 308), (0, 370), (0, 230)], '#F8B69F')
          + shape([(370, 330), (712, 162), (800, 221), (800, 370), (370, 370), (370, 330)], '#DA9BA7')
          + shape([(0, 289), (194, 244), (500, 346), (800, 248), (800, 370), (0, 370), (0, 289)], '#657AA6'))


def ridge(y=185):
    return shape([(x, y) for x in range(160, 641, 60)], ink=navy, width=8)


def heading(y=130):
    return f"""<DOMStaticText left="0" top="0" width="700" height="92">
<matrix><Matrix tx="50" ty="{y}"/></matrix><textRuns><DOMTextRun><characters>Into the Sky</characters>
<textAttrs><DOMTextAttrs face="ArialMT" size="74" bold="true" fillColor="{navy}" alignment="center"/>
</textAttrs></DOMTextRun></textRuns></DOMStaticText>"""


def document(folder, scene):
    backdrop = sunset
    media = ''
    diamond = [(400, 44), (538, 134), (400, 309), (262, 134), (400, 44)]
    if scene == 'ridge':
        art = [ridge()]
    elif scene == 'words':
        backdrop = ''
        art = [heading()]
    elif scene == 'morph':
        art = [shape([(230, 185), (350, 96), (470, 185), (350, 274), (230, 185)], teal, obj=False),
               shape([(276, 271), (320, 50), (610, 94), (531, 288), (276, 271)], coral, obj=False)]
    elif scene == 'empty':
        art = ['']
    elif scene == 'canvas':
        backdrop = ''
        art = ['']
    elif scene == 'stroke':
        art = [shape([(160, 185), (640, 185)], ink=navy, width=10)]
    elif scene == 'arm':
        art = [shape([(160, 124), (280, 124), (400, 124), (520, 124), (640, 124),
                      (692, 185), (640, 246), (520, 246), (400, 246), (280, 246),
                      (160, 246), (108, 185), (160, 124)], teal, navy)]
    elif scene in ('merge', 'fill', 'ink'):
        art = [shape(diamond, '' if scene == 'fill' else coral, '' if scene == 'ink' else navy, obj=False)]
    elif scene == 'gradient':
        gradient = ('<RadialGradient><matrix><Matrix a="0.16" d="0.16" tx="400" ty="170"/></matrix>'
                    '<GradientEntry color="#FFE37E" ratio="0"/><GradientEntry color="#EC4656" ratio="1"/>'
                    '</RadialGradient>')
        art = [shape(diamond, coral, navy).replace(f'<SolidColor color="{coral}"/>', gradient)]
    elif scene == 'flight':
        art = [disc(144 + 16*i, 233 - 148*math.sin(i*math.pi/32), 40, coral) for i in range(33)]
    elif scene in ('clip', 'mini', 'travel', 'motes', 'motion', 'path', 'bars', 'source', 'counter'):
        library = folder / 'LIBRARY'
        library.mkdir()
        local = shape([(x-400, y-170) for x, y in diamond], coral, navy)
        local += shape([(0, -126), (138, -36), (0, 139), (0, -126)], gold, navy)
        if scene == 'bars':
            local = shape([(-26, 0), (-26, -72), (26, -72), (26, 0), (-26, 0)], teal)
        (library / 'Kite.xml').write_text(f"""<DOMSymbolItem xmlns="http://ns.adobe.com/xfl/2008/" name="Kite">
<timeline><DOMTimeline name="Kite"><layers><DOMLayer name="Kite"><frames><DOMFrame index="0">
<elements>{local}</elements></DOMFrame></frames></DOMLayer></layers></DOMTimeline></timeline></DOMSymbolItem>""")
        media = '<symbols><Include href="Kite.xml"/></symbols>'
        def kite(x, y, scale):
            return (f'<DOMSymbolInstance libraryItemName="Kite"><matrix><Matrix a="{scale}" d="{scale}" '
                    f'tx="{x}" ty="{y}"/></matrix><transformationPoint><Point/></transformationPoint></DOMSymbolInstance>')

        scale = {'motes': 0.08, 'mini': 0.22, 'motion': 0.68, 'source': 0.08}.get(scene, 1)
        art = [kite(400, 170, scale)]
        if scene == 'bars':
            art = [kite(400, 282, 1)]
        elif scene == 'source':
            backdrop = kite(100, 170, 0.22)
        elif scene == 'path':
            art = [kite(132, 184, 0.32)]
        elif scene == 'counter':
            art = [heading(70)]
            backdrop = kite(100, 253, 0.22)
        elif scene == 'travel':
            art = [kite(x, 170, 0.52) for x in (165, 635)]
    elif scene == 'bitmap':
        media = '<media><DOMBitmapItem name="Sky.png" href="Sky.png" frameRight="16000" frameBottom="7400"/></media>'
        fill = '<BitmapFill bitmapPath="Sky.png"><matrix><Matrix a="20" d="20"/></matrix></BitmapFill>'
        art = [shape([(0, 0), (800, 0), (800, 370), (0, 370), (0, 0)], coral, obj=False)
               .replace(f'<SolidColor color="{coral}"/>', fill)]
        backdrop = ''
    elif scene == 'kite':
        art = [shape(diamond, coral, navy)]
    elif scene == 'open':
        art = [shape([(334, 90), (236, 176), (400, 300), (564, 176), (466, 90)], ink=navy, width=8)]
    elif scene == 'tween':
        art = [ridge(y) for y in (185, 215, 245)]
    elif scene == 'peak':
        art = [shape([(160, 230), (280, 185), (400, 75), (520, 185), (640, 230)], ink=navy, width=8)]
    elif scene == 'curve':
        art = [shape([(40, 200), (400, 200)], ink=navy, width=8).replace(
            '!800 4000|8000 4000', '!4400 5200[8000 400 11600 5200')]
    else:
        raise ValueError(f'Unknown scene {scene}')
    duration = 60 if scene in ('clip', 'mini', 'words', 'motes', 'motion', 'source', 'path', 'counter') else 1
    if scene in ('travel', 'morph'):
        duration = 40
    guide = ''
    if scene == 'path':
        guide = ('<DOMLayer name="Stroke"><frames><DOMFrame index="0" duration="60"><elements>' +
                 shape([(132, 184), (268, 117), (380, 107), (548, 131), (662, 221)], ink=navy, width=4) +
                 '</elements></DOMFrame></frames></DOMLayer>')
    frames = ''
    for index, elements in enumerate(art):
        tween = ' tweenType="shape"' if scene == 'tween' and not index else ''
        frames += f'<DOMFrame index="{index * duration}" duration="{duration}"{tween}><elements>{elements}</elements></DOMFrame>'
    back_frames = f'<DOMFrame index="0" duration="{len(art)*duration}"><elements>{backdrop}</elements></DOMFrame>'
    if scene == 'counter':
        back_frames = (f'<DOMFrame index="0" duration="55" tweenType="motion"><elements>{backdrop}</elements></DOMFrame>'
                       f'<DOMFrame index="55" duration="5"><elements>{kite(700, 253, 0.22)}</elements></DOMFrame>')
    (folder / 'DOMDocument.xml').write_text(f"""<DOMDocument xmlns="http://ns.adobe.com/xfl/2008/"
width="800" height="370" frameRate="25" backgroundColor="#FFF4DE">{media}<timelines>
<DOMTimeline name="Scene 1"><layers>{guide}<DOMLayer name="Drawing"><frames>{frames}</frames></DOMLayer>
<DOMLayer name="Landscape" locked="true"><frames>{back_frames}</frames></DOMLayer></layers></DOMTimeline></timelines></DOMDocument>""",
                                            encoding='utf-8')


point = 'menu Modify>Shape>Point Editing>'
soft = point + 'Soft Selection\ndialog "Radius (shape units)=210" Falloff=Linear press=OK\n' + point + 'Point Settings'
select = 'click 400,185\nselected shape\n'
demo('soft-selection', 'Subselection / Soft Selection', 'Subselection', 'ridge',
     ('Choose Modify > Shape > Point Editing > Soft Selection. Click a path.', 'click 400,185\nselected shape'),
     ('Drag one point. Neighbors move less as the distance grows.', 'drag 400,185 400,66\nexpect Move Anchor'),
     setup=soft)
demo('pin-point', 'Subselection / Pin Point', 'Subselection', 'ridge',
     ('With Soft Selection on, right-click a neighbor and choose Pin Point.', 'context 340,185 Pin Point'),
     ('Pull the middle point. The pin stops the falloff on the left.', 'drag 400,185 400,72\nexpect Move Anchor'),
     setup=select + soft)
demo('insert-point', 'Insert Point / Tangent handles', 'Insert Point', 'curve',
     ('Click on the curve to split it without changing its outline.', 'click 400,140\nexpect Insert Point'),
     ('Drag the round handle. The opposite handle follows.', 'drag 460,140 477,207\nexpect Move Handle'),
     page='drawing-tools')

demo('subselection', 'Subselection / Move several points', 'Subselection', 'peak',
     ('Click the outline, then click one of its square points.', 'click 280,185\nclick 280,185'),
     ('Shift-click a second point to add it.', 'click 520,185 shift'),
     ('Drag either selected point to move both shoulders.', 'drag 520,185 520,123\nexpect Move Anchor'))
demo('cancel-point', 'Subselection / Cancel a drag', 'Subselection', 'ridge',
     ('Select the path and begin dragging a point.',
      'click 400,185\nstroke 400,185 400,125 400,80 hold'),
     ('Press Escape before releasing the mouse.',
      'key Escape\nrelease\nanchor 4 400,185'),
     page='selecting')
demo('bezier-gestures', 'Insert Point / Linear and Bezier', 'Insert Point', 'peak',
     ('Alt-drag from a corner to pull out two handles.', 'drag 400,75 510,94 alt\nexpect Convert Anchor'),
     ('Alt-drag a handle to change just that side.', 'drag 510,94 510,43 alt\nexpect Move Handle'),
     ('Alt-click the point to restore the corner.', 'click 400,75 alt\nexpect Convert Anchor'),
     page='drawing-tools')
demo('bezier-menu', 'Subselection / Convert points', 'Subselection', 'peak',
     ('Right-click the peak and choose Convert to B\u00e9zier.', 'context 400,75 Convert to B\u00e9zier\nexpect Convert Anchor'),
     ('Right-click again and choose Convert to Linear.', 'context 400,75 Convert to Linear\nexpect Convert Anchor'),
     setup='click 400,75')
demo('one-sided', 'Soft Selection / Direction', 'Subselection', 'ridge',
     ('In Point Settings, set Direction to Next and Falloff to Linear.', soft.replace('press=', 'Direction=Next press=')),
     ('Drag up. Only the following points share the movement.', 'drag 400,185 400,66\nexpect Move Anchor'),
     setup=select)
demo('radius', 'Soft Selection / Adjust the radius', 'Subselection', 'ridge',
     ('Start a drag with Soft Selection on. Keep holding the button.', 'stroke 400,185 400,136 400,80 hold'),
     ('Scroll up to widen the radius, then release.', 'wheel 2\nhold 10\nwheel 2\nhold 10\nwheel 2\nhold 12\nrelease'),
     setup=select + soft.replace('210', '110'))
demo('point-inspector', 'Subselection / Point Inspector', 'Subselection', 'peak',
     ('Right-click the peak and choose Point Inspector.', 'dialog Y=150 press=OK\ncontext 400,75 Point Inspector'),
     ('Set Y to 150 to lower the tip precisely.', 'expect Point Inspector\nanchor 2 400,150'),
     setup='click 400,75')
demo('slide-point', 'Subselection / Slide Point', 'Subselection', 'ridge',
     ('Right-click an anchor and choose Slide Point. Set it to 80%.',
      'dialog "Position on combined segment (%)=80" press=OK\ncontext 400,185 Slide Point\nexpect Slide Point'),
     ('Pull the relocated point up to check the new spacing.', 'drag 436,185 436,76\nexpect Move Anchor'),
     setup=select)
demo('mirror', 'Subselection / Mirror Point Edits', 'Subselection', 'peak',
     ('In Point Settings, set the vertical mirror axis to X = 400.',
      'dialog "Axis position=400" press=OK\n' + point + 'Point Settings'),
     ('Enable Mirror Point Edits. Drag one shoulder to move both.',
      point + 'Mirror Point Edits\ndrag 280,185 246,105\nexpect Move Anchor\nanchor 3 554,105'),
     setup='click 400,75')
demo('preserve-area', 'Subselection / Preserve Area', 'Subselection', 'kite',
     ('Enable Preserve Area and Reference Silhouette on a closed path.',
      point + 'Preserve Area\n' + point + 'Reference Silhouette\nclick 400,44'),
     ('Pull one side out. Free points adjust to compensate.', 'drag 262,134 133,134\nexpect Move Anchor'))
demo('curvature', 'Subselection / Curvature Comb', 'Subselection', 'curve',
     ('Turn on Curvature Comb to see how sharply the path bends.',
      point + 'Curvature Comb\nclick 400,140'),
     ('Enable Reference Silhouette. Compare the new and old curves.',
      point + 'Reference Silhouette\ndrag 400,140 340,240\nexpect Move Anchor'),
     setup='tool "Insert Point"\nclick 400,140\ntool Subselection')
demo('snap-tangents', 'Insert Point / Snap Tangents', 'Insert Point', 'curve',
     ('Enable Snap Tangents to 15 Degrees. Click the curve.', point + 'Snap Tangents to 15 Degrees\nclick 400,140'),
     ('Drag the handle in an arc to step between angles.', 'stroke 460,140 510,160 500,200 470,235 410,260\nexpect Move Handle'),
     page='drawing-tools')
for style, hint in [('Symmetric', 'Drag a handle. Both sides keep the same length.'),
                    ('Smooth', 'Drag a handle. The opposite one turns without stretching.'),
                    ('Broken', 'Drag one handle to change the curve on just that side.'),
                    ('Auto Bezier', 'Move a neighboring point to recalculate the tangent.')]:
    demo('anchor-' + style.split()[0].lower(), 'Anchor Type / ' + style, 'Subselection', 'peak',
         (f'Right-click the peak. Choose Anchor Type > {style}.',
          f'context 400,75 Anchor Type>{style}\nexpect Set Anchor Type'),
         (hint, 'drag 280,185 230,110\nexpect Move Anchor' if style.startswith('Auto')
          else 'drag 454.26,75 505,138\nexpect Move Handle'), setup='click 400,75\nclick 400,75')
for slug, command, field, hint in [
        ('relax', 'Relax Selected Points', 'Strength (%)=65', 'Set strength to 65% to lower the peak toward its neighbors.'),
        ('round', 'Round Corners', 'Radius=80', 'Preview a radius of 80 and confirm the rounded tip.'),
        ('simplify', 'Simplify Selected Points', 'Tolerance=1', 'Use a small tolerance to remove a redundant point.')]:
    simple = slug == 'simplify'
    pos = '400,185' if simple else '400,75'
    demo(slug, 'Subselection / ' + command, 'Subselection', 'ridge' if simple else 'peak',
         ('Click the path, then select the point to refine.', f'click {pos}\nclick {pos}'),
         (f'Right-click and choose {command}.', f'dialog "{field}" press=OK\ncontext {pos} {command}\nexpect {command}'),
         (hint, 'hold 1'))
demo('radius-grip', 'Subselection / Corner Radius Grips', 'Subselection', 'peak',
     ('Enable Corner Radius Grips. Select the tip.', point + 'Corner Radius Grips\nclick 400,75\nclick 400,75'),
     ('Drag the round grip away from the corner to soften it.', 'drag 412,63 472,34\nexpect Round Corners'))
for mode, hint in [('Smooth', 'Brush across the peak to soften the angle.'),
                   ('Push', 'Drag up to lift nearby points together.'),
                   ('Inflate', 'Stroke below the line to push points away from the brush.'),
                   ('Pinch', 'Stroke below the line to pull points toward the brush.')]:
    demo('reshape-' + mode.lower(), 'Reshape Brush / ' + mode, 'Subselection',
         'peak' if mode == 'Smooth' else 'ridge',
         (f'Under Point Editing, choose Reshape Brush > {mode}.',
          f'dialog "Radius (shape units)=165" "Brush strength (%)=45" press=OK\n{point}Point Settings\n{point}Reshape Brush>{mode}'),
         (hint, ('drag 400,75 450,100' if mode == 'Smooth' else
                 'drag 400,185 400,75' if mode == 'Push' else 'drag 338,185 476,246') + '\nexpect Reshape Brush'),
         ('Press Escape to leave the brush.', 'key Escape'))
for method, hint in [('Join', 'Bridge the gap with a new segment.'), ('Weld', 'Move both ends to their midpoint.')]:
    demo(method.lower(), 'Subselection / ' + method + ' Endpoints', 'Subselection', 'open',
         ('Click the path, then select one end and Shift-click the other.',
          'click 334,90\nclick 334,90\nclick 466,90 shift'),
         (f'Right-click and choose {method} Endpoints. {hint}', f'context 334,90 {method} Endpoints\nexpect {method} Endpoints'))
demo('transform-box', 'Subselection / Transform Box', 'Subselection', 'peak',
     ('Enable Transform Box. Shift-click to select the three top points.',
      point + 'Transform Box\nclick 400,75\nclick 280,185\nclick 400,75 shift\nclick 520,185 shift'),
     ('Drag a corner grip to scale the selection.', 'drag 530,195 625,233\nexpect Scale Points'))
demo('transform-points', 'Subselection / Transform Selected Points', 'Subselection', 'peak',
     ('Select both shoulders with Shift-click.', 'click 280,185\nclick 280,185\nclick 520,185 shift'),
     ('Right-click > Transform Selected Points. Set Offset Y to -75.',
      'dialog "Offset Y=-75" press=OK\ncontext 280,185 Transform Selected Points\nexpect Transform Selected Points'))
demo('align-points', 'Subselection / Align and Distribute', 'Subselection', 'peak',
     ('Shift-click to select the three high points.', 'click 280,185\nclick 280,185\nclick 400,75 shift\nclick 520,185 shift'),
     ('Right-click > Align and Distribute > Align Horizontally.',
      'context 280,185 Align and Distribute>Align Horizontally\nexpect Align Horizontally'))
demo('point-trails', 'Subselection / Editing across keyframes', 'Subselection', 'tween',
     ('Turn on Point Motion Trails and Shape Tween Correspondence.',
      select + point + 'Point Motion Trails\n' + point + 'Shape Tween Correspondence\nclick 400,185'),
     ('Choose Edit > Timeline > Edit Multiple Frames. Pull a point up.',
      'menu Edit>Timeline>Edit Multiple Frames\ndrag 400,185 400,65\nexpect Move Anchor'),
     ('Step forward. Temporal Falloff reduces the change on later keys.', 'goto 2\nhold 22\ngoto 3'))


def draw(title, scene, *beats, setup='', slug=None):
    demo(slug or title.lower().replace(' ', '-'), title, title, scene, *beats, setup=setup, page='drawing-tools')


draw('Pen', 'empty',
     ('Click to place the first corner.', 'click 170,232'),
     ('Drag at the next point to pull out curve handles.', 'drag 400,94 517,94'),
     ('Click to place the last corner. Press Enter to finish.', 'click 630,232\nkey Return\nexpect Pen'))
draw('Add Anchor Point', 'peak',
     ('Click midway along a segment to add an anchor.', 'click 340,130'),
     ('Switch to Subselection and pull the new point up.', 'tool Subselection\nclick 340,130\ndrag 340,130 340,56\nexpect Move Anchor'))
draw('Delete Anchor Point', 'peak',
     ('Click the left shoulder to remove that point.', 'click 280,185'),
     ('Click the other shoulder to leave two long segments.', 'click 520,185'))
draw('Convert Anchor Point', 'peak',
     ('Drag from the peak to pull out handles.', 'drag 400,75 520,75'),
     ('Click the same point to turn it back into a corner.', 'click 400,75'))
draw('Line', 'empty',
     ('Drag between two points to draw a straight line.', 'drag 186,239 392,87'),
     ('Hold Shift to constrain the next line to 45 degrees.', 'drag 392,87 573,225 shift'))
for name, kind in [('Rectangle', 'square'), ('Oval', 'circle'), ('Rectangle Primitive', 'square'),
                   ('Oval Primitive', 'circle')]:
    draw(name, 'empty',
         ('Drag from one corner to the opposite corner.', 'drag 136,100 359,240'),
         (f'Hold Shift as you drag to make a {kind}.', 'drag 434,98 612,276 shift'))
draw('PolyStar', 'empty',
     ('Drag outward from the center to set the size and angle.', 'drag 230,172 230,57'),
     ('Check Star in Tool Properties. Drag out a second shape.', 'check Star on\ndrag 526,172 526,57'))
draw('Width', 'stroke',
     ('Drag away from the center of a stroke to widen it.', 'drag 400,185 400,239'),
     ('Add a second width point nearer the end.', 'drag 572,185 572,206'))
swash = 'stroke 154,234 210,158 258,115 310,93 355,106 402,152 455,202 517,224 566,203 632,136'
for name, hint in [('Pencil', 'Draw a flowing line with the Pencil.'),
                   ('Brush', 'Draw a broad freehand stroke with the Brush.'),
                   ('Nib Brush', 'Drag to paint with the nib selected in Tool Properties.'),
                   ('Ink Brush', 'Sweep the Ink Brush across the stage.'),
                   ('Paint Brush', 'Draw a curve with the current stroke style.')]:
    draw(name, 'canvas', (hint, swash), ('Release, then start a separate stroke.',
                                        'stroke 200,265 242,211 291,185 336,188 399,238 456,276 514,292'))
draw('Eraser', 'merge',
     ('Drag through merge artwork to cut a channel.', 'drag 278,82 505,266\nexpect Eraser'),
     ('Start a second stroke to cut across the first.', 'drag 287,249 521,80\nexpect Eraser'))
draw('Paint Bucket', 'fill',
     ('Choose a fill color and find a closed outline.', 'hold 4'),
     ('Click inside the outline to flood the region.', 'click 400,150'))
draw('Ink Bottle', 'ink',
     ('Choose the stroke style for the edge of the fill.', 'hold 4'),
     ('Click the fill to add an outline.', 'click 400,150'))
draw('Eyedropper', 'merge',
     ('Click inside a shape to sample its fill.', 'click 400,174'),
     ('Choose Oval. Draw with the sampled color.', 'tool Oval\ndrag 112,95 242,225 shift'))
draw('Drawing Guides', 'canvas',
     ('Drag on empty stage to place a ruler.', 'drag 160,255 600,105'),
     ('Switch to Pencil and draw close to the guide to snap to it.', 'tool Pencil\ndrag 205,240 571,115'))
demo('symmetry', 'Brush / Symmetry', 'Brush', 'canvas',
     ('Choose View > Symmetry > Symmetry Drawing.', 'menu View>Symmetry>Symmetry Drawing'),
     ('Paint on one side. A second stroke follows across the axis.',
      'stroke 397,260 325,231 248,176 199,106 225,64 302,96 332,164 312,218 234,269'), page='drawing-tools')
demo('bitmap-brush', 'Brush / Bitmap painting', 'Brush', 'canvas',
     ('Check Bitmap brush and paint a stroke.', 'check "Bitmap brush" on\n' + swash + '\nexpect Bitmap Brush'),
     ('Check Erase pixels. Drag through the paint.', 'check "Erase pixels" on\ndrag 286,58 286,181\nexpect Bitmap Erase'),
     page='drawing-tools')
demo('selection', 'Selection', 'Selection', 'kite',
     ('Click the drawing object to select it.', 'click 400,160\nselected shape'),
     ('Drag inside the object to move the whole kite.', 'drag 400,160 244,188'))
demo('free-transform', 'Free Transform', 'Free Transform', 'kite',
     ('Click the drawing to reveal the transform handles.', 'click 400,150'),
     ('Drag a corner handle to resize the drawing.', 'drag 541,312 623,262'))
demo('lasso', 'Lasso', 'Lasso', 'merge',
     ('Draw a loop through part of a merge shape.', 'stroke 215,145 242,63 376,18 384,278 299,307 211,194 215,145'),
     ('Switch to Selection. Move the selected portion.', 'tool Selection\ndrag 334,141 219,178'))
demo('polygon', 'Polygon', 'Polygon', 'merge',
     ('Click corners around part of a merge shape.', 'click 200,82\nclick 393,20\nclick 347,294'),
     ('Click the first corner to close the selection.', 'click 200,82'),
     ('Use Selection to move the cut piece.', 'tool Selection\ndrag 331,143 220,180'))
demo('magic-wand', 'Magic Wand', 'Magic Wand', 'bitmap',
     ('On a broken-apart bitmap, click a region of similar color.', 'click 560,126\nselected shape'),
     ('Use Selection to move the selected pixels.', 'tool Selection\ndrag 560,126 344,108'))
demo('gradient-transform', 'Gradient Transform', 'Gradient Transform', 'gradient',
     ('Click a gradient fill to show its handles.', 'click 384,146'),
     ('Drag the center circle to move the highlight.', 'drag 400,170 324,122'), page='color')
demo('text', 'Text', 'Text', 'empty',
     ('Click on the stage to start a text box.', 'click 375,178'),
     ('Type a word. The box grows as you type.', '\n'.join(f'key {c}\nhold 4' for c in 'phoenix')),
     ('Press Escape to finish editing.', 'key Escape'), setup='tool Zoom\nclick 400,185\nclick 400,185\ntool Text', page='text')

demo('bone', 'Bone', 'Bone', 'arm',
     ('Drag inside the shape to create the first bone.', 'drag 149,185 400,185'),
     ('Drag from its end joint to extend the chain.', 'drag 400,185 643,185\nbones'), page='bones')
demo('bind', 'Bind', 'Bind', 'arm',
     ('Click the left bone to see the points it controls.', 'click 280,185'),
     ('Click a point on the right to bind it to both bones.', 'click 520,124'),
     ('Alt-click again to give the left bone more influence.', 'click 520,124 alt'),
     setup='tool Bone\ndrag 149,185 400,185\ndrag 400,185 643,185\ntool Bind', page='bones')
demo('asset-warp', 'Asset Warp', 'Asset Warp', 'arm',
     ('Click the artwork to add a pin. Click again near the other end.', 'click 160,185\nclick 627,185'),
     ('Add a pin between the ends, then drag it to bend the shape.', 'click 400,185\ndrag 400,185 400,82'),
     page='bones')
demo('3d-rotation', '3D Rotation', '3D Rotation', 'clip',
     ('Drag across a movie clip to turn it about its vertical axis.', 'drag 400,170 531,191'),
     ('Alt-click the clip to set it flat again.', 'click 400,170 alt'), page='3d')
demo('3d-translation', '3D Translation', '3D Translation', 'clip',
     ('Drag up on a movie clip to push it deeper into the stage.', 'drag 400,207 400,44'),
     ('Drag down to bring it closer.', 'drag 400,118 400,308'), page='3d')
demo('hand', 'Hand', 'Hand', 'kite',
     ('Drag the stage to bring the left edge into view.', 'drag 244,169 444,166'),
     ('Drag again to reframe your view. The artwork stays in place.', 'drag 322,174 122,177'), page='stage')
demo('rotation', 'Rotation', 'Rotation', 'kite',
     ('Click to set the pivot for the canvas.', 'click 400,185'),
     ('Hold Shift and drag around the pivot to turn in 15 degree steps.', 'drag 560,185 480,314 shift'), page='stage')
demo('time-scrub', 'Time Scrub', 'Time Scrub', 'flight',
     ('Drag right across the stage to step forward through the motion.', 'drag 272,260 528,260'),
     ('Drag left to revisit the top of the arc.', 'drag 528,260 400,260'), page='stage')
demo('camera', 'Camera', 'Camera', 'kite',
     ('Drag to pan the scene camera on this frame.', 'drag 400,174 326,176'),
     ('Hold Shift and drag vertically to adjust the zoom.', 'drag 389,193 389,129 shift'), page='stage')
demo('zoom', 'Zoom', 'Zoom', 'kite',
     ('Click a detail to zoom in.', 'click 400,134'),
     ('Alt-click to zoom back out.', 'click 400,134 alt'), page='stage')
demo('shape-behavior', 'Behaviors / Round Corners', 'Selection', 'merge',
     ('Select a shape. In Behaviors, use Add Operator > Round Corners.',
      'click 400,160\nbuttonmenu behaviorsAdd Round Corners\nexpect Add Operator\ninset Behaviors'),
     ('Click away to inspect the result.', 'click 185,160\nselected none'),
     ('Select the shape again to find the operator in Behaviors.',
      'click 400,160\nselected shape\npick Behaviors 1\ninset Behaviors'), setup='show Behaviors', page='behaviors')


# Each animation is sampled from the editor timeline after the menu command.
for effect, hint in [
        ('Wiggle', 'Play to see small, irregular changes in position.'),
        ('Oscillate', 'Play to see the regular back-and-forth motion.'),
        ('Spin', 'Play to turn the kite around its transformation point.'),
        ('Pulse', 'Play to watch the size rise and fall.'),
        ('Fade In and Out', 'Play the span to see the fades at both ends.'),
        ('Repeat in a Circle', 'Click away to inspect the radial copies.'),
        ('Repeat in a Line or Grid', 'Click away to see the spacing between copies.'),
        ('Particles', 'Play the scene. Each particle is a copy of the symbol.')]:
    scene = 'motes' if effect == 'Particles' else 'mini' if effect.startswith('Repeat') else 'clip'
    demo(effect.lower().replace(' ', '-'), 'Behaviors / ' + effect, 'Selection', scene,
         ('Select a symbol instance. Open Window > Behaviors.', 'click 400,170\nselected instance\nshow Behaviors'),
         (f'Choose Add Behavior > {effect}.', f'buttonmenu behaviorsAdd {effect}\nexpect Add Behavior\ninset Behaviors'),
         (hint, 'click 52,45\nplaythrough 1 60'), page='behaviors')
for effect, hint in [
        ('Typewriter', 'Letters per second sets the typing speed.'),
        ('Bounce In', 'Each letter grows past its final size and settles back.'),
        ('Cascade In', 'The letters slide into position one after another.'),
        ('Fade by Word', 'Each word fades in separately.'),
        ('Scramble', 'Random characters settle into the title from left to right.'),
        ('Flip In', 'The letters turn from edge-on to face the viewer.'),
        ('Blur In', 'The letters come into focus one by one.')]:
    demo(effect.lower().replace(' ', '-'), 'Letter animators / ' + effect, 'Selection', 'words',
         ('Select a text field. Open Window > Behaviors.', 'click 390,160\nshow Behaviors'),
         (f'Choose Add Animator > {effect}.', f'buttonmenu behaviorsAdd {effect}\nexpect Add Letter Animator\ninset Behaviors'),
         ('Play the span. ' + hint, 'click 55,54\nplaythrough 1 48'), page='text')
for effect, hint in [
        ('Zig-zag', 'Size controls the height of the teeth.'),
        ('Pucker and Bloat', 'The sides bow between the corners.'),
        ('Twist', 'The path twists around the center.'),
        ('Repeater', 'Copies step across the stage.'),
        ('Wiggle Path', 'The straight stroke takes on a rough edge.'),
        ('Dashes', 'Dash and Gap set the spacing.'),
        ('Taper', 'The right end of the line narrows to a point.')]:
    line = effect in ('Wiggle Path', 'Dashes', 'Taper')
    demo('operator-' + effect.lower().replace(' ', '-'), 'Shape operators / ' + effect,
         'Selection', 'stroke' if line else 'kite',
         ('Select the artwork and open Window > Behaviors.', 'click 400,185\nselected shape\nshow Behaviors'),
         (f'Choose Add Operator > {effect}.', f'buttonmenu behaviorsAdd {effect}\nexpect Add Operator\ninset Behaviors'),
         ('Click away. ' + hint, 'click 43,51'), page='behaviors')

demo('onion-skin', 'Frames / Onion skinning', 'Selection', 'flight',
     ('Choose View > Onion Skin to compare nearby drawings.', 'goto 9\nmenu View>Onion Skin'),
     ('Step through the arc and compare the spacing of the ghosts.', 'goto 12\nhold 14\ngoto 16\nhold 14\ngoto 22'),
     page='frames')
demo('keyframe', 'Frames / Insert a keyframe', 'Selection', 'clip',
     ('Go to frame 25. Choose Insert > Timeline > Keyframe.',
      'target frame:Drawing:25\nmenu Insert>Timeline>Keyframe\nexpect Insert Keyframe'),
     ('Move the kite on the new keyframe.', 'drag 400,170 582,180'),
     ('Compare frames 24 and 25. The first pose stays in place.', 'goto 24\nhold 23\ngoto 25'), page='frames')
for kind, scene, subject, hint in [
        ('Classic', 'travel', 'the same symbol in two positions', 'The symbol travels between the two poses.'),
        ('Shape', 'morph', 'two different merge shapes', 'The outline and color change together.')]:
    demo(kind.lower() + '-tween', kind + ' Tween', 'Selection', scene,
         (f'Start with {subject} on frames 1 and 41.', 'goto 41\nhold 16'),
         (f'Return to frame 1. Choose Insert > {kind} Tween.',
          f'target frame:Drawing:1\nmenu Insert>{kind} Tween\nexpect Create {kind} Tween'),
         ('Play the span. ' + hint, 'playthrough 1 41'), page='tweens')

demo('motion-tween', 'Motion Tween', 'Selection', 'motion',
     ('Select the first frame of a symbol span. Choose Insert > Motion Tween.',
      'target frame:Drawing:1\nmenu Insert>Motion Tween\nexpect Create Motion Tween'),
     ('Go to frame 60 and move the symbol to set a position key.',
      'target frame:Drawing:60\ndrag 364,124 560,110\nexpect Move'),
     ('Drag the middle of the motion path to bend it.', 'drag 498,163 493,94\nexpect Bend Motion Path'),
     ('Play from the beginning to check the path.', 'click 57,54\ngoto 1\nhold 10\nplaythrough 1 60'), page='tweens')
for grip, y, end, action in [('square', 65, '462,65', 'Skew'), ('circle', 43, '470,78', 'Rotate')]:
    demo(action.lower() + '-points', 'Transform Box / ' + action + ' Points', 'Subselection', 'peak',
         ('Turn on Transform Box. Shift-click to select the three top points.',
          point + 'Transform Box\nclick 400,75\nclick 280,185\nclick 400,75 shift\nclick 520,185 shift'),
         (f'Drag the top {grip} to {action.lower()} the selected points.',
          f'drag 400,{y} {end}\nexpect {action} Points'))
demo('distribute-points', 'Align and Distribute / Point spacing', 'Subselection', 'peak',
     ('Move the peak off center. Shift-click both shoulders.',
      'click 400,75\ndrag 400,75 476,75\nclick 476,75\nclick 280,185 shift\nclick 520,185 shift'),
     ('Right-click > Align and Distribute > Distribute Horizontally.',
      'context 476,75 Align and Distribute>Distribute Horizontally\nexpect Distribute Horizontally\nanchor 2 400,75'))
demo('insert-drag', 'Insert Point / Split and reshape', 'Insert Point', 'stroke',
     ('Press halfway along the line. Drag to add and move a point.',
      'drag 400,185 400,77\nexpect Insert Point'),
     ('Drag the new corner again to reposition it.', 'drag 400,77 524,130\nexpect Move Corner'),
     page='drawing-tools')
demo('soft-insert', 'Insert Point / Soft Selection', 'Insert Point', 'ridge',
     ('Enable Soft Selection and locate a straight segment.', 'click 400,185'),
     ('Drag on a segment. The new point pulls its neighbors with it.', 'drag 370,185 370,58\nexpect Insert Point'),
     ('Undo once to remove the split and the movement.', 'menu Edit>Undo Insert Point'), setup=soft, page='drawing-tools')
demo('sharp-corners', 'Soft Selection / Preserve Sharp Corners', 'Subselection', 'peak',
     ('Keep Preserve Sharp Corners checked in Soft Selection.', 'click 400,75'),
     ('Pull a shoulder. The sharp peak limits the influence.', 'drag 280,185 239,99\nexpect Move Anchor'),
     ('Undo, clear Preserve Sharp Corners and try the same drag.',
      'menu Edit>Undo Move Anchor\n' + point + 'Preserve Sharp Corners\ndrag 280,185 239,99\nexpect Move Anchor'),
     setup=soft.replace('210', '390'))
demo('tangent-offset', 'Subselection / Move Tangents with Points', 'Subselection', 'curve',
     ('Pull the anchor. Its handles follow the movement.', 'drag 400,140 400,234\nexpect Move Anchor'),
     ('Undo and turn off Move Tangents with Points.', 'menu Edit>Undo Move Anchor\n' + point + 'Move Tangents with Points'),
     ('Drag again. The handle tips stay where they started.', 'drag 400,140 400,234\nexpect Move Anchor'),
     setup='tool "Insert Point"\nclick 400,140\ntool Subselection\nclick 400,140')


for slug, effect, scene, at, hint in [
        ('spiral-cloner', 'Spiral and Radial Cloner', 'motes', '400,170', 'The Sunflower layout spreads copies around the pivot.'),
        ('throw-bounce', 'Throw and Bounce', 'mini', '400,170', 'Play to check the throw, impact and smaller bounces.'),
        ('flow-layout', 'Flow Layout', 'mini', '400,170', 'Item widths and available width determine where the row wraps.'),
        ('data-bars', 'Data Bars', 'bars', '400,238', 'Each number in Values scales a bar from its bottom pivot.')]:
    demo(slug, 'Motion graphics / ' + effect, 'Selection', scene,
         ('Select a symbol instance and open Window > Behaviors.', f'click {at}\nselected instance\nshow Behaviors'),
         (f'Choose Add Behavior > {effect}.', f'buttonmenu behaviorsAdd {effect}\nexpect Add Behavior\ninset Behaviors'),
         (hint, 'click 74,52' + ('\nplaythrough 1 60' if slug == 'throw-bounce' else '')),
         page='motion-graphics')
cloner = 'click 400,170\nshow Behaviors\nbuttonmenu behaviorsAdd Spiral and Radial Cloner\nexpect Add Behavior'
demo('spatial-field', 'Motion graphics / Spatial Field', 'Selection', 'motes',
     ('Select a symbol. In Behaviors, add Spiral and Radial Cloner.', cloner),
     ('Add Spatial Field below the cloner.', 'buttonmenu behaviorsAdd Spatial Field\nexpect Add Behavior\ninset Behaviors'),
     ('The field lifts the copies closest to its center the most.', 'click 67,42'), page='motion-graphics')
demo('behavior-mixer', 'Behaviors / Mix and group', 'Selection', 'clip',
     ('In Behaviors, add Spin to a symbol and open the mixer.',
      'click 400,170\nshow Behaviors\nbuttonmenu behaviorsAdd Spin\ninset Behaviors'),
     ('Name the group Turn. Set Weight to 50% to halve the effect.',
      'dialog Group=Turn "Weight (%)=50" press=OK\ntarget widget:behaviorMixer\nexpect Mix Behaviors'),
     ('Play the span to check the slower spin.', 'click 50,44\nplaythrough 1 60'), page='motion-graphics')
demo('property-link', 'Motion graphics / Link a property', 'Selection', 'source',
     ('Add Spiral and Radial Cloner. Select Link beside Copies.', cloner + '\ninset Behaviors'),
     ('Choose Landscape / x. Set Multiply by to 0.2.',
      'dialog "Source=Landscape / x" "Multiply by=0.2" press=OK\ntarget widget:propertyLink_count\nexpect Link Property'),
     ('The source position now controls the copy count.', 'click 75,41'), page='motion-graphics')
demo('path-from-stroke', 'Motion path / Copy Stroke as Path', 'Selection', 'path',
     ('Select a stroke. Choose Modify > Motion Path > Copy Stroke as Path.',
      'click 380,107\nselected shape\nmenu Modify>Motion Path>Copy Stroke as Path'),
     ('Select a tweened symbol. Choose Apply Stroke to Tween.',
      'click 132,196\nselected instance\nmenu Modify>Motion Path>Apply Stroke to Tween\nexpect Apply Stroke to Tween'),
     ('Toggle Roving Position Keys in Motion Path. Play the span.',
      'menu Modify>Motion Path>Toggle Roving Position Keys\nexpect Edit Motion Path\nclick 53,43\nplaythrough 1 60'),
     setup='target frame:Drawing:1\nmenu Insert>Motion Tween\nexpect Create Motion Tween\ntool Selection', page='tweens')

demo('number-counter', 'Motion graphics / Number Counter', 'Selection', 'counter',
     ('Select text. In Behaviors, choose Add Animator > Number Counter.',
      'click 390,114\nshow Behaviors\nbuttonmenu behaviorsAdd Number Counter\nexpect Add Letter Animator\ninset Behaviors'),
     ('Click Link beside Value. Choose Landscape / x as the source.',
      'dialog "Source=Landscape / x" press=OK\ntarget widget:propertyLink_value\nexpect Link Property'),
     ('Play the tween. The number follows the horizontal position.',
      'click 40,35\nplaythrough 1 60'), page='motion-graphics')
for first, second, hint in [('Linear', 'Sharp', 'Sharp concentrates the movement near the point.'),
                            ('Smooth', 'Bell', 'Bell eases the motion at both ends of the range.')]:
    demo('falloff-' + second.lower(), f'Soft Selection / {first} and {second}', 'Subselection', 'ridge',
         (f'Set Falloff to {first} in Point Settings. Pull the center up.',
          soft.replace('Linear', first) + '\ndrag 400,185 400,65\nexpect Move Anchor'),
         (f'Undo. Set Falloff to {second} and repeat the same drag.',
          f'menu Edit>Undo Move Anchor\ndialog Falloff={second} press=OK\n{point}Point Settings\ndrag 400,185 400,65\nexpect Move Anchor'),
         (hint, 'hold 2'), setup=select)
demo('temporal-falloff', 'Edit Multiple Frames / Temporal Falloff', 'Subselection', 'tween',
     ('With Point Motion Trails on, drag a point across multiple keys.',
      'drag 400,185 400,80\nexpect Move Anchor'),
     ('Undo. In Point Editing, turn off Temporal Falloff.',
      'menu Edit>Undo Move Anchor\n' + point + 'Temporal Falloff'),
     ('Repeat the drag. All matching points now move equally.',
      'drag 400,185 400,80\nexpect Move Anchor\nanchor 4 400,110 1'),
     setup=select + point + 'Point Motion Trails\nmenu Edit>Timeline>Edit Multiple Frames')
