#include "rig.h"

#include "../util/parallel.h"

#include <algorithm>
#include <cmath>

namespace painted3d {

namespace {

/// How much of each of two turns there is \a t of the way from one to the
/// other, evenly round the shorter way. \a cosine is the one times the other.
void turning(double cosine, double t, double& left, double& right)
{
    left = 1.0 - t;
    right = t;
    const double angle = std::acos(std::min(std::fabs(cosine), 1.0));
    if (angle > 1e-4)
    {
        left = std::sin((1.0 - t) * angle) / std::sin(angle);
        right = std::sin(t * angle) / std::sin(angle);
    }
    if (cosine < 0.0)
        right = -right;
}

/// A track's numbers at \a time; \a width of them.
void sample(const Rig::Track& track, double time, size_t width, double* out)
{
    const bool cubic = track.way == Rig::Track::Way::Cubic;
    const size_t each = cubic ? width * 3 : width;
    const auto value = [&](size_t key, size_t part, size_t i) {
        return static_cast<double>(track.values[key * each + part * width + i]);
    };
    const size_t middle = cubic ? 1 : 0;
    const size_t after = static_cast<size_t>(std::upper_bound(track.times.begin(), track.times.end(), static_cast<float>(time))
        - track.times.begin());
    if (after == 0 || after == track.times.size() || track.way == Rig::Track::Way::Step)
    {
        const size_t key = after == 0 ? 0 : after - 1;
        for (size_t i = 0; i < width; ++i)
            out[i] = value(key, middle, i);
        return;
    }
    const size_t a = after - 1;
    const double span = static_cast<double>(track.times[after]) - track.times[a];
    const double t = span > 0.0 ? (time - track.times[a]) / span : 0.0;
    if (cubic)
    {
        const double t2 = t * t;
        const double t3 = t2 * t;
        for (size_t i = 0; i < width; ++i)
            out[i] = value(a, 1, i) * (2 * t3 - 3 * t2 + 1) + value(a, 2, i) * span * (t3 - 2 * t2 + t)
                + value(after, 1, i) * (3 * t2 - 2 * t3) + value(after, 0, i) * span * (t3 - t2);
        return;
    }
    double left = 1.0 - t;
    double right = t;
    if (track.path == Rig::Track::Path::Turn)
    {
        double cosine = 0.0;
        for (size_t i = 0; i < 4; ++i)
            cosine += value(a, 0, i) * value(after, 0, i);
        turning(cosine, t, left, right);
    }
    for (size_t i = 0; i < width; ++i)
        out[i] = value(a, 0, i) * left + value(after, 0, i) * right;
}

} // namespace

Rig::Stance Rig::stance(int which, double time) const
{
    const Clip* clip = which >= 0 && static_cast<size_t>(which) < clips.size() ? &clips[static_cast<size_t>(which)] : nullptr;
    Stance made{nodes, {}};
    for (const Body& body : bodies)
        made.weights.push_back(body.weights);
    std::vector<Node>& now = made.nodes;
    std::vector<std::vector<float>>& weights = made.weights;
    static const std::vector<Track> none;
    for (const Track& track : clip ? clip->tracks : none)
    {
        Node& node = now[track.node];
        double v[4];
        switch (track.path)
        {
        case Track::Path::Move:
            sample(track, time, 3, v);
            node.move = {v[0], v[1], v[2]};
            break;
        case Track::Path::Size:
            sample(track, time, 3, v);
            node.size = {v[0], v[1], v[2]};
            break;
        case Track::Path::Turn:
        {
            sample(track, time, 4, v);
            const double size = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2] + v[3] * v[3]);
            for (int i = 0; i < 4; ++i)
                node.turn[i] = size > 0.0 ? v[i] / size : (i == 3 ? 1.0 : 0.0);
            break;
        }
        case Track::Path::Shapes:
            for (size_t b = 0; b < bodies.size(); ++b)
            {
                const size_t width = track.values.size() / track.times.size() / (track.way == Track::Way::Cubic ? 3 : 1);
                if (bodies[b].node != track.node || width == 0)
                    continue;
                std::vector<double> given(width);
                sample(track, time, width, given.data());
                weights[b].assign(given.begin(), given.end());
            }
            break;
        }
    }
    return made;
}

