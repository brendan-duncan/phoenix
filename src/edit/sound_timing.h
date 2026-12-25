#pragma once

#include "audio_analysis.h"

#include <utility>
#include <vector>

namespace fla {

class Layer;

/// Timing animation to sound: a grid of beats, where phrases are spoken, a
/// band's level as keys, and keyframes moved onto markers. Frames count
/// from 0. Free of Qt.
namespace audio {

/// How loud each of \a frames frames of \a stereo is, 0 to 1 against the
/// loudest.
std::vector<double> levels(const std::vector<float>& stereo, int sampleRate, double fps, int frames);

/// The analysis band \a hz falls in, of \a bands (see analyze).
int bandAt(double hz, int bands);

/// Evenly spaced beats: one every 60 / bpm seconds from the downbeat at
/// \a first (a frame, or part way into one), \a beats to a bar.
struct Grid
{
    double bpm = 120.0;
    double first = 0.0;
    int beats = 4;

    double framesPerBeat(double fps) const { return bpm > 0.0 ? 60.0 * fps / bpm : 0.0; }
};

/// The grid that best fits the attacks in the bands from \a firstBand to
/// \a lastBand, between 60 and 200 beats a minute; bpm is 0 when there is
/// nothing to go by.
Grid estimateGrid(const Analysis& sound, double fps, int firstBand = 0, int lastBand = -1);

/// The frames nearest the grid's beats, or its bars, before \a frames.
/// \a division cuts each beat into so many.
std::vector<int> gridFrames(const Grid& grid, double fps, int frames, bool bars, int division = 1);

/// \a marks moved to the grid's nearest (divided) beat, in order, each frame
/// once.
std::vector<int> snapToGrid(const std::vector<int>& marks, const Grid& grid, double fps, int frames, int division = 1);

/// The beats a minute of taps at \a times (seconds): their median spacing's
/// neighbors averaged. 0 for fewer than 3.
double tappedTempo(const std::vector<double>& times);

/// Runs of sound louder than \a quiet (0 to 1), first and last frame: a
/// pause shorter than \a pause seconds does not end one, and what is
/// shorter than a tenth of a second is not one.
std::vector<std::pair<int, int>> phrases(const std::vector<double>& levels, double fps, double quiet, double pause);

/// The level a frame of the bands from \a firstBand to \a lastBand, 0 to 1
/// against its loudest: nothing below \a quiet, rising over \a attack frames
/// and falling over \a release.
std::vector<double> envelope(const Analysis& sound, int firstBand, int lastBand, double quiet, double attack, double release);

/// \a values as keys joined by straight lines, none further than
/// \a tolerance from what it leaves out.
std::vector<std::pair<int, double>> reduced(const std::vector<double>& values, double tolerance);

/// Moves the keyframes of \a layer between \a first and \a last to the
/// nearest of \a marks within \a reach frames, keeping their order, the
/// first keyframe and the ones that carry a sound. Returns how many moved.
int snapKeyframes(Layer& layer, const std::vector<int>& marks, int first, int last, int reach);

} // namespace audio
} // namespace fla
