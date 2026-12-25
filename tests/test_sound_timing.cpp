#include "test_util.h"

#include "../src/data/frame.h"
#include "../src/data/layer.h"
#include "../src/edit/sound_timing.h"

#include <cmath>
#include <memory>

using namespace fla;

namespace {

constexpr int kRate = 44100;

/// Short bursts of a tone at \a hz every \a gap seconds from \a first.
void burst(std::vector<float>& stereo, double first, double gap, double hz, float loud = 0.8f)
{
    const double seconds = stereo.size() / 2.0 / kRate;
    for (double at = first; at < seconds; at += gap)
        for (size_t i = 0; i < kRate / 25; ++i)
        {
            const size_t place = static_cast<size_t>(at * kRate) + i;
            if (place * 2 + 1 >= stereo.size())
                break;
            const float sample = loud * std::exp(-static_cast<float>(i) / 500.0f) *
                static_cast<float>(std::sin(6.283185307 * hz * i / kRate));
            stereo[place * 2] += sample;
            stereo[place * 2 + 1] += sample;
        }
}

std::unique_ptr<Layer> layerWith(const std::vector<int>& starts, int end)
{
    auto layer = std::make_unique<Layer>(nullptr);
    for (size_t i = 0; i < starts.size(); ++i)
    {
        auto* frame = new Frame(layer.get());
        frame->index = starts[i];
        frame->duration = (i + 1 < starts.size() ? starts[i + 1] : end) - starts[i];
        layer->frames.push_back(frame);
    }
    return layer;
}

std::vector<int> startsOf(const Layer& layer)
{
    std::vector<int> out;
    for (const Frame* frame : layer.frames)
        out.push_back(frame->index);
    return out;
}

} // namespace

TEST(sound_timing_finds_the_tempo_between_frames)
{
    // 24 fps: a beat is 13.09, 11.61 and 16 frames, so the spacing of whole
    // frames alone would give the wrong tempo.
    for (double bpm : {110.0, 124.0, 90.0})
    {
        std::vector<float> stereo(static_cast<size_t>(40) * kRate * 2);
        burst(stereo, 0.3, 60.0 / bpm, 110.0);
        const auto sound = audio::analyze(stereo, kRate, 24, 960);
        const auto grid = audio::estimateGrid(sound, 24);
        CHECK(std::fabs(grid.bpm - bpm) < 0.1);
        // The beats are on their hits from the first to the last.
        const auto beats = audio::gridFrames(grid, 24, 960, false);
        int wrong = 0;
        for (int beat : beats)
        {
            const double place = (beat / 24.0 - 0.3) / (60.0 / bpm);
            const double off = std::fabs(place - std::round(place)) * 60.0 / bpm * 24.0;
            wrong += off > 1.6;
        }
        CHECK(beats.size() > 50);
        CHECK(wrong == 0);
    }
    CHECK(audio::estimateGrid(audio::Analysis(), 24).bpm == 0);
    const auto silent = audio::analyze(std::vector<float>(kRate * 4), kRate, 24, 48);
    CHECK(audio::estimateGrid(silent, 24).bpm == 0);
}

TEST(sound_timing_listens_to_a_range)
{
    // A low drum twice a second under a high tick four times as often.
    std::vector<float> stereo(static_cast<size_t>(8) * kRate * 2);
    burst(stereo, 0.25, 1.0, 70.0);
    burst(stereo, 0.05, 0.25, 7000.0, 0.5f);
    const auto sound = audio::analyze(stereo, kRate, 24, 192);
    const int low = audio::bandAt(200, sound.bands);
    const int high = audio::bandAt(4000, sound.bands);
    CHECK(audio::bandAt(10, 32) == 0);
    CHECK(audio::bandAt(40000, 32) == 31);
    CHECK(audio::detectBeats(sound, 24, 1.5, 0, low).frames.size() == 8);
    // More sensitive, the ticks' own trace among the low notes is heard too.
    CHECK(audio::detectBeats(sound, 24, 1.0, 0, low).frames.size() > 8);
    CHECK(audio::detectBeats(sound, 24, 1.5, high, -1).frames.size() >= 30);
}

TEST(sound_timing_grid_frames)
{
    const audio::Grid grid{120, 5, 4}; // 12 frames a beat
    CHECK(audio::gridFrames(grid, 24, 40, false) == std::vector<int>({5, 17, 29}));
    CHECK(audio::gridFrames(grid, 24, 24, false, 2) == std::vector<int>({5, 11, 17, 23}));
    CHECK(audio::gridFrames(grid, 24, 110, true) == std::vector<int>({5, 53, 101}));
    // A downbeat part way in: the beats before it count too.
    CHECK(audio::gridFrames({120, 29, 4}, 24, 40, false) == std::vector<int>({5, 17, 29}));
    CHECK(audio::gridFrames({0, 0, 4}, 24, 40, false).empty());
    CHECK(audio::snapToGrid({6, 9, 16, 18, 39}, grid, 24, 40) == std::vector<int>({5, 17, 29}));
    CHECK(audio::snapToGrid({6, 9}, {0, 0, 4}, 24, 40) == std::vector<int>({6, 9}));
    CHECK(std::fabs(audio::tappedTempo({0, 0.5, 1.01, 1.5, 4.0}) - 120) < 1);
    CHECK(audio::tappedTempo({0, 0.5}) == 0);
}

