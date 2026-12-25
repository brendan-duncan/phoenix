#include "test_util.h"

#include "../src/data/symbol_instance.h"
#include "../src/edit/behaviors.h"
#include "../src/edit/keyframe_tools.h"
#include "../src/edit/property_links.h"
#include "../src/data/frame.h"
#include "../src/data/layer.h"
#include "../src/data/timeline.h"
#include "../src/jsfl/behavior_engine.h"
#include "../src/jsfl/behavior_frames.h"
#include "../src/edit/guide_path.h"
#include "../src/edit/life_curve.h"
#include "../src/edit/physics.h"
#include "../src/edit/timeline_edit.h"
#include "../src/data/edge.h"
#include "../src/edit/shape_operators.h"
#include "../src/edit/text_animators.h"
#include "../src/edit/adjustments.h"
#include "../src/edit/templates.h"
#include "../src/edit/motion_blur.h"
#include "../src/edit/motion_object.h"
#include "../src/edit/audio_analysis.h"
#include "../src/data/document.h"
#include "../src/data/static_text.h"
#include "../src/data/symbol.h"
#include "../src/data/bitmap_instance.h"
#include "../src/data/linear_gradient.h"
#include "../src/data/shape.h"
#include "../src/data/stroke_style.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <map>
#include <memory>
#include <string>
#include <vector>

using namespace fla::behaviors;

namespace {

bool near(double a, double b, double tolerance = 1e-9)
{
    return std::fabs(a - b) <= tolerance;
}

/// A moment on frame \a frame with nothing keyed moving.
Moment still(int frame, int start = 0, int end = 100)
{
    Moment moment;
    moment.frame = frame;
    moment.frameRate = 24.0;
    moment.start = start;
    moment.end = end;
    return moment;
}

/// The first copy behaviors make.
Delta one(Engine& engine, const std::vector<Applied>& list, const Moment& moment, std::string* error = nullptr)
{
    const Copies copies = engine.evaluate(list, moment, error);
    return copies.empty() ? Delta() : copies.front();
}

} // namespace

TEST(behaviors_are_kept_on_the_instance)
{
    Applied wiggle;
    wiggle.type = "wiggle";
    wiggle.params["position"] = "12.5";
    wiggle.params["odd|name"] = "a=b&c?d%";
    Applied off;
    off.type = "spin";
    off.enabled = false;
    const std::vector<Applied> list = {wiggle, off};
    const std::vector<Applied> back = decode(encode(list));
    CHECK(back.size() == 2 && back[0] == wiggle && back[1] == off);

    fla::SymbolInstance instance(nullptr);
    instance.extraAttributes.emplace_back("other", "kept");
    instance.extraAttributes = withBehaviors(instance, list);
    CHECK(of(instance).size() == 2 && any(instance));
    CHECK(instance.extraAttributes.front().first == "other");
    instance.extraAttributes = withBehaviors(instance, {off});
    CHECK(!any(instance));
    instance.extraAttributes = withBehaviors(instance, {});
    CHECK(instance.extraAttributes.size() == 1);
}

TEST(behaviors_turn_and_scale_about_the_transformation_point)
{
    // An instance at (100, 50), its transformation point 10 right of its
    // origin: a quarter turn keeps that point where it is.
    const fla::Transform keyed(1, 0, 0, 1, 100, 50);
    const fla::Point pivot(10, 0);
    Delta delta;
    delta.rotation = 90;
    delta.scaleX = 2;
    delta.x = 5;
    const fla::Transform out = apply(keyed, pivot, delta);
    const double px = out.m11 * pivot.x + out.m21 * pivot.y + out.tx;
    const double py = out.m12 * pivot.x + out.m22 * pivot.y + out.ty;
    CHECK(near(px, 115.0) && near(py, 50.0));
    const Keyed now = keyedOf(out, pivot, fla::ColorTransform());
    CHECK(near(now.rotation, 90.0) && near(now.scaleX, 2.0) && near(now.scaleY, 1.0));
}

TEST(behaviors_built_in_ones_run_the_same_every_time)
{
    Engine engine;
    engine.addBuiltIns();
    CHECK(engine.find("wiggle") && engine.find("oscillate") && engine.find("follow") && engine.find("fade"));
    const Definition* wiggle = engine.find("wiggle");
    CHECK(wiggle && wiggle->params.size() == 5 && wiggle->params[0].name == "frequency");

    const Applied applied = engine.defaults("wiggle", 7);
    CHECK(applied.params.at("seed") == "7" && applied.params.at("position") == "10");
    const Delta a = one(engine, {applied}, still(30));
    const Delta b = one(engine, {applied}, still(30));
    const Delta c = one(engine, {applied}, still(31));
    CHECK(a.x == b.x && a.y == b.y && (a.x != c.x || a.y != c.y));
    CHECK(std::fabs(a.x) <= 10.0 && std::fabs(a.y) <= 10.0);
    // Another seed wiggles differently.
    const Delta other = one(engine, {engine.defaults("wiggle", 8)}, still(30));
    CHECK(other.x != a.x);

    // Oscillate a quarter of the way through a one-second swing: the top.
    Applied swing = engine.defaults("oscillate", 1);
    swing.params["amount"] = "20";
    CHECK(near(one(engine, {swing}, still(6)).y, 20.0, 1e-6));
    // Fade in over 12 frames from the start of its keyframes.
    const Delta fading = one(engine, {engine.defaults("fade", 1)}, still(15, 10, 100));
    CHECK(near(fading.alpha, 6.0 / 12.0));
    // Turned off, it does nothing.
    Applied off = swing;
    off.enabled = false;
    CHECK(one(engine, {off}, still(6)).none());
}

TEST(behaviors_follow_lags_behind_the_keyed_motion)
{
    Engine engine;
    engine.addBuiltIns();
    // Keyed to move 10 pixels a frame to the right.
    Moment moment = still(20);
    moment.keyed.x = 200;
    moment.keyedAt = [](int frame, Keyed& keyed) {
        keyed = Keyed();
        keyed.x = frame * 10.0;
        return frame >= 0;
    };
    Applied follow = engine.defaults("follow", 1);
    follow.params["bounce"] = "0";
    const Delta delta = one(engine, {follow}, moment);
    CHECK(delta.x < -1.0 && delta.x > -200.0);
    // Standing still from the start, nothing to trail.
    Moment resting = still(20);
    resting.keyedAt = [](int, Keyed& keyed) {
        keyed = Keyed();
        return true;
    };
    CHECK(near(one(engine, {follow}, resting).x, 0.0, 1e-9));
}

TEST(behaviors_of_ones_own_report_errors_and_stop_when_too_slow)
{
    Engine engine;
    std::string error;
    CHECK(engine.add("drift", "behavior({ name: 'Drift', params: { speed: { value: 3 } }, "
                              "evaluate: function (ctx, p) { return { x: ctx.frame * p.speed }; } });",
        "drift.js", false, error));
    Applied drift = engine.defaults("drift", 1);
    CHECK(near(one(engine, {drift}, still(4)).x, 12.0));
    CHECK(!engine.add("broken", "behavior({ name: 'Broken' });", "broken.js", false, error) && !error.empty());
    CHECK(!engine.add("syntax", "behavior({", "syntax.js", false, error) && !error.empty());

    CHECK(engine.add("thrower", "behavior({ evaluate: function () { throw new Error('nope'); } });", "t.js", false, error));
    std::string why;
    const Delta thrown = one(engine, {drift, engine.defaults("thrower", 1)}, still(4), &why);
    CHECK(near(thrown.x, 12.0) && why.find("nope") != std::string::npos);

    CHECK(engine.add("forever", "behavior({ evaluate: function () { for (;;) {} } });", "f.js", false, error));
    why.clear();
    const Delta stuck = one(engine, {engine.defaults("forever", 1)}, still(1), &why);
    CHECK(stuck.none() && why.find("too long") != std::string::npos);

    // One asking about another for ever, whose behaviors run each time,
    // still stops: the other's run does not give it more time.
    CHECK(engine.add("asker", "behavior({ evaluate: function (ctx) { for (;;) ctx.other('ball'); } });", "a.js", false,
        error));
    const auto started = std::chrono::steady_clock::now();
    bool ranOver = false;
    Moment asking = still(1);
    asking.other = [&](const std::string&, int, Keyed& keyed) {
        if (std::chrono::steady_clock::now() - started > std::chrono::seconds(5))
        {
            ranOver = true;
            return false;
        }
        keyed = Keyed();
        engine.evaluate({drift}, still(2));
        return true;
    };
    why.clear();
    const Delta asked = one(engine, {engine.defaults("asker", 1)}, asking, &why);
    CHECK(!ranOver && asked.none() && why.find("too long") != std::string::npos);
    // The engine goes on as before after.
    CHECK(near(one(engine, {drift}, still(4)).x, 12.0));
}

TEST(behaviors_settings_can_be_keyed)
{
    Applied applied;
    applied.type = "circle";
    applied.params["radius"] = "10";
    applied.params["align"] = "true";
    CHECK(!applied.keyed("radius") && applied.valueAt("radius", 5, "0") == "10");
    applied.setKey("radius", 24, "50");
    applied.setKey("radius", 0, "10");
    CHECK(applied.keyed("radius") && applied.keys("radius").size() == 2);
    // In a straight line between keys, held past them.
    CHECK(applied.valueAt("radius", 12, "0") == "30");
    CHECK(applied.valueAt("radius", -5, "0") == "10" && applied.valueAt("radius", 99, "0") == "50");
    // Text holds until the next key.
    applied.setKey("align", 0, "true");
    applied.setKey("align", 10, "false");
    CHECK(applied.valueAt("align", 9, "") == "true" && applied.valueAt("align", 10, "") == "false");
    // Kept through the attribute's text.
    CHECK(decode(encode({applied})).front() == applied);
    applied.removeKey("radius", 24, "10");
    applied.removeKey("radius", 0, "10");
    CHECK(!applied.keyed("radius") && applied.params["radius"] == "10");
}

TEST(behaviors_comic_tools_are_seekable)
{
    Engine engine;
    engine.addBuiltIns();
    const Applied impact = engine.defaults("comicImpact", 1);
    CHECK(one(engine, {impact}, still(3, 3)).scaleX > 1);
    CHECK(one(engine, {impact}, still(12, 3)).none());
    Applied speed = engine.defaults("speedLines", 7);
    speed.params["count"] = "18";
    const auto before = engine.evaluate({speed}, still(5));
    const auto later = engine.evaluate({speed}, still(6));
    const auto again = engine.evaluate({speed}, still(5));
    CHECK(before.size() == 18 && later.size() == 18 && again.size() == 18);
    if (!before.empty() && !later.empty() && !again.empty())
    {
        CHECK(near(before.front().x, again.front().x));
        CHECK(!near(before.front().x, later.front().x));
    }
    Applied ribbon = engine.defaults("inkRibbon", 3);
    ribbon.params["segments"] = "8";
    ribbon.params["dx"] = "160";
    ribbon.params["amplitude"] = "0";
    auto silk = engine.evaluate({ribbon}, still(3));
    CHECK(silk.size() == 8);
    if (silk.size() == 8)
    {
        CHECK(near(silk.front().x, 0) && near(silk.back().x, 140));
        CHECK(silk.front().scaleY > silk.back().scaleY);
    }
    ribbon.params["style"] = "Electric";
    ribbon.params["amplitude"] = "31";
    const auto arc = engine.evaluate({ribbon}, still(3));
    CHECK(arc.size() == 8 && !near(arc[4].y, 0));
}

TEST(behaviors_repeat_into_copies_that_later_behaviors_change)
{
    Engine engine;
    engine.addBuiltIns();
    Applied circle = engine.defaults("circle", 1);
    circle.params["count"] = "4";
    circle.params["radius"] = "100";
    const Copies ring = engine.evaluate({circle}, still(0));
    CHECK(ring.size() == 4);
    if (ring.size() == 4)
    {
        CHECK(near(ring[0].x, 100.0, 1e-9) && near(ring[1].y, 100.0, 1e-9) && near(ring[2].x, -100.0, 1e-9));
        CHECK(near(ring[1].rotation, 90.0) && near(ring[3].rotation, 270.0));
    }
    // Stagger runs each copy's loop on further.
    Applied stagger = engine.defaults("stagger", 1);
    stagger.params["frames"] = "3";
    const Copies staggered = engine.evaluate({circle, stagger}, still(0));
    CHECK(staggered.size() == 4 && staggered[3].frame == 9 && near(staggered[3].y, -100.0, 1e-9));
    // A wiggle after the ring wiggles each copy its own way.
    const Copies wiggled = engine.evaluate({circle, engine.defaults("wiggle", 3)}, still(10));
    CHECK(wiggled.size() == 4 && wiggled[0].x - 100.0 != wiggled[2].x + 100.0);
    // A keyed radius grows the ring over time.
    circle.setKey("radius", 0, "0");
    circle.setKey("radius", 10, "100");
    CHECK(near(engine.evaluate({circle}, still(5)).front().x, 50.0, 1e-9));
    // A grid of 3 by 2.
    Applied grid = engine.defaults("grid", 1);
    grid.params["columns"] = "3";
    grid.params["rows"] = "2";
    const Copies cells = engine.evaluate({grid}, still(0));
    CHECK(cells.size() == 6 && near(cells[5].x, 120.0) && near(cells[5].y, 60.0));
}

