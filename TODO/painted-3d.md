# Painted 3D scenes

Import a 3D model as a guide, paint brush strokes on it, and film the strokes with an animated 3D camera. The strokes are rendered and the model is not. Start with painted environments that 2D characters move through; animated models come later.

Scenes are in the app: `Insert > 3D Scene`. How they are kept is in [docs/phx-format.md](../docs/phx-format.md#painted-3d-scenes).

## 1. Prototype

Built in [prototypes/painted3d](../prototypes/painted3d/README.md), with a fly-through of a painted village as its test scene.

- [x] Load a static glTF mesh and show it as a guide.
- [x] Raycast pen samples onto the mesh. Each dab is kept as a triangle, a position within it and an offset along the normal.
- [x] Project the dabs through the camera on each frame, scale their width by distance, and draw them with the existing sweep code (`src/edit/brush_stroke.h`).
- [x] Hide strokes behind the model with a depth buffer.
- [x] Measure the time per frame. The village is 306,000 strokes in 117 MB. A 1280 by 720 frame shows 18,000 to 87,000 of them and takes about 0.24 seconds on average with 32 threads, or 2 to 5 seconds with one. Nearly all of that is projecting and sweeping strokes.
- [x] Draw on the graphics card through WebGPU. The same village at 1920 by 1080 typically takes about 5 ms a frame on an RTX 4080 and 296 MB of its memory; 3840 by 2160 takes about 22 ms. Now and then a frame takes far longer (290 ms at worst), which is not explained yet. The pictures differ from the processor's by over 40 of 255 in about 0.3% of pixels or fewer, mostly at edges.
- [x] Paint by hand in a window: turn the model, paint with mouse or pen, erase, undo and save.
- [ ] **Decision** Do the strokes look painted in motion, or like a texture stuck to a model? Do they hold steady from frame to frame? Stop here if not.

What it showed:

- Hiding has to be gradual. Testing each dab as simply seen or hidden made strokes pop; many soft samples a dab fixed most of it.
- The order of objects has to hold still. Sorted by distance alone, the ground and the water changed places once and 2% of the picture jumped. Two objects that touch now keep a fixed order.
- Painting needs masks. Without keeping a stroke to one object and material, paint for a wall lands on the roof in front of it.
- Coverage needs planning. A broad base coat and evenly spread strokes left under 1% of the picture bare. Strokes left to chance did not.
- A dab lying flat on its surface looks like a texture at a slant, so dabs keep at least a third of their width.

## 2. Scene and camera

- [x] Add a painted 3D scene item that sits on a layer, so 2D art and the multiplane camera work around it.
- [x] Add a 3D camera with keyframes for position, target, roll and field of view, with easing and a smooth path through the keys.
- [x] Go forward, back and sideways through a scene, and tween a look round without leaving the spot.
- [x] Let several scenes' layers share one camera.
- [ ] Show the camera's path in 3D and shape it by hand. Add its values to Function Curves.
- [x] Save models, strokes and cameras in the document, with undo.
- [x] Place, turn and scale several models in one scene.
- [x] Take a model out of a scene for good, with its paint.
- [x] Lay a scene out: pick several models, move, turn and stretch them with handles, on a grid or on what is under them, and lock what is done.
- [x] Add plain shapes to paint on, join them into one object, and take a model from a file apart into its objects.
- [x] Copy models with their paint, one by one or stamped along a drag.
- [x] Let copies share one model and its paint, so that a large forest takes less memory and repainting one tree repaints all.
- [x] Have the graphics card draw copies from one set of dabs, leave out those out of view, and draw many in several rounds.
- [ ] Do the same for copies of animated models, which still have a set of dabs each there.
- [x] Have copies that were given paint of their own share again.
- [x] Rename models, and list them beside the Paint window.
- [ ] Lean stamped copies with the slope, and scatter them over an area by density.
- [ ] Snap a model to the edges and corners of others.
- [x] Key where a model stands over time, and have it face the way it goes.
- [ ] Shape a model's path by hand, and keep it on the ground of another model.
- [x] Blend from one of a model's animations into the next.
- [x] Line up the steps of a walk and a run while one goes into the other.
- [ ] Line up different gaits of four-legged models, such as a walk and a gallop.
- [x] Match the speed of a walk to the ground it covers.
- [ ] Use walks that carry the body forward themselves, by taking that out of them.
- [x] Show the guide shaded or hidden.
- [x] Show it in the model's own colors and textures, and draw it in the movie when asked.
- [ ] Show it as a wireframe.
- [ ] Copy a scene's layer into another document.

## 3. Painting

- [ ] Paint on the surface, at an offset from it, or on a free plane, including past the silhouette for foliage and fur.
- [ ] Select, erase, recolor and reshape strokes from any view.
- [ ] Order strokes by when they were painted within a surface, and by depth between objects.
- [ ] Split or taper strokes cleanly where they pass out of view, and fade those turning away from the camera.
- [ ] Fix smoothing and dab spacing when a stroke is painted, and keep outline simplification from shimmering.
- [x] Fill gaps with the model's own colors, drawn under the paint.
- [x] Take each stroke's color from the model's texture where it begins.
- [ ] Leave out the transparent parts of textures, such as the space around painted leaves.
- [ ] Highlight the bare areas the camera will see over the whole shot.

## 4. Output

Painted 3D scenes are for `.phx` documents only. FLA and SWF do not support them.

- [x] Say so when a document with a painted scene is saved as FLA or published as SWF, and what is left out.
- [x] Draw the scene on the stage with WebGPU, between the 2D layers. The picture is read back and drawn as an image, up to 4096 pixels across; zoomed in further, it is stretched.
- [ ] Draw only the part in view when zoomed in, and hand the picture to the stage without reading it back.
- [x] Export image sequences and video through the normal movie export.
- [ ] Consider drawing strokes live with WebGPU in published HTML5.
- [x] Keep the picture while the camera and scene are still.
- [ ] Leave out dabs that add nothing when a scene is saved. The samples tool drops half of them.
- [ ] Start a stroke without copying the painting: 65 to 80 ms with 306,000 strokes, too little to notice with a few thousand.

## 5. Stylization

- [ ] Draw contour and crease lines from the model with Phoenix brushes.
- [ ] Add live modifiers for noise and boil, thickness, and strokes that draw themselves on.
- [ ] Let strokes react to light, such as hatching that appears only in shadow.
- [ ] Scatter strokes: paint a few examples and fill a surface with them along its curvature.
- [ ] Draw keyframed frame-by-frame art in 3D space, with onion skinning.

## 6. Animated models

- [x] Play glTF node, skin and morph animation, with the paint following the surface.
- [x] Blend from one clip to the next.
- [ ] Keep paint attached when a model is replaced with an edited version.
- [ ] Let 2D characters pass behind and in front of parts of the scene.
- [x] Pin a 2D layer to a place in a 3D scene, so that it follows the camera.
- [ ] Cut pinned art along the edges of the models in front of it. It fades as a whole now.
- [x] Draw new art where the pointer is on a layer that a pin, a peg or a panned camera has moved.
- [x] Make samples: a village with people and 2D animation in it, and a lighthouse small enough to paint by hand.

## Open questions

- What should draw a painted scene where there is no WebGPU? The processor takes 2 to 5 seconds a frame on one thread, which is too slow for playback.
- Can the web editor handle a useful number of strokes? The WebGPU drawing should carry over, but browsers may allow less memory: the village needs about 115 MB in one buffer.
- How should memory be cut for larger scenes? Leaving out parts that are out of view, and lighter paint far away, are the first things to try.
- Is a third the right least width for a slanted dab, and should the artist set it for each brush?
