#include "sound_timing.h"

#include "timeline_edit.h"
#include "../data/frame.h"
#include "../data/layer.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace fla::audio {
namespace {

constexpr double kLowest = 40.0;
constexpr double kHighest = 16000.0;

/// How much of a grid point falls on the attacks: \a flux at a place
/// between frames, by straight lines.
double fluxAt(const std::vector<double>& flux, double at)
{
    // A frame's attack is heard anywhere in the frame.
    const double place = at - 0.5;
    const int left = static_cast<int>(std::floor(place));
    const double part = place - left;
    const auto value = [&](int i) { return i >= 0 && i < static_cast<int>(flux.size()) ? flux[static_cast<size_t>(i)] : 0.0; };
    return value(left) * (1.0 - part) + value(left + 1) * part;
}

/// The mean attack on the beats, for the best place to start; \a phase is
/// that place.
double bestPhase(const std::vector<double>& flux, double period, double step, double& phase)
{
    double best = -1.0;
    for (double start = 0.0; start < period; start += step)
    {
        double sum = 0.0;
        int count = 0;
        for (double at = start; at < static_cast<double>(flux.size()); at += period)
        {
            sum += fluxAt(flux, at);
            ++count;
        }
        const double mean = count ? sum / count : 0.0;
        if (mean > best)
        {
            best = mean;
            phase = start;
        }
    }
    return best;
}

} // namespace

std::vector<double> levels(const std::vector<float>& stereo, int sampleRate, double fps, int frames)
{
    std::vector<double> out;
    if (sampleRate <= 0 || !(fps > 0.0))
        return out;
    const double perFrame = sampleRate / fps;
    double loudest = 0.0;
    for (int f = 0; f < frames; ++f)
    {
        const size_t from = std::min(stereo.size(), static_cast<size_t>(std::llround(f * perFrame)) * 2);
        const size_t to = std::min(stereo.size(), static_cast<size_t>(std::llround((f + 1) * perFrame)) * 2);
        double sum = 0.0;
        for (size_t i = from; i < to; ++i)
            sum += static_cast<double>(stereo[i]) * stereo[i];
        out.push_back(to > from ? std::sqrt(sum / static_cast<double>(to - from)) : 0.0);
        loudest = std::max(loudest, out.back());
    }
    for (double& each : out)
        each = loudest > 1e-4 ? each / loudest : 0.0;
    return out;
}

int bandAt(double hz, int bands)
{
    if (bands <= 0 || hz <= kLowest)
        return 0;
    return std::clamp(static_cast<int>(bands * std::log(hz / kLowest) / std::log(kHighest / kLowest)), 0, bands - 1);
}

Grid estimateGrid(const Analysis& sound, double fps, int firstBand, int lastBand)
{
    Grid grid;
    grid.bpm = 0.0;
    std::vector<double> flux = attacks(sound, firstBand, lastBand);
    if (flux.empty() || !(fps > 0.0))
        return grid;
    // Loud attacks count for more, but one crash does not decide it.
    for (double& each : flux)
        each = std::sqrt(each);
    const double loudest = *std::max_element(flux.begin(), flux.end());
    const auto heard = std::count_if(flux.begin(), flux.end(), [&](double each) { return each > loudest * 0.25; });
    if (loudest < 0.03 || heard < 3)
        return grid;
    double total = 0.0;
    for (double each : flux)
        total += each;
    const double mean = total / static_cast<double>(flux.size());

    // A minute is enough to choose by; then all of it, more finely, so the
    // last beats are as true as the first.
    std::vector<double> part(flux.begin(), flux.begin() + static_cast<std::ptrdiff_t>(
        std::min(flux.size(), static_cast<size_t>(60.0 * fps))));
    double best = -1.0;
    for (double bpm = 60.0; bpm <= 200.0; bpm += 0.25)
    {
        double phase = 0.0;
        const double period = 60.0 * fps / bpm;
        double score = bestPhase(part, period, std::max(0.25, period / 48.0), phase) - mean;
        // Between a tempo and its half or double, the one nearer 120.
        const double away = std::log2(bpm / 120.0);
        score *= std::exp(-0.5 * away * away / (0.9 * 0.9));
        if (score > best)
        {
            best = score;
            grid.bpm = bpm;
            grid.first = phase;
        }
    }
    const double seconds = static_cast<double>(flux.size()) / fps;
    for (double span = 0.5; span > 0.02; span /= 4.0)
    {
        const double middle = grid.bpm;
        double top = -1.0;
        // Fine enough that the last beat moves under half a frame a step.
        const double step = std::max(0.002, std::min(span / 4.0, 30.0 / (seconds * fps) * middle / 60.0));
        for (double bpm = middle - span; bpm <= middle + span + 1e-9; bpm += step)
        {
            double phase = 0.0;
            const double score = bestPhase(flux, 60.0 * fps / bpm, 0.25, phase);
            if (score > top + 1e-9)
            {
                top = score;
                grid.bpm = bpm;
                grid.first = phase;
            }
        }
    }
    // Music is mostly made at a whole tempo: that, when it does as well.
    const double whole = std::round(grid.bpm);
    double phase = 0.0;
    double own = 0.0;
    const double had = bestPhase(flux, 60.0 * fps / grid.bpm, 0.25, own);
    if (std::fabs(whole - grid.bpm) < 0.6 && bestPhase(flux, 60.0 * fps / whole, 0.25, phase) >= had * 0.97)
    {
        grid.bpm = whole;
        grid.first = phase;
    }
    return grid;
}