TEST(behaviors_bake_keeps_a_keyframe_only_where_something_changes)
{
    Engine engine;
    engine.addBuiltIns();
    fla::Timeline timeline(nullptr);
    auto* layer = new fla::Layer(&timeline);
    timeline.layers.push_back(layer);
    auto* frame = new fla::Frame(layer);
    frame->duration = 10;
    layer->frames.push_back(frame);
    auto* instance = new fla::SymbolInstance(frame);
    instance->libraryItemName = "Dot";
    instance->symbolType = fla::SymbolType::MovieClip;
    // Fades in over two frames, then holds.
    Applied fade = engine.defaults("fade", 1);
    fade.params["fadeIn"] = "2";
    fade.params["fadeOut"] = "0";
    instance->extraAttributes = withBehaviors(*instance, {fade});
    frame->elements.push_back(instance);

    CHECK(bake(engine, *layer, 0, 9, 24.0) == 10);
    CHECK(layer->frames.size() == 2);
    if (layer->frames.size() != 2)
        return;
    CHECK(layer->frames[0]->index == 0 && layer->frames[0]->duration == 1);
    CHECK(layer->frames[1]->index == 1 && layer->frames[1]->duration == 9);
    const auto* half = static_cast<const fla::SymbolInstance*>(layer->frames[0]->elements[0]);
    const auto* full = static_cast<const fla::SymbolInstance*>(layer->frames[1]->elements[0]);
    CHECK(near(half->colorTransform.alphaMultiplier, 0.5, 1e-9) && near(full->colorTransform.alphaMultiplier, 1.0, 1e-9));

    // A graphic that plays on is held only where its loop would be anyway.
    fla::Timeline cycle(nullptr);
    auto* steps = new fla::Layer(&cycle);
    cycle.layers.push_back(steps);
    auto* key = new fla::Frame(steps);
    key->duration = 4;
    steps->frames.push_back(key);
    auto* graphic = new fla::SymbolInstance(key);
    graphic->libraryItemName = "Walk";
    graphic->symbolType = fla::SymbolType::Graphic;
    graphic->loopType = fla::LoopType::Loop;
    Applied still = engine.defaults("fade", 1);
    still.params["fadeIn"] = "0";
    still.params["fadeOut"] = "0";
    graphic->extraAttributes = withBehaviors(*graphic, {still});
    key->elements.push_back(graphic);
    CHECK(bake(engine, *steps, 0, 3, 24.0) == 4);
    CHECK(steps->frames.size() == 1 && steps->frames[0]->duration == 4);
}

TEST(behaviors_bake_into_keyframes_with_copies_of_their_own)
{
    Engine engine;
    engine.addBuiltIns();
    fla::Timeline timeline(nullptr);
    auto* layer = new fla::Layer(&timeline);
    timeline.layers.push_back(layer);
    auto* frame = new fla::Frame(layer);
    frame->index = 0;
    frame->duration = 3;
    layer->frames.push_back(frame);
    auto* instance = new fla::SymbolInstance(frame);
    instance->libraryItemName = "Dot";
    instance->transform = fla::Transform(1, 0, 0, 1, 50, 50);
    Applied circle = engine.defaults("circle", 1);
    circle.params["count"] = "2";
    circle.params["align"] = "false";
    circle.setKey("radius", 0, "10");
    circle.setKey("radius", 2, "30");
    instance->extraAttributes = withBehaviors(*instance, {circle});
    frame->elements.push_back(instance);
    // A plain instance beside it is left as it is.
    auto* plain = new fla::SymbolInstance(frame);
    plain->libraryItemName = "Other";
    frame->elements.push_back(plain);

    CHECK(bake(engine, *layer, 0, 2, 24.0) == 3);
    CHECK(layer->frames.size() == 3);
    if (layer->frames.size() != 3)
        return;
    for (int f = 0; f < 3; ++f)
    {
        const fla::Frame* keyframe = layer->frames[static_cast<size_t>(f)];
        CHECK(keyframe->index == f && keyframe->elements.size() == 3);
        if (keyframe->elements.size() != 3)
            continue;
        const auto* first = static_cast<const fla::SymbolInstance*>(keyframe->elements[0]);
        const auto* second = static_cast<const fla::SymbolInstance*>(keyframe->elements[1]);
        const double radius = 10.0 + 10.0 * f;
        CHECK(near(first->transform.tx, 50.0 + radius, 1e-9) && near(second->transform.tx, 50.0 - radius, 1e-9));
        CHECK(!any(*first) && !any(*second) && second->libraryItemName == "Dot");
        CHECK(static_cast<const fla::SymbolInstance*>(keyframe->elements[2])->libraryItemName == "Other");
    }
    // Nothing left to bake.
    CHECK(bake(engine, *layer, 0, 2, 24.0) == 0);
}

TEST(behaviors_repeat_and_follow_along_a_motion_guide)
{
    Engine engine;
    engine.addBuiltIns();
    fla::GuidePath path;
    path.build(std::vector<std::vector<fla::Point>>{{fla::Point(0, 0), fla::Point(100, 0), fla::Point(100, 100)}});
    Moment moment = still(0);
    moment.keyed.x = 10;
    moment.keyed.y = 10;
    moment.path = &path;

    // Three copies from end to end of a 200-pixel path, not wrapped.
    Applied repeat = engine.defaults("pathrepeat", 1);
    repeat.params["count"] = "3";
    repeat.params["wrap"] = "false";
    const Copies along = engine.evaluate({repeat}, moment);
    CHECK(along.size() == 3);
    if (along.size() == 3)
    {
        CHECK(near(along[0].x, -10.0) && near(along[0].y, -10.0) && near(along[0].rotation, 0.0));
        CHECK(near(along[1].x, 90.0) && near(along[1].y, -10.0));
        CHECK(near(along[2].x, 90.0) && near(along[2].y, 90.0) && near(along[2].rotation, 90.0));
    }
    // Slid along off the end, unwrapped: those copies go.
    repeat.params["offset"] = "60";
    CHECK(engine.evaluate({repeat}, moment).size() == 1);
    // Wrapped, they come round to the start.
    repeat.params["wrap"] = "true";
    CHECK(engine.evaluate({repeat}, moment).size() == 3);

    // Follow Path, keyed from start to end over 10 frames.
    Applied follow = engine.defaults("followpath", 1);
    follow.setKey("progress", 0, "0");
    follow.setKey("progress", 10, "100");
    Moment halfway = moment;
    halfway.frame = 5;
    const Delta middle = engine.evaluate({follow}, halfway).front();
    CHECK(near(middle.x, 90.0) && near(middle.y, -10.0));

    // Without a guide, it says so and changes nothing.
    std::string why;
    const Copies none = engine.evaluate({follow}, still(5), &why);
    CHECK(none.size() == 1 && none.front().none() && why.find("motion guide") != std::string::npos);
}

TEST(behaviors_follow_sound_by_its_loudness)
{
    Engine engine;
    engine.addBuiltIns();
    // A beat on frame 10, silence elsewhere.
    const auto beat = [](int frame) { return frame == 10 ? 1.0 : 0.0; };
    Applied sound = engine.defaults("sound", 1);
    sound.params["quiet"] = "0";
    sound.params["smoothing"] = "2";
    Moment moment = still(10);
    moment.loudness = beat;
    CHECK(near(engine.evaluate({sound}, moment).front().scaleX, 1.3, 1e-9));
    // It falls away after the beat, and is still before it.
    moment = still(11);
    moment.loudness = beat;
    const double after = engine.evaluate({sound}, moment).front().scaleX;
    CHECK(after > 1.0 && after < 1.3);
    moment = still(9);
    moment.loudness = beat;
    CHECK(near(engine.evaluate({sound}, moment).front().scaleX, 1.0, 1e-9));
    // As a jump, delayed a frame; with nothing to hear, nothing moves.
    sound.params["change"] = "Move Up";
    sound.params["delay"] = "1";
    moment = still(11);
    moment.loudness = beat;
    CHECK(near(engine.evaluate({sound}, moment).front().y, -30.0, 1e-9));
    CHECK(engine.evaluate({sound}, still(11)).front().none());
}

TEST(behaviors_look_at_and_link_to_other_instances_and_controllers)
{
    Engine engine;
    engine.addBuiltIns();
    Moment moment = still(10, 0, 20);
    moment.keyed.x = 0;
    moment.keyed.y = 0;
    // "ball" starts at (100, 0) and is at (0, 100) on frame 10.
    moment.other = [](const std::string& name, int frame, Keyed& keyed) {
        if (name != "ball")
            return false;
        keyed = Keyed();
        keyed.x = frame == 0 ? 100 : 0;
        keyed.y = frame == 0 ? 0 : 100;
        keyed.rotation = frame == 0 ? 0 : 45;
        return true;
    };
    moment.controller = [](const std::string& name, double& value) {
        value = 0.25;
        return name == "Smile";
    };
    Applied look = engine.defaults("lookat", 1);
    look.params["target"] = "ball";
    CHECK(near(engine.evaluate({look}, moment).front().rotation, 90.0, 1e-9));
    look.params["target"] = "nobody";
    CHECK(engine.evaluate({look}, moment).front().none());

    Applied link = engine.defaults("linkobject", 1);
    link.params["target"] = "ball";
    const Delta moved = engine.evaluate({link}, moment).front();
    CHECK(near(moved.x, -100.0) && near(moved.y, 100.0));
    link.params["what"] = "Turn";
    link.params["amount"] = "50";
    CHECK(near(engine.evaluate({link}, moment).front().rotation, 22.5));
    // Its moving down turns this one, plus ten degrees, kept within limits.
    link.params["what"] = "Move down";
    link.params["into"] = "Turn";
    link.params["amount"] = "100";
    link.params["offset"] = "10";
    CHECK(near(engine.evaluate({link}, moment).front().rotation, 110.0));
    link.params["limit"] = "true";
    link.params["low"] = "-30";
    link.params["high"] = "30";
    CHECK(near(engine.evaluate({link}, moment).front().rotation, 30.0));
    // Lagging back to where it started: no change but the offset.
    link.params["limit"] = "false";
    link.params["lag"] = "10";
    CHECK(near(engine.evaluate({link}, moment).front().rotation, 10.0));

    Applied slider = engine.defaults("linkcontroller", 1);
    slider.params["controller"] = "Smile";
    slider.params["what"] = "Turn";
    slider.params["from"] = "0";
    slider.params["to"] = "40";
    CHECK(near(engine.evaluate({slider}, moment).front().rotation, 10.0));

    // An effector grows the copies near its point and leaves the far ones.
    Applied line = engine.defaults("grid", 1);
    line.params["columns"] = "5";
    line.params["across"] = "100";
    Applied effector = engine.defaults("effector", 1);
    effector.params["size"] = "150";
    effector.params["grow"] = "100";
    effector.params["moveY"] = "0";
    const Copies grown = engine.evaluate({line, effector}, still(0));
    CHECK(grown.size() == 5 && near(grown[0].scaleX, 2.0) && near(grown[4].scaleX, 1.0) && grown[1].scaleX > 1.0 &&
          grown[1].scaleX < 2.0);
}

TEST(behaviors_find_other_instances_on_the_timeline_by_name)
{
    Engine engine;
    engine.addBuiltIns();
    fla::Timeline timeline(nullptr);
    const auto place = [&timeline](const char* name, double x, double y) {
        auto* layer = new fla::Layer(&timeline);
        timeline.layers.push_back(layer);
        auto* frame = new fla::Frame(layer);
        frame->duration = 10;
        layer->frames.push_back(frame);
        auto* instance = new fla::SymbolInstance(frame);
        instance->libraryItemName = "Thing";
        instance->name = name;
        instance->transform = fla::Transform(1, 0, 0, 1, x, y);
        frame->elements.push_back(instance);
        return instance;
    };
    fla::SymbolInstance* eye = place("eye", 0, 0);
    fla::SymbolInstance* ball = place("ball", 0, 50);
    Applied look = engine.defaults("lookat", 1);
    look.params["target"] = "ball";
    eye->extraAttributes = withBehaviors(*eye, {look});
    CHECK(near(evaluateOn(engine, *eye, eye->transform, 3, 24.0).front().rotation, 90.0, 1e-9));
    // The ball's own behavior moves where the eye looks.
    Applied drift = engine.defaults("oscillate", 1);
    drift.params["motion"] = "Side to side";
    drift.params["amount"] = "50";
    ball->extraAttributes = withBehaviors(*ball, {drift});
    CHECK(near(evaluateOn(engine, *eye, eye->transform, 6, 24.0).front().rotation, 45.0, 1e-6));
    auto* leader = place("leader", 0, 0);
    leader->extraAttributes = withBehaviors(*leader, {drift});
    auto follow = engine.defaults("linkobject", 1);
    follow.params["target"] = "leader";
    ball->extraAttributes = withBehaviors(*ball, {follow});
    CHECK(near(evaluateOn(engine, *eye, eye->transform, 6, 24.0).front().rotation, 45.0, 1e-6));
    // Two that look at each other do not go round for ever.
    Applied back = engine.defaults("lookat", 1);
    back.params["target"] = "eye";
    ball->extraAttributes = withBehaviors(*ball, {back});
    std::string cycle;
    const Copies settled = evaluateOn(engine, *eye, eye->transform, 3, 24.0, &cycle);
    CHECK(settled.size() == 1 && cycle.find("Cycle") != std::string::npos);
}

TEST(behaviors_particles_are_born_live_and_die_by_the_clock)
{
    Engine engine;
    engine.addBuiltIns();
    Applied particles = engine.defaults("particles", 5);
    particles.params["rate"] = "10";
    particles.params["life"] = "1";
    // Three seconds in, ten a second living a second: ten alive.
    const Copies alive = engine.evaluate({particles}, still(72));
    CHECK(alive.size() == 10);
    // The same frame, the same particles.
    const Copies again = engine.evaluate({particles}, still(72));
    CHECK(again.size() == alive.size() && again.back().x == alive.back().x && again.back().y == alive.back().y);
    // The newest is just born where it is; the oldest has fallen and faded.
    CHECK(near(alive.back().x, 0.0, 1e-9) && alive.front().alpha < alive.back().alpha);
    // Stopped after half a second: none left at three seconds.
    particles.params["emitFor"] = "0.5";
    CHECK(engine.evaluate({particles}, still(72)).empty());
    CHECK(!engine.evaluate({particles}, still(12)).empty());
}

TEST(behaviors_life_curves_and_gradients_read_back)
{
    const std::vector<CurvePoint> curve = curveOf("0,0 0.5,1 1,0");
    CHECK(curve.size() == 3 && curveText(curve) == "0,0 0.5,1 1,0");
    CHECK(near(curveAt(curve, 0.5), 1.0) && near(curveAt(curve, 0.0), 0.0) && near(curveAt(curve, 0.25), curveAt(curve, 0.75)));
    for (int i = 0; i <= 100; ++i)
        CHECK(curveAt(curve, i / 100.0) >= 0.0 && curveAt(curve, i / 100.0) <= 1.0);
    // In order whatever order they are written in, held past the ends.
    CHECK(near(curveAt(curveOf("0.8,0.2 0.2,0.6"), 0.0), 0.6) && near(curveAt(curveOf("0.8,0.2 0.2,0.6"), 1.0), 0.2));
    CHECK(curveOf("").empty() && curveOf("nonsense").empty());
    const std::vector<GradientStop> stops = gradientOf("0:#000000 0.5:#FF0000 1:#0000FF");
    CHECK(stops.size() == 3 && gradientText(stops) == "0:#000000 0.5:#FF0000 1:#0000FF");
    CHECK(colorText(gradientAt(stops, 0.25)) == "#800000" && colorText(gradientAt(stops, 2.0)) == "#0000FF");
    // Kept in an instance's attribute and keyed like any setting.
    Applied applied;
    applied.type = "particles";
    applied.params["sizeCurve"] = "0,0 0.5,1 1,0";
    applied.params["colors"] = gradientText(stops);
    CHECK(decode(encode({applied})).front() == applied);
    applied.setKey("sizeCurve", 0, "0,1 1,0");
    applied.setKey("sizeCurve", 10, "0,0 1,1");
    CHECK(decode(encode({applied})).front().valueAt("sizeCurve", 10, "") == "0,0 1,1");
}