TEST(sound_timing_phrases_and_levels)
{
    std::vector<double> levels(100, 0.0);
    for (int i = 10; i < 30; ++i)
        levels[i] = 0.5;
    levels[20] = 0; // a breath
    for (int i = 60; i < 90; ++i)
        levels[i] = 1;
    levels[45] = 1; // a click
    using Runs = std::vector<std::pair<int, int>>;
    CHECK(audio::phrases(levels, 24, 0.1, 0.25) == Runs({{10, 29}, {60, 89}}));
    CHECK(audio::phrases(levels, 24, 0.7, 0.25) == Runs({{60, 89}}));

    std::vector<float> stereo(static_cast<size_t>(kRate) * 2, 0.0f);
    for (size_t i = stereo.size() / 2; i < stereo.size(); ++i)
        stereo[i] = 0.25f;
    const auto measured = audio::levels(stereo, kRate, 10, 12);
    CHECK(measured.size() == 12);
    CHECK(measured[2] == 0 && measured[11] == 0);
    CHECK(std::fabs(measured[7] - 1) < 1e-6);
}

TEST(sound_timing_envelope_and_keys)
{
    audio::Analysis sound;
    sound.frames = 6;
    sound.bands = 2;
    sound.spectrum = {0, 0, 0, 1, 0, 1, 0, 0, 0, 0, 0, 0};
    CHECK(audio::envelope(sound, 0, 0, 0, 0, 0) == std::vector<double>(6, 0.0));
    CHECK(audio::envelope(sound, 1, 1, 0, 0, 0) == std::vector<double>({0, 1, 1, 0, 0, 0}));
    const auto slow = audio::envelope(sound, 1, 1, 0, 2, 4);
    CHECK(slow == std::vector<double>({0, 0.5, 1, 0.75, 0.5, 0.25}));

    using Keys = std::vector<std::pair<int, double>>;
    CHECK(audio::reduced({0, 1, 2, 3, 2, 1, 0}, 0.01) == Keys({{0, 0}, {3, 3}, {6, 0}}));
    CHECK(audio::reduced({2, 2, 2}, 0.01) == Keys({{0, 2}}));
    CHECK(audio::reduced({}, 0.01).empty());
    CHECK(audio::reduced({5}, 0.01) == Keys({{0, 5}}));
}

TEST(sound_timing_snaps_keyframes)
{
    auto layer = layerWith({0, 9, 21, 33}, 50);
    CHECK(audio::snapKeyframes(*layer, {0, 10, 20, 30, 40}, 0, 49, 2) == 2);
    CHECK(startsOf(*layer) == std::vector<int>({0, 10, 20, 33}));
    CHECK(layer->frames[0]->duration == 10);
    CHECK(layer->frames[1]->duration == 10);
    CHECK(layer->frames[2]->duration == 13);

    // The last one moved leaves the layer as long as it was.
    CHECK(audio::snapKeyframes(*layer, {32}, 30, 49, 2) == 1);
    CHECK(layer->frames[3]->index == 32 && layer->frames[3]->duration == 18);

    // Two near one mark: the nearer has it. Outside the range none move.
    layer = layerWith({0, 8, 11, 25}, 40);
    CHECK(audio::snapKeyframes(*layer, {10, 26}, 0, 20, 3) == 1);
    CHECK(startsOf(*layer) == std::vector<int>({0, 8, 10, 25}));

    // A run moving the same way does not get in its own way.
    layer = layerWith({0, 10, 14, 18}, 30);
    CHECK(audio::snapKeyframes(*layer, {13, 17, 21}, 0, 29, 3) == 2);
    CHECK(startsOf(*layer) == std::vector<int>({0, 10, 13, 17}));
    layer = layerWith({0, 10, 14, 18}, 30);
    CHECK(audio::snapKeyframes(*layer, {12, 16, 20}, 0, 29, 2) >= 1);
    CHECK(startsOf(*layer).size() == 4);
    layer = layerWith({0, 9, 13, 17}, 30);
    CHECK(audio::snapKeyframes(*layer, {10, 14, 18}, 0, 29, 1) == 3);
    CHECK(startsOf(*layer) == std::vector<int>({0, 10, 14, 18}));

    // A sound's keyframe stays, or the sound would move with it.
    layer = layerWith({0, 9}, 30);
    layer->frames[1]->extraAttributes.push_back({"soundName", "a.mp3"});
    CHECK(audio::snapKeyframes(*layer, {10}, 0, 29, 3) == 0);
}