std::vector<int> gridFrames(const Grid& grid, double fps, int frames, bool bars, int division)
{
    std::vector<int> out;
    double period = grid.framesPerBeat(fps);
    if (!(period > 0.0) || !std::isfinite(grid.first))
        return out;
    period = bars ? period * std::max(1, grid.beats) : period / std::max(1, division);
    if (period < 0.25)
        return out;
    // Back to the first one on the timeline.
    double start = grid.first - std::floor(grid.first / period) * period;
    for (long long i = 0;; ++i)
    {
        const double at = start + static_cast<double>(i) * period;
        if (at >= frames)
            break;
        const int frame = static_cast<int>(std::floor(at + 1e-6));
        if (out.empty() || out.back() != frame)
            out.push_back(frame);
    }
    return out;
}

std::vector<int> snapToGrid(const std::vector<int>& marks, const Grid& grid, double fps, int frames, int division)
{
    const std::vector<int> beats = gridFrames(grid, fps, frames, false, division);
    if (beats.empty())
        return marks;
    std::vector<int> out;
    for (int mark : marks)
    {
        const auto after = std::lower_bound(beats.begin(), beats.end(), mark);
        int nearest = after == beats.end() ? beats.back() : *after;
        if (after != beats.begin() && mark - *(after - 1) <= std::abs(nearest - mark))
            nearest = *(after - 1);
        out.push_back(nearest);
    }
    std::sort(out.begin(), out.end());
    out.erase(std::unique(out.begin(), out.end()), out.end());
    return out;
}

double tappedTempo(const std::vector<double>& times)
{
    if (times.size() < 3)
        return 0.0;
    std::vector<double> gaps;
    for (size_t i = 1; i < times.size(); ++i)
        gaps.push_back(times[i] - times[i - 1]);
    std::vector<double> sorted = gaps;
    std::sort(sorted.begin(), sorted.end());
    const double middle = sorted[sorted.size() / 2];
    if (!(middle > 0.0))
        return 0.0;
    double sum = 0.0;
    int count = 0;
    for (double gap : gaps)
        if (std::fabs(gap - middle) < middle * 0.25)
        {
            sum += gap;
            ++count;
        }
    return 60.0 * count / sum;
}

std::vector<std::pair<int, int>> phrases(const std::vector<double>& levels, double fps, double quiet, double pause)
{
    std::vector<std::pair<int, int>> out;
    const int wait = std::max(1, static_cast<int>(std::lround(pause * fps)));
    const int shortest = std::max(1, static_cast<int>(std::lround(0.1 * fps)));
    for (int i = 0; i < static_cast<int>(levels.size()); ++i)
    {
        if (levels[static_cast<size_t>(i)] <= quiet)
            continue;
        if (!out.empty() && i - out.back().second <= wait)
            out.back().second = i;
        else
            out.emplace_back(i, i);
    }
    out.erase(std::remove_if(out.begin(), out.end(),
                  [shortest](const std::pair<int, int>& each) { return each.second - each.first + 1 < shortest; }),
        out.end());
    return out;
}