TEST(behaviors_particles_follow_curves_burst_and_draw_ribbons)
{
    Engine engine;
    engine.addBuiltIns();
    std::string error;
    Applied one = engine.defaults("particles", 4);
    // A single particle, straight down, landing 100 below after a second.
    one.params["rate"] = "1";
    one.params["emitFor"] = "0.5";
    one.params["life"] = "2";
    one.params["direction"] = "90";
    one.params["spread"] = one.params["speedRandom"] = one.params["sizeRandom"] = one.params["gravity"] = "0";
    one.params["speed"] = "100";
    Applied shaped = one;
    shaped.params["sizeCurve"] = "0,0 0.5,1 1,0";
    shaped.params["opacityCurve"] = "0,0.2 1,0.2";
    shaped.params["colors"] = "0:#000000 0.5:#FF0000 1:#0000FF";
    const Copies middle = engine.evaluate({shaped}, still(24), &error);
    CHECK(error.empty() && middle.size() == 1);
    CHECK(near(middle.front().scaleX, 1.0, 1e-6) && near(middle.front().alpha, 0.2, 1e-6));
    CHECK(middle.front().tint == 1.0 && middle.front().tintColor[0] == 255 && middle.front().tintColor[2] == 0);

    Applied splash = one;
    splash.params["burst"] = "On impact";
    splash.params["burstFloor"] = "100";
    splash.params["burstCount"] = "6";
    CHECK(engine.evaluate({splash}, still(23), &error).size() == 1);
    const Copies burst = engine.evaluate({splash}, still(28), &error);
    CHECK(error.empty() && burst.size() == 6);
    for (const Delta& drop : burst)
        CHECK(drop.y < 100.0 && drop.y > 60.0);
    // Over half a second later, and the same when gone back to.
    CHECK(engine.evaluate({splash}, still(40)).empty());
    CHECK(near(engine.evaluate({splash}, still(28)).back().x, burst.back().x));
    // At its death instead: nothing on the way down.
    splash.params["burst"] = "At death";
    CHECK(engine.evaluate({splash}, still(28)).size() == 1);
    CHECK(engine.evaluate({splash}, still(50)).size() == 6);

    Applied ribbon = one;
    ribbon.params["draw"] = "Ribbons";
    ribbon.params["ribbonLength"] = "0.5";
    ribbon.params["ribbonSegments"] = "5";
    ribbon.params["ribbonSource"] = "10";
    const Copies joined = engine.evaluate({ribbon}, still(24), &error);
    CHECK(error.empty() && joined.size() == 5);
    // Fifty pixels of it, from 50 to 100 down, end to end.
    CHECK(near(joined.front().y, 55.0, 1e-6) && near(joined.back().y, 95.0, 1e-6));
    CHECK(near(joined.front().rotation, 90.0, 1e-6) && near(joined.front().scaleX, 1.1, 1e-6));
    CHECK(joined.front().scaleY < joined.back().scaleY);
    // The tail runs in after the particle dies.
    CHECK(engine.evaluate({ribbon}, still(54)).size() == 5 && engine.evaluate({ribbon}, still(61)).empty());

    // Left behind as the instance moves: the oldest stays where it was let go.
    Applied left = one;
    left.params["leave"] = "true";
    left.params["speed"] = "0";
    Moment moving = still(24);
    moving.keyed.x = 240.0;
    moving.keyedAt = [](int at, Keyed& value) { value.x = at * 10.0; return true; };
    const Copies behind = engine.evaluate({left}, moving, &error);
    CHECK(behind.size() == 1 && near(behind.front().x, -240.0));
}

TEST(shape_operators_offset_round_bloat_and_repeat)
{
    using fla::shapeops::Line;
    Line square;
    square.closed = true;
    square.points = {fla::Point(0, 0), fla::Point(100, 0), fla::Point(100, 100), fla::Point(0, 100)};
    const auto bounds = [](const std::vector<Line>& lines, double& minX, double& maxX) {
        minX = 1e9;
        maxX = -1e9;
        for (const Line& line : lines)
            for (const fla::Point& point : line.points)
            {
                minX = std::min(minX, point.x);
                maxX = std::max(maxX, point.x);
            }
    };
    double minX = 0, maxX = 0;
    // Offset grows it on every side, either way round it runs.
    Applied grow = fla::shapeops::defaults("offset", 1);
    grow.params["amount"] = "10";
    bounds(fla::shapeops::apply({square}, false, {grow}, 0, 24.0), minX, maxX);
    CHECK(near(minX, -10.0, 1e-6) && near(maxX, 110.0, 1e-6));
    Line reversed = square;
    std::reverse(reversed.points.begin(), reversed.points.end());
    bounds(fla::shapeops::apply({reversed}, false, {grow}, 0, 24.0), minX, maxX);
    CHECK(near(minX, -10.0, 1e-6) && near(maxX, 110.0, 1e-6));
    // A hole inside it shrinks as the outline grows.
    Line hole;
    hole.closed = true;
    hole.points = {fla::Point(40, 40), fla::Point(60, 40), fla::Point(60, 60), fla::Point(40, 60)};
    const std::vector<Line> both = fla::shapeops::apply({square, hole}, false, {grow}, 0, 24.0);
    bounds({both[1]}, minX, maxX);
    CHECK(near(minX, 50.0, 1e-6) && near(maxX, 50.0, 1e-6));

    // Round corners: no point left at a corner, the sides kept straight.
    Applied round = fla::shapeops::defaults("round", 1);
    round.params["radius"] = "20";
    const std::vector<Line> rounded = fla::shapeops::apply({square}, false, {round}, 0, 24.0);
    bool cornerLeft = false;
    for (const fla::Point& point : rounded[0].points)
        cornerLeft = cornerLeft || (near(point.x, 0.0, 1e-9) && near(point.y, 0.0, 1e-9));
    CHECK(!cornerLeft && rounded[0].points.size() == 36);

    // Bloat pushes the middle of each side out; pucker draws it in.
    Applied bloat = fla::shapeops::defaults("puckerbloat", 1);
    bloat.params["amount"] = "20";
    bounds(fla::shapeops::apply({square}, false, {bloat}, 0, 24.0), minX, maxX);
    CHECK(near(maxX, 110.0, 0.5) && near(minX, -10.0, 0.5));
    bloat.params["amount"] = "-20";
    bounds(fla::shapeops::apply({square}, false, {bloat}, 0, 24.0), minX, maxX);
    CHECK(near(maxX, 100.0, 1e-6));

    // Repeater: the shape and three copies, each 20 pixels on.
    const std::vector<Line> repeated = fla::shapeops::apply({square}, false, {fla::shapeops::defaults("repeater", 1)}, 0, 24.0);
    bounds(repeated, minX, maxX);
    CHECK(repeated.size() == 4 && near(maxX, 160.0, 1e-6));
}

TEST(behaviors_loop_scatter_and_jiggle)
{
    Engine engine;
    engine.addBuiltIns();
    // Keyed: x goes 0, 10, 20... a frame.
    const auto keyedAt = [](int frame, Keyed& keyed) {
        keyed = Keyed();
        keyed.x = frame * 10.0;
        return true;
    };
    Applied loop = engine.defaults("loop", 1);
    loop.params["length"] = "4";
    Moment moment = still(6);
    moment.keyed.x = 60.0;
    moment.keyedAt = keyedAt;
    // A cycle of four frames: frame 6 shows frame 2.
    CHECK(near(one(engine, {loop}, moment).x, -40.0, 1e-9));
    loop.params["mode"] = "Back and Forth";
    // 0 1 2 3 2 1 0: frame 6 shows frame 0.
    CHECK(near(one(engine, {loop}, moment).x, -60.0, 1e-9));
    loop.params["mode"] = "Continue";
    // On at ten a frame: where it is keyed anyway.
    CHECK(near(one(engine, {loop}, moment).x, 0.0, 1e-9));
    moment = still(2);
    moment.keyedAt = keyedAt;
    CHECK(one(engine, {loop}, moment).none());

    // Scatter: every copy inside the square the guide draws.
    fla::GuidePath square;
    square.build(std::vector<std::vector<fla::Point>>{
        {fla::Point(0, 0), fla::Point(100, 0), fla::Point(100, 100), fla::Point(0, 100), fla::Point(0, 0)}});
    Applied scatter = engine.defaults("scatter", 1);
    scatter.params["count"] = "25";
    scatter.params["spacing"] = "5";
    moment = still(0);
    moment.path = &square;
    const Copies scattered = engine.evaluate({scatter}, moment);
    bool allInside = scattered.size() == 25;
    for (const Delta& copy : scattered)
        allInside = allInside && copy.x >= 0.0 && copy.x <= 100.0 && copy.y >= 0.0 && copy.y <= 100.0;
    CHECK(allInside);

    // Jiggle: still when nothing moves; swings when the parent carries it.
    Applied jiggle = engine.defaults("jiggle", 1);
    moment = still(12);
    moment.keyedAt = [](int, Keyed& keyed) {
        keyed = Keyed();
        return true;
    };
    CHECK(near(one(engine, {jiggle}, moment).rotation, 0.0, 1e-9));
    moment.parentAt = [](int frame, double m[6]) {
        m[0] = 1;
        m[1] = 0;
        m[2] = 0;
        m[3] = 1;
        m[4] = frame < 10 ? 0.0 : 200.0;
        m[5] = 0;
        return true;
    };
    // Carried to the right, it trails to the left: it leans left.
    CHECK(one(engine, {jiggle}, moment).rotation < -1.0);
}

TEST(text_animators_space_color_and_blur_letters)
{
    using fla::textanim::Letter;
    std::vector<Letter> letters(3);
    for (int i = 0; i < 3; ++i)
    {
        letters[static_cast<size_t>(i)].index = i;
        letters[static_cast<size_t>(i)].count = 3;
        letters[static_cast<size_t>(i)].words = 1;
        letters[static_cast<size_t>(i)].character = 'a';
    }
    Applied range = fla::textanim::defaults("range", 1);
    range.params["moveY"] = "0";
    range.params["tracking"] = "5";
    range.params["colorAmount"] = "50";
    range.params["color"] = "#FF0000";
    range.params["blur"] = "2";
    const std::vector<fla::textanim::Change> changes = fla::textanim::apply({range}, letters, 0, 0, 24.0);
    CHECK(near(changes[0].x, 0.0) && near(changes[1].x, 5.0) && near(changes[2].x, 10.0));
    CHECK(near(changes[1].tint, 0.5) && changes[1].tintColor == 0xFF0000u && near(changes[2].blur, 2.0));
}

TEST(shape_operators_trim_wiggle_and_zigzag_lines)
{
    using fla::shapeops::Line;
    // A line 100 pixels across, and a square outline.
    Line straight;
    straight.points = {fla::Point(0, 0), fla::Point(100, 0)};
    Line square;
    square.closed = true;
    square.points = {fla::Point(0, 0), fla::Point(10, 0), fla::Point(10, 10), fla::Point(0, 10)};

    Applied trim = fla::shapeops::defaults("trim", 1);
    trim.setKey("end", 0, "0");
    trim.setKey("end", 10, "100");
    // Half drawn on at frame 5.
    std::vector<Line> half = fla::shapeops::apply({straight}, true, {trim}, 5, 24.0);
    CHECK(half.size() == 1 && near(half[0].points.back().x, 50.0, 1e-9));
    // Nothing drawn at frame 0, all at frame 10.
    CHECK(fla::shapeops::apply({straight}, true, {trim}, 0, 24.0).empty());
    CHECK(fla::shapeops::apply({straight}, true, {trim}, 10, 24.0).front().points.back().x == 100.0);
    // Fills are not trimmed.
    CHECK(fla::shapeops::apply({square}, false, {trim}, 5, 24.0).size() == 1);
    // A stretch slid round past the end comes back at the start.
    Applied window = fla::shapeops::defaults("trim", 1);
    window.params["start"] = "0";
    window.params["end"] = "20";
    window.params["offset"] = "90";
    const std::vector<Line> round = fla::shapeops::apply({straight}, true, {window}, 0, 24.0);
    CHECK(round.size() == 2 && near(round[0].points.front().x, 90.0, 1e-9) && near(round[1].points.back().x, 10.0, 1e-9));

    // Wiggle moves points, the same each time, differently on another frame.
    Applied wiggle = fla::shapeops::defaults("wigglepath", 3);
    wiggle.params["amount"] = "5";
    const std::vector<Line> a = fla::shapeops::apply({straight}, true, {wiggle}, 3, 24.0);
    const std::vector<Line> b = fla::shapeops::apply({straight}, true, {wiggle}, 3, 24.0);
    const std::vector<Line> c = fla::shapeops::apply({straight}, true, {wiggle}, 9, 24.0);
    CHECK(a.size() == 1 && a[0].points.size() > 10 && a[0].points[5].y == b[0].points[5].y);
    CHECK(a[0].points[5].y != c[0].points[5].y && std::fabs(a[0].points[5].y) <= 5.0);
    // Zig-zag teeth alternate either side.
    Applied zigzag = fla::shapeops::defaults("zigzag", 1);
    const std::vector<Line> teeth = fla::shapeops::apply({straight}, true, {zigzag}, 0, 24.0);
    CHECK(teeth.size() == 1 && teeth[0].points.size() > 4 && teeth[0].points[0].y * teeth[0].points[1].y < 0);
}

