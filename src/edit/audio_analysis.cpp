#include "audio_analysis.h"

#include <algorithm>
#include <cmath>
#include <complex>

namespace fla::audio {

std::vector<double> attacks(const Analysis& sound, int firstBand, int lastBand)
{
    if (sound.frames <= 0 || sound.bands <= 0 || sound.spectrum.size() / sound.bands < static_cast<size_t>(sound.frames))
        return {};
    const int first = std::clamp(firstBand, 0, sound.bands - 1);
    const int last = lastBand < 0 ? sound.bands - 1 : std::clamp(lastBand, first, sound.bands - 1);
    std::vector<double> flux(static_cast<size_t>(sound.frames));
    for (int i = 0; i < sound.frames; ++i)
        for (int j = first; j <= last; ++j)
        {
            const auto index = static_cast<size_t>(i) * sound.bands + j;
            const double rise = sound.spectrum[index] - (i ? sound.spectrum[index - sound.bands] : 0);
            if (rise > 0)
                flux[i] += rise * rise;
        }
    return flux;
}

Beats detectBeats(const Analysis& sound, double fps, double threshold, int firstBand, int lastBand)
{
    Beats result;
    const std::vector<double> flux = attacks(sound, firstBand, lastBand);
    if (flux.empty() || !std::isfinite(fps) || fps <= 0 || fps > 10000)
        return result;
    std::vector<double> sum(sound.frames + 1);
    for (int i = 0; i < sound.frames; ++i)
        sum[i+1] = sum[i] + flux[i];
    // Faint ones beside the loudest are another instrument's trace, unless
    // asked for.
    const double faint = std::max(0.001, *std::max_element(flux.begin(), flux.end()) * 0.08 * (threshold - 1.0));
    const int window = std::max(2, static_cast<int>(fps / 4));
    const int gap = std::max(1, static_cast<int>(std::round(fps * 0.18)));
    auto& beats = result.frames;
    for (int i = 0; i < sound.frames; ++i)
    {
        const int left = std::max(0, i - window), right = std::min(sound.frames, i + window + 1);
        const double mean = (sum[right] - sum[left]) / (right - left);
        if (flux[i] < faint || flux[i] <= mean * threshold || (i && flux[i] <= flux[i-1]) ||
            (i + 1 < sound.frames && flux[i] < flux[i+1]))
            continue;
        if (beats.empty() || i - beats.back() >= gap)
            beats.push_back(i);
        else if (flux[i] > flux[beats.back()])
            beats.back() = i;
    }
    if (beats.size() >= 3)
    {
        std::vector<int> gaps;
        for (size_t i = 1; i < beats.size(); ++i)
            gaps.push_back(beats[i] - beats[i-1]);
        std::sort(gaps.begin(), gaps.end());
        result.bpm = 60 * fps / gaps[gaps.size()/2];
    }
    return result;
}

namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr size_t kWindow = 2048;

/// An in-place radix-2 FFT of a power-of-two length.
void fft(std::vector<std::complex<double>>& data)
{
    const size_t n = data.size();
    for (size_t i = 1, j = 0; i < n; ++i)
    {
        size_t bit = n >> 1;
        for (; j & bit; bit >>= 1)
            j ^= bit;
        j ^= bit;
        if (i < j)
            std::swap(data[i], data[j]);
    }
    for (size_t length = 2; length <= n; length <<= 1)
    {
        const double angle = -2.0 * kPi / static_cast<double>(length);
        const std::complex<double> step(std::cos(angle), std::sin(angle));
        for (size_t i = 0; i < n; i += length)
        {
            std::complex<double> w(1.0, 0.0);
            for (size_t k = 0; k < length / 2; ++k)
            {
                const std::complex<double> even = data[i + k];
                const std::complex<double> odd = data[i + k + length / 2] * w;
                data[i + k] = even + odd;
                data[i + k + length / 2] = even - odd;
                w *= step;
            }
        }
    }
}

} // namespace

bool Analysis::at(int frame, std::vector<double>& bandsOut, std::vector<double>& waveOut) const
{
    if (frame < 0 || frame >= frames)
        return false;
    bandsOut.assign(spectrum.begin() + static_cast<long>(frame) * bands, spectrum.begin() + static_cast<long>(frame + 1) * bands);
    waveOut.assign(wave.begin() + static_cast<long>(frame) * points, wave.begin() + static_cast<long>(frame + 1) * points);
    return true;
}

