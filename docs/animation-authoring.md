# Animation authoring

These tools are in the desktop source under development. The tables cover the 18 areas from the Toon Boom Harmony and After Effects review. The last column describes work still open.

## Try a pose controller

1. Open [the completed head-turn tutorial](../resources/tutorials/36-head-turn/final/DOMDocument.xml) and select the **Tuft** layer.
2. Choose **Modify > Rigging > Capture Poses**. Name the controller **Look**. Enter `1,13,31,1` in **Frame numbers**, set **Grid columns** to **2**, and select **Only properties that change between poses**. This example repeats frame 1 to return to the original pose in the lower right.
3. Go to a frame you want to change. Drag the joystick in **Controllers** to apply a pose. The two axes blend position, scale, skew, rotation and alpha. A graphic's first drawing comes from the nearest sample. Its playback mode stays the same.
4. Undo the pose edit. Capture again with **Slider** and frames `1,13,31`. In **Controllers > Poses > Apply Action**, choose a duration and strength. An action places keys on existing spans starting at the playhead. If it ends inside a hold, the original drawing resumes afterward.
5. To reuse the controller, choose **Poses > Pose and Action Library** and save it. The thumbnail shows the current frame. Load it on a timeline with the same layer names.

Use one symbol per layer, unique names and unlocked layers. On each layer the same symbol must be present at every sample. A single frame captures a still pose. A range such as `1-9` with three columns captures a grid in row order. Samples are evenly spaced on the control regardless of the source frame intervals. Capture and action duration each have a 1,000-frame limit.

## Character work

| Area | Available in Phoenix | Remaining work |
| --- | --- | --- |
| Pose controllers | **Modify > Rigging > Capture Poses** samples holds and classic tweens. **Show Stage Controller** opens a movable controller over the stage with a selector for sliders and joysticks. | Multiple simultaneous handles and editing individual grid samples. |
| Pose and action library | **Controllers > Poses** saves, loads and removes local entries. Apply a slider to selected layers, play backward or mirror horizontal motion and turns around the first source pose. | Animated previews, swapping left and right parts, shared libraries and remapping mismatched rigs. |
| Joint patches | **Toggle Live Joint Patch** redraws the overlap of a rear fill and front outline as parts move. **Create Joint Patch** still creates an editable copy for plain drawings. | Live patching requires adjacent layers, matching solid fills and actual vector strokes. Renaming the front layer requires relinking. |
| Parenting and constraints | **Switch Parent at Keyframe** changes the parent from the current key onward and compensates the keyed transforms. **Two-Point Constraint** positions a pivot between named parts, with optional rotation and stretch. | Blending parent transforms, external IK targets and keyed draw order. Check interpolation across a parent change. |
| Nested properties | **Modify > Instance Overrides** sets X, Y, scale and turn for named movie clips in a symbol. **Reset This Part** clears its offsets. | Exposing arbitrary properties, continuous interpolation of overrides and pushing edits to the master. |
| Rig setup | **Smart Rig** estimates pivots and builds either a chain with joint sliders or an IK armature with an optional end target. **Set Up Rig** assigns parents manually. | Automatic segmentation of a single drawing and branched rig generation. |
| Animation layers | **Modify > Animation Layers** offers draggable clip bars, trim, fades, ordering, channel selection, blend mode, weight, speed, mute and solo for one symbol instance. Use Behaviors to bake the result. | Whole-rig mixing across multiple target instances and audio tracks. |

**Solo** affects enabled Animation Layer behaviors on the same instance. Other kinds of behavior still run. **Add** uses changes since the start of the span. **Replace** blends toward the source pose. Use distinct instance names for motion sources.

### Build an arm or a tail

Start with 2 to 16 uniquely named, unlocked layers. Each should have one unparented symbol on a plain final hold. Place the playhead at the start of those holds and give them equal durations. In **Modify > Rigging > Smart Rig**, uncheck unrelated layers and drag the rest into root-to-tip order. For example, the parenting tutorial starts with Hand at the top of the stack. Drag Body first, then Arm, then Hand.

- **Joint sliders and parenting** keeps the layers separate. Phoenix estimates a joint at the overlap of neighboring parts and creates a rotation slider for each part. Drag the grip beside the selector to move the controller over the stage. Changes key the current frame. Use Free Transform to refine pivots.
- **IK armature** moves and renames the instances on a pose layer. Check scripts that use their old names. Pin the last joint to its initial point if needed. Pose with the Selection tool and change targets from the bone menu.
- For separate limbs, select the rear layer and choose **Toggle Live Joint Patch**. Phoenix composites its fill over the overlapping stroke of the named layer directly above it. Toggle again to remove the link. Live patches use the Phoenix renderer. A flat export preserves the appearance, while another FLA editor may show the original outlines.

### Mix performances

Name source instances on other layers and key their motion. Select a target symbol with a long enough hold, open **Modify > Animation Layers**, and add a row for each source. Trim the right edge to shorten a clip, then drag the bar to move it. Speed changes the rate at which the source keys play. Fade sets the number of frames at each end. Order matters when replacing an earlier pose. Click OK to apply the mix in one undo step. The Behaviors panel also exposes source offset, mirroring and keyed curves.

## Drawing and timing