TEST(templates_find_fields_and_read_csv_rows)
{
    namespace tpl = fla::templates;
    // Values survive the trip through the attribute, odd characters too.
    tpl::Values values{{"title", "Ada & Grace = 100%"}, {"bar", "#00C000"}};
    CHECK(tpl::decode(tpl::encode(values)) == values);
    fla::SymbolInstance instance(nullptr);
    instance.extraAttributes = tpl::withValues(instance, values);
    CHECK(tpl::any(instance) && tpl::valuesOf(instance) == values);
    instance.extraAttributes = tpl::withValues(instance, {});
    CHECK(!tpl::any(instance) && instance.extraAttributes.empty());

    unsigned char rgb[3];
    CHECK(tpl::colorOf("#00C0FF", rgb) && rgb[0] == 0 && rgb[1] == 0xC0 && rgb[2] == 0xFF);
    CHECK(tpl::colorOf("ff0000", rgb) && rgb[0] == 0xFF);
    CHECK(!tpl::colorOf("", rgb) && !tpl::colorOf("red", rgb));

    // A symbol with a named dynamic text, a static text and a named clip.
    fla::Symbol symbol(nullptr);
    auto* timeline = new fla::Timeline(&symbol);
    symbol.timelines.push_back(timeline);
    auto* layer = new fla::Layer(timeline);
    timeline->layers.push_back(layer);
    auto* frame = new fla::Frame(layer);
    layer->frames.push_back(frame);
    auto* name = new fla::StaticText(frame);
    name->textType = fla::StaticText::TextType::Dynamic;
    name->instanceName = "title";
    fla::TextRun run;
    run.text = "Name Here";
    name->runs.push_back(run);
    auto* plain = new fla::StaticText(frame);
    plain->runs.push_back(run);
    auto* bar = new fla::SymbolInstance(frame);
    bar->symbolType = fla::SymbolType::MovieClip;
    bar->name = "bar";
    frame->elements = {name, plain, bar};
    const std::vector<tpl::Field> fields = tpl::fieldsOf(symbol);
    CHECK(fields.size() == 2);
    CHECK(fields[0].name == "title" && fields[0].kind == tpl::Field::Kind::Text && fields[0].value == "Name Here");
    CHECK(fields[1].name == "bar" && fields[1].kind == tpl::Field::Kind::Color);

    // A clip of several frames is a slider; one holding just a bitmap is an
    // image.
    const auto clipOf = [](fla::Symbol& clip, int frames, fla::Element* (*make)(fla::Frame*)) {
        auto* inner = new fla::Timeline(&clip);
        clip.timelines.push_back(inner);
        auto* innerLayer = new fla::Layer(inner);
        inner->layers.push_back(innerLayer);
        auto* innerFrame = new fla::Frame(innerLayer);
        innerFrame->duration = frames;
        innerLayer->frames.push_back(innerFrame);
        if (make)
            innerFrame->elements.push_back(make(innerFrame));
    };
    fla::Symbol stars(nullptr);
    clipOf(stars, 5, nullptr);
    int frames = 0;
    CHECK(tpl::clipKind(stars, &frames) == tpl::Field::Kind::Frame && frames == 5);
    fla::Symbol photo(nullptr);
    clipOf(photo, 1, [](fla::Frame* at) -> fla::Element* {
        auto* bitmap = new fla::BitmapInstance(at);
        bitmap->libraryItemName = "face.png";
        return bitmap;
    });
    std::string drawn;
    CHECK(tpl::clipKind(photo, nullptr, &drawn) == tpl::Field::Kind::Image && drawn == "face.png");
    bar->symbol = &photo;
    CHECK(tpl::fieldsOf(symbol)[1].kind == tpl::Field::Kind::Image && tpl::fieldsOf(symbol)[1].value == "face.png");
    bar->symbol = nullptr;
    int held = 0;
    CHECK(tpl::frameOf("3", held) && held == 3);
    CHECK(!tpl::frameOf("0", held) && !tpl::frameOf("2.5", held) && !tpl::frameOf("#00FF00", held));

    // CSV: quotes, commas and line breaks in them, a byte order mark, an
    // empty cell left out.
    const std::vector<tpl::Values> rows =
        tpl::rowsOfCsv("\xEF\xBB\xBF" "file,title,bar\r\none,\"Hello, \"\"world\"\"\",#0000FF\r\ntwo,\"two\nlines\",\r\n\r\n");
    CHECK(rows.size() == 2);
    CHECK(rows[0].at("file") == "one" && rows[0].at("title") == "Hello, \"world\"" && rows[0].at("bar") == "#0000FF");
    CHECK(rows[1].at("title") == "two\nlines" && rows[1].count("bar") == 0);

    // A slider's labeled frames make a list, picked by name.
    fla::Symbol medal(nullptr);
    clipOf(medal, 1, nullptr);
    for (const auto& [label, at] : std::vector<std::pair<const char*, int>>{{"Bronze", 0}, {"Silver", 1}, {"Gold", 2}})
    {
        auto* keyed = new fla::Frame(medal.timelines.front()->layers.front());
        keyed->index = at;
        keyed->name = label;
        medal.timelines.front()->layers.front()->frames.push_back(keyed);
    }
    medal.timelines.front()->layers.front()->frames.erase(medal.timelines.front()->layers.front()->frames.begin());
    bar->symbol = &medal;
    const tpl::Field list = tpl::fieldsOf(symbol)[1];
    CHECK(list.kind == tpl::Field::Kind::Frame && list.frames == 3 && list.labels.size() == 3 &&
          list.labels[2].first == "Gold" && list.labels[2].second == 3);
    CHECK(tpl::frameIn(medal, "Silver", held) && held == 2);
    CHECK(tpl::frameIn(medal, "1", held) && held == 1 && !tpl::frameIn(medal, "Platinum", held));
    bar->symbol = nullptr;
    CHECK(tpl::fontKey("title") == "title.font");

    // Pinned to a field, kept and read back.
    fla::SymbolInstance pinned(nullptr);
    pinned.extraAttributes = tpl::withPin(pinned, {"title", "width"});
    CHECK(tpl::pinOf(pinned).text == "title" && tpl::pinOf(pinned).mode == "width");
    pinned.extraAttributes = tpl::withPin(pinned, {});
    CHECK(pinned.extraAttributes.empty() && !tpl::pinOf(pinned).any());
}

TEST(templates_responsive_time_stretches_the_middle)
{
    namespace tpl = fla::templates;
    // 30 frames: an intro of 10, a middle of 10 and an outro of 10.
    tpl::Responsive responsive;
    responsive.stretch = 10;
    responsive.outro = 20;
    // As long as the symbol: as it is.
    for (int e = 0; e < 30; ++e)
        CHECK(tpl::responsiveElapsed(responsive, 30, 30, e) == e);
    // Twice as long: the intro and outro as they are, the middle at half
    // speed.
    CHECK(tpl::responsiveElapsed(responsive, 30, 60, 5) == 5);
    CHECK(tpl::responsiveElapsed(responsive, 30, 60, 10) == 10);
    CHECK(tpl::responsiveElapsed(responsive, 30, 60, 30) == 15);
    CHECK(tpl::responsiveElapsed(responsive, 30, 60, 49) == 19);
    CHECK(tpl::responsiveElapsed(responsive, 30, 60, 50) == 20);
    CHECK(tpl::responsiveElapsed(responsive, 30, 60, 59) == 29);
    // Shorter: the middle squeezed, the outro still whole at the end.
    CHECK(tpl::responsiveElapsed(responsive, 30, 25, 12) == 14);
    CHECK(tpl::responsiveElapsed(responsive, 30, 25, 15) == 20 && tpl::responsiveElapsed(responsive, 30, 25, 24) == 29);
    // Too short even for both: the intro, then the end of the outro.
    CHECK(tpl::responsiveElapsed(responsive, 30, 12, 1) == 1 && tpl::responsiveElapsed(responsive, 30, 12, 11) == 29);
    // No labels: as it is.
    CHECK(tpl::responsiveElapsed(tpl::Responsive(), 30, 60, 45) == 45);
}

TEST(compositing_displacement_moves_pixels)
{
    namespace comp = fla::compositing;
    // A white column on the left of a 40 by 20 image.
    std::vector<uint32_t> image(40 * 20, 0xFF000000u);
    for (int y = 0; y < 20; ++y)
        image[static_cast<size_t>(y) * 40 + 5] = 0xFFFFFFFFu;
    // A wave running down the image pushes the column sideways, more in some
    // rows than others, and nothing with no height.
    Applied wave = comp::defaults("wave", 1);
    wave.params["direction"] = "90";
    wave.params["wavelength"] = "20";
    wave.params["amount"] = "3";
    std::vector<uint32_t> waved = image;
    comp::apply(waved.data(), 40, 20, {wave}, 0, 1.0, nullptr, 24.0);
    int moved = 0;
    for (int y = 0; y < 20; ++y)
        moved += waved[static_cast<size_t>(y) * 40 + 5] != 0xFFFFFFFFu;
    CHECK(moved > 0 && moved < 20);
    wave.params["amount"] = "0";
    std::vector<uint32_t> still = image;
    comp::apply(still.data(), 40, 20, {wave}, 0, 1.0, nullptr, 24.0);
    CHECK(still == image);
    // Turbulence: the same frame twice gives the same picture; another
    // frame, another.
    Applied turbulent = comp::defaults("turbulent", 1);
    turbulent.params["size"] = "8";
    std::vector<uint32_t> one = image, again = image, later = image;
    comp::apply(one.data(), 40, 20, {turbulent}, 3, 1.0, nullptr, 24.0);
    comp::apply(again.data(), 40, 20, {turbulent}, 3, 1.0, nullptr, 24.0);
    comp::apply(later.data(), 40, 20, {turbulent}, 30, 1.0, nullptr, 24.0);
    CHECK(one == again && one != image && one != later);
}

TEST(compositing_mattes_and_adjustments)
{
    namespace comp = fla::compositing;
    fla::Layer layer(nullptr);
    layer.extraAttributes = comp::withMatte(layer, comp::Matte::LumaInverted);
    CHECK(comp::matteOf(layer) == comp::Matte::LumaInverted);
    layer.extraAttributes = comp::withMatte(layer, comp::Matte::None);
    CHECK(comp::matteOf(layer) == comp::Matte::None && layer.extraAttributes.empty());
    // A new adjustment layer starts with a blur; turned off, its effects stay.
    layer.extraAttributes = comp::withAdjustment(layer, true);
    CHECK(comp::isAdjustment(layer) && comp::effectsOf(layer).size() == 1 && comp::effectsOf(layer)[0].type == "blur");
    layer.extraAttributes = comp::withAdjustment(layer, false);
    CHECK(!comp::isAdjustment(layer) && comp::effectsOf(layer).size() == 1);

    // Matte strength: alpha, inverted, and luma of premultiplied white at half.
    const uint32_t matte[3] = {0xFF000000u, 0x00000000u, 0x80808080u};
    std::vector<uint8_t> alpha = comp::matteStrength(matte, 3, 1, comp::Matte::Alpha);
    std::vector<uint8_t> inverted = comp::matteStrength(matte, 3, 1, comp::Matte::AlphaInverted);
    std::vector<uint8_t> luma = comp::matteStrength(matte, 3, 1, comp::Matte::Luma);
    CHECK(alpha[0] == 255 && alpha[1] == 0 && inverted[1] == 255 && luma[0] == 0 && luma[2] == 128);

    // Color: full saturation down to gray; tint keeps the alpha.
    Applied gray = comp::defaults("color", 1);
    gray.params["saturation"] = "-100";
    uint32_t red = 0xFFFF0000u;
    comp::apply(&red, 1, 1, {gray}, 0, 1.0);
    const unsigned r = (red >> 16) & 0xFF, g = (red >> 8) & 0xFF, b = red & 0xFF;
    CHECK(r == g && g == b && (red >> 24) == 0xFF);
    uint32_t half = 0x80808080u;
    comp::apply(&half, 1, 1, {comp::defaults("tint", 1)}, 0, 1.0);
    CHECK((half >> 24) == 0x80);
    // Blur spreads a dot; with no coverage there, nothing changes.
    std::vector<uint32_t> dot(15 * 15, 0);
    dot[7 * 15 + 7] = 0xFFFFFFFFu;
    std::vector<uint32_t> blurred = dot;
    comp::apply(blurred.data(), 15, 15, {comp::defaults("blur", 1)}, 0, 1.0);
    CHECK(blurred[7 * 15 + 8] != 0 && blurred[7 * 15 + 7] != 0xFFFFFFFFu);
    std::vector<uint8_t> none(15 * 15, 0);
    std::vector<uint32_t> covered = dot;
    comp::apply(covered.data(), 15, 15, {comp::defaults("blur", 1)}, 0, 1.0, none.data());
    CHECK(covered == dot);
}

TEST(text_animators_change_letters_one_by_one)
{
    using fla::textanim::Change;
    using fla::textanim::Letter;
    // "ab cd": five characters, two words.
    std::vector<Letter> letters;
    const std::string text = "ab cd";
    for (int i = 0; i < 5; ++i)
    {
        Letter letter;
        letter.index = i;
        letter.word = i < 3 ? 0 : 1;
        letter.count = 5;
        letter.words = 2;
        letter.character = static_cast<unsigned char>(text[static_cast<size_t>(i)]);
        letters.push_back(letter);
    }
    // Typewriter at 24 letters a second: the first at once, then one a
    // frame, so three shown two frames on.
    Applied type = fla::textanim::defaults("typewriter", 1);
    type.params["rate"] = "24";
    std::vector<Change> typed = fla::textanim::apply({type}, letters, 12, 10, 24.0);
    CHECK(typed[0].alpha == 1.0 && typed[2].alpha == 1.0 && typed[3].alpha == 0.0);
    // Fade by word: the second word later than the first.
    std::vector<Change> words = fla::textanim::apply({fla::textanim::defaults("fadeword", 1)}, letters, 6, 0, 24.0);
    CHECK(words[0].alpha > 0.0 && words[4].alpha == 0.0);
    // A range over the first half lifts those letters only.
    Applied range = fla::textanim::defaults("range", 1);
    range.params["end"] = "50";
    std::vector<Change> lifted = fla::textanim::apply({range}, letters, 0, 0, 24.0);
    CHECK(near(lifted[0].y, -20.0) && near(lifted[1].y, -20.0) && near(lifted[4].y, 0.0));
    // Scramble swaps letters not yet settled, never spaces, the same each time.
    std::vector<Change> scrambled = fla::textanim::apply({fla::textanim::defaults("scramble", 2)}, letters, 0, 0, 24.0);
    std::vector<Change> again = fla::textanim::apply({fla::textanim::defaults("scramble", 2)}, letters, 0, 0, 24.0);
    CHECK(scrambled[1].character != 0 && scrambled[2].character == 0 && scrambled[1].character == again[1].character);
    // Bounce: nothing yet before its time, full size long after.
    std::vector<Change> early = fla::textanim::apply({fla::textanim::defaults("bounce", 1)}, letters, 0, 0, 24.0);
    std::vector<Change> late = fla::textanim::apply({fla::textanim::defaults("bounce", 1)}, letters, 100, 0, 24.0);
    CHECK(early[4].scale == 0.0 && near(late[4].scale, 1.0, 1e-6));
}

