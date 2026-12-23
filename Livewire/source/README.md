# Livewire

[Open Livewire](../Livewire.phx) in Phoenix 0.30.0 or later for the comic behaviors and Comic Print effect. The project embeds the artwork and stereo soundtrack. It runs for 16 seconds at 24 fps on a 1920 × 816 stage.

The edit uses 118 keys on the scene timeline, including labels, blank exposures and 26 camera keys. The scene and all 108 library symbols together use 1,361 keys, including 752 tween starts. The nine shots play for 384 frames in all. Release and Livewire share the final shot.

- **Jinx** holds the whole-body trajectory for each shot inside a graphic. For example, open **Jinx 73** to edit the launch, then **Poses 73** to pose the character. The forearm follows the upper arm and the hand follows the forearm. Edit the two scarf layers in the Behaviors panel to change the waving motion.
- **Goldfinch** holds the bird paths. The library graphic **Goldfinch** has a shared wing cycle. Select the bird on the Flock shot's inner timeline to change particle settings.
- **Camera** frames the background. Ink balconies and wires sit closer than the painted city. Action and text stay attached to the camera. The **sunrise** and **drop** graphics contain the original generated panoramas and a separate native bitmap paint layer. Their **ink** graphics contain editable vector work.
- **Comic Print** adjusts dot spacing, misregistration, shadow hatching, edges and grain. **Fibers** holds the original fine texture. Toggle either independently.

## Paint inside Phoenix

[Sunset](../Sunset.phx) is an independent [example](../Sunset.png) made with native strokes and shapes. Choose **Commands > Run Command** and select [paint_city.py](../../tools/paint_city.py) to generate it in a new document. For a smaller edit, select artwork and run [comic_ink.py](../../tools/comic_ink.py). Its drawing fits the selection's bounding box on a new layer. The original selection remains in place.

| Enter | Result |
| --- | --- |
| `facade 5 3 16` | Five floors, three windows across, roof falls 16% of the selected height |
| `hatch 45 8` | Vector hatch strokes at 45 degrees, eight pixels apart |
| `cable 50` | Vector wire sagging 50 pixels at its midpoint |
| `tone` | Halftone wash on a new bitmap canvas |

## Editing

Use the labels in **Shots** to jump to a cut. The table uses Phoenix's one-based frame numbers.

| Frame | Action |
| ---: | --- |
| 1 | Jinx spots the paper bird |
| 49 | Eye close-up |
| 73 | Rooftop launch |
| 121 | Dive over the intersection |
| 169 | Shoe hits the wire |
| 193 | Rail slide |
| 241 | Somersault |
| 289 | Catch |
| 313 | The flock breaks free |
| 337 | Title |

Edit a library symbol to change its design throughout the film. Hide **Comic Print** for faster timing previews. Mute **Score and Foley** for silent playback.

## Rebuilding

Run `python Livewire/source/editable.py` from the Phoenix repository with Python 3.12, NumPy, Pillow, and the Windows release build of Phoenix and its bundled FFmpeg in `build/Release`. Save manual edits under another name first. The script replaces `Livewire/Livewire.phx` and renders `build/livewire-edit/Livewire.mp4`.

To build the original frame-by-frame reference, run `python Livewire/source/film.py`. Its project and render stay in `build/livewire/`. MP4 renders are excluded from version control.

[film.py](film.py) defines the drawings, poses, camera and effects. [score.py](score.py) synthesizes the music and sound effects. The two bitmap backgrounds are [sunrise.png](sunrise.png) and [drop.png](drop.png). [plates.txt](plates.txt) records the prompts used with the built-in image generator.