Analysis analyze(const std::vector<float>& stereo, int sampleRate, double fps, int frames, int bands, int points)
{
    Analysis out;
    if (frames <= 0 || sampleRate <= 0 || fps <= 0.0 || bands <= 0 || points <= 0)
        return out;
    out.frames = frames;
    out.bands = bands;
    out.points = points;
    out.spectrum.assign(static_cast<size_t>(frames) * bands, 0.0f);
    out.wave.assign(static_cast<size_t>(frames) * points, 0.0f);
    // One channel, the two mixed.
    std::vector<float> mono(stereo.size() / 2);
    for (size_t i = 0; i < mono.size(); ++i)
        mono[i] = 0.5f * (stereo[i * 2] + stereo[i * 2 + 1]);
    if (mono.empty())
        return out;
    const double perFrame = sampleRate / fps;
    // Which FFT bins each band takes, spaced evenly in pitch.
    const double lowest = 40.0;
    const double highest = std::min(16000.0, sampleRate / 2.0);
    std::vector<std::pair<size_t, size_t>> bins(static_cast<size_t>(bands));
    for (int b = 0; b < bands; ++b)
    {
        const double from = lowest * std::pow(highest / lowest, static_cast<double>(b) / bands);
        const double to = lowest * std::pow(highest / lowest, static_cast<double>(b + 1) / bands);
        size_t first = static_cast<size_t>(std::floor(from * kWindow / sampleRate));
        size_t last = static_cast<size_t>(std::ceil(to * kWindow / sampleRate));
        first = std::clamp<size_t>(first, 1, kWindow / 2 - 1);
        last = std::clamp<size_t>(last, first + 1, kWindow / 2);
        bins[static_cast<size_t>(b)] = {first, last};
    }
    std::vector<double> hann(kWindow);
    for (size_t i = 0; i < kWindow; ++i)
        hann[i] = 0.5 - 0.5 * std::cos(2.0 * kPi * static_cast<double>(i) / (kWindow - 1));
    std::vector<std::complex<double>> data(kWindow);
    std::vector<double> levels(static_cast<size_t>(frames) * bands, -200.0);
    double loudestLevel = -200.0;
    float peak = 0.0f;
    for (float sample : mono)
        peak = std::max(peak, std::fabs(sample));
    for (int f = 0; f < frames; ++f)
    {
        // The window centered on the middle of the frame.
        const double middle = (f + 0.5) * perFrame;
        const long start = static_cast<long>(std::llround(middle)) - static_cast<long>(kWindow / 2);
        bool any = false;
        for (size_t i = 0; i < kWindow; ++i)
        {
            const long at = start + static_cast<long>(i);
            const double sample = at >= 0 && at < static_cast<long>(mono.size()) ? mono[static_cast<size_t>(at)] : 0.0;
            any = any || sample != 0.0;
            data[i] = std::complex<double>(sample * hann[i], 0.0);
        }
        if (any)
        {
            fft(data);
            for (int b = 0; b < bands; ++b)
            {
                double sum = 0.0;
                const auto [first, last] = bins[static_cast<size_t>(b)];
                for (size_t k = first; k < last; ++k)
                    sum += std::abs(data[k]);
                const double magnitude = sum / static_cast<double>(last - first);
                const double level = 20.0 * std::log10(magnitude + 1e-9);
                levels[static_cast<size_t>(f) * bands + b] = level;
                loudestLevel = std::max(loudestLevel, level);
            }
        }
        // The wave over the frame, a point at a time.
        for (int p = 0; p < points; ++p)
        {
            const double at = f * perFrame + perFrame * (p + 0.5) / points;
            const size_t index = static_cast<size_t>(at);
            const float sample = index < mono.size() ? mono[index] : 0.0f;
            out.wave[static_cast<size_t>(f) * points + p] = peak > 1e-6f ? sample / peak : 0.0f;
        }
    }
    // The bands from 60 dB under the loudest (silent) to the loudest (1).
    constexpr double kRange = 60.0;
    if (loudestLevel <= -199.0)
        return out;
    for (size_t i = 0; i < levels.size(); ++i)
        out.spectrum[i] = static_cast<float>(std::clamp((levels[i] - (loudestLevel - kRange)) / kRange, 0.0, 1.0));
    return out;
}

} // namespace fla::audio
