# Painted 3D scenes

Import a 3D model as a guide, paint brush strokes on it, and film the strokes with an animated 3D camera. The strokes are rendered and the model is not. Start with painted environments that 2D characters move through; animated models come later.

This is an idea, not a commitment. The prototype decides whether the rest goes ahead.

## 1. Prototype

One static model, one brush and an orbiting camera, exported as a frame sequence. Throwaway code.

- [ ] Load a static glTF mesh and show it as a guide.
- [ ] Raycast pen samples onto the mesh. Keep each as a triangle, a position within it and an offset along the normal, with its pressure and tilt.
- [ ] Project the samples through the camera on each frame, scale their width by distance, and draw them with the existing dab and sweep code (`src/edit/brush_stroke.h`).
- [ ] Hide strokes behind the model with a depth buffer.
- [ ] Measure the time per frame with hundreds, then thousands, of strokes.
- [ ] **Decision** Do the strokes look painted in motion, or like a texture stuck to a model? Do they hold steady from frame to frame? Stop here if not.

## 2. Scene and camera

- [ ] Add a painted 3D scene item that sits on a layer, so 2D art and the multiplane camera work around it.
- [ ] Add a 3D camera with keyframes for position, target, roll and field of view, with easing and motion paths.
- [ ] Save models, strokes and cameras in the document, with undo.
- [ ] Place, turn and scale several models in one scene.
- [ ] Show the guide shaded, as a wireframe or hidden. Never export it.

## 3. Painting

- [ ] Paint on the surface, at an offset from it, or on a free plane, including past the silhouette for foliage and fur.
- [ ] Select, erase, recolor and reshape strokes from any view.
- [ ] Order strokes by when they were painted within a surface, and by depth between objects.
- [ ] Split or taper strokes cleanly where they pass out of view, and fade those turning away from the camera.
- [ ] Fix smoothing and dab spacing when a stroke is painted, and keep outline simplification from shimmering.
- [ ] Fill gaps with an optional flat-color underpainting taken from the model.
- [ ] Highlight the bare areas the camera will see over the whole shot.

## 4. Output

- [ ] Bake each frame to ordinary shapes for SWF and FLA.
- [ ] Export image sequences and video through the normal movie export.
- [ ] Bake for HTML5 first, then consider projecting strokes live in the player.
- [ ] Cache projected strokes while the camera and scene are still.

## 5. Stylization

- [ ] Draw contour and crease lines from the model with Phoenix brushes.
- [ ] Add live modifiers for noise and boil, thickness, and strokes that draw themselves on.
- [ ] Let strokes react to light, such as hatching that appears only in shadow.
- [ ] Scatter strokes: paint a few examples and fill a surface with them along its curvature.
- [ ] Draw keyframed frame-by-frame art in 3D space, with onion skinning.

## 6. Animated models

- [ ] Play glTF node, skin and morph animation, with the paint following the surface.
- [ ] Keep paint attached when a model is replaced with an edited version.
- [ ] Let 2D characters pass behind and in front of parts of the scene.

## Open questions

- Should stroke width follow distance fully, or partly keep its size on screen?
- Does hiding strokes need exact vector splits, or is testing each dab enough?
- Can the web editor handle a useful number of strokes?
