#pragma once

#include "../edit/behaviors.h"
#include "../edit/guide_path.h"
#include "../edit/physics.h"

#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace fla::behaviors {

/// What a behavior is told about the frame it works out.
struct Moment
{
    /// The frame on the instance's own timeline, from 0, and its rate.
    int frame = 0;
    double frameRate = 24.0;
    /// The first and last frames of the run of keyframes the instance is
    /// on (its layer's keyframes holding it, one after another).
    int start = 0;
    int end = 0;
    /// The keyed values now, and at another frame of the run (false when
    /// it is not there).
    Keyed keyed;
    std::function<bool(int frame, Keyed& keyed)> keyedAt;
    /// The line of the motion guide the instance's layer is under, on this
    /// frame, in the same space as the instance's place; null without one.
    const GuidePath* path = nullptr;
    /// Another instance on the same timeline, by its instance name, as it
    /// is on \a frame (its keys and its own behaviors' first copy); false
    /// when there is none of that name.
    std::function<bool(const std::string& name, int frame, Keyed& keyed)> other;
    /// A master controller's value, from 0 to 1; false when there is none
    /// of that name.
    std::function<bool(const std::string& name, double& value)> controller;
    /// A control (Slider, Angle, Point, Color or Checkbox Control) named
    /// \a name on the instance named \a holder, on \a frame: its \a kind
    /// ("slider", "angle", "point", "color" or "checkbox") and its value as
    /// text (a point's as "x,y"); false when there is none.
    std::function<bool(const std::string& holder, const std::string& name, int frame, std::string& kind,
        std::string& value)>
        control;
    /// How loud the scene's sound is on a frame, from 0 (silent) to 1 (its
    /// loudest); null when nothing can hear it.
    std::function<double(int frame)> loudness;
    /// The sound's spectrum on a frame (bands low to high, 0 to 1) and its
    /// wave over the frame (-1 to 1); false when nothing can hear it.
    std::function<bool(int frame, std::vector<double>& bands, std::vector<double>& wave)> spectrum;
    /// The transform the layers it is parented to give it on a frame (a, b,
    /// c, d, tx, ty); false when it has none to say.
    std::function<bool(int frame, double matrix[6])> parentAt;
    /// How many frames the instance's symbol has, and how far what one of
    /// them (from 0) shows reaches left and right of the transformation
    /// point, in the symbol's own pixels; false when it shows nothing.
    int drawings = 0;
    std::function<bool(int drawing, double& left, double& right)> reach;
    /// The lines drawn on the layer \a name on \a frame, in the same space as
    /// the instance's place; null when there is no such layer or it is the
    /// instance's own. Good until the moment is done with.
    std::function<const physics::Lines*(const std::string& name, int frame)> lines;
};

/// Runs behaviors: JavaScript files of the form
///
///     behavior({
///         name: "Wiggle",
///         description: "Shakes it about at random, smoothly.",
///         params: {
///             frequency: { label: "Wiggles per second", value: 2, min: 0, max: 30, step: 0.1 },
///             position: { label: "Move (pixels)", value: 10, min: 0, max: 500 },
///             seed: { type: "seed", value: 1 }
///         },
///         evaluate: function (ctx, p) {
///             var t = ctx.time * p.frequency;
///             return { x: ctx.noise(t, 1) * p.position, y: ctx.noise(t, 2) * p.position };
///         }
///     });
///
/// evaluate gets ctx (frame, time, fps, start, end, keyed, keyedAt(frame),
/// random(n) and noise(t, n), both seeded by the "seed" setting) and the
/// settings, and returns what to add: x and y (pixels), rotation
/// (degrees), scale, scaleX and scaleY (factors), alpha (a factor), and
/// tint (0 to 1) toward color ("#RRGGBB"). ctx.spectrum(frame) and
/// ctx.waveform(frame) give the scene's sound as bands from low to high
/// (0 to 1) and as its wave over the frame (-1 to 1); ctx.control(holder, name)
/// reads a control on another instance: a number for a slider or an
/// angle, {x, y} for a point, "#RRGGBB" for a color, true or false for a
/// checkbox. A "curve" or "gradient" setting is text to give
/// ctx.curve(text, at) (0 to 1) or ctx.gradient(text, at) ("#RRGGBB"), \a at
/// being 0 to 1; empty when it is off.
/// ctx.drawings is how many frames the symbol has, and ctx.drawing(n) how far
/// its frame n (from 0) reaches from the transformation point: {left, right},
/// or null when nothing is on it.
/// ctx.collide(settings) and ctx.chain(settings, frames) run the
/// simulations of physics.h: a round body thrown among the lines of a layer
/// (settings.layer, from settings.from to the frame shown), and links hanging
/// from an anchor given frame by frame.
/// Every call has a time limit; nothing reaches files, the clock or the
/// document, so a frame always comes out the same. The built-in
/// behaviors are written the same way.
class Engine
{
public:
    Engine();
    ~Engine();

    /// Reads a behavior file's \a source as behavior \a id. False with \a
    /// error when it does not define one.
    bool add(const std::string& id, const std::string& source, const std::string& file, bool builtIn,
        std::string& error);
    /// The behaviors Phoenix comes with.
    void addBuiltIns();

    const std::vector<Definition>& definitions() const;
    const Definition* find(const std::string& id) const;

    /// A behavior of \a id with its settings at their defaults; its seed,
    /// when it has one, is \a seed.
    Applied defaults(const std::string& id, int seed) const;

    /// What \a list makes of the instance on \a moment: the behaviors that
    /// are on, in order, each working on every copy the ones before it
    /// made (one, unless one repeats it). One that fails (an error, or too
    /// slow) adds nothing, and \a error says why.
    Copies evaluate(const std::vector<Applied>& list, const Moment& moment, std::string* error = nullptr);

    /// The sources of the built-in behaviors, by id.
    static const std::vector<std::pair<std::string, std::string>>& builtInSources();

private:
    struct Impl;
    std::unique_ptr<Impl> _impl;
};

} // namespace fla::behaviors
