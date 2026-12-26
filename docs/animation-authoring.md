# Animation authoring

This guide covers tools in the desktop build. The [roadmap](../TODO/README.md) lists development work by category.

## Comic illustration and motion

In **Window > Behaviors**, select a symbol and add **Comic Impact** to stretch, recoil and settle over a chosen number of frames. **Speed Lines** repeats a horizontal slash around its registration point. Draw the slash pointing right with its left end at the origin. Set the clear radius, vertical aspect, travel, speed and seed to frame the action.

**Ink Ribbon** joins copies of a horizontal mark, also registered at the left. Enter the mark's original length in pixels. Fabric waves outward along the strip. Electric varies the intermediate joints with a fixed seed. Set the end offsets or pick a named instance in the same timeline to pin the other end. The behavior follows a procedural wave and does not simulate collisions. For drawing variation, add **Wiggle Path** to shapes. For trails, enable **Echo** on a layer.

Add **Comic Print** to a symbol's effects or an adjustment layer. The effect separates the colors into four angled dot screens, keeps the original alpha, and allows plate offset, dot gain, tonal steps, edge ink, shadow hatching and grain. Try a small amount over artwork that already has texture. Set the amount to zero to bypass the effect.

The Ink Brush includes **Dry India Ink**, **Screen Tone** and **Etching**. The bitmap brush includes **Newsprint Wash** and **Dot Shading**. See [Painting a backdrop](python-and-mcp.md#painting-a-backdrop) for the procedural drawing commands.

## Sketch with graphite and dry paint

Choose **Ink Brush**, then **Brush Properties and Presets...** in the Tool panel. Leave **Bitmap brush** off for separate vector drawings, or turn it on for the same presets on a shared paint canvas.

Open [Brush studies](../samples/brushes/brush-studies.phx) ([preview](../samples/brushes/brush-studies.png)) to compare the pencils at matching sizes. The first column varies pressure, the second tilts the pen and the last stacks separate strokes. The two curves at the bottom compare vector and bitmap paint.

- Start with **HB Pencil**. Make a light mark, press harder, then lift. The grain fills in as pressure increases. Try **4H Pencil** for construction lines or **6B Pencil** for dark shadows. Rest the pen on its side and draw across the direction of lean for broad shading.
- Use **Mechanical Pencil** for a fixed width with variable density. **Animation Blue** and **Animation Red** set the fill color when selected. The other presets keep the current color. With a mouse, use a lighter grade or lower the fill alpha and build up tone in separate passes.
- Try **Dry Bristle** on an S curve. The tracks follow the turn and lose paint toward the end. Lift and start another stroke to reload.

Open [Kingfisher](../samples/brushes/kingfisher.phx) ([preview](../samples/brushes/kingfisher.png)) and hide the wing layer to see how broad paint strokes sit over solid shapes. Select a pencil mark and change **Texture** to try a different grade with the same outline.

## Try a pose controller

1. Open [the completed head-turn tutorial](../resources/tutorials/36-head-turn/final/DOMDocument.xml) and select the **Tuft** layer.
2. Choose **Modify > Rigging > Capture Poses**. Name the controller **Look**. Enter `1,13,31,1` in **Frame numbers**, set **Grid columns** to **2**, and select **Only properties that change between poses**. This example repeats frame 1 to return to the original pose in the lower right.
3. Go to a frame you want to change. Drag the joystick in **Controllers** to apply a pose. The two axes blend position, scale, skew, rotation and alpha. A graphic's first drawing comes from the nearest sample. Its playback mode stays the same.
4. Undo the pose edit. Capture again with **Slider** and frames `1,13,31`. In **Controllers > Poses > Apply Action**, choose a duration and strength. An action places keys on existing spans starting at the playhead. If it ends inside a hold, the original drawing resumes afterward.
5. To reuse the controller, choose **Poses > Pose and Action Library** and save it. The thumbnail shows the current frame. Load it on a timeline with the same layer names.

Use one symbol per layer, unique names and unlocked layers. On each layer the same symbol must be present at every sample. A single frame captures a still pose. A range such as `1-9` with three columns captures a grid in row order. Samples are evenly spaced on the control regardless of the source frame intervals. Capture and action duration each have a 1,000-frame limit.

## Character work

| Area | Available in Phoenix |
| --- | --- |
| Pose controllers | **Modify > Rigging > Capture Poses** samples holds and classic tweens. **Show Stage Controller** opens a movable controller over the stage with a selector for sliders and joysticks. |
| Pose and action library | **Controllers > Poses** saves, loads and removes local entries. Apply a slider to selected layers, play backward or mirror horizontal motion and turns around the first source pose. |
| Joint patches | **Toggle Live Joint Patch** redraws the overlap of a rear fill and front outline as parts move. **Create Joint Patch** still creates an editable copy for plain drawings. Live patching requires adjacent layers, matching solid fills and actual vector strokes. The patch follows the front layer when you rename it. |
| Parenting and constraints | **Switch Parent at Keyframe** changes the parent from the current key onward and compensates the keyed transforms. **Two-Point Constraint** positions a pivot between named parts, with optional rotation and stretch. Check interpolation across a parent change. |
| Nested properties | **Modify > Instance Overrides** sets X, Y, scale and turn for named movie clips in a symbol. **Reset This Part** clears its offsets. |
| Rig setup | **Smart Rig** estimates pivots and builds either a chain with joint sliders or an IK armature with an optional end target. **Set Up Rig** assigns parents manually. |
| Animation layers | **Modify > Animation Layers** offers draggable clip bars, trim, fades, ordering, channel selection, blend mode, weight, speed, mute and solo for one symbol instance. Use Behaviors to bake the result. |

**Solo** affects enabled Animation Layer behaviors on the same instance. Other kinds of behavior still run. **Add** uses changes since the start of the span. **Replace** blends toward the source pose. Use distinct instance names for motion sources.

### Build an arm or a tail

Start with 2 to 16 uniquely named, unlocked layers. Each should have one unparented symbol on a plain final hold. Place the playhead at the start of those holds and give them equal durations. In **Modify > Rigging > Smart Rig**, uncheck unrelated layers and drag the rest into root-to-tip order. For example, the parenting tutorial starts with Hand at the top of the stack. Drag Body first, then Arm, then Hand.

- **Joint sliders and parenting** keeps the layers separate. Phoenix estimates a joint at the overlap of neighboring parts and creates a rotation slider for each part. Drag the grip beside the selector to move the controller over the stage. Changes key the current frame. Use Free Transform to refine pivots.
- **IK armature** moves and renames the instances on a pose layer. Check scripts that use their old names. Pin the last joint to its initial point if needed. Pose with the Selection tool and change targets from the bone menu.
- For separate limbs, select the rear layer and choose **Toggle Live Joint Patch**. Phoenix composites its fill over the overlapping stroke of the named layer directly above it. Toggle again to remove the link. Live patches use the Phoenix renderer. A flat export preserves the appearance, while another FLA editor may show the original outlines.

### Mix performances

Name source instances on other layers and key their motion. Select a target symbol with a long enough hold, open **Modify > Animation Layers**, and add a row for each source. Trim the right edge to shorten a clip, then drag the bar to move it. Speed changes the rate at which the source keys play. Fade sets the number of frames at each end. Order matters when replacing an earlier pose. Click OK to apply the mix in one undo step. The Behaviors panel also exposes source offset, mirroring and keyed curves.

## Drawing and timing

| Area | Available in Phoenix |
| --- | --- |
| Drawing marks | **Edit > Timeline > Drawing Marks** labels exposures as Key, Breakdown, In-between, Extreme or Retake. Jump by mark, filter **View > Onion Skin Settings > Drawing Mark**, or loop marked keys on the current layer with **Control > Flip Marked Drawings**. |
| Substitution | In **Frame Picker**, search numbers, labels or tags. Hover to enlarge a picture. Right-click for tags and favorites. Choose a single drawing, a selected range, or matching drawings on the current layer. Batch changes preserve the instance transform and require one Single Frame graphic per hold. |
| Palette variants | **Modify > Instance Overrides > Linked colors** chooses a palette for linked solid fills, strokes and text. Choose **Inherit palette** to remove the override. |
| Property search | **Window > Inspect Animation > Reveal Animated Properties** and **Reveal Modified Properties** list tween data, transform changes, effects and behavior settings. Filter the current timeline and double-click a row to seek. |
| Motion paths | **Modify > Motion Path** supports copying strokes, smoothing, spatial handles, distance spacing, roving interior positions and linear key reduction. |
| Drawing checks | **Window > Inspect Animation > Check Drawings** lists marked retakes, possible one-frame gaps and substitutions, and abrupt speed changes. Double-click to review the affected frame. Speed warnings compare adjacent key positions and can include intentional accents. |

### Move along a drawn stroke

Select a shape with one continuous stroke. Choose **Modify > Motion Path > Copy Stroke as Path**, then select a motion tween and choose **Apply Stroke to Tween**. The first point stays at the object's original position. Only the position channels change. Use **Smooth Path** for straight paths with three or more positions. Drag circular tangent handles on curves or drag a square to move a position. **Toggle Roving Position Keys** fixes the endpoints and redistributes interior times by distance as you drag paired position keys and tangents on the stage. Toggle again to keep the current timing.

## Motion graphics

### Keep a shape operator editable

Select a fill or stroke and choose **Add Operator** in the Behaviors panel. For example, try **Round Corners** on a rectangle. Click away and select the fill again to edit its settings. Phoenix keeps the selected artwork together and separate from neighboring artwork while it has any operators, even disabled ones. Remove the last operator to let raw artwork split and merge again.

### Drive a stack with another layer

1. Give the source layer a unique name. Place a single symbol there and animate its position. Select a different symbol, add **Spin** in the Behaviors panel and click **Link** beside Speed.
2. Choose the source layer's X channel. Set a multiplier, an offset and an optional delay in frames. A negative delay looks ahead. The dialog samples the source at the playhead.
3. The local setting and its keys remain available as a fallback. Choose **Unlinked** to restore them. **Modify > Motion Graphics > Check Motion** reports missing sources, duplicate source layer names and cycles on the current frame.

Links also accept numeric settings from behaviors, instance effects, shape operators, letter animators, adjustment layers and node graphs. Numeric fields in the node inspector have the same Link button. Nodes use their graph ID. Each layer source uses its layer name and, for a stack, the occurrence of that type of item. Links follow a layer when you rename it. When you duplicate or paste layers together, the copies link to each other, and a pasted layer that a link depends on gets a new name if its own is taken. Recheck links after reordering repeated items. Transform channels read keyed or tweened values. For motion that includes another instance's behaviors, use **Link to Object**.

### Animate a field of copies

Add **Spiral and Radial Cloner** and then **Spatial Field**. Choose Rings and use a graphic with several drawings to cycle frames across the copies. Set the field center to a moving named instance. Key the reach, lift, size or tint to animate the falloff. **Sunflower** in the preset browser is a ready-made example.

Choose **Mix, group and inspect** for a behavior. Add combines moves and turns and multiplies scales and opacity. Replace blends the channels the behavior emits with the preceding result. Weight can be keyed. First and Last are inclusive timeline frame numbers. Fade works in frames from each specified boundary. A last frame of zero keeps the behavior active through the end. A zero weight bypasses the behavior, including any copies it would create. Items with the same group name on a symbol share a mute switch. Neighbors in a group sit under one heading in the Behaviors panel, which folds, drags and turns on or off as a unit. Drag an item in or out of a group to change its group. **Solo** on items or groups leaves out everything else in the stack, in exports too. A muted or disabled item doesn't count as soloed, and a soloed item waiting for its frame label still leaves the others out. **Affects** masks channels: a cleared channel keeps the result of the preceding items, with either blend.

**Modify > Motion Graphics > Edit Property Keys** lists numeric keyed settings in unlocked stacks on this timeline and in its node graph. Select several rows to ease, linearize, reverse, shift, stagger or stretch them together. Stagger follows row order. Stretch keeps the first key of each row fixed. Changes that would merge keys or move them before frame 1 are rejected together.

### Time motion to sound

Choose **Modify > Motion Graphics > Sound Markers** in the scene containing audio. It writes frame labels to a guide layer at sharp increases in spectral energy, on the beats or bars of a tempo grid, or at the start of each spoken line. Choose one sound layer and a frequency range, set the sensitivity, and double-click the waveform to add or remove a marker. The grid is fitted between frames, so it stays in step when a beat isn't a whole number of frames. Correct the tempo and first beat by typing or tapping.

**Snap Keyframes to Markers** moves keyframes onto the nearest frame label within a limit you set, keeping their order. When two are near one label, the closer one takes it. **Sound to Keys** bakes a frequency range's level into keys on a numeric stack setting, or on a new Slider Control for other settings to link to. The keys cover the element's own span. **Modify > Timeline > Fit Frames to Sound** lengthens a sound's span to hold all of it.

In the mixer, enter a marker's label and a duration. Leave **Number them** off in Sound Markers so every cue has the same label. A matching label opens the gate and updates the behavior's start frame. Behaviors using elapsed time from their start, such as **Throw and Bounce**, restart at every cue. Absolute-time oscillators keep their phase. **Beat Pulse** also works directly from bass, midrange, treble or all bands, with adjustable attack and release.

### Secondary motion, particles and data

- **Throw and Bounce** uses gravity, horizontal drag, a floor relative to the keyed position and impact squash. **Inertial Swing** responds to changes in horizontal or vertical keyed velocity over up to 240 frames.
- **Collide with Drawing** throws a round body among the lines of the layer named, its fills' edges included. The simulation runs from the start of the instance's span each time, so any frame can be shown first. Tweened, parented and behavior-driven surfaces are read frame by frame and pass their speed on. Movie clips count as their first frame, and copies ignore each other.
- **Chain** hangs links from the keyed position. The bend limit runs from the start to the tip. It simulates the last ten seconds and settles before the first of them. A chain held at both ends ignores its bend limits.
- **Bake Path** (also **Modify > Timeline > Bake Behaviors to Motion Path**) fits an object motion tween to the behaviors, within half a pixel, degree or percent on every frame.
- **Particles** supports rectangle, line, ring and motion guide emitters. Its size and opacity curves and color gradient replace the matching birth, death and fade settings while they are set. Bursts at impact use a level floor below the start. A frame draws up to 2,000 copies, ribbon segments and burst particles included. Prewarm starts the simulation before the first visible frame. Try **Ember Ring** for a tinted example with drag. Random drawing selection takes precedence over starting a graphic loop at birth.
- **Flow Layout** wraps a list of item widths into rows. Place each drawing on a separate frame of one graphic. With Item widths empty each drawing's own width is measured (`ctx.drawing(n)`); with widths typed in, use a centered pivot. Link Available width to another setting to reflow the rows. Choose left, center, right or justified alignment.
- Apply **Number Counter** to a text field and key or link Value. Set a style (`src/edit/number_format.h`), decimal places and a prefix or suffix. Apply **Data Bars** to a bar symbol with a bottom pivot. Paste comma or space separated values, choose a column, row or radial layout, and key Reveal from 0 to 100.
- **Chart** is a shape operator that replaces the shape with a chart in its box. `src/edit/charts.cpp` works out areas, lines and labels without Qt; `PhoenixView::chartedEntries` turns them into paths, so baking and every export draw the same thing.
- **Data tables** (`src/edit/data_tables.h`) are kept as CSV text in the document's `phoenixDataTables` attribute, with the file each one follows. A setting bound to one has `@data.<setting>` beside it in its stack entry, resolved by `links::resolve` with the property links. `MainWindow::followDataFiles` watches the files; the document keeps the last rows, so rendering never reads them.
- **Pin to Text > Fit round the words** (`PhoenixView::pinnedTransform`) reads the words' bounds on the frame shown. While it changes size it averages the bounds over the frames before, each widened to those that follow, so the background is never smaller than the words. **Bake** and exports to other apps write the result as keyframes before the text is baked.
- Keyed settings are text in the form `@frame=value;frame=value`. A `;` or `~` inside a value is written `%3B` or `%7E`.

## Compositing and output

In the node graph, **Lighting > Stage Light** tints and attenuates the incoming image around a position in stage pixels, preserving alpha. **Time > Motion Trails** composites up to twelve earlier samples behind the current picture. Spacing is in frames. Retention compounds per sample. During history sampling upstream trails pass their input through to bound the render cost.


| Area | Available in Phoenix |
| --- | --- |
| Tracking | **Modify > Motion Path > Track Reference Video** tracks one, two or four points on an imported bitmap guide. Supply corrections at later frames, stabilize the result or generate a scene camera. |
| Profiling | **Window > Inspect Animation > Profile Layer Rendering** times two isolated CPU renders per layer at the current frame, up to 960 pixels on the long edge. The second pass can reuse cached art. Adding the rows will not predict playback time. |
| Presets | **Modify > Animation Presets** saves and replaces a compatible symbol, shape or text stack, including key times. It can also replace the timeline's node graph. Check layer names before applying a graph. |
| Node groups | **Node Graph > More** collapses connected effects into a compound with editable settings and named inputs. Save and insert it like a node group. **Compare Nodes** shows two current-frame previews. |
| Export preview | **File > Export > Export Preview** runs the FLA for Other Apps, HTML5 or Lottie exporter in a temporary directory. It reports file size and exporter notes. For a scene, FLA also reopens in Phoenix and compares current-frame thumbnails. |

### Package a reusable composite

Select two or more connected effects with one common output. Leave layer sources and the Output node outside. Choose **More > Collapse to Compound**, name the effect and adjust its member settings in the inspector. Free sockets become inputs and external connections are preserved. Use **Save Node Group** and **Insert Node Group** to reuse the compound. **Expand Compound** restores individual nodes with their current settings and keys.

### Track a held symbol or a new camera

Import reference video and keep its guide at the imported scale and position. Place an unparented symbol without a deformer on its own layer and extend its hold over the desired frames. Select it on the first frame of the hold and open **Track Reference Video**.

Pick one contrasting detail for translation, two for rotation and scale, or four in perimeter order for a perspective corner pin. Right-click to undo a point. The tracker searches up to 16 pixels per axis from the previous position using an 11 by 11 patch from the first frame. Work in short sections for fast motion or changes in lighting. Cancel or a low-confidence match leaves the timeline unchanged. A successful track adds keys in one undo step.

For a scene without an existing camera, **Apply to > New scene camera** works without a selected symbol. One point pans, two add rotation and zoom. **Stabilize** applies inverse movement. A perspective track needs a symbol. Camera keys hold their last pose past the range.

For drift or a lost point, select **Correct frame**, then click all the original features on that frame in the same order. You can also enter space-separated pixel pairs such as `24,24 68,45`. Phoenix uses the corrected image as its reference going forward. Clear the points on a later frame to remove its correction. Changing the guide or destination resets point choices.

## Storage and verification

The document stores pose samples in `phoenixControllers`, marks in `phoenixDrawingMark`, and instance overrides in `phoenixTemplate`. Marks are separate from frame labels and scripts. The FLA for Other Apps conversion applies instance overrides to symbol copies. Pose library entries, thumbnails, drawing tags, favorites, stack presets and node groups live in local application settings. Frame Picker tags and favorites use the symbol name and frame number, so equally named symbols share them across files on this machine.

Run `python tools/authoring_check.py` from the repository root with Pillow installed for desktop checks of shape selection with operators, both rig types, the mixer, motion diagnostics, linked settings, batch easing and undo, stroke conversion, roving, camera tracking, correction and joint overlap pixels. For production files use `python tools/roundtrip_check.py <folder> --samples 4 --jobs 2 --out build/production`. This checks sampled renders after saving FLA and PHX in Phoenix. Use `build/Release/Phoenix.exe benchmark <file> --frames 24 --json build/benchmark.json` for timing and peak memory.

Run the [native test suite](building.md) for command, serialization, playback and conversion checks. From the repository root on Windows, these desktop checks exercise the head-turn, parenting and node graph tutorials. They write screenshots to `build/`. Inspect the pictures for rendering differences. The offscreen platform can use a different theme from the desktop.

```powershell
$env:QT_QPA_PLATFORM='offscreen'
$scenes = @{ animation='09-layer-parenting'; posecheck='36-head-turn'; compare='27-node-graph' }
foreach ($name in $scenes.Keys) {
    $doc = "resources/tutorials/$($scenes[$name])/final/DOMDocument.xml"
    build/Release/Phoenix.exe capture-window $doc --out "build/$name.png" --steps "tests/authoring/$name.steps"
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
}
```

### Desktop validation results

On Windows, a Release build checked 91 local projects before and after the authoring changes. The round-trip tool sampled up to four frames per project, 201 frames in total for each format. Both runs passed for every project. PHX had a maximum channel difference of 0 and FLA had a maximum of 4 on a 0 to 255 scale. The tool flags differences greater than 8. These comparisons cover reopening the files in Phoenix. They do not measure playback in third-party software or compare every frame.

The following measurements come from three separate local projects using the offscreen Qt platform. Vulkan was unavailable. Cold and warm times are mean render times, without playback scheduling. Peak memory includes opening and saving the project.

| Resolution | Sampled frames | Cold ms/frame | Warm ms/frame | Warm 95th percentile ms | Peak MB |
| --- | ---: | ---: | ---: | ---: | ---: |
| 720 x 540 | 24 | 3.58 | 2.90 | 3.25 | 205.9 |
| 720 x 540 | 10 | 7.37 | 7.00 | 8.75 | 164.4 |
| 1920 x 1080 | 24 | 17.80 | 17.53 | 19.81 | 265.6 |

The 1080p scene exceeded a 60 fps frame budget of 16.67 ms on the warm pass. Profile its expensive layers before assuming real-time playback at that rate. These numbers characterize this machine and the sampled scenes only.