TEST(motion_blur_settings_and_sample_times)
{
    namespace mb = fla::motionblur;
    // Centered on the frame: a half-frame shutter takes pictures from a
    // quarter frame before to a quarter after.
    const std::vector<double> times = mb::sampleTimes(180.0, 4);
    CHECK(times.size() == 4 && near(times.front(), -0.1875, 1e-9) && near(times.back(), 0.1875, 1e-9));
    CHECK(near(times[0] + times[3], 0.0, 1e-9));
    CHECK(mb::sampleTimes(0.0, 3) == std::vector<double>({0.0, 0.0, 0.0}));

    fla::Layer layer(nullptr);
    CHECK(!mb::on(layer));
    layer.extraAttributes = mb::withOn(layer, true);
    CHECK(mb::on(layer));
    layer.extraAttributes = mb::withOn(layer, false);
    CHECK(!mb::on(layer) && layer.extraAttributes.empty());

    fla::Document document(nullptr);
    CHECK(mb::shutter(document) == 180.0 && mb::samples(document) == 16);
    document.extraAttributes = mb::withSettings(document, 270.0, 32);
    CHECK(mb::shutter(document) == 270.0 && mb::samples(document) == 32);
    // Back to the defaults, nothing is kept.
    document.extraAttributes = mb::withSettings(document, 180.0, 16);
    CHECK(document.extraAttributes.empty());
}

TEST(time_remap_holds_the_frame_keyed)
{
    Engine engine;
    engine.addBuiltIns();
    Applied remap = engine.defaults("timeremap", 1);
    // Frames 1 to 11 of the graphic over frames 0 to 20: half speed.
    remap.params["frame"] = "@0=1;20=11";
    CHECK(engine.evaluate({remap}, still(0)).front().hold == 0);
    CHECK(engine.evaluate({remap}, still(10)).front().hold == 5);
    CHECK(engine.evaluate({remap}, still(20)).front().hold == 10);
    // Held, run backwards from 11 to 1.
    remap.params["frame"] = "@0=11;10=1";
    CHECK(engine.evaluate({remap}, still(5)).front().hold == 5);
    // Blended: part way between frames 3 and 4, both, the later faded in.
    Applied blended = engine.defaults("timeremap", 1);
    blended.params["frame"] = "3.25";
    CHECK(engine.evaluate({blended}, still(0)).size() == 1);
    blended.params["blend"] = "true";
    const Copies both = engine.evaluate({blended}, still(0));
    CHECK(both.size() == 2 && both[0].hold == 2 && both[0].alpha == 1.0 && both[1].hold == 3 && near(both[1].alpha, 0.25));
    blended.params["frame"] = "3";
    CHECK(engine.evaluate({blended}, still(0)).size() == 1);
    // With copies, every copy is held; a later behavior's loop shift does
    // not undo it.
    Applied ring = engine.defaults("circle", 1);
    remap.params["frame"] = "4";
    const Copies copies = engine.evaluate({ring, remap}, still(3));
    CHECK(copies.size() > 1 && copies.front().hold == 3 && copies.back().hold == 3);
    fla::behaviors::Delta delta;
    delta.add(copies.front());
    fla::behaviors::Delta shift;
    shift.frame = 2;
    delta.add(shift);
    CHECK(delta.hold == 3 && !delta.none());
}

TEST(link_to_control_follows_controls_on_a_null)
{
    Engine engine;
    engine.addBuiltIns();
    // Controls on an instance named "rig", as the timeline would find them.
    Moment moment = still(10);
    moment.control = [](const std::string& holder, const std::string& name, int, std::string& kind, std::string& value) {
        if (holder != "rig")
            return false;
        const std::map<std::string, std::pair<std::string, std::string>> controls = {{"Dial", {"angle", "45"}},
            {"Aim", {"point", "30,-20"}}, {"Accent", {"color", "#FF8000"}}, {"Visible", {"checkbox", "false"}},
            {"Level", {"slider", "50"}}};
        const auto found = controls.find(name);
        if (found == controls.end())
            return false;
        kind = found->second.first;
        value = found->second.second;
        return true;
    };
    Applied link = engine.defaults("linkcontrol", 1);
    link.params["target"] = "rig";
    const auto run = [&](const char* control, const char* into) {
        link.params["control"] = control;
        link.params["into"] = into;
        return engine.evaluate({link}, moment).front();
    };
    CHECK(near(run("Dial", "Same").rotation, 45.0));
    const Delta aim = run("Aim", "Same");
    CHECK(near(aim.x, 30.0) && near(aim.y, -20.0));
    CHECK(near(run("Aim", "Move down").y, -20.0));
    const Delta accent = run("Accent", "Same");
    CHECK(accent.tint == 1.0 && accent.tintColor[0] == 0xFF && accent.tintColor[1] == 0x80 && accent.tintColor[2] == 0);
    CHECK(run("Visible", "Same").alpha == 0.0);
    CHECK(near(run("Level", "Size").scaleX, 1.5));
    // Not there: nothing changes.
    CHECK(run("Nothing", "Same").none());
    link.params["target"] = "elsewhere";
    CHECK(run("Dial", "Same").none());
    // A control on its own does nothing to the instance holding it.
    CHECK(engine.evaluate({engine.defaults("anglecontrol", 1)}, moment).front().none());
}

TEST(audio_spectrum_finds_a_tone_and_draws_its_wave)
{
    // One second of 440 Hz then one of 4 kHz, at 24 frames a second.
    const int rate = 48000;
    std::vector<float> stereo;
    for (int i = 0; i < rate * 2; ++i)
    {
        const double hz = i < rate ? 440.0 : 4000.0;
        const float s = static_cast<float>(0.5 * std::sin(2.0 * 3.14159265358979 * hz * i / rate));
        stereo.push_back(s);
        stereo.push_back(s);
    }
    const fla::audio::Analysis analysis = fla::audio::analyze(stereo, rate, 24.0, 48, 32, 64);
    CHECK(analysis.frames == 48 && analysis.spectrum.size() == 48u * 32u && analysis.wave.size() == 48u * 64u);
    const auto loudestBand = [&](int frame) {
        std::vector<double> bands, wave;
        analysis.at(frame, bands, wave);
        return static_cast<int>(std::max_element(bands.begin(), bands.end()) - bands.begin());
    };
    // 440 Hz is a third of the way up from 40 Hz to 16 kHz; 4 kHz three
    // quarters.
    const int low = loudestBand(10);
    const int high = loudestBand(36);
    CHECK(low >= 11 && low <= 14);
    CHECK(high >= 23 && high <= 26);
    std::vector<double> bands, wave;
    CHECK(analysis.at(10, bands, wave) && bands[static_cast<size_t>(low)] > 0.95);
    // A frame of 440 Hz holds over 18 cycles: the wave swings to both
    // sides, as loud as the loudest sample.
    CHECK(*std::max_element(wave.begin(), wave.end()) > 0.9 && *std::min_element(wave.begin(), wave.end()) < -0.9);
    CHECK(!analysis.at(48, bands, wave) && !analysis.at(-1, bands, wave));
    // Silence analyzes as nothing.
    const fla::audio::Analysis quiet = fla::audio::analyze(std::vector<float>(9600, 0.0f), rate, 24.0, 2);
    CHECK(quiet.at(0, bands, wave) && *std::max_element(bands.begin(), bands.end()) == 0.0);
}

TEST(recorded_motion_moves_by_the_keys_recorded)
{
    Engine engine;
    engine.addBuiltIns();
    // As Motion Sketch writes it: how far from the press, a key a frame.
    Applied recorded = engine.defaults("recorded", 1);
    recorded.params["dx"] = "@0=0.00;1=10.00;2=30.00";
    recorded.params["dy"] = "@0=0.00;1=-5.00;2=-20.00";
    const Copies at0 = engine.evaluate({recorded}, still(0));
    CHECK(near(at0.front().x, 0.0) && near(at0.front().y, 0.0));
    const Copies at2 = engine.evaluate({recorded}, still(2));
    CHECK(near(at2.front().x, 30.0) && near(at2.front().y, -20.0));
}

TEST(shape_operators_dash_and_taper_strokes)
{
    using fla::shapeops::Line;
    Line line;
    line.points = {fla::Point(0, 0), fla::Point(100, 0)};
    // Dashes of 20 with gaps of 10: four whole dashes and a short one.
    Applied dashes = fla::shapeops::defaults("dashes", 1);
    std::vector<Line> out = fla::shapeops::apply({line}, true, {dashes}, 0, 24.0);
    CHECK(out.size() == 4);
    CHECK(near(out[0].points.front().x, 0.0) && near(out[0].points.back().x, 20.0));
    CHECK(near(out[1].points.front().x, 30.0));
    // Sent 5 along: the first dash starts at 5.
    dashes.params["offset"] = "5";
    out = fla::shapeops::apply({line}, true, {dashes}, 0, 24.0);
    CHECK(near(out[0].points.front().x, 5.0) && near(out[0].points.back().x, 25.0));
    // A fill's outline is left whole.
    CHECK(fla::shapeops::apply({line}, false, {dashes}, 0, 24.0).size() == 1);

    // Taper: full width at the start, none at the end.
    Applied taper = fla::shapeops::defaults("taper", 1);
    const fla::shapeops::Taper look = fla::shapeops::taperOf({taper}, 0);
    CHECK(look.on && look.start == 100.0 && look.end == 0.0);
    const std::vector<fla::Point> outline = fla::shapeops::taperedOutline(line, 10.0, look, 0.0);
    CHECK(!outline.empty());
    double startWidth = 0.0;
    double endWidth = 0.0;
    for (const fla::Point& point : outline)
    {
        if (near(point.x, 0.0, 1e-6))
            startWidth = std::max(startWidth, std::fabs(point.y) * 2.0);
        if (near(point.x, 100.0, 1e-6))
            endWidth = std::max(endWidth, std::fabs(point.y) * 2.0);
    }
    CHECK(near(startWidth, 10.0, 1e-6) && near(endWidth, 0.0, 1e-6));
    CHECK(!fla::shapeops::taperOf({}, 0).on);

    // Baked for other apps: a gradient stroke tapered is its outline filled
    // with the gradient, placed as it was.
    fla::SolidStroke stroke(nullptr);
    stroke.weight = 10.0;
    stroke.caps = "square";
    auto* gradient = new fla::LinearGradient(&stroke);
    gradient->entries.push_back({0.0, {255, 0, 0, 255}});
    gradient->entries.push_back({1.0, {0, 0, 255, 255}});
    gradient->transform = fla::Transform(0.061, 0.0, 0.0, 0.061, 50.0, 0.0);
    stroke.fill = gradient;
    Line ring;
    ring.closed = true;
    ring.points = outline;
    std::unique_ptr<fla::Shape> filled(fla::shapeops::bakedFill({ring}, *gradient));
    CHECK(filled && filled->strokesMap.empty() && filled->fillsMap.size() == 1);
    const auto* bakedGradient = dynamic_cast<const fla::LinearGradient*>(filled->getFillStyleByIndex(1));
    CHECK(bakedGradient && bakedGradient->entries.size() == 2 && near(bakedGradient->transform.tx, 50.0) &&
        bakedGradient->entries[1].color[2] == 255);
    CHECK(near(filled->localBounds.width(), 100.0, 1e-6));
    // Dashes: each dash its own line, stroked as the shape's stroke is, its
    // gradient and caps kept.
    std::unique_ptr<fla::Shape> stroked(fla::shapeops::bakedStroke(fla::shapeops::apply({line}, true, {dashes}, 0, 24.0), stroke));
    CHECK(stroked && stroked->fillsMap.empty() && stroked->edges.size() == 4);
    const fla::StrokeStyle* kept = stroked->getStrokeStyleByIndex(1);
    CHECK(kept && kept->weight == 10.0 && kept->caps == "square" && dynamic_cast<const fla::LinearGradient*>(kept->fill));
}

TEST(text_on_a_path_and_wiggly_letters)
{
    namespace ta = fla::textanim;
    // Three letters 10 apart along x, middles on y = 5.
    std::vector<ta::Letter> letters(3);
    for (int i = 0; i < 3; ++i)
    {
        letters[i].index = i;
        letters[i].count = 3;
        letters[i].middleX = 5.0 + 10.0 * i;
        letters[i].middleY = 5.0;
    }
    // A line going straight down from (100, 0), 50 long.
    ta::PathInText path;
    path.length = 50.0;
    path.at = [](double d) { return fla::Point(100.0, d); };
    path.angleAt = [](double) { return 90.0; };
    Applied onPath = ta::defaults("path", 1);
    onPath.params["margin"] = "10";
    std::vector<ta::Change> changes = ta::apply({onPath}, letters, 0, 0, 24.0, &path);
    // The first letter's middle at 10 along, the next at 20, turned down.
    CHECK(near(letters[0].middleX + changes[0].x, 100.0) && near(letters[0].middleY + changes[0].y, 10.0));
    CHECK(near(letters[1].middleY + changes[1].y, 20.0) && near(changes[1].rotation, 90.0));
    // Past the end, not shown; with Wrap, round to the start.
    onPath.params["margin"] = "40";
    changes = ta::apply({onPath}, letters, 0, 0, 24.0, &path);
    CHECK(changes[2].alpha == 0.0 && changes[0].alpha == 1.0);
    onPath.params["wrap"] = "true";
    changes = ta::apply({onPath}, letters, 0, 0, 24.0, &path);
    CHECK(changes[2].alpha == 1.0 && near(letters[2].middleY + changes[2].y, 10.0));
    // No guide: the letters stay put.
    CHECK(ta::apply({onPath}, letters, 0, 0, 24.0, nullptr)[1].none());

    // Vertical text: three letters down a column, 12 apart. They go along
    // the line by their place down it, upright as in the column where the
    // line runs down, turned a quarter less than the line elsewhere.
    std::vector<ta::Letter> column = letters;
    for (int i = 0; i < 3; ++i)
    {
        column[i].vertical = true;
        column[i].middleX = 6.0;
        column[i].middleY = 6.0 + 12.0 * i;
    }
    Applied down = ta::defaults("path", 1);
    changes = ta::apply({down}, column, 0, 0, 24.0, &path);
    CHECK(near(column[1].middleX + changes[1].x, 100.0) && near(column[1].middleY + changes[1].y, 12.0));
    CHECK(near(changes[2].rotation, 0.0) && near(column[2].middleY + changes[2].y, 24.0));
    ta::PathInText across;
    across.length = 100.0;
    across.at = [](double d) { return fla::Point(d, 50.0); };
    across.angleAt = [](double) { return 0.0; };
    changes = ta::apply({down}, column, 0, 0, 24.0, &across);
    CHECK(near(column[2].middleX + changes[2].x, 24.0) && near(column[2].middleY + changes[2].y, 50.0));
    CHECK(near(changes[0].rotation, -90.0));

    // Wiggly: each letter its own way, the same on the same frame, and all
    // alike when wholly together.
    Applied wiggly = ta::defaults("wiggly", 3);
    changes = ta::apply({wiggly}, letters, 7, 0, 24.0);
    CHECK(!changes[0].none() && (changes[0].x != changes[1].x || changes[0].y != changes[1].y));
    CHECK(ta::apply({wiggly}, letters, 7, 0, 24.0)[1].x == changes[1].x);
    wiggly.params["together"] = "100";
    changes = ta::apply({wiggly}, letters, 7, 0, 24.0);
    CHECK(near(changes[0].x, changes[2].x) && near(changes[0].rotation, changes[1].rotation));
}

