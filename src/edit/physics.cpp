#include "physics.h"

#include <algorithm>
#include <cmath>

namespace fla::physics {

namespace {

constexpr double kPi = 3.14159265358979323846;

/// A piece of a surface over one frame: where it is at the start and the end.
struct Segment
{
    Point a0, b0, a1, b1;
};

Point between(const Point& a, const Point& b, double t)
{
    return Point(a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t);
}

bool alike(const Lines& a, const Lines& b)
{
    if (a.size() != b.size())
        return false;
    for (size_t i = 0; i < a.size(); ++i)
        if (a[i].size() != b[i].size())
            return false;
    return true;
}

/// The pieces near \a box (left, top, right, bottom) while they move from
/// \a before to \a after; \a fastest is the furthest any point of them goes.
std::vector<Segment> nearby(const Lines* before, const Lines* after, const double box[4], double& fastest)
{
    std::vector<Segment> near;
    fastest = 0.0;
    if (!after)
        return near;
    // Lines redrawn from one frame to the next are taken as they end up.
    const Lines& from = before && alike(*before, *after) ? *before : *after;
    for (size_t l = 0; l < after->size(); ++l)
        for (size_t i = 1; i < (*after)[l].size(); ++i)
        {
            const Segment s{from[l][i - 1], from[l][i], (*after)[l][i - 1], (*after)[l][i]};
            if (std::max({s.a0.x, s.b0.x, s.a1.x, s.b1.x}) < box[0] || std::min({s.a0.x, s.b0.x, s.a1.x, s.b1.x}) > box[2] ||
                std::max({s.a0.y, s.b0.y, s.a1.y, s.b1.y}) < box[1] || std::min({s.a0.y, s.b0.y, s.a1.y, s.b1.y}) > box[3])
                continue;
            fastest = std::max({fastest, std::hypot(s.a1.x - s.a0.x, s.a1.y - s.a0.y),
                std::hypot(s.b1.x - s.b0.x, s.b1.y - s.b0.y)});
            near.push_back(s);
        }
    return near;
}

double angleOf(const Point& a, const Point& b)
{
    return std::atan2(b.y - a.y, b.x - a.x);
}

/// \a angle brought to within half a turn of zero.
double wrapped(double angle)
{
    return std::remainder(angle, 2.0 * kPi);
}

} // namespace

Thrown thrown(const Throw& body, int frames, double frameRate, const std::function<const Lines*(int frame)>& surfaces)
{
    Thrown now;
    now.x = body.x;
    now.y = body.y;
    now.vx = body.vx;
    now.vy = body.vy;
    const double dt = 1.0 / (frameRate > 0.0 ? frameRate : 24.0);
    const double radius = std::max(1.0, body.radius);
    const double bounce = std::clamp(body.bounce, 0.0, 1.0);
    const double friction = std::max(0.0, body.friction);
    const double pull = std::hypot(body.gravity, body.wind);
    double turning = 0.0; // radians a second
    double turned = 0.0;
    bool touching = false;
    for (int frame = 0; frame < frames; ++frame)
    {
        const Lines* before = surfaces ? surfaces(frame) : nullptr;
        const Lines* after = surfaces ? surfaces(frame + 1) : nullptr;
        // As far as it could get this frame, and a good margin for what a
        // moving surface knocks it.
        const double reach = (std::hypot(now.vx, now.vy) + pull * dt) * dt * 2.0 + radius * 2.0;
        const double box[4] = {now.x - reach, now.y - reach, now.x + reach, now.y + reach};
        double fastest = 0.0;
        const std::vector<Segment> near = nearby(before, after, box, fastest);
        const double furthest = (std::hypot(now.vx, now.vy) + pull * dt) * dt + fastest;
        // Steps a good deal shorter than its radius, so it can't pass
        // through a line.
        const int steps = near.empty() ? 4 : static_cast<int>(std::clamp(std::ceil(furthest / (radius * 0.4)), 4.0, 400.0));
        const double h = dt / steps;
        for (int step = 0; step < steps; ++step)
        {
            now.vx += body.wind * h;
            now.vy += body.gravity * h;
            // Exact over the step without drag: half of what this step added.
            now.x += (now.vx - body.wind * h / 2.0) * h;
            now.y += (now.vy - body.gravity * h / 2.0) * h;
            const double slowed = std::exp(-std::max(0.0, body.drag) * h);
            now.vx *= slowed;
            now.vy *= slowed;
            bool touched = false;
            for (const Segment& segment : near)
            {
                const double t = (step + 1.0) / steps;
                const Point a = between(segment.a0, segment.a1, t);
                const Point b = between(segment.b0, segment.b1, t);
                const double dx = b.x - a.x;
                const double dy = b.y - a.y;
                const double span = dx * dx + dy * dy;
                const double s = span > 0.0 ? std::clamp(((now.x - a.x) * dx + (now.y - a.y) * dy) / span, 0.0, 1.0) : 0.0;
                const double ox = now.x - (a.x + s * dx);
                const double oy = now.y - (a.y + s * dy);
                const double apart = std::hypot(ox, oy);
                if (apart >= radius)
                    continue;
                // Its middle exactly on the line: out against the way it moves.
                const double speed = std::hypot(now.vx, now.vy);
                const double nx = apart > 1e-9 ? ox / apart : speed > 0.0 ? -now.vx / speed : 0.0;
                const double ny = apart > 1e-9 ? oy / apart : speed > 0.0 ? -now.vy / speed : -1.0;
                now.x += nx * (radius - apart);
                now.y += ny * (radius - apart);
                touched = true;
                // How the surface itself moves where they touch.
                const double sx = ((segment.a1.x - segment.a0.x) * (1.0 - s) + (segment.b1.x - segment.b0.x) * s) / dt;
                const double sy = ((segment.a1.y - segment.a0.y) * (1.0 - s) + (segment.b1.y - segment.b0.y) * s) / dt;
                const double into = (now.vx - sx) * nx + (now.vy - sy) * ny;
                if (into >= 0.0)
                    continue;
                // Too slow to bounce, it rests.
                const bool rests = -into < 2.0 * pull * h + 2.0;
                const double push = -(1.0 + (rests ? 0.0 : bounce)) * into;
                if (!rests && !touching)
                    ++now.hits;
                now.vx += nx * push;
                now.vy += ny * push;
                // Grip along the surface, up to what the push allows.
                const double tx = -ny;
                const double ty = nx;
                const double along = (now.vx - sx) * tx + (now.vy - sy) * ty;
                const double most = friction * push;
                if (body.roll)
                {
                    // A disk: a third of the grip slows the slide, the rest
                    // turns it.
                    const double grip = std::clamp(-(along - turning * radius) / 3.0, -most, most);
                    now.vx += tx * grip;
                    now.vy += ty * grip;
                    turning -= 2.0 * grip / radius;
                }
                else
                {
                    const double grip = std::clamp(-along, -most, most);
                    now.vx += tx * grip;
                    now.vy += ty * grip;
                }
            }
            touching = touched;
            turned += turning * h;
        }
    }
    now.rotation = turned * 180.0 / kPi;
    return now;
}

std::vector<Point> chained(const Chain& chain, const std::vector<ChainFrame>& frames, double frameRate)
{
    const int links = std::clamp(chain.links, 1, 200);
    const double length = std::max(0.01, chain.length);
    const double dt = 1.0 / (frameRate > 0.0 ? frameRate : 24.0);
    std::vector<Point> joints;
    if (frames.empty())
        return joints;
    constexpr int kSteps = 5;
    const double h = dt / kSteps;
    const int iterations = 10 + links / 3;
    const double kept = std::exp(-std::max(0.0, chain.damping) * h);
    const double straighten = 1.0 - std::pow(1.0 - std::clamp(chain.stiffness, 0.0, 1.0), h * 30.0);
    const auto limit = [&](int link) {
        const double t = links > 1 ? static_cast<double>(link) / (links - 1) : 0.0;
        return std::clamp(chain.rootLimit + (chain.tipLimit - chain.rootLimit) * t, 0.0, 180.0) * kPi / 180.0;
    };
    const auto restOf = [&](const ChainFrame& frame) {
        return (chain.direction + (chain.rooted ? frame.rotation : 0.0)) * kPi / 180.0;
    };
    const ChainFrame& start = frames.front();
    for (int i = 0; i <= links; ++i)
    {
        const double t = static_cast<double>(i) / links;
        joints.push_back(start.held
                ? Point(start.x + (start.endX - start.x) * t, start.y + (start.endY - start.y) * t + std::sin(kPi * t) * length)
                : Point(start.x + std::cos(restOf(start)) * length * i, start.y + std::sin(restOf(start)) * length * i));
    }
    std::vector<Point> last = joints;
    const auto run = [&](const ChainFrame& from, const ChainFrame& to, double damped) {
        for (int step = 1; step <= kSteps; ++step)
        {
            const double t = static_cast<double>(step) / kSteps;
            const auto mix = [t](double a, double b) { return a + (b - a) * t; };
            const Point anchor(mix(from.x, to.x), mix(from.y, to.y));
            const Point end(mix(from.endX, to.endX), mix(from.endY, to.endY));
            const bool held = from.held && to.held;
            const double wind = mix(from.wind, to.wind);
            const double rest = mix(restOf(from), restOf(to));
            for (int i = 1; i <= links; ++i)
            {
                Point& p = joints[i];
                const Point was = p;
                p.x += (p.x - last[i].x) * damped + wind * h * h;
                p.y += (p.y - last[i].y) * damped + chain.gravity * h * h;
                last[i] = was;
            }
            joints[0] = last[0] = anchor;
            // Turns link i toward an angle about its near joint.
            const auto aim = [&](int i, double angle) {
                joints[i + 1] = Point(joints[i].x + std::cos(angle) * length, joints[i].y + std::sin(angle) * length);
            };
            if (straighten > 0.0)
                for (int i = 0; i < links; ++i)
                {
                    if (i == 0 && !chain.rooted)
                        continue;
                    const double toward = i == 0 ? rest : angleOf(joints[i - 1], joints[i]);
                    const double angle = angleOf(joints[i], joints[i + 1]);
                    aim(i, angle + wrapped(toward - angle) * straighten);
                }
            for (int pass = 0; pass < iterations; ++pass)
            {
                joints[0] = anchor;
                if (held)
                    joints[links] = end;
                for (int i = 0; i < links; ++i)
                {
                    Point& a = joints[i];
                    Point& b = joints[i + 1];
                    const double dx = b.x - a.x;
                    const double dy = b.y - a.y;
                    const double far = std::hypot(dx, dy);
                    if (far < 1e-9)
                        continue;
                    const double off = (far - length) / far;
                    const bool holdA = i == 0;
                    const bool holdB = held && i + 1 == links;
                    const double moveA = holdA ? 0.0 : holdB ? 1.0 : 0.5;
                    const double moveB = holdB ? 0.0 : 1.0 - moveA;
                    a = Point(a.x + dx * off * moveA, a.y + dy * off * moveA);
                    b = Point(b.x - dx * off * moveB, b.y - dy * off * moveB);
                }
            }
            // From the anchor out: each link its own length and no further
            // round than its joint lets it. One held at both ends keeps
            // what the passes made of it.
            if (held)
                continue;
            for (int i = 0; i < links; ++i)
            {
                double angle = angleOf(joints[i], joints[i + 1]);
                if (i > 0 || chain.rooted)
                {
                    const double base = i == 0 ? rest : angleOf(joints[i - 1], joints[i]);
                    const double most = limit(i);
                    angle = base + std::clamp(wrapped(angle - base), -most, most);
                }
                aim(i, angle);
            }
        }
    };
    // Settled first, so it doesn't drop into place as the frames begin.
    const int settle = static_cast<int>(std::lround(2.0 / dt));
    for (int i = 0; i < settle; ++i)
        run(start, start, std::min(kept, std::exp(-5.0 * h)));
    last = joints;
    for (size_t f = 1; f < frames.size(); ++f)
        run(frames[f - 1], frames[f], kept);
    return joints;
}

} // namespace fla::physics