void Rig::mix(Stance& into, const Stance& other, double share)
{
    for (size_t i = 0; i < into.nodes.size(); ++i)
    {
        Node& a = into.nodes[i];
        const Node& b = other.nodes[i];
        a.move = a.move + (b.move - a.move) * share;
        a.size = a.size + (b.size - a.size) * share;
        double left = 0.0;
        double right = 0.0;
        turning(a.turn[0] * b.turn[0] + a.turn[1] * b.turn[1] + a.turn[2] * b.turn[2] + a.turn[3] * b.turn[3], share, left, right);
        double size = 0.0;
        for (int k = 0; k < 4; ++k)
        {
            a.turn[k] = a.turn[k] * left + b.turn[k] * right;
            size += a.turn[k] * a.turn[k];
        }
        size = std::sqrt(size);
        for (double& v : a.turn)
            v = size > 0.0 ? v / size : (&v == &a.turn[3] ? 1.0 : 0.0);
    }
    for (size_t b = 0; b < into.weights.size(); ++b)
    {
        std::vector<float>& to = into.weights[b];
        const std::vector<float>& from = other.weights[b];
        to.resize(std::max(to.size(), from.size()), 0.0f);
        for (size_t s = 0; s < to.size(); ++s)
            to[s] += static_cast<float>(((s < from.size() ? from[s] : 0.0f) - to[s]) * share);
    }
}

std::vector<Matrix> Rig::places(const std::vector<Node>& now)
{
    std::vector<Matrix> made(now.size());
    for (size_t i = 0; i < now.size(); ++i)
    {
        const Node& node = now[i];
        const Matrix own = node.fixed ? node.matrix : Matrix::of(node.move, node.turn, node.size);
        made[i] = node.parent >= 0 ? made[static_cast<size_t>(node.parent)] * own : own;
    }
    return made;
}

void Rig::pose(const std::vector<Playing>& playing, Vec3* out) const
{
    Stance now = playing.empty() ? stance(-1, 0.0) : stance(playing[0].clip, playing[0].time);
    // How far those have carried the body that are to stay on the spot, mixed
    // as they are.
    Vec3 back;
    const auto gone = [&](const Playing& one) {
        const double length = one.onSpot && one.clip >= 0 && static_cast<size_t>(one.clip) < clips.size() ? clips[static_cast<size_t>(one.clip)].length : 0.0;
        return length > 0.0 ? carried(one.clip) * (one.time / length) : Vec3{};
    };
    if (!playing.empty())
        back = gone(playing[0]);
    for (size_t i = 1; i < playing.size(); ++i)
    {
        mix(now, stance(playing[i].clip, playing[i].time), playing[i].share);
        back = painted3d::mix(back, gone(playing[i]), playing[i].share);
    }
    const std::vector<std::vector<float>>& weights = now.weights;
    const std::vector<Matrix> place = places(now.nodes);
    for (size_t b = 0; b < bodies.size(); ++b)
    {
        const Body& body = bodies[b];
        std::vector<Matrix> pull;
        if (body.skin >= 0)
        {
            const Skin& skin = skins[static_cast<size_t>(body.skin)];
            for (size_t j = 0; j < skin.joints.size(); ++j)
                pull.push_back(place[skin.joints[j]] * skin.inverse[j]);
        }
        fla::parallelFor(body.count, 4096, [&](size_t from, size_t to) {
            for (size_t i = from; i < to; ++i)
            {
                const size_t at = body.first + i;
                Vec3 p{points[at * 3], points[at * 3 + 1], points[at * 3 + 2]};
                for (size_t s = 0; s < std::min(body.shapes.size(), weights[b].size()); ++s)
                {
                    const float* by = &body.shapes[s][i * 3];
                    if (weights[b][s] != 0.0f)
                        p = p + Vec3{by[0], by[1], by[2]} * weights[b][s];
                }
                double whole = 0.0;
                Vec3 pulled;
                for (size_t k = 0; !pull.empty() && k < 4; ++k)
                {
                    const double by = pulls[at * 4 + k];
                    if (by == 0.0)
                        continue;
                    whole += by;
                    pulled = pulled + pull[joints[at * 4 + k]].map(p) * by;
                }
                out[at] = (whole > 0.0 ? pulled * (1.0 / whole) : place[body.node].map(p)) - back;
            }
        });
    }
}