TEST(adjustment_effects_color_generate_distort_and_wipe)
{
    namespace comp = fla::compositing;
    // A 20 by 10 picture, a mid-gray left half and a clear right half.
    std::vector<uint32_t> image(200, 0u);
    for (int y = 0; y < 10; ++y)
        for (int x = 0; x < 10; ++x)
            image[static_cast<size_t>(y) * 20 + x] = 0xFF808080u;
    const auto run = [&](const char* id, std::map<std::string, std::string> params) {
        Applied effect = comp::defaults(id, 1);
        for (const auto& [name, value] : params)
            effect.params[name] = value;
        std::vector<uint32_t> out = image;
        comp::apply(out.data(), 20, 10, {effect}, 0, 1.0, nullptr, 24.0);
        return out;
    };
    // Every effect is listed, with its settings.
    CHECK(comp::find("glow") && comp::find("dissolve") && comp::find("fractalnoise") && comp::find("levels"));
    // Fill: the gray goes red, the clear stays clear.
    std::vector<uint32_t> out = run("fill", {{"color", "#FF0000"}});
    CHECK(out[0] == 0xFFFF0000u && out[15] == 0u);
    // Levels: white pulled down to the gray makes it white.
    out = run("levels", {{"inWhite", "128"}});
    CHECK(((out[0] >> 16) & 0xFF) == 255);
    // A ramp, replacing: black at the left edge, white at the right.
    out = run("ramp", {});
    CHECK((out[0] & 0xFF) < 20 && (out[19] & 0xFF) > 235 && (out[19] >> 24) == 255);
    // Wipes: nothing left at 100, all of it at 0.
    CHECK(run("linearwipe", {{"completion", "100"}})[0] == 0u);
    CHECK(run("linearwipe", {{"completion", "0"}})[0] == image[0]);
    CHECK(run("dissolve", {{"completion", "100"}})[5] == 0u);
    // Vignette: the corners darken, the clear part of the stage too (as
    // black laid over it), and the middle stays.
    out = run("vignette", {{"darkness", "100"}, {"size", "0"}, {"softness", "1"}});
    CHECK((out[0] >> 24) == 255 && (out[0] & 0xFF) < 10);
    CHECK((out[19] >> 24) > 200 && (out[19] & 0xFFFFFF) == 0u);
    // Fractal noise the same twice, and changing with the seed.
    CHECK(run("fractalnoise", {}) == run("fractalnoise", {}));
    CHECK(run("fractalnoise", {{"seed", "2"}}) != run("fractalnoise", {}));
    // Displacement Map with no map: nothing moves.
    CHECK(run("displace", {{"layer", "Nowhere"}}) == image);
    CHECK(comp::find("comicPrint"));
    CHECK(run("comicPrint", {{"amount", "0"}}) == image);
    image[0] = 0x80404040u;
    out = run("comicPrint", {{"amount", "100"}});
    CHECK(out != image && out == run("comicPrint", {{"amount", "100"}}));
    CHECK(out != run("comicPrint", {{"amount", "100"}, {"angle", "45"}}));
    CHECK(out[15] == 0 && (out[0] >> 24) == 128);
    for (int shift : {0, 8, 16})
        CHECK(((out[0] >> shift) & 255) <= 128);
    CHECK(comp::effects::layersNeeded({comp::defaults("displace", 1)}, 0).empty());
}

TEST(adjustment_large_uniform_blend_matches_full_coverage)
{
    namespace comp = fla::compositing;
    constexpr int side = 512;
    std::vector<uint32_t> image(side * side);
    for (size_t i = 0; i < image.size(); ++i)
    {
        const uint32_t a = (i >> 8) & 255;
        const uint32_t c = (i & 255) * a / 255;
        image[i] = (a << 24) | (c << 16) | ((a - c) << 8) | (c / 2);
    }
    const std::vector<uint8_t> coverage(image.size(), 255);
    for (const char* id : {"comicPrint", "linearwipe"})
    {
        Applied effect = comp::defaults(id, 1);
        effect.params["register"] = "1.5";
        effect.params["completion"] = "50";
        effect.params["amount"] = "14";
        auto uniform = image, masked = image;
        comp::apply(uniform.data(), side, side, {effect}, 0, 1.0, nullptr, 24.0);
        comp::apply(masked.data(), side, side, {effect}, 0, 1.0, coverage.data(), 24.0);
        CHECK(uniform != image);
        CHECK(uniform == masked);
    }
}

TEST(mask_edges_and_layer_modes)
{
    namespace comp = fla::compositing;
    fla::Layer layer(nullptr);
    CHECK(comp::maskEdgeOf(layer).plain() && comp::layerModeOf(layer) == comp::LayerMode::Normal);
    comp::MaskEdge edge;
    edge.feather = 12.0;
    edge.expand = -3.0;
    edge.invert = true;
    layer.extraAttributes = comp::withMaskEdge(layer, edge);
    const comp::MaskEdge read = comp::maskEdgeOf(layer);
    CHECK(read.feather == 12.0 && read.expand == -3.0 && read.invert);
    layer.extraAttributes = comp::withMaskEdge(layer, comp::MaskEdge());
    CHECK(layer.extraAttributes.empty());
    layer.extraAttributes = comp::withLayerMode(layer, comp::LayerMode::Silhouette);
    CHECK(comp::layerModeOf(layer) == comp::LayerMode::Silhouette);

    // A 21 by 21 square mask, 7 wide in the middle.
    std::vector<uint8_t> mask(21 * 21, 0);
    for (int y = 7; y < 14; ++y)
        for (int x = 7; x < 14; ++x)
            mask[static_cast<size_t>(y) * 21 + x] = 255;
    // Grown by 2: covers from 5 to 15 along the middle row.
    std::vector<uint8_t> grown = mask;
    comp::MaskEdge grow;
    grow.expand = 2.0;
    comp::shapeMask(grown, 21, 21, grow, 1.0);
    CHECK(grown[10 * 21 + 5] == 255 && grown[10 * 21 + 4] == 0 && grown[10 * 21 + 15] == 255);
    // Shrunk by 2: from 9 to 11.
    std::vector<uint8_t> shrunk = mask;
    comp::MaskEdge shrink;
    shrink.expand = -2.0;
    comp::shapeMask(shrunk, 21, 21, shrink, 1.0);
    CHECK(shrunk[10 * 21 + 9] == 255 && shrunk[10 * 21 + 8] == 0);
    // Feathered: the edge between in and out; inverted, the outside in.
    std::vector<uint8_t> soft = mask;
    comp::MaskEdge feather;
    feather.feather = 4.0;
    comp::shapeMask(soft, 21, 21, feather, 1.0);
    CHECK(soft[10 * 21 + 7] > 0 && soft[10 * 21 + 7] < 255 && soft[10 * 21 + 10] > soft[10 * 21 + 7] &&
        soft[10 * 21 + 5] < soft[10 * 21 + 7]);
    std::vector<uint8_t> inside = mask;
    comp::MaskEdge flip;
    flip.invert = true;
    comp::shapeMask(inside, 21, 21, flip, 1.0);
    CHECK(inside[0] == 255 && inside[10 * 21 + 10] == 0);
}

TEST(mask_variable_feather_and_several_masks)
{
    namespace comp = fla::compositing;
    // An object's own feather, in place of the layer's; blended through a
    // tween toward the next keyframe's.
    fla::Shape soft(nullptr);
    fla::Shape plain(nullptr);
    CHECK(comp::elementFeatherOf(plain, 3.0) == 3.0);
    soft.extraAttributes = comp::withElementFeather(soft, 20.0);
    CHECK(comp::elementFeatherOf(soft, 3.0) == 20.0);
    CHECK(near(comp::blendedFeather(soft, &plain, 0.25, 4.0), 16.0));
    CHECK(comp::blendedFeather(soft, nullptr, 0.5, 4.0) == 20.0);
    soft.extraAttributes = comp::withElementFeather(soft, -1.0);
    CHECK(soft.extraAttributes.empty());

    // Other masks by name, in any order; names with a semicolon or a
    // percent sign come back whole.
    fla::Layer layer(nullptr);
    CHECK(comp::moreMasksOf(layer).empty());
    std::vector<comp::MoreMask> masks(3);
    masks[0].layer = "Spot; light";
    masks[1].mode = comp::MaskCombine::Subtract;
    masks[1].layer = "50% hole";
    masks[2].mode = comp::MaskCombine::Intersect;
    masks[2].layer = "Window";
    layer.extraAttributes = comp::withMoreMasks(layer, masks);
    CHECK(comp::moreMasksOf(layer) == masks);
    layer.extraAttributes = comp::withMoreMasks(layer, {});
    CHECK(layer.extraAttributes.empty());

    // Four pixels: own mask on the first two, an Add mask on the third, a
    // Subtract mask on the second, an Intersect mask on all but the third.
    std::vector<uint8_t> own = {255, 255, 0, 0};
    const std::vector<uint8_t> add = {0, 0, 255, 0};
    const std::vector<uint8_t> cut = {0, 255, 0, 0};
    const std::vector<uint8_t> overlap = {255, 255, 0, 255};
    comp::combineMasks(own, {{comp::MaskCombine::Subtract, &cut}, {comp::MaskCombine::Intersect, &overlap},
                                {comp::MaskCombine::Add, &add}});
    // Added before it is overlapped: the third is lost to the Intersect mask.
    CHECK(own == std::vector<uint8_t>({255, 0, 0, 0}));
    // Soft masks by degrees: half cut out leaves half.
    std::vector<uint8_t> half = {255};
    const std::vector<uint8_t> halfCut = {128};
    comp::combineMasks(half, {{comp::MaskCombine::Subtract, &halfCut}});
    CHECK(half[0] == 127);
}

TEST(shape_operators_twist_and_merge)
{
    using fla::shapeops::Line;
    Line square;
    square.closed = true;
    square.points = {fla::Point(0, 0), fla::Point(100, 0), fla::Point(100, 100), fla::Point(0, 100)};
    Applied twist = fla::shapeops::defaults("twist", 1);
    const std::vector<Line> out = fla::shapeops::apply({square}, false, {twist}, 0, 24.0);
    CHECK(out.size() == 1 && out.front().points.size() > 4);
    // The corners, at the far edge, stay put; points nearer the middle turn.
    bool corner = false;
    for (const fla::Point& point : out.front().points)
        corner = corner || (near(point.x, 100.0, 1e-6) && near(point.y, 100.0, 1e-6));
    CHECK(corner);
    CHECK(fla::shapeops::mergeOf({}, 0).empty());
    Applied merge = fla::shapeops::defaults("merge", 1);
    CHECK(fla::shapeops::mergeOf({merge}, 0) == "Add");
    merge.params["mode"] = "Exclude";
    CHECK(fla::shapeops::mergeOf({merge}, 0) == "Exclude");
    // Geometry alone, merging leaves the lines as they are.
    CHECK(fla::shapeops::apply({square}, false, {merge}, 0, 24.0).front().points.size() == 4);
}

TEST(letter_flips_source_text_and_presets)
{
    namespace ta = fla::textanim;
    std::vector<ta::Letter> letters(3);
    for (int i = 0; i < 3; ++i)
    {
        letters[i].index = i;
        letters[i].count = 3;
    }
    // Flip In: at the start the letters are turned edge-on; once in, flat.
    Applied flip = ta::defaults("flipin", 1);
    CHECK(near(ta::apply({flip}, letters, 0, 0, 24.0)[0].turnX, 90.0));
    CHECK(near(ta::apply({flip}, letters, 48, 0, 24.0)[2].turnX, 0.0));
    flip.params["axis"] = "Swing";
    CHECK(near(ta::apply({flip}, letters, 0, 0, 24.0)[0].turnY, 90.0));
    // Animate Letters turns them in depth too.
    Applied range = ta::defaults("range", 1);
    range.params["turnX"] = "30";
    range.params["moveY"] = "0";
    CHECK(near(ta::apply({range}, letters, 0, 0, 24.0)[1].turnX, 30.0));
    // Source Text: the words keyed for each frame, held between keys.
    Applied source = ta::defaults("sourcetext", 1);
    source.params["text"] = "@0=Three;24=Two;48=One";
    std::string words;
    CHECK(ta::sourceTextOf({source}, 30, words) && words == "Two");
    CHECK(ta::sourceTextOf({source}, 60, words) && words == "One");
    CHECK(!ta::sourceTextOf({range}, 0, words));
    // The presets are made of animators there are.
    CHECK(ta::presets().size() >= 10);
    for (const ta::Preset& preset : ta::presets())
        for (const Applied& animator : preset.animators)
            CHECK(ta::find(animator.type) != nullptr);
}

TEST(layer_echo_and_posterize_time)
{
    namespace mb = fla::motionblur;
    fla::Layer layer(nullptr);
    CHECK(!mb::layerTimeOf(layer).any());
    mb::LayerTime time;
    time.echoes = 4;
    time.interval = 3;
    time.decay = 0.5;
    time.posterize = 2;
    layer.extraAttributes = mb::withLayerTime(layer, time);
    const mb::LayerTime read = mb::layerTimeOf(layer);
    CHECK(read.echoes == 4 && read.interval == 3 && near(read.decay, 0.5) && read.posterize == 2);
    // On twos: frames 0 and 1 show 0, 2 and 3 show 2.
    CHECK(mb::posterized(read, 1) == 0 && mb::posterized(read, 3) == 2 && mb::posterized(read, 4) == 4);
    layer.extraAttributes = mb::withLayerTime(layer, mb::LayerTime());
    CHECK(layer.extraAttributes.empty());
}