| Area | Available in Phoenix | Remaining work |
| --- | --- | --- |
| Drawing marks | **Edit > Timeline > Drawing Marks** labels exposures as Key, Breakdown, In-between, Extreme or Retake. Jump by mark, filter **View > Onion Skin Settings > Drawing Mark**, or loop marked keys on the current layer with **Control > Flip Marked Drawings**. | Combining several marks in one filter and reviewing multiple layers at once. |
| Substitution | In **Frame Picker**, search numbers, labels or tags. Hover to enlarge a picture. Right-click for tags and favorites. Choose a single drawing, a selected range, or matching drawings on the current layer. | Automatic alignment of artwork drawn around different pivots. Batch changes preserve the instance transform and require one Single Frame graphic per hold. |
| Palette variants | **Modify > Instance Overrides > Linked colors** chooses a palette for linked solid fills, strokes and text. Choose **Inherit palette** to remove the override. | Blending between palettes over time. |
| Property search | **Window > Inspect Animation > Reveal Animated Properties** and **Reveal Modified Properties** list tween data, transform changes, effects and behavior settings. Filter the current timeline and double-click a row to seek. | A document-wide dependency search including nested timelines. |
| Motion paths | **Modify > Motion Path** supports copying strokes, smoothing, spatial handles, distance spacing, roving interior positions and linear key reduction. | Selective roving between user-defined fixed interior keys and disconnected strokes. |
| Drawing checks | **Window > Inspect Animation > Check Drawings** lists marked retakes, possible one-frame gaps and substitutions, and abrupt speed changes. Double-click to review the affected frame. | Detecting sliding feet and inconsistent strokes. Speed warnings compare adjacent key positions and can include intentional accents. |

### Move along a drawn stroke

Select a shape with one continuous stroke. Choose **Modify > Motion Path > Copy Stroke as Path**, then select a motion tween and choose **Apply Stroke to Tween**. The first point stays at the object's original position. Only the position channels change. Use **Smooth Path** for straight paths with three or more positions. Drag circular tangent handles on curves or drag a square to move a position. **Toggle Roving Position Keys** fixes the endpoints and redistributes interior times by distance as you drag paired position keys and tangents on the stage. Toggle again to keep the current timing.

## Compositing and output

| Area | Available in Phoenix | Remaining work |
| --- | --- | --- |
| Tracking | **Modify > Motion Path > Track Reference Video** tracks one, two or four points on an imported bitmap guide. Supply corrections at later frames, stabilize the result or generate a scene camera. | Automatic recovery after occlusion, direct editing of existing camera keys and paged searches for larger displacements. |
| Profiling | **Window > Inspect Animation > Profile Layer Rendering** times two isolated CPU renders per layer at the current frame, up to 960 pixels on the long edge. The second pass can reuse cached art. | Per-effect and GPU measurements, cache controls and memory accounting. Adding the rows will not predict playback time. |
| Presets | **Modify > Animation Presets** saves and replaces a compatible symbol, shape or text stack, including key times. It can also replace the timeline's node graph. | Bundling external assets, custom controls and remapping references. Check layer names before applying a graph. |
| Node groups | **Node Graph > More** collapses connected effects into a compound with editable settings and named inputs. Save and insert it like a node group. **Compare Nodes** shows two current-frame previews. | Nested compounds, curated subsets of controls, cache points and multiple outputs. |
| Export preview | **File > Export > Export Preview** runs the FLA for Other Apps, HTML5 or Lottie exporter in a temporary directory. It reports file size and exporter notes. For a scene, FLA also reopens in Phoenix and compares current-frame thumbnails. | Visual playback checks in other applications, HTML5 and Lottie image comparisons and full-resolution sequence comparisons. |

### Package a reusable composite

Select two or more connected effects with one common output. Leave layer sources and the Output node outside. Choose **More > Collapse to Compound**, name the effect and adjust its member settings in the inspector. Free sockets become inputs and external connections are preserved. Use **Save Node Group** and **Insert Node Group** to reuse the compound. **Expand Compound** restores individual nodes with their current settings and keys.

### Track a held symbol or a new camera

Import reference video and keep its guide at the imported scale and position. Place an unparented symbol without a deformer on its own layer and extend its hold over the desired frames. Select it on the first frame of the hold and open **Track Reference Video**.

Pick one contrasting detail for translation, two for rotation and scale, or four in perimeter order for a perspective corner pin. Right-click to undo a point. The tracker searches up to 16 pixels per axis from the previous position using an 11 by 11 patch from the first frame. Work in short sections for fast motion or changes in lighting. Cancel or a low-confidence match leaves the timeline unchanged. A successful track adds keys in one undo step.

For a scene without an existing camera, **Apply to > New scene camera** works without a selected symbol. One point pans, two add rotation and zoom. **Stabilize** applies inverse movement. A perspective track needs a symbol. Camera keys hold their last pose past the range.

For drift or a lost point, select **Correct frame**, then click all the original features on that frame in the same order. You can also enter space-separated pixel pairs such as `24,24 68,45`. Phoenix uses the corrected image as its reference going forward. Clear the points on a later frame to remove its correction. Changing the guide or destination resets point choices.

## Storage and verification

The document stores pose samples in `phoenixControllers`, marks in `phoenixDrawingMark`, and instance overrides in `phoenixTemplate`. Marks are separate from frame labels and scripts. The FLA for Other Apps conversion applies instance overrides to symbol copies. Pose library entries, thumbnails, drawing tags, favorites, stack presets and node groups live in local application settings. Frame Picker tags and favorites use the symbol name and frame number, so equally named symbols share them across files on this machine.

Run `python tools/authoring_check.py` from the repository root with Pillow installed for desktop checks of both rig types, the mixer, stroke conversion, roving, camera tracking, correction and joint overlap pixels. For production files use `python tools/roundtrip_check.py <folder> --samples 4 --jobs 2 --out build/production`. This checks sampled renders after saving FLA and PHX in Phoenix. Use `build/Release/Phoenix.exe benchmark <file> --frames 24 --json build/benchmark.json` for timing and peak memory.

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
