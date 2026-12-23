# Livewire

Livewire is a 16-second comic-book chase made as an example project for Phoenix. A character called Jinx chases a paper bird across the rooftops of a tropical city. You can open the project to see how it was animated, change it, or rebuild it from its Python scripts.

This folder also has Sunset, a single illustration with a step-by-step drawing tutorial.

![A red train crossing a brick viaduct at sunset, between tall apartment buildings](sunset/final.webp)

## What's here

| File | What it is |
| --- | --- |
| [Livewire.phx](../Livewire.phx) | The animation, with its artwork and stereo soundtrack included |
| [Sunset.html](../Sunset.html) | The drawing tutorial. Open your local copy in a browser |
| [Sunset-Study.phx](../Sunset-Study.phx) | The finished file for the tutorial |
| [Sunset.phx](../Sunset.phx) | The original version of the illustration ([preview](../Sunset.png)) |

## Explore the animation

Open [Livewire.phx](../Livewire.phx) in Phoenix 0.30.0 or later. Earlier versions don't have the comic behaviors or the Comic Print effect. The stage is 1920 × 816 pixels and plays at 24 fps.

To jump to a shot, use the labels on the **Shots** layer or go to one of these frames:

| Frame | Shot |
| ---: | --- |
| 1 | Jinx spots the paper bird |
| 49 | Close-up of Jinx's eye |
| 73 | Jinx leaps from the rooftop |
| 121 | Dive over the intersection |
| 169 | Jinx's shoe hits the wire |
| 193 | Slide along the rail |
| 241 | Somersault |
| 289 | Jinx catches the bird |
| 313 | The flock breaks free |
| 337 | Title |

### Make changes

- **Jinx:** Each shot with Jinx in it has its own graphic symbol, numbered by the shot's starting frame. To edit the leap, open **Jinx 73** for the path through the air, then **Poses 73** inside it for the poses. The forearms follow the upper arms, and the hands follow the forearms.
- **Scarf:** Select either scarf layer and use the Behaviors panel to change how it waves.
- **Bird:** The **Goldfinch** layer holds its flight paths. The **Goldfinch** symbol in the library holds the wing flap, which every bird shares.
- **Flock:** In the flock shot, open the graphic and select the bird on its timeline to change the particle settings.
- **Camera and backgrounds:** The **Camera** layer frames each shot. Balconies and wires sit closer to the camera than the painted city, which adds depth. To edit the city, open the **sunrise** and **drop** graphics. Each has a painted background, a bitmap layer you can paint on, and vector line work.
- **Printed look:** **Comic Print** adds the dots, color misalignment, hatching and grain. **Fibers** adds the paper texture. You can turn either one off.

Changing a library symbol updates it everywhere it's used. For faster playback while you work on timing, hide **Comic Print**. To play without sound, mute **Score and Foley**.

## Draw with scripts

These optional scripts draw artwork for you. You don't need them for the Sunset tutorial. To run one, choose **Commands > Run Command** in Phoenix and select the file from your copy of this repository.

- [paint_city.py](../../tools/paint_city.py) draws the original Sunset illustration in a new document.
- [comic_ink.py](../../tools/comic_ink.py) adds one comic-style detail to the document you have open. Select some artwork first to set the size and position. The script asks what to draw, then puts it on a new layer and leaves your selection unchanged.

Comic Ink accepts these commands. The numbers are examples you can change:

| Command | What it draws |
| --- | --- |
| `facade 5 3 16` | A building with five floors and three windows on each. The roof slopes down to the right by 16% of the selection's height |
| `hatch 45 8` | Hatching lines at 45 degrees, 8 pixels apart |
| `cable 50` | A wire that sags 50 pixels in the middle |
| `tone` | Halftone shading on a new bitmap layer |

## Rebuild the animation

> [!WARNING]
> Rebuilding replaces `Livewire/Livewire.phx`. If you've edited that file, save it under another name first.

You'll need Windows, Python 3.12, NumPy, Pillow, and a release build of Phoenix in `build/Release` with its bundled FFmpeg. From the root of the repository, run:

```
python Livewire/source/editable.py
```

This also renders the video to `build/livewire-edit/Livewire.mp4`. Git ignores MP4 files in the `Livewire` folder.

An earlier version of the animation was drawn frame by frame, without tweens. To build it, run `python Livewire/source/film.py`. The project and video are saved in `build/livewire/`.

| Source file | What it does |
| --- | --- |
| [editable.py](editable.py) | Builds the tweened version in `Livewire.phx` |
| [film.py](film.py) | Defines the drawings, poses, camera and effects |
| [score.py](score.py) | Creates the music and sound effects |

## AI-generated artwork

The two painted city backgrounds, [sunrise.png](sunrise.png) and [drop.png](drop.png), were made with an AI image generator. The prompts are in [plates.txt](plates.txt).
