# Painted 3D prototype

Brush strokes painted on a 3D model and filmed by a 3D camera. The strokes are drawn and the model is not. This is stage 1 of the [painted 3D roadmap](../../TODO/painted-3d.md). The code that paints and draws is in the app now ([src/paint3d](../../src/paint3d) and [src/gpu](../../src/gpu)); what is left here is the test village and two small programs.

## Try it

```
cmake --build build --config Release --target painted3d
build/Release/painted3d tests/data/painted3d/village.glb out
```

This writes the 18-second fly-through of the village as 433 PNG pictures. Useful options:

- `--frame N` draws one frame (from 0). Give it more than once for several.
- `--size 1920x1080`, `--fps 12` and `--density 0.5` change the picture, the frame rate and how many strokes are painted.
- `--guide` adds the unpainted model beside each frame.
- `--svg` writes each frame's shapes as SVG. The files are large.
- `--turntable` circles the village.
- `--pick X,Y` says which stroke shows at a pixel.
- `--gpu` draws with the graphics card through WebGPU, and `--fine` then smooths the edges further. The whole film takes seconds rather than minutes.
- `--compare` draws both ways and says how far apart the pictures are. `--time` saves no pictures, for timing alone.
- `--phx village.phx` saves the painted village as a Phoenix document, with the flight as camera keyframes, and draws nothing. The output folder can be left out.

## Paint by hand

```
cmake --build build --config Release --target painted3d_studio
build/Release/painted3d_studio
```

It opens the village unpainted; `--village` opens it painted, and a `.glb`, `.gltf` or saved `.paint3d` file can be named instead. Without a graphics card it is slow.

- Left-drag paints. A pen's pressure sets the width, and its eraser end erases.
- Right-drag or Alt-drag turns the view. Middle-drag moves it, the wheel zooms, F looks at what is under the pointer and Home shows everything.
- Ctrl-click takes the color under the pointer. `[` and `]` change the brush's size.
- B paints and E erases. Erasing takes away the whole stroke on top.
- G shows or hides the guide, and Space spins the model.
- **One object** keeps a stroke to the object it begins on.

A `.paint3d` file holds the strokes and the path of the model, not the model itself. `--try <folder>` drives the window with made-up mouse and pen events, checks the results and saves pictures. `--time` says how long a forest of 400 copies takes to draw, still and animated.

## The samples on the website

```
cmake --build build --config Release --target Phoenix painted3d_samples
python tools/build_3d_samples.py
```

This makes Fjord Morning, Lighthouse and the unpainted Lighthouse, with their movies, in `website/assets/samples/3d`. Name `village`, `lighthouse`, `lighthouse-start` or `film` to make only that.

- [samples.cpp](samples.cpp) paints, poses and films what is 3D. For the lighthouse it works as a person would in the Paint window: from a few views, in rows, with One object on.
- [build_3d_samples.py](../../tools/build_3d_samples.py) draws what is 2D. It asks `painted3d_samples --where` where places in the scene are on the stage on each frame, and keys the gulls to them. The fire, smoke and fish are on layers that samples.cpp pins in the scene.
- [make_sample_models.py](make_sample_models.py) builds the villagers and the lighthouse in `models/`.

## Tests

The tests are `phoenix_tests painted3d`. Set `PHOENIX_PAINTED3D_OUT` to a folder to keep the ten pictures the fly-through test checks.

## How it works

- [painted3d.h](../../src/paint3d/painted3d.h) reads the glTF model, paints on it and draws it. `paint()` takes a pen gesture in a view, runs it through the app's own brush (`src/edit/brush_stroke.h`), and casts each dab onto the surface. A dab is kept as a triangle, a place on it, and a size and turn in the model's units.
- `render()` projects the dabs for a camera, hides those behind the model with a depth buffer, and sweeps each stroke into filled polygons with the app's own code. The result is vector shapes.
- A stroke is painted once and stays on its surface: every frame draws the same strokes. Objects are drawn from the farthest to the nearest, except that two that touch always keep the same order, so their paint never restacks.
- [gpu_painter.h](../../src/gpu/gpu_painter.h) does the work of `render()` in shaders. The strokes go to the graphics card once, and each frame sends only the camera and the order of the objects. It never makes outlines, so SVG comes from `render()` alone. A change to how strokes are projected or hidden belongs in both.
- [easel.h](../../src/paint3d/easel.h) is painting by hand without the window: strokes, erasing, undo, files and the turning view. [studio.cpp](studio.cpp) puts the app's painting window ([paint3d_window.h](../../src/gui/paint3d_window.h)) on files of its own.
- [village.h](village.h) is a stand-in for an artist. It turns the view square to each surface and draws gestures over it, choosing brush and color by the material's name and the sun.
- [make_village.py](make_village.py) builds the guide model.

## What it leaves out

Models are static. A stroke can only be painted or erased whole: it can't be selected, reshaped or recolored. Each frame holds tens of thousands of shapes, so baking it into SWF or FLA is not planned. The WebGPU code has not been tried in a browser.
