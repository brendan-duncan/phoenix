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
| Pose controllers | **Modify > Rigging > Capture Poses** samples holds and classic tweens into sliders or complete rectangular grids. Select the parts to capture. | Draggable controls on the stage and editing individual grid samples. |
| Pose and action library | **Controllers > Poses** saves, loads and removes local entries. Apply a slider to selected layers, play backward or mirror horizontal motion and turns around the first source pose. | Animated previews, swapping left and right parts, shared libraries and remapping mismatched rigs. |
| Joint patches | **Modify > Rigging > Create Joint Patch** copies the rear limb's fills above the adjacent front limb. Use matching flat colors on separate vector drawing layers in the same folder. | Clipping to the joint and live updates when the artwork changes. Inspect and adjust the copied shape after editing a limb. |
| Parenting and constraints | **Switch Parent at Keyframe** changes the parent from the current key onward and compensates the keyed transforms. **Two-Point Constraint** positions a pivot between named parts, with optional rotation and stretch. | Blending parent transforms, external IK targets and keyed draw order. Check interpolation across a parent change. |
| Nested properties | **Modify > Instance Overrides** sets X, Y, scale and turn for named movie clips in a symbol. **Reset This Part** clears its offsets. | Exposing arbitrary properties, continuous interpolation of overrides and pushing edits to the master. |
| Rig setup | **Modify > Rigging > Set Up Rig** assigns parents across separate layers, checks for cycles and applies parents before children. Set pivots with Free Transform. | Automatic part separation, joint placement, IK and generated test poses. |
| Animation layers | Add **Animation Layer** behaviors on an instance. Choose named keyed sources, Add or Replace, channels, weight, speed, time offset and mirroring. Disable or solo individual contributions. Use the behavior bake command for keys. | A dedicated timeline for mixing performances across an entire rig. |

**Solo** affects enabled Animation Layer behaviors on the same instance. Other kinds of behavior still run. **Add** uses changes since the start of the span. **Replace** blends toward the source pose. Use distinct instance names for motion sources.

## Drawing and timing

| Area | Available in Phoenix | Remaining work |
| --- | --- | --- |
| Drawing marks | **Edit > Timeline > Drawing Marks** labels exposures as Key, Breakdown, In-between, Extreme or Retake. Jump by mark, filter **View > Onion Skin Settings > Drawing Mark**, or loop marked keys on the current layer with **Control > Flip Marked Drawings**. | Combining several marks in one filter and reviewing multiple layers at once. |
| Substitution | In **Frame Picker**, search numbers, labels or tags. Hover to enlarge a picture. Right-click for tags and favorites. Choose a single drawing, a selected range, or matching drawings on the current layer. | Automatic alignment of artwork drawn around different pivots. Batch changes preserve the instance transform and require one Single Frame graphic per hold. |
| Palette variants | **Modify > Instance Overrides > Linked colors** chooses a palette for linked solid fills, strokes and text. Choose **Inherit palette** to remove the override. | Blending between palettes over time. |
| Property search | **Window > Inspect Animation > Reveal Animated Properties** and **Reveal Modified Properties** list tween data, transform changes, effects and behavior settings. Filter the current timeline and double-click a row to seek. | A document-wide dependency search including nested timelines. |
| Motion paths | **Modify > Motion Path** spaces position keys by estimated curve length, smooths a path or reduces straight segments within a pixel tolerance. Use a motion tween with at least three position keys. | Continuously roving keys, converting strokes to paths and additional stage handles. |
| Drawing checks | **Window > Inspect Animation > Check Drawings** lists marked retakes, possible one-frame gaps and substitutions, and abrupt speed changes. Double-click to review the affected frame. | Detecting sliding feet and inconsistent strokes. Speed warnings compare adjacent key positions and can include intentional accents. |

## Compositing and output

| Area | Available in Phoenix | Remaining work |
| --- | --- | --- |
| Tracking | **Modify > Motion Path > Track Reference Video** tracks one, two or four points on an imported bitmap guide. Inverse motion is optional. | Manual track correction, camera and peg targets, and recovery after occlusion. |
| Profiling | **Window > Inspect Animation > Profile Layer Rendering** times two isolated CPU renders per layer at the current frame, up to 960 pixels on the long edge. The second pass can reuse cached art. | Per-effect and GPU measurements, cache controls and memory accounting. Adding the rows will not predict playback time. |
| Presets | **Modify > Animation Presets** saves and replaces a compatible symbol, shape or text stack, including key times. It can also replace the timeline's node graph. | Bundling external assets, custom controls and remapping references. Check layer names before applying a graph. |
| Node groups | **Node Graph > More** saves and inserts selected nodes with internal connections and fresh IDs. The output stays behind. **Window > Inspect Animation > Compare Nodes** shows two current-frame previews. | Collapsible groups with ports and exposed controls, cache points and multiple outputs. |
| Export preview | **File > Export > Export Preview** runs the FLA for Other Apps, HTML5 or Lottie exporter in a temporary directory. It reports file size and exporter notes. For a scene, FLA also reopens in Phoenix and compares current-frame thumbnails. | Visual playback checks in other applications, HTML5 and Lottie image comparisons and full-resolution sequence comparisons. |

### Track a held symbol

Import reference video and keep its guide at the imported scale and position. Place an unparented symbol without a deformer on its own layer and extend its hold over the desired frames. Select it on the first frame of the hold and open **Track Reference Video**.

Pick one contrasting detail for translation, two for rotation and scale, or four in perimeter order for a perspective corner pin. Right-click to undo a point. The tracker searches up to 16 pixels per axis from the previous position using an 11 by 11 patch from the first frame. Work in short sections for fast motion or changes in lighting. Cancel or a low-confidence match leaves the timeline unchanged. A successful track adds keys in one undo step.

## Storage and verification

The document stores pose samples in `phoenixControllers`, marks in `phoenixDrawingMark`, and instance overrides in `phoenixTemplate`. Marks are separate from frame labels and scripts. The FLA for Other Apps conversion applies instance overrides to symbol copies. Pose library entries, thumbnails, drawing tags, favorites, stack presets and node groups live in local application settings. Frame Picker tags and favorites use the symbol name and frame number, so equally named symbols share them across files on this machine.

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