std::vector<double> envelope(const Analysis& sound, int firstBand, int lastBand, double quiet, double attack, double release)
{
    std::vector<double> out;
    if (sound.frames <= 0 || sound.bands <= 0)
        return out;
    const int first = std::clamp(firstBand, 0, sound.bands - 1);
    const int last = std::clamp(lastBand < 0 ? sound.bands - 1 : lastBand, first, sound.bands - 1);
    double loudest = 0.0;
    for (int f = 0; f < sound.frames; ++f)
    {
        double sum = 0.0;
        for (int b = first; b <= last; ++b)
            sum += sound.spectrum[static_cast<size_t>(f) * sound.bands + b];
        out.push_back(sum / (last - first + 1));
        loudest = std::max(loudest, out.back());
    }
    if (loudest <= 0.0)
        return out;
    quiet = std::clamp(quiet, 0.0, 0.99);
    double now = 0.0;
    for (double& each : out)
    {
        const double heard = std::max(0.0, (each / loudest - quiet) / (1.0 - quiet));
        const double limit = heard > now ? attack : release;
        now = limit <= 0.0 ? heard : now + std::clamp(heard - now, -1.0 / limit, 1.0 / limit);
        each = now;
    }
    return out;
}

std::vector<std::pair<int, double>> reduced(const std::vector<double>& values, double tolerance)
{
    std::vector<std::pair<int, double>> keys;
    if (values.empty())
        return keys;
    std::vector<bool> kept(values.size(), false);
    kept.front() = kept.back() = true;
    std::vector<std::pair<size_t, size_t>> runs = {{0, values.size() - 1}};
    while (!runs.empty())
    {
        const auto [from, to] = runs.back();
        runs.pop_back();
        double furthest = tolerance;
        size_t split = 0;
        for (size_t i = from + 1; i < to; ++i)
        {
            const double part = static_cast<double>(i - from) / static_cast<double>(to - from);
            const double off = std::fabs(values[from] + (values[to] - values[from]) * part - values[i]);
            if (off > furthest)
            {
                furthest = off;
                split = i;
            }
        }
        if (split)
        {
            kept[split] = true;
            runs.emplace_back(from, split);
            runs.emplace_back(split, to);
        }
    }
    for (size_t i = 0; i < values.size(); ++i)
        if (kept[i])
            keys.emplace_back(static_cast<int>(i), values[i]);
    // One value throughout is one key.
    if (keys.size() == 2 && std::fabs(keys[0].second - keys[1].second) <= 1e-12)
        keys.pop_back();
    return keys;
}

int snapKeyframes(Layer& layer, const std::vector<int>& marks, int first, int last, int reach)
{
    std::vector<int> from;
    std::vector<int> to;
    for (const Frame* frame : layer.frames)
    {
        if (!frame)
            return 0;
        from.push_back(frame->index);
        int target = frame->index;
        const bool sounds = std::any_of(frame->extraAttributes.begin(), frame->extraAttributes.end(),
            [](const auto& each) { return each.first == "soundName" && !each.second.empty(); });
        if (frame->index > 0 && frame->index >= first && frame->index <= last && !sounds)
        {
            int nearest = reach + 1;
            for (int mark : marks)
                if (mark > 0 && std::abs(mark - frame->index) < nearest)
                {
                    nearest = std::abs(mark - frame->index);
                    target = mark;
                }
        }
        to.push_back(target);
    }
    // Two at one mark, or past each other: the one that came further stays
    // where it was.
    for (bool crossed = true; crossed;)
    {
        crossed = false;
        for (size_t i = 0; i + 1 < to.size(); ++i)
            if (to[i] >= to[i + 1])
            {
                crossed = true;
                const size_t back = std::abs(to[i] - from[i]) > std::abs(to[i + 1] - from[i + 1]) ? i : i + 1;
                to[back] = from[back];
            }
    }
    // One at a time, the way clear: those going right from the right, then
    // those going left from the left.
    int moved = 0;
    const Frame* ends = layer.frames.empty() ? nullptr : layer.frames.back();
    const int end = ends ? ends->index + std::max(ends->duration, 1) : 0;
    for (size_t i = from.size(); i-- > 0;)
        if (to[i] > from[i] && timeline::moveKeyframe(layer, from[i], to[i]))
            ++moved;
    for (size_t i = 0; i < from.size(); ++i)
        if (to[i] < from[i] && timeline::moveKeyframe(layer, from[i], to[i]))
            ++moved;
    // The layer ends where it did.
    if (moved)
    {
        Frame* last = layer.frames.back();
        last->duration = std::max(1, end - last->index);
    }
    return moved;
}

} // namespace fla::audio