Vec3 Rig::carried(int clip) const
{
    const Walk walk = known(clip);
    return walk.carries ? walk.ground : Vec3{};
}

Rig::Walk Rig::known(int clip) const
{
    const std::lock_guard<std::mutex> lock(_known.mutex);
    const auto found = _known.grounds.find(clip);
    if (found != _known.grounds.end())
        return found->second;
    return _known.grounds[clip] = walked(clip);
}

Rig::Walk Rig::walked(int which) const
{
    const size_t count = pointCount();
    if (which < 0 || static_cast<size_t>(which) >= clips.size() || !(clips[static_cast<size_t>(which)].length > 0.0) || count == 0)
        return {};
    // Of a large model some of the points say as much.
    constexpr size_t kEnough = 30000;
    if (count > kEnough * 2)
    {
        const size_t each = count / kEnough;
        Rig thin;
        thin.nodes = nodes;
        thin.skins = skins;
        thin.clips = {clips[static_cast<size_t>(which)]};
        for (const Body& body : bodies)
        {
            Body some = body;
            some.first = static_cast<uint32_t>(thin.pointCount());
            for (std::vector<float>& shape : some.shapes)
                shape.clear();
            for (uint32_t i = 0; i < body.count; i += static_cast<uint32_t>(each))
            {
                const size_t at = body.first + i;
                thin.points.insert(thin.points.end(), points.begin() + at * 3, points.begin() + at * 3 + 3);
                if (!joints.empty())
                {
                    thin.joints.insert(thin.joints.end(), joints.begin() + at * 4, joints.begin() + at * 4 + 4);
                    thin.pulls.insert(thin.pulls.end(), pulls.begin() + at * 4, pulls.begin() + at * 4 + 4);
                }
                for (size_t s = 0; s < body.shapes.size(); ++s)
                    some.shapes[s].insert(some.shapes[s].end(), body.shapes[s].begin() + i * 3, body.shapes[s].begin() + i * 3 + 3);
            }
            some.count = static_cast<uint32_t>(thin.pointCount()) - some.first;
            thin.bodies.push_back(std::move(some));
        }
        return thin.walked(0);
    }
    // The soles are what is lowest: how the lowest points move from one
    // moment to the next, when they are as low as anything gets.
    constexpr size_t kMoments = 64;
    const double length = clips[static_cast<size_t>(which)].length;
    std::vector<Vec3> before(count);
    std::vector<Vec3> now(count);
    pose(which, 0.0, before.data());
    const auto lowestOf = [](const std::vector<Vec3>& points) {
        double low = points[0].y;
        for (const Vec3& p : points)
            low = std::min(low, p.y);
        return low;
    };
    double tall = 0.0;
    for (const Vec3& p : before)
        tall = std::max(tall, p.y);
    tall -= lowestOf(before);
    if (!(tall > 0.0))
        return {};
    const std::vector<Vec3> start = before;
    struct Step
    {
        double low = 0.0;
        Vec3 way;
    };
    std::vector<Step> steps;
    double floor = 1e30;
    for (size_t k = 1; k <= kMoments; ++k)
    {
        // The last moment is the end of the round and not the start again.
        pose(which, length * k / kMoments, now.data());
        const double lowBefore = lowestOf(before);
        const double low = lowestOf(now);
        Vec3 way;
        double held = 0.0;
        for (size_t i = 0; i < count; ++i)
        {
            // What is down at both ends of it, the lower the surer.
            const double off = std::max(before[i].y - lowBefore, now[i].y - low) / (tall * 0.015);
            if (off >= 1.0)
                continue;
            const double sure = (1.0 - off) * (1.0 - off);
            way = way + (now[i] - before[i]) * sure;
            held += sure;
        }
        if (held > 0.0)
            steps.push_back({std::max(low, lowBefore), way * (1.0 / held)});
        floor = std::min(floor, std::min(low, lowBefore));
        std::swap(before, now);
    }
    // One that goes along by itself ends elsewhere than it began.
    Vec3 gone;
    for (size_t i = 0; i < count; ++i)
        gone = gone + (before[i] - start[i]) * (1.0 / count);
    gone.y = 0.0;
    if (painted3d::length(gone) > tall * 0.05)
        return {gone, true};
    // In the middle of all those on the ground, so that a heel that comes
    // down or a toe that turns doesn't count for much.
    std::vector<double> x;
    std::vector<double> z;
    for (const Step& step : steps)
        if (step.low < floor + tall * 0.03)
        {
            x.push_back(step.way.x);
            z.push_back(step.way.z);
        }
    const auto middle = [](std::vector<double>& values) {
        std::nth_element(values.begin(), values.begin() + static_cast<ptrdiff_t>(values.size() / 2), values.end());
        return values[values.size() / 2];
    };
    if (x.empty())
        return {};
    const Vec3 whole{-middle(x) * kMoments, 0.0, -middle(z) * kMoments};
    return {painted3d::length(whole) > tall * 0.15 ? whole : Vec3{}, false};
}