TEST(time_remap_frame_shown_shaped_as_a_curve)
{
    Applied remap;
    remap.type = "timeremap";
    remap.setKey("frame", 0, "1");
    remap.setKey("frame", 20, "21");
    // A straight line without handles, as before.
    CHECK(remap.valueAt("frame", 10, "") == "11");
    std::vector<fla::motion::PropertyKey> curve = remap.curve("frame");
    CHECK(curve.size() == 2 && curve[0].time == 0.0 && curve[1].value == 21.0);
    // Eased out of the first key and into the last: slow, fast, slow.
    curve[0].nextTime = 10.0;
    curve[0].nextValue = 1.0;
    curve[1].previousTime = -10.0;
    curve[1].previousValue = 21.0;
    remap.setCurve("frame", curve);
    CHECK(remap.keyed("frame"));
    const double early = std::stod(remap.valueAt("frame", 2, ""));
    CHECK(early > 1.0 && early < 2.5);
    CHECK(near(std::stod(remap.valueAt("frame", 10, "")), 11.0, 1e-6));
    // The keys read as plain values; the handles come back as set.
    const auto keys = remap.keys("frame");
    CHECK(keys.size() == 2 && keys[0].second == "1" && keys[1].second == "21");
    const std::vector<fla::motion::PropertyKey> again = remap.curve("frame");
    CHECK(again.size() == 2 && near(again[0].nextTime, 10.0) && near(again[1].previousTime, -10.0));
    // Keying a value keeps the curve's handles on every key.
    remap.setKey("frame", 20, "31");
    CHECK(near(remap.curve("frame")[1].previousTime, -10.0) && near(remap.curve("frame")[1].previousValue, 31.0));
    // Kept through the instance's attribute.
    const std::vector<Applied> back = decode(encode({remap}));
    CHECK(back.size() == 1 && back[0].params == remap.params);
    // Taking the keys away leaves the value.
    remap.removeKey("frame", 0, "5");
    remap.removeKey("frame", 20, "5");
    CHECK(!remap.keyed("frame") && remap.valueAt("frame", 3, "") == "5");
}

TEST(animation_layers_and_two_point_constraint_follow_keyed_sources)
{
    Engine engine;
    engine.addBuiltIns();
    Moment moment = still(10, 0, 20);
    moment.keyed = Keyed();
    moment.other = [](const std::string& name, int frame, Keyed& keyed) {
        keyed = Keyed();
        if (name == "start")
            return true;
        if (name != "end")
            return false;
        keyed.y = 10 * frame;
        keyed.rotation = 3 * frame;
        return true;
    };
    auto layer = engine.defaults("animationlayer", 0);
    layer.params["target"] = "end";
    layer.params["weight"] = "50";
    layer.params["offset"] = "2";
    auto mixed = one(engine, {layer, layer}, moment);
    CHECK(near(mixed.y, 80) && near(mixed.rotation, 24));
    auto timed = layer;
    timed.params["clipStart"] = "6";
    timed.params["clipLength"] = "8";
    CHECK(near(one(engine, {timed}, moment).y, 15));
    timed.params["fade"] = "4";
    CHECK(near(one(engine, {timed}, moment).y, 7.5));
    timed.params["clipLength"] = "5";
    CHECK(one(engine, {timed}, moment).none());
    timed.params["clipStart"] = "12";
    CHECK(one(engine, {timed}, moment).none());
    auto solo = layer;
    solo.params["solo"] = "true";
    CHECK(near(one(engine, {layer, solo}, moment).y, 40));
    CHECK(near(one(engine, {solo, solo}, moment).y, 80));
    solo.enabled = false;
    CHECK(near(one(engine, {solo, layer}, moment).y, 40));
    layer.params["mix"] = "Replace";
    mixed = one(engine, {layer, layer}, moment);
    CHECK(near(mixed.y, 60) && near(mixed.rotation, 18));
    auto constraint = engine.defaults("twopoint", 0);
    constraint.params["a"] = "start";
    constraint.params["b"] = "end";
    constraint.params["length"] = "50";
    auto placed = one(engine, {constraint}, moment);
    CHECK(near(placed.y, 50) && near(placed.rotation, 90) && near(placed.scaleX, 2));
    constraint.params["a"] = "missing";
    CHECK(one(engine, {constraint}, moment).none());
}

TEST(motion_links_follow_numeric_channels_with_fallback_and_cycle_detection)
{
    fla::Timeline timeline(nullptr);
    auto* layer = new fla::Layer(&timeline);
    timeline.layers.push_back(layer);
    layer->name = "Level & gain";
    auto* frame = new fla::Frame(layer);
    layer->frames.push_back(frame);
    frame->duration = 25;
    auto* obj = new fla::SymbolInstance(frame);
    frame->elements.push_back(obj);
    obj->name = "test";
    obj->libraryItemName = "Art";
    Applied driver;
    driver.type = "spin";
    driver.setKey("speed", 0, "0");
    driver.setKey("speed", 10, "100");
    obj->extraAttributes = withBehaviors(*obj, {driver});
    fla::links::Source source{layer->name, "phoenixBehaviors", "spin", "speed", 0, 2, 1, 2};
    Applied effect;
    effect.type = "opacity";
    effect.params["amount"] = "42";
    effect.params["@link.amount"] = source.encode();
    const auto stored = decode(encode({effect}));
    std::string error;
    auto linked = fla::links::resolve(*obj, stored, 5, &error);
    CHECK(error.empty() && near(linked.front().number("amount", 0), 61));
    CHECK(stored.front().params.at("amount") == "42");
    CHECK(!fla::links::sources(timeline, 5).empty());
    driver.params["@link.speed"] = source.encode();
    obj->extraAttributes = withBehaviors(*obj, {driver});
    linked = fla::links::resolve(*obj, stored, 5, &error);
    CHECK(error.find("Cycle") != std::string::npos && linked.front().number("amount", 0) == 42);
    layer->name = "renamed";
    linked = fla::links::resolve(*obj, stored, 5, &error);
    CHECK(error.find("Missing layer") != std::string::npos && linked.front().number("amount", 0) == 42);
}

TEST(behaviors_solo_leaves_out_the_rest_across_groups)
{
    Engine engine;
    engine.addBuiltIns();
    Applied slow = engine.defaults("spin", 1);
    slow.params["speed"] = "90";
    Applied fast = slow;
    fast.params["speed"] = "180";
    fast.params["@group"] = "Fast";
    CHECK(near(one(engine, {slow, fast}, still(24)).rotation, 270));
    setSolo(fast, true);
    CHECK(near(one(engine, {slow, fast}, still(24)).rotation, 180));
    Applied both = slow;
    setSolo(both, true);
    CHECK(near(one(engine, {both, fast}, still(24)).rotation, 270));
    // Muted or turned off, a solo counts for nothing.
    fast.params["@mute"] = "1";
    CHECK(near(one(engine, {slow, fast}, still(24)).rotation, 90));
    fast.params["@mute"] = "0";
    fast.enabled = false;
    CHECK(near(one(engine, {slow, fast}, still(24)).rotation, 90));
    fast.enabled = true;
    // Waiting for its label, it still leaves the others out.
    fla::Timeline timeline(nullptr);
    auto* layer = new fla::Layer(&timeline);
    timeline.layers.push_back(layer);
    auto* frame = new fla::Frame(layer);
    layer->frames.push_back(frame);
    frame->duration = 50;
    auto* obj = new fla::SymbolInstance(frame);
    frame->elements.push_back(obj);
    fast.params["@trigger"] = "Never";
    obj->extraAttributes = withBehaviors(*obj, {slow, fast});
    CHECK(evaluateOn(engine, *obj, obj->transform, 24, 24).front().none());
    setSolo(fast, false);
    CHECK(!fast.params.count("@solo"));
    obj->extraAttributes = withBehaviors(*obj, {slow, fast});
    CHECK(near(evaluateOn(engine, *obj, obj->transform, 24, 24).front().rotation, 90));
}

TEST(behaviors_channel_masks_keep_what_came_before)
{
    Engine engine;
    engine.addBuiltIns();
    std::string error;
    CHECK(engine.add("all", "behavior({ name: 'All', evaluate: function () { return { x: 10, y: 20, rotation: 30, "
                            "scale: 2, alpha: 0.5, frame: 4, color: '#ff0000', tint: 1 }; } });", "all.js", false, error));
    Applied all;
    all.type = "all";
    const auto run = [&](const Applied& entry) { return one(engine, {all, entry}, still(0)); };
    CHECK(near(run(all).x, 20) && near(run(all).scaleX, 4) && run(all).frame == 8);
    Applied masked = all;
    for (const Channel& channel : channels())
        setAffects(masked, channel.id, false);
    const Delta first = one(engine, {all}, still(0));
    for (const char* blend : {"add", "replace"})
    {
        masked.params["@blend"] = blend;
        const Delta now = run(masked);
        CHECK(near(now.x, first.x) && near(now.y, first.y) && near(now.rotation, first.rotation));
        CHECK(near(now.scaleX, first.scaleX) && near(now.alpha, first.alpha) && now.frame == first.frame);
    }
    CHECK(one(engine, {masked}, still(0)).none());
    // One channel back at a time, and saved with the rest.
    masked.params["@blend"] = "add";
    setAffects(masked, "rotation", true);
    masked = decode(encode({masked})).front();
    CHECK(affects(masked, "rotation") && !affects(masked, "position"));
    CHECK(near(run(masked).rotation, 60) && near(run(masked).x, 10) && near(run(masked).scaleX, 2));
    for (const Channel& channel : channels())
        setAffects(masked, channel.id, true);
    CHECK(!masked.params.count("@off"));
}

TEST(motion_behavior_mixer_and_label_triggers)
{
    Engine engine;
    engine.addBuiltIns();
    Applied spin = engine.defaults("spin", 1);
    Applied second = spin;
    second.params["speed"] = "180";
    second.params["@weight"] = "50";
    CHECK(near(one(engine, {spin, second}, still(24)).rotation, 180));
    second.params["@blend"] = "replace";
    CHECK(near(one(engine, {spin, second}, still(24)).rotation, 135));
    second.params["@mute"] = "1";
    CHECK(near(one(engine, {spin, second}, still(24)).rotation, 90));
    second.params["@mute"] = "0";
    second.params["@first"] = "23";
    second.params["@fade"] = "4";
    CHECK(near(one(engine, {second}, still(24)).rotation, 45));
    CHECK(one(engine, {second}, still(15)).none());
    fla::Timeline timeline(nullptr);
    auto* layer = new fla::Layer(&timeline);
    timeline.layers.push_back(layer);
    auto* frame = new fla::Frame(layer);
    layer->frames.push_back(frame);
    frame->duration = 100;
    auto* obj = new fla::SymbolInstance(frame);
    frame->elements.push_back(obj);
    spin.params["@trigger"] = "Beat";
    spin.params["@duration"] = "25";
    obj->extraAttributes = withBehaviors(*obj, {spin});
    auto* guide = new fla::Layer(&timeline);
    timeline.layers.push_back(guide);
    for (int at : {5, 40})
    {
        auto* label = new fla::Frame(guide);
        label->index = at;
        label->name = "Beat";
        guide->frames.push_back(label);
    }
    for (int at : {4, 30, 39, 40, 65})
        CHECK(evaluateOn(engine, *obj, obj->transform, at, 24).front().none());
    for (int at : {29, 64})
        CHECK(near(evaluateOn(engine, *obj, obj->transform, at, 24).front().rotation, 90));
}

TEST(motion_cloners_fields_inertia_and_particles_are_seekable)
{
    Engine engine;
    engine.addBuiltIns();
    for (auto id : {"phyllotaxis", "spatialfield", "ballistic", "inertia", "particles", "barchart", "beatpulse"})
        CHECK(engine.find(id));
    auto spiral = engine.defaults("phyllotaxis", 1);
    spiral.params["drawings"] = "3";
    auto field = engine.defaults("spatialfield", 1);
    auto copies = engine.evaluate({spiral, field}, still(10));
    CHECK(copies.size() == 36 && copies.front().hold == 0 && copies.back().hold == 2);
    CHECK(near(copies.front().y, -45) && copies.front().scaleX > copies.back().scaleX);
    auto motion = engine.defaults("ballistic", 1);
    motion.params["floor"] = "100";
    motion.params["vy"] = "0";
    motion.params["g"] = "200";
    auto impact = one(engine, {motion}, still(24));
    CHECK(near(impact.y, 100) && impact.scaleX > 1 && near(impact.scaleY * impact.scaleX, 1));
    CHECK(one(engine, {motion}, still(30)).y < 100);
    CHECK(near(one(engine, {motion}, still(2000)).y, 100));
    auto moment = still(6);
    moment.keyedAt = [](int at, Keyed& value) { value.x = std::min(at, 3) * 10; return true; };
    CHECK(std::abs(one(engine, {engine.defaults("inertia", 1)}, moment).rotation) > 1);
    auto sparks = engine.defaults("particles", 3);
    sparks.params["warm"] = "1";
    sparks.params["emitter"] = "Ring";
    sparks.params["width"] = sparks.params["height"] = "100";
    sparks.params["colorize"] = "true";
    sparks.params["drag"] = "1";
    sparks.params["drawings"] = "3";
    const auto atStart = engine.evaluate({sparks}, still(0));
    CHECK(atStart.size() == 21 && near(std::hypot(atStart.back().x, atStart.back().y), 50));
    CHECK(atStart.front().tint == 1 && atStart.front().hold >= 0);
    engine.evaluate({sparks}, still(120));
    CHECK(near(engine.evaluate({sparks}, still(0)).front().x, atStart.front().x));
}

namespace {

/// A line across from \a a to \a b, drawn as a stroke on a keyframe.
void drawLine(fla::Frame& frame, fla::Point a, fla::Point b)
{
    auto* shape = new fla::Shape(&frame);
    auto* edge = new fla::Edge(shape);
    edge->strokeStyle = 1;
    auto* path = new fla::Path(edge);
    auto* move = new fla::PathSegment(fla::PathSegment::Command::Move, {a}, path);
    auto* line = new fla::PathSegment(fla::PathSegment::Command::Line, {b}, path);
    path->segments = {move, line};
    edge->paths.push_back(path);
    shape->edges.push_back(edge);
    frame.elements.push_back(shape);
}

fla::Frame* spanOf(fla::Layer& layer, int index, int duration)
{
    auto* frame = new fla::Frame(&layer);
    frame->index = index;
    frame->duration = duration;
    layer.frames.push_back(frame);
    return frame;
}

} // namespace

