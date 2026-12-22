# Recording guide videos

Open [the video library](../website/videos.html) in a browser to search the
clips. Choose **Read the guide** to see a demonstration in context. The URL
changes as you choose a clip, so you can link to a particular gesture.

The recordings use the desktop editor, scripted mouse and keyboard events,
and an illustrated XFL scene. They are silent. A pointer and orange press
ring follow the stage events. Captions above the stage also appear as text
below the player. The guide opens the player on request and never starts
playback automatically.

## Rebuild clips

Build the desktop target [as usual](building.md). Run these commands at the
repository root. The default Windows build uses the FFmpeg executable next
to Phoenix. For other builds, supply `--exe` and `--ffmpeg`. The encoder needs
libx264 and WebP support.

```sh
python tools/guide_videos.py --list
python tools/guide_videos.py soft-selection insert-point
python tools/guide_videos.py --check
```

With no clip IDs the script records the entire library. Use `--jobs 1` to
run one editor at a time. Each job has its own temporary project and settings
under `build/`. The editor uses Qt offscreen and the CPU renderer. The script
encodes each demonstration at 800 by 450, 25 fps, with an H.264 video stream
and a WebP poster. It decodes the MP4 before replacing the old files.

## Add a demonstration

1. Add a `demo` call to [video_scenes.py](../tools/video_scenes.py). Give it
   a unique lowercase ID, a short title, the exact toolbox name, a scene and
   a pair of instructions and actions for each part. Set `page` to the guide
   filename without `.html`. Use `setup` for work that should happen off camera.
2. Reuse an existing scene or add one in `document`. Coordinates are in
   document pixels. The demonstration stage is 800 by 370. Put contrasting
   artwork on a locked layer and keep the action away from the lower edge,
   where browsers show playback controls.
3. Put the new ID in a `data-demos` group on the relevant page. Run
   `python tools/guide_videos.py your-id` and then `--check`. Check the
   gestures, result and text in the browser. Keep the scene, MP4, poster,
   updated catalog and page together when committing.

For example, this shows how to cancel a drag. The final assertion checks
that Escape restored the original point.

```python
demo('cancel-point', 'Subselection / Cancel a drag', 'Subselection', 'ridge',
     ('Select the path and begin dragging a point.',
      'click 400,185\nstroke 400,185 400,125 400,80 hold'),
     ('Press Escape before releasing the mouse.',
      'key Escape\nrelease\nanchor 4 400,185'),
     page='selecting')
```

Each instruction becomes a caption and a written step. Use short sentences.
The strings of actions use [capture-window steps](../src/gui/capture_steps.h).
Use `expect`, `selected` or `anchor` to catch gestures that miss their targets.

The runner starts `record <folder> <center-x,center-y> <title>` after setup.
It fixes the crop at that location in the view until the script ends. The
`cue` command holds the instruction before the action. Mouse events capture
the drag automatically. `hold 25` adds a second at the current pose.
`inset Behaviors` shows the top of an open panel. `playthrough 1 60` samples
frames 1 through 60 inclusive, one output frame per document frame. Timing
comes from the script, independent of the computer's rendering speed.

## Embed a clip

Guide pages load `assets/site.js`, `assets/video-catalog.js` and
`assets/guide-videos.js` in that order with `defer`. One group can offer
several demonstrations in the same space.

```html
<div data-demos="soft-selection radius one-sided pin-point"></div>
```

For a standalone page, copy the MP4 and poster, adjust the paths and
include the steps in the surrounding text. No Phoenix scripts are needed.

```html
<video controls muted playsinline preload="none" width="800" height="450"
       style="max-width:100%;height:auto" aria-label="Soft Selection"
       poster="assets/videos/soft-selection.webp">
  <source src="assets/videos/soft-selection.mp4" type="video/mp4">
  <a href="assets/videos/soft-selection.mp4">Watch Soft Selection</a>
</video>
<p>Enable Soft Selection in Modify &gt; Shape &gt; Point Editing.
Click the path with Subselection and drag a point. Nearby points follow.</p>
```

The catalog in `website/assets/video-catalog.js` comes from the scene
definitions. The offline check verifies the catalog, guide placements,
media files and coverage against the toolbox in `main_window.cpp`.