std::optional<Rig::Steps> Rig::steps(int first, int second) const
{
    const std::lock_guard<std::mutex> lock(_known.mutex);
    const auto found = _known.of.find({first, second});
    if (found != _known.of.end())
        return found->second;
    return _known.of[{first, second}] = compared(first, second);
}

std::optional<Rig::Steps> Rig::compared(int first, int second) const
{
    // The joints' ways round a clip, each about its own middle and all
    // about the body's, so that neither where a clip goes nor how the body
    // bobs is counted. What swings furthest counts most: hands and feet.
    std::vector<uint32_t> which;
    for (const Skin& skin : skins)
        which.insert(which.end(), skin.joints.begin(), skin.joints.end());
    std::sort(which.begin(), which.end());
    which.erase(std::unique(which.begin(), which.end()), which.end());
    if (which.empty())
        for (uint32_t i = 0; i < nodes.size(); ++i)
            which.push_back(i);
    const size_t wide = which.size();
    using Ways = std::vector<Vec3>;
    constexpr size_t kMoments = 120;
    const auto waysOf = [&](int clip) {
        Ways ways;
        if (clip < 0 || static_cast<size_t>(clip) >= clips.size() || !(clips[static_cast<size_t>(clip)].length > 0.0) || wide == 0)
            return ways;
        double all = 0.0;
        for (size_t k = 0; k <= kMoments; ++k)
        {
            const std::vector<Matrix> at = places(stance(clip, clips[static_cast<size_t>(clip)].length * k / kMoments).nodes);
            Vec3 middle;
            for (const uint32_t node : which)
            {
                ways.push_back(at[node].map({}));
                middle = middle + ways.back() * (1.0 / wide);
            }
            for (size_t j = ways.size() - wide; j < ways.size(); ++j)
            {
                ways[j] = ways[j] - middle;
                all += dot(ways[j], ways[j]);
            }
        }
        double moving = 0.0;
        for (size_t j = 0; j < wide; ++j)
        {
            const Vec3 gone = ways[kMoments * wide + j] - ways[j];
            Vec3 middle;
            for (size_t k = 0; k < kMoments; ++k)
            {
                Vec3& p = ways[k * wide + j];
                p = p - gone * (static_cast<double>(k) / kMoments);
                middle = middle + p * (1.0 / kMoments);
            }
            for (size_t k = 0; k < kMoments; ++k)
            {
                ways[k * wide + j] = ways[k * wide + j] - middle;
                moving += dot(ways[k * wide + j], ways[k * wide + j]);
            }
        }
        ways.resize(kMoments * wide);
        if (!(moving > all * 1e-8))
            ways.clear();
        return ways;
    };
    /// How alike two are with the second so many moments on.
    const auto alike = [&](const Ways& a, const Ways& b, size_t on) {
        const size_t moments = a.size() / wide;
        double both = 0.0;
        double ofA = 0.0;
        double ofB = 0.0;
        for (size_t k = 0; k < moments; ++k)
            for (size_t j = 0; j < wide; ++j)
            {
                const Vec3& p = a[k * wide + j];
                const Vec3& q = b[(k + on) % moments * wide + j];
                both += dot(p, q);
                ofA += dot(p, p);
                ofB += dot(q, q);
            }
        return ofA > 0.0 && ofB > 0.0 ? both / std::sqrt(ofA * ofB) : 0.0;
    };
    // A clip of several strides is much the same one stride on.
    const auto stridesIn = [&](const Ways& ways) {
        for (const size_t strides : {8, 6, 5, 4, 3, 2})
            if (alike(ways, ways, kMoments / strides) > 0.85)
                return strides;
        return size_t{1};
    };
    // One stride, the middle of all there are.
    const auto strideOf = [&](const Ways& ways, size_t strides) {
        Ways one(ways.size());
        for (size_t k = 0; k < kMoments; ++k)
            for (size_t s = 0; s < strides; ++s)
            {
                const double at = static_cast<double>(k + s * kMoments) / strides;
                const size_t low = static_cast<size_t>(at);
                const double part = at - low;
                for (size_t j = 0; j < wide; ++j)
                    one[k * wide + j] = one[k * wide + j]
                        + (ways[low % kMoments * wide + j] * (1.0 - part) + ways[(low + 1) % kMoments * wide + j] * part) * (1.0 / strides);
            }
        return one;
    };
    const Ways a = waysOf(first);
    const Ways b = waysOf(second);
    if (a.empty() || b.empty())
        return std::nullopt;
    const size_t inA = stridesIn(a);
    const size_t inB = stridesIn(b);
    const Ways strideA = strideOf(a, inA);
    const Ways strideB = strideOf(b, inB);
    std::vector<double> likeness(kMoments);
    for (size_t on = 0; on < kMoments; ++on)
        likeness[on] = alike(strideA, strideB, on);
    const size_t best = static_cast<size_t>(std::max_element(likeness.begin(), likeness.end()) - likeness.begin());
    // Legs that swing alike but in another order, as in a walk and a gallop:
    // each joint by itself, when it goes best with itself in the other. How
    // far they swing has to be much alike too, or a body that only breathes
    // would go with some of them.
    double each = 0.0;
    double sizes[2] = {};
    for (size_t j = 0; j < wide; ++j)
    {
        double most = 0.0;
        for (size_t on = 0; on < kMoments; ++on)
        {
            double both = 0.0;
            for (size_t k = 0; k < kMoments; ++k)
                both += dot(strideA[k * wide + j], strideB[(k + on) % kMoments * wide + j]);
            most = std::max(most, both);
        }
        each += most;
        for (size_t k = 0; k < kMoments; ++k)
        {
            sizes[0] += dot(strideA[k * wide + j], strideA[k * wide + j]);
            sizes[1] += dot(strideB[k * wide + j], strideB[k * wide + j]);
        }
    }
    const double all = std::sqrt(sizes[0] * sizes[1]);
    const double apart = all > 0.0 && std::min(sizes[0], sizes[1]) > 0.16 * std::max(sizes[0], sizes[1]) ? each / all : 0.0;
    const double well = apart > 0.7 ? std::max(likeness[best], apart) : likeness[best];
    // Between two moments, where a curve through three of them is highest.
    const double low = likeness[(best + kMoments - 1) % kMoments];
    const double high = likeness[(best + 1) % kMoments];
    const double bend = low - 2.0 * likeness[best] + high;
    const double more = bend < 0.0 ? std::clamp(0.5 * (low - high) / bend, -0.5, 0.5) : 0.0;
    return Steps{static_cast<double>(inA), static_cast<double>(inB), (best + more) / kMoments, well};
}