TEST(physics_throws_bounce_rest_and_ride_moving_lines)
{
    using namespace fla::physics;
    const Lines floor = {{fla::Point(-1000, 100), fla::Point(1000, 100)}};
    const auto still = [&](int) { return &floor; };
    Throw ball;
    ball.radius = 10.0;
    ball.gravity = 800.0;
    ball.bounce = 0.5;
    // Falls as a throw does until it touches, then never goes through.
    CHECK(near(thrown(ball, 6, 24.0, still).y, 0.5 * 800.0 * 0.25 * 0.25, 1e-6));
    double highest = 1000.0;
    for (int f = 0; f <= 240; ++f)
    {
        const Thrown now = thrown(ball, f, 24.0, still);
        CHECK(now.y <= 90.0 + 1e-6);
        if (f > 12 && f < 24)
            highest = std::min(highest, now.y);
    }
    // Half its speed back is a quarter of its height: 90 down, 22.5 up.
    CHECK(near(highest, 90.0 - 22.5, 3.0));
    const Thrown rest = thrown(ball, 240, 24.0, still);
    CHECK(near(rest.y, 90.0, 0.01) && near(rest.vy, 0.0, 0.01) && rest.hits >= 2);
    // Very fast at a thin line: still stopped by it.
    Throw fast = ball;
    fast.vy = 5000.0;
    CHECK(thrown(fast, 24, 24.0, still).y <= 90.0 + 1e-6);
    // Rolling, a ball turns by as far as it goes once it has grip.
    Throw roll = ball;
    roll.y = 90.0;
    roll.vx = 100.0;
    roll.friction = 1.0;
    const Thrown a = thrown(roll, 48, 24.0, still);
    const Thrown b = thrown(roll, 72, 24.0, still);
    CHECK(b.x > a.x && near((b.rotation - a.rotation) * 3.14159265 / 180.0 * 10.0, b.x - a.x, 0.5));
    // A lift carries it up, and a belt moving along drags it with it.
    std::vector<Lines> lift;
    for (int f = 0; f <= 48; ++f)
        lift.push_back({{fla::Point(-1000 + f * 2.0, 100.0 - f), fla::Point(1000 + f * 2.0, 100.0 - f)}});
    Throw box = ball;
    box.y = 90.0;
    box.roll = false;
    box.friction = 1.0;
    const Thrown carried = thrown(box, 48, 24.0, [&](int f) { return &lift[static_cast<size_t>(f)]; });
    CHECK(near(carried.y, 90.0 - 48.0, 1.0) && carried.x > 80.0);
    // Nothing to hit: it falls on.
    CHECK(thrown(ball, 48, 24.0, nullptr).y > 1000.0);
}

TEST(physics_chains_hang_swing_and_keep_their_limits)
{
    using namespace fla::physics;
    Chain chain;
    chain.links = 6;
    chain.length = 20.0;
    std::vector<ChainFrame> frames(1);
    const std::vector<fla::Point> hanging = chained(chain, frames, 24.0);
    CHECK(hanging.size() == 7 && near(hanging.back().y, 120.0, 0.01) && near(hanging.back().x, 0.0, 0.01));
    // Moved across, the tip lags; long after, it hangs again.
    for (int f = 1; f <= 6; ++f)
        frames.push_back({f * 20.0, 0.0});
    const std::vector<fla::Point> swinging = chained(chain, frames, 24.0);
    CHECK(swinging.back().x < 115.0 && near(swinging.front().x, 120.0));
    for (size_t i = 1; i < swinging.size(); ++i)
        CHECK(near(std::hypot(swinging[i].x - swinging[i - 1].x, swinging[i].y - swinging[i - 1].y), 20.0, 1e-6));
    for (int f = 0; f < 240; ++f)
        frames.push_back({120.0, 0.0});
    CHECK(near(chained(chain, frames, 24.0).back().x, 120.0, 3.0));
    // Held out sideways, no joint bends further than its limit.
    chain.rooted = true;
    chain.direction = 0.0;
    chain.rootLimit = 5.0;
    chain.tipLimit = 15.0;
    const std::vector<fla::Point> stiff = chained(chain, {ChainFrame()}, 24.0);
    double last = 0.0;
    for (size_t i = 1; i < stiff.size(); ++i)
    {
        const double angle = std::atan2(stiff[i].y - stiff[i - 1].y, stiff[i].x - stiff[i - 1].x) * 180.0 / 3.14159265358979;
        CHECK(std::fabs(angle - last) <= 5.0 + 2.0 * (i - 1) + 0.01);
        last = angle;
    }
    CHECK(last > 30.0);
    // Held at both ends it reaches from one to the other.
    ChainFrame held;
    held.held = true;
    held.endX = 80.0;
    const std::vector<fla::Point> bridge = chained(Chain{6, 20.0}, {held}, 24.0);
    CHECK(near(bridge.back().x, 80.0) && near(bridge.back().y, 0.0) && bridge[3].y > 30.0);
}

TEST(behaviors_collide_with_a_layer_that_moves)
{
    Engine engine;
    engine.addBuiltIns();
    fla::Timeline timeline(nullptr);
    auto* hill = new fla::Layer(&timeline);
    hill->name = "Hill";
    drawLine(*spanOf(*hill, 0, 200), fla::Point(-500, 100), fla::Point(500, 100));
    auto* balls = new fla::Layer(&timeline);
    balls->name = "Ball";
    fla::Frame* span = spanOf(*balls, 0, 200);
    auto* ball = new fla::SymbolInstance(span);
    ball->libraryItemName = "Ball";
    span->elements.push_back(ball);
    timeline.layers = {hill, balls};
    Applied collide = engine.defaults("collide", 1);
    collide.params["layer"] = "Hill";
    collide.params["speed"] = "0";
    collide.params["radius"] = "10";
    ball->extraAttributes = withBehaviors(*ball, {collide});
    std::string error;
    const Copies resting = evaluateOn(engine, *ball, fla::Transform(), 150, 24.0, &error);
    CHECK(error.empty() && resting.size() == 1 && near(resting.front().y, 90.0, 0.05));
    // The same whichever frame was asked for before.
    evaluateOn(engine, *ball, fla::Transform(), 20, 24.0);
    CHECK(near(evaluateOn(engine, *ball, fla::Transform(), 150, 24.0).front().y, resting.front().y));
    // The lines of a symbol the layer places, moved by a behavior of its own.
    fla::Symbol platform(nullptr);
    platform.timelines.push_back(new fla::Timeline(&platform));
    auto* inside = new fla::Layer(platform.timelines.front());
    platform.timelines.front()->layers.push_back(inside);
    drawLine(*spanOf(*inside, 0, 1), fla::Point(-200, 0), fla::Point(200, 0));
    fla::Frame* place = hill->frames.front();
    for (fla::Element* element : place->elements)
        delete element;
    place->elements.clear();
    auto* lift = new fla::SymbolInstance(place);
    lift->symbol = &platform;
    lift->libraryItemName = "Platform";
    lift->transform.ty = 100.0;
    place->elements.push_back(lift);
    CHECK(near(evaluateOn(engine, *ball, fla::Transform(), 150, 24.0).front().y, 90.0, 0.05));
    Applied sway = engine.defaults("oscillate", 1);
    sway.params["motion"] = "Up and down";
    sway.params["amount"] = "30";
    sway.params["period"] = "4";
    lift->extraAttributes = withBehaviors(*lift, {sway});
    const double lifted = evaluateOn(engine, *lift, lift->transform, 150, 24.0).front().y;
    CHECK(std::fabs(lifted) > 5.0);
    CHECK(near(evaluateOn(engine, *ball, fla::Transform(), 150, 24.0).front().y, 90.0 + lifted, 1.5));
    // A layer that isn't there is said, and it falls.
    collide.params["layer"] = "Nowhere";
    ball->extraAttributes = withBehaviors(*ball, {collide});
    CHECK(evaluateOn(engine, *ball, fla::Transform(), 150, 24.0, &error).front().y > 1000.0);
    CHECK(error.find("Nowhere") != std::string::npos);
}

TEST(behaviors_bake_to_an_editable_motion_path)
{
    Engine engine;
    engine.addBuiltIns();
    fla::Timeline timeline(nullptr);
    auto* layer = new fla::Layer(&timeline);
    timeline.layers = {layer};
    fla::Frame* span = spanOf(*layer, 0, 60);
    auto* ball = new fla::SymbolInstance(span);
    ball->libraryItemName = "Ball";
    ball->transform = fla::Transform(1.5, 0.0, 0.0, 1.5, 40.0, 30.0);
    ball->transformationPoint = fla::Point(7.0, 9.0);
    span->elements.push_back(ball);
    Applied bounce = engine.defaults("ballistic", 1);
    Applied spin = engine.defaults("spin", 1);
    Applied fade = engine.defaults("fade", 1);
    std::vector<Applied> list = {bounce, spin};
    if (engine.find("fade"))
        list.push_back(fade);
    ball->extraAttributes = withBehaviors(*ball, list);
    std::vector<fla::Point> places;
    const fla::Transform stored = ball->transform;
    for (int f = 0; f < 60; ++f)
    {
        const fla::Transform t = apply(stored, ball->transformationPoint, evaluateOn(engine, *ball, stored, f, 24.0).front());
        places.emplace_back(t.m11 * 7.0 + t.m21 * 9.0 + t.tx, t.m12 * 7.0 + t.m22 * 9.0 + t.ty);
    }
    std::string problem;
    CHECK(bakeToMotion(engine, *layer, 0, 24.0, 0.5, problem) && problem.empty());
    CHECK(!any(*ball) && fla::timeline::motionOf(*span) != nullptr);
    const std::string xml = *fla::timeline::motionOf(*span);
    fla::MotionObject motion;
    CHECK(motion.parse(xml));
    for (int f = 0; f < 60; ++f)
    {
        const fla::Transform t = fla::applyMotion(ball->transform, ball->transformationPoint, motion.at(0, 24.0), motion.at(f, 24.0));
        CHECK(near(t.m11 * 7.0 + t.m21 * 9.0 + t.tx, places[f].x, 0.6));
        CHECK(near(t.m12 * 7.0 + t.m22 * 9.0 + t.ty, places[f].y, 0.6));
    }
    // A handful of points, across and down at the same times.
    const auto x = fla::motion::keysOf(xml, "Motion_X");
    const auto y = fla::motion::keysOf(xml, "Motion_Y");
    CHECK(x.size() == y.size() && x.size() >= 3 && x.size() < 20);
    // Behaviors see the motion a tween gives as keyed motion.
    fla::Transform ignored;
    Keyed keyed;
    CHECK(keyedOn(*layer, 0, "Ball", 30, ignored, keyed, 24.0) && near(keyed.x, places[30].x, 0.6));
    // Copies can't be one path: said, and left alone.
    ball->extraAttributes = withBehaviors(*ball, {engine.defaults("circle", 1)});
    CHECK(!bakeToMotion(engine, *layer, 0, 24.0, 0.5, problem) && !problem.empty() && any(*ball));
}

TEST(motion_curves_retime_and_format_data)
{
    auto counter = fla::textanim::defaults("counter", 1);
    counter.params["suffix"] = "%";
    counter.params["places"] = "1";
    counter.setKey("value", 0, "10");
    counter.setKey("value", 10, "90");
    std::string label;
    CHECK(fla::textanim::sourceTextOf({counter}, 5, label) && label == "50.0%");
    CHECK(editKeys(counter, "value", KeyEdit::Ease, 40, 0));
    CHECK(counter.curve("value").front().nextTime == 4);
    CHECK(editKeys(counter, "value", KeyEdit::Reverse, 0, 0));
    CHECK(counter.curve("value").front().value == 90 && counter.curve("value").back().previousTime == -4);
    CHECK(editKeys(counter, "value", KeyEdit::Stretch, 150, 0));
    CHECK(counter.curve("value").back().time == 15 && counter.curve("value").back().previousTime == -6);
    CHECK(editKeys(counter, "value", KeyEdit::Stagger, 3, 2));
    CHECK(counter.curve("value").front().time == 6);
    auto before = counter;
    CHECK(!editKeys(counter, "value", KeyEdit::Shift, -7, 0) && counter == before);
    CHECK(!editKeys(counter, "value", KeyEdit::Stretch, 1, 0) && counter == before);
    Engine engine;
    engine.addBuiltIns();
    auto flow = engine.defaults("flowlayout", 1);
    flow.params["widths"] = "30 60 80";
    flow.params["gap"] = "10";
    flow.params["align"] = "Right";
    flow.setKey("width", 0, "100");
    flow.setKey("width", 10, "200");
    auto layout = engine.evaluate({flow}, still(0));
    CHECK(layout.size() == 3 && layout.back().y == 60 && layout.back().x == 60 && layout.back().hold == 2);
    CHECK(engine.evaluate({flow}, still(10)).back().y == 0);
    auto bars = engine.defaults("barchart", 1);
    bars.params["values"] = "-1, 2 junk 4";
    auto chart = engine.evaluate({bars}, still(0));
    CHECK(chart.size() == 3 && near(chart.front().scaleY, -0.75) && near(chart.back().scaleY, 3));
}

TEST(motion_beats_use_onsets_and_release)
{
    fla::audio::Analysis sound;
    sound.bands = 2;
    sound.frames = 60;
    sound.spectrum.resize(120);
    CHECK(fla::audio::detectBeats(sound, 24).frames.empty());
    for (int frame : {0, 12, 24, 36, 48})
        sound.spectrum[frame*2] = 1;
    const auto beats = fla::audio::detectBeats(sound, 24);
    CHECK(beats.frames.size() == 5 && beats.frames.back() == 48 && near(beats.bpm, 120));
    Engine engine;
    engine.addBuiltIns();
    auto pulse = engine.defaults("beatpulse", 1);
    auto moment = still(13);
    moment.spectrum = [](int frame, std::vector<double>& bands, std::vector<double>&) {
        bands = {frame == 12 ? 1.0 : 0.0};
        return true;
    };
    CHECK(near(one(engine, {pulse}, moment).scaleY, 1.4));
    moment.frame = 22;
    CHECK(near(one(engine, {pulse}, moment).scaleY, 1));
}