double Rig::handedness(const Body& body) const
{
    const std::vector<Matrix> place = places(nodes);
    if (body.skin < 0 || skins[static_cast<size_t>(body.skin)].joints.empty())
        return place[body.node].determinant();
    const Skin& skin = skins[static_cast<size_t>(body.skin)];
    return (place[skin.joints[0]] * skin.inverse[0]).determinant();
}

bool Rig::sound() const
{
    const auto finite = [](const std::vector<float>& values) {
        return std::all_of(values.begin(), values.end(), [](float v) { return std::isfinite(v); });
    };
    const size_t count = pointCount();
    if (points.size() % 3 != 0 || !finite(points) || !finite(pulls) || joints.size() != pulls.size())
        return false;
    for (size_t i = 0; i < nodes.size(); ++i)
    {
        const Node& node = nodes[i];
        if (node.parent < -1 || node.parent >= static_cast<int32_t>(i))
            return false;
        for (const double v : {node.move.x, node.move.y, node.move.z, node.turn[0], node.turn[1], node.turn[2], node.turn[3],
                 node.size.x, node.size.y, node.size.z})
            if (!std::isfinite(v))
                return false;
        for (const double v : node.matrix.m)
            if (!std::isfinite(v))
                return false;
    }
    for (const Skin& skin : skins)
    {
        if (skin.joints.empty() || skin.joints.size() != skin.inverse.size())
            return false;
        for (const uint32_t joint : skin.joints)
            if (joint >= nodes.size())
                return false;
        for (const Matrix& matrix : skin.inverse)
            for (const double v : matrix.m)
                if (!std::isfinite(v))
                    return false;
    }
    size_t next = 0;
    for (const Body& body : bodies)
    {
        if (body.first != next || body.count > count - next || body.node >= nodes.size()
            || body.skin >= static_cast<int32_t>(skins.size()) || body.skin < -1 || !finite(body.weights))
            return false;
        next += body.count;
        for (const std::vector<float>& shape : body.shapes)
            if (shape.size() != static_cast<size_t>(body.count) * 3 || !finite(shape))
                return false;
        if (body.skin < 0)
            continue;
        if (joints.size() != count * 4)
            return false;
        const size_t most = skins[static_cast<size_t>(body.skin)].joints.size();
        for (size_t i = static_cast<size_t>(body.first) * 4; i < next * 4; ++i)
            if (joints[i] >= most)
                return false;
    }
    if (next != count)
        return false;
    for (const Clip& clip : clips)
    {
        if (!std::isfinite(clip.length) || clip.length < 0.0)
            return false;
        for (const Track& track : clip.tracks)
        {
            const size_t keys = track.times.size() * (track.way == Track::Way::Cubic ? 3 : 1);
            const size_t width = track.path == Track::Path::Shapes ? 0 : track.path == Track::Path::Turn ? 4 : 3;
            if (track.node >= nodes.size() || keys == 0 || track.path > Track::Path::Shapes || track.way > Track::Way::Cubic
                || (width ? track.values.size() != keys * width : track.values.empty() || track.values.size() % keys != 0)
                || !finite(track.times) || !finite(track.values) || !std::is_sorted(track.times.begin(), track.times.end()))
                return false;
        }
    }
    return true;
}

} // namespace painted3d
