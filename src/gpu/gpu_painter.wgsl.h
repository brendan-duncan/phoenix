#pragma once

namespace painted3d {

/// What both of the shaders below begin with.
constexpr const char* kSharedShader = R"wgsl(
struct Frame {
    eye: vec4f,
    right: vec4f,
    down: vec4f,
    forward: vec4f,
    // Focal length and middle of the picture, in pixels, and the near limit.
    focal: f32, cx: f32, cy: f32, near: f32,
    width: f32, height: f32, depthScale: f32, hazeHalf: f32,
    haze: vec4f,
    bristleRanks: u32, occlusion: u32, pictureScale: f32, thickness: f32,
    wobble: f32, boil: u32, drawn: f32, each: f32,
    light: vec4f,
    drawing: u32, alone: u32, strokes: f32, nearer: f32,
}
struct Dab {
    at: vec3f, stroke: u32,
    normal: u32, along: u32, size: u32,
    // How far off the surface. Kept at rest for copies, half as fine, with
    // the turn from the first edge, which along then is, in the other half.
    // For copies that bend it is by its triangle instead: normal is which,
    // at.xy where on it, at.z 1 / its length at rest and along the turn.
    lift: u32,
}
struct Stroke {
    color: vec3f, opacity: f32,
    first: u32, count: u32, part: u32, seed: u32,
    grain: f32, haze: f32, facing: f32, traits: u32, // bristles, 256 when standing, 512 when hidden,
    // 2048 when only in shadow and 4096 when only lit
    // Its number among the strokes of its part.
    rank: u32,
    // And of all, and the drawing it is in, or 0.
    place: u32, drawing: u32,
}
// A dab as the camera sees it: nothing of it shows when show is 0, and under
// 0 it is only out of the picture.
struct Seen {
    at: vec2f, size: vec2f,
    angle: f32, show: f32, color: u32,
    // Its depth, and once gathered how much the bristles show.
    depth: f32,
}
// A run of the painting's dabs and strokes, as they lie or on a copy of the
// model they are on, and where among those drawn at one time they come.
struct Instance {
    x: vec4f, y: vec4f, z: vec4f,
    dabFirst: u32, dabCount: u32, seenFirst: u32, strokeFirst: u32,
    strokeCount: u32, strokeBase: u32, partOn: u32,
    // 0 as they lie, 1 on a copy that stands at x, y and z, and otherwise 2
    // more than how far on the triangles are of a copy that bends.
    copied: u32,
}
struct Table {
    count: u32, dabs: u32, strokes: u32, dabGroups: u32,
    items: array<Instance>,
}
const kPi = 3.14159265;

// Where on the picture a place turned the camera's way is, 1 / depth in z.
fn clipped(p: vec3f) -> vec4f {
    return vec4f((p.x * frame.focal + p.z * frame.cx) * 2.0 / frame.width - p.z,
        p.z - (p.y * frame.focal + p.z * frame.cy) * 2.0 / frame.height, frame.near, p.z);
}

@group(0) @binding(0) var<uniform> frame: Frame;
@group(0) @binding(1) var<storage, read> dabs: array<Dab>;
@group(0) @binding(2) var<storage, read> strokes: array<Stroke>;
@group(0) @binding(10) var<storage, read> table: Table;

// A stroke as it is in an instance: its dabs by where they are seen.
fn strokeOn(on: Instance, index: u32) -> Stroke {
    var stroke = strokes[index];
    stroke.first = stroke.first - on.dabFirst + on.seenFirst;
    stroke.part += on.partOn;
    return stroke;
}

fn noise(seed: u32, k: u32) -> f32 {
    var h = seed * 0x9E3779B1u + k * 0x85EBCA77u;
    h ^= h >> 15u;
    h *= 0x2C1B3C6Du;
    h ^= h >> 12u;
    h *= 0x297A2D39u;
    h ^= h >> 15u;
    return f32(h) / 4294967296.0;
}
fn inBristle(stroke: Stroke, k: u32, dab: u32) -> bool {
    if (stroke.count <= 3u) { return true; }
    let start = 0.35 * noise(stroke.seed, k * 4u + 2u);
    let share = f32(dab - stroke.first) / f32(stroke.count - 1u);
    return share >= start && share <= 1.0 - start * 0.6;
}
)wgsl";

/// The frame's work on the graphics card. project() and gather() follow
/// StrokeProjector in painted3d.cpp: a change to one belongs in both.
constexpr const char* kPainterShader = R"wgsl(
struct Draws {
    wideVertices: u32, wide: atomic<u32>, a: u32, b: u32,
    thinVertices: u32, thin: atomic<u32>, c: u32, d: u32,
    dropped: atomic<u32>,
}

@group(0) @binding(3) var<storage, read_write> seen: array<Seen>;
@group(0) @binding(4) var<storage, read_write> draws: Draws;
@group(0) @binding(5) var<storage, read_write> wideOut: array<vec2u>;
@group(0) @binding(6) var<storage, read_write> thinOut: array<vec2u>;
@group(0) @binding(7) var depths: texture_depth_2d;
// The corners of the model's triangles where they are now, three by three.
@group(0) @binding(11) var<storage, read> corners: array<f32>;
@group(0) @binding(12) var<storage, read> starts: array<u32>;
// As the paint has them: with the highest bit all of an object is there,
// however far off.
@group(0) @binding(13) var<storage, read> objects: array<u32>;

fn unpackDirection(bits: u32) -> vec3f {
    let e = unpack2x16snorm(bits);
    var n = vec3f(e, 1.0 - abs(e.x) - abs(e.y));
    let t = max(-n.z, 0.0);
    n.x -= select(-t, t, n.x >= 0.0);
    n.y -= select(-t, t, n.y >= 0.0);
    return normalize(n);
}
fn turned(d: vec3f) -> vec3f {
    return vec3f(dot(d, frame.right.xyz), dot(d, frame.down.xyz), dot(d, frame.forward.xyz));
}
fn turn(y: f32, x: f32) -> f32 {
    // atan2 of nothing is not settled.
    if (abs(x) + abs(y) < 1e-12) { return 0.0; }
    return atan2(y, x);
}

// The instance a seen dab or a stroke of those drawn at one time is in: the
// last that begins at it or before, looked for from the one that the first
// of its workgroup is in.
fn instanceOfDab(i: u32) -> u32 {
    var on = starts[i / 256u];
    while (on + 1u < table.count && table.items[on + 1u].seenFirst <= i) { on++; }
    return on;
}
fn instanceOfStroke(i: u32) -> u32 {
    var on = starts[table.dabGroups + i / 64u];
    while (on + 1u < table.count && table.items[on + 1u].strokeBase <= i) { on++; }
    return on;
}

// The model's depths, 1 / depth, that the strokes are hidden by.
@vertex fn depthVertex(@location(0) position: vec3f) -> @builtin(position) vec4f {
    let p = turned(position - frame.eye.xyz);
    return clipped(p);
}

fn visible(standing: bool, size: vec2f, plane: f32, normal: vec3f, own: f32, at: vec2f, radius: f32) -> f32 {
    let slack = 0.02 + 0.0015 * own + 0.12 * min(size.x, size.y);
    let spread = min(radius * 0.7, 24.0);
    let count = i32(clamp(spread * 6.0, 24.0, 96.0));
    var open = 0.0;
    var within = 0.0;
    for (var k = 0; k < count; k++) {
        let out = spread * sqrt((f32(k) + 0.5) / f32(count));
        let around = f32(k) * 2.399963;
        let p = at + out * vec2f(cos(around), sin(around));
        if (p.x < 0.0 || p.y < 0.0 || p.x >= frame.width || p.y >= frame.height) { continue; }
        within += 1.0;
        let stored = textureLoad(depths, vec2i(p * frame.depthScale), 0);
        if (stored <= 0.0) {
            open += 1.0;
            continue;
        }
        var expected = own;
        if (!standing) {
            let ray = frame.forward.xyz + frame.right.xyz * ((p.x - frame.cx) / frame.focal)
                + frame.down.xyz * ((p.y - frame.cy) / frame.focal);
            let slope = dot(normal, ray);
            if (abs(slope) > 1e-7 && plane / slope > 0.0) { expected = clamp(plane / slope, own * 0.5, own * 2.0); }
        }
        open += clamp((frame.near / stored - expected + 1.5 * slack) / slack, 0.0, 1.0);
    }
    return select(1.0, open / max(within, 1.0), within > 0.0);
}

// A dab at rest as it lies on a copy. A surface grows by how much its normal
// does when that is turned as areas are.
struct Lying {
    at: vec3f, normal: vec3f, along: vec3f, size: vec2f, lift: f32,
}
fn cornerAt(i: u32) -> vec3f { return vec3f(corners[i], corners[i + 1u], corners[i + 2u]); }
fn lying(dab: Dab, on: Instance) -> Lying {
    let size = unpack2x16float(dab.size);
    if (on.copied > 1u) {
        let first = (dab.normal + on.copied - 2u) * 9u;
        let corner = cornerAt(first);
        let ab = cornerAt(first + 3u) - corner;
        let ac = cornerAt(first + 6u) - corner;
        let area = cross(ab, ac);
        let grown = length(area);
        let up = area / max(grown, 1e-30);
        let edge = ab / max(length(ab), 1e-30);
        let turned = bitcast<f32>(dab.along);
        let stretch = select(1.0, min(sqrt(grown) * dab.at.z, 1e4), dab.at.z > 0.0);
        return Lying(corner + ab * dab.at.x + ac * dab.at.y, up, edge * cos(turned) + cross(up, edge) * sin(turned),
            size * stretch, bitcast<f32>(dab.lift) * stretch);
    }
    let normal = unpackDirection(dab.normal);
    let along = unpackDirection(dab.along);
    if (on.copied == 0u) { return Lying(dab.at, normal, along, size, bitcast<f32>(dab.lift)); }
    let a = vec3f(on.x.x, on.y.x, on.z.x);
    let b = vec3f(on.x.y, on.y.y, on.z.y);
    let c = vec3f(on.x.z, on.y.z, on.z.z);
    let area = cross(b, c) * normal.x + cross(c, a) * normal.y + cross(a, b) * normal.z;
    let grown = length(area);
    let up = area / max(grown, 1e-30);
    let edge = normalize(a * along.x + b * along.y + c * along.z);
    let turned = unpack2x16snorm(dab.lift).y * kPi;
    let stretch = min(sqrt(grown), 1e4);
    let at = vec4f(dab.at, 1.0);
    return Lying(vec3f(dot(on.x, at), dot(on.y, at), dot(on.z, at)), up, edge * cos(turned) + cross(up, edge) * sin(turned),
        size * stretch, unpack2x16float(dab.lift).x * stretch);
}

// A number from 0 to 1 that goes over slowly from one dab to the next.
fn drift(seed: u32, dab: u32, which: u32) -> f32 {
    let first = dab / 2u;
    let a = noise(seed, 4096u + first * 3u + which);
    return mix(a, noise(seed, 4096u + (first + 1u) * 3u + which), smoothstep(0.0, 1.0, f32(dab) * 0.5 - f32(first)));
}

// Which sides of what is seen a place is past by reach, a bit for each.
fn pastSides(at: vec3f, reach: f32, cut: f32) -> u32 {
    let low = vec2f(frame.cx, frame.cy);
    let high = vec2f(frame.width, frame.height) - low;
    let over = at.xy * frame.focal - high * at.z > reach * sqrt(frame.focal * frame.focal + high * high);
    let under = -at.xy * frame.focal - low * at.z > reach * sqrt(frame.focal * frame.focal + low * low);
    return select(0u, 1u, at.z + reach < cut) | select(0u, 2u, over.x) | select(0u, 4u, under.x)
        | select(0u, 8u, over.y) | select(0u, 16u, under.y);
}
// Where the camera sees a dab.
fn seenAt(index: u32, on: Instance) -> vec3f {
    let dab = lying(dabs[index], on);
    return turned(dab.at + dab.normal * dab.lift - frame.eye.xyz);
}

fn projected(index: u32, on: Instance) -> Seen {
    var none: Seen;
    let kept = dabs[index];
    let stroke = strokes[kept.stroke];
    if ((stroke.traits & 512u) != 0u) { return none; }
    if ((stroke.drawing != 0u || frame.alone != 0u) && stroke.drawing != frame.drawing) { return none; }
    let standing = (stroke.traits & 256u) != 0u;
    var dab = lying(kept, on);
    let which = index - stroke.first;
    var more = which + 1u < stroke.count;
    if (frame.drawn < 1.0) {
        // Up to where it is drawn, which may be between two dabs.
        let share = (frame.drawn - f32(stroke.place) / frame.strokes * (1.0 - frame.each)) / frame.each;
        let last = min(share, 1.0) * f32(stroke.count - 1u);
        if (share <= 0.0 || f32(which) >= last + 1.0) { return none; }
        more = more && f32(which) < last;
        if (f32(which) > last) {
            let before = lying(dabs[index - 1u], on);
            let t = last - (f32(which) - 1.0);
            let start = before.at + before.normal * before.lift;
            dab.at = mix(start, dab.at + dab.normal * dab.lift, t) - dab.normal * dab.lift;
            dab.size = mix(before.size, dab.size, t);
        }
    }
    dab.size *= frame.thickness;
    if (frame.wobble > 0.0) {
        let seed = stroke.seed + frame.boil * 0x9E37u;
        let stray = frame.wobble * min(dab.size.x, dab.size.y);
        dab.at += dab.along * ((drift(seed, which, 0u) - 0.5) * stray)
            + cross(dab.normal, dab.along) * ((drift(seed, which, 1u) - 0.5) * stray);
        dab.size *= 1.0 + frame.wobble * 0.8 * (drift(seed, which, 2u) - 0.5);
    }
    let size = dab.size;
    var ground = dab.at - frame.eye.xyz;
    let rough = turned(ground + dab.normal * dab.lift);
    let reach = max(size.x, size.y);
    // On something hidden.
    if (reach <= 0.0) { return none; }
    // What is nearer is cut off, which for a big dab is a little sooner. One
    // is out of the picture when it and those next to it are all past one
    // side, so that nothing swept between them shows either.
    let cut = max(frame.near, reach * 0.02);
    let past = pastSides(rough, reach, cut);
    var at = rough;
    if (past != 0u || rough.z < cut) {
        var before = rough;
        var after = rough;
        if (which > 0u) { before = seenAt(index - 1u, on); }
        if (more) { after = seenAt(index + 1u, on); }
        if ((past & pastSides(before, reach, cut)) != 0u && (past & pastSides(after, reach, cut)) != 0u) {
            none.show = -1.0;
            return none;
        }
        // Where the stroke comes out from behind the camera it is cut off.
        let front = select(after, before, before.z > cut);
        if (rough.z < cut && front.z > cut) {
            at = mix(rough, front, (cut - rough.z) / (front.z - rough.z));
            let step = at - rough;
            ground += frame.right.xyz * step.x + frame.down.xyz * step.y + frame.forward.xyz * step.z;
        }
    }

    let normal = dab.normal;
    let along = dab.along;
    // One the camera goes right through goes gradually.
    var show = smoothstep(cut, 1.5 * cut, length(at));
    if (!standing) { show *= smoothstep(0.0, 0.14, dot(normal, -normalize(ground))); }
    if ((stroke.traits & 6144u) != 0u) {
        let lit = smoothstep(-0.1, 0.3, dot(normal, frame.light.xyz));
        show *= select(1.0 - lit, lit, (stroke.traits & 4096u) != 0u);
    }
    if (show <= 0.02) { return none; }

    // The tip lies on the surface; seen from the camera it is an ellipse.
    let u = turned(along * (size.x * 0.5));
    let v = turned(cross(normal, along) * (size.y * 0.5));
    if (frame.nearer > 0.0 && at.z + length(vec2f(u.z, v.z)) > frame.nearer && (objects[stroke.part + on.partOn] & 0x80000000u) == 0u) {
        none.show = -1.0;
        return none;
    }
    // Turned so that only one half of it goes off into the picture, whose ends
    // then are seen at the ends of the ellipse.
    let off = length(vec2f(u.z, v.z));
    var deep = u;
    var level = v;
    if (off > 1e-9) {
        deep = (u * u.z + v * v.z) / off;
        level = (v * u.z - u * v.z) / off;
    }
    // Only what is far enough off of it.
    var middle = at;
    var depthHalf = off;
    if (at.z + off <= cut * 1.0001) {
        none.show = -1.0;
        return none;
    }
    if (at.z - off < cut) {
        let start = select(-1.0, clamp((cut - at.z) / max(off, 1e-9), -1.0, 1.0), off > 1e-9);
        middle = at + deep * ((1.0 + start) * 0.5);
        deep = deep * ((1.0 - start) * 0.5);
        depthHalf = off * (1.0 - start) * 0.5;
    }
    let farScale = frame.focal / max(middle.z + depthHalf, cut);
    let nearScale = frame.focal / max(middle.z - depthHalf, cut);
    let farEnd = (middle.xy + deep.xy) * farScale;
    let nearEnd = (middle.xy - deep.xy) * nearScale;
    let place = vec2f(frame.cx, frame.cy) + (farEnd + nearEnd) * 0.5;
    let scale = frame.focal / middle.z;
    let m0 = (farEnd - nearEnd) * 0.5;
    let m1 = level.xy * sqrt(farScale * nearScale);
    let e = (m0.x + m1.y) * 0.5;
    let f = (m0.x - m1.y) * 0.5;
    let g = (m0.y + m1.x) * 0.5;
    let h = (m0.y - m1.x) * 0.5;
    let q = length(vec2f(e, h));
    let r = length(vec2f(f, g));
    let half = vec2f(q + r,
        max(abs(q - r), stroke.facing * 0.5 * min(size.x, size.y) * scale));
    if (frame.occlusion != 0u) {
        show *= smoothstep(0.0, 0.55,
            visible(standing, size, dot(normal, ground), normal, middle.z, place, max(half.y, 2.0)));
        if (show <= 0.02) { return none; }
    }
    return Seen(place, max(2.0 * half * show, vec2f(0.05)), (turn(h, e) + turn(g, f)) * 0.5, show, 0u, middle.z);
}

@compute @workgroup_size(256) fn project(@builtin(global_invocation_id) id: vec3u) {
    if (id.x >= table.dabs) { return; }
    let on = table.items[instanceOfDab(id.x)];
    seen[id.x] = projected(id.x - on.seenFirst + on.dabFirst, on);
}

fn addWide(piece: vec2u) {
    let at = atomicAdd(&draws.wide, 1u);
    if (at < arrayLength(&wideOut)) { wideOut[at] = piece; }
}
fn addThin(piece: vec2u) {
    let at = atomicAdd(&draws.thin, 1u);
    if (at < arrayLength(&thinOut)) { thinOut[at] = piece; }
}
fn inPicture(a: Seen, b: Seen) -> bool {
    let reach = max(max(a.size.x, a.size.y), max(b.size.x, b.size.y)) * 0.5;
    return all(max(a.at, b.at) + reach > vec2f(0.0)) && all(min(a.at, b.at) - reach < vec2f(frame.width, frame.height));
}

// One run of a stroke's dabs that all show, from and up to but not with to.
fn finish(on: u32, stroke: Stroke, begin: u32, end: u32) {
    var shown = 0.0;
    var depth = 0.0;
    for (var i = begin; i < end; i++) {
        shown += seen[i].show;
        depth += seen[i].depth;
    }
    // One that only goes on out of the picture is no scrap.
    let goesOn = (begin > stroke.first && seen[begin - 1u].show < 0.0) || (end < stroke.first + stroke.count && seen[end].show < 0.0);
    let whole = select(min(1.0, shown / min(4.0, f32(stroke.count) * 0.4)), 1.0, goesOn);
    var widest = 0.0;
    var last = seen[begin].angle;
    for (var i = begin; i < end; i++) {
        let size = seen[i].size * whole;
        seen[i].size = size;
        widest = max(widest, max(size.x, size.y));
        // An ellipse is the same turned half round: keep the turn nearest
        // the dab before.
        last = seen[i].angle + kPi * round((last - seen[i].angle) / kPi);
        seen[i].angle = last;
    }
    var color = stroke.color;
    if (frame.hazeHalf > 0.0) {
        let far = 1.0 - pow(0.5, depth / f32(end - begin) / frame.hazeHalf);
        color = mix(color, frame.haze.rgb, stroke.haze * far);
    }
    let bits = pack4x8unorm(vec4f(color, stroke.opacity));
    let bristles = stroke.traits & 255u;
    var streaks = smoothstep(7.0, 18.0, widest);
    if (bristles == 0u || streaks <= 0.02 || end - begin < 2u) { streaks = 0.0; }
    for (var i = begin; i < end; i++) {
        seen[i].color = bits;
        seen[i].depth = streaks;
    }
    // Strokes that let what is under them through are drawn from a list of
    // their own, in order.
    if (stroke.opacity < 1.0) { return; }
    for (var i = begin; i < max(end - 1u, begin + 1u); i++) {
        let next = min(i + 1u, end - 1u);
        if (!inPicture(seen[i], seen[next])) { continue; }
        let piece = vec2u(i, on << 4u);
        if (widest > 5.0) { addWide(piece); } else { addThin(piece); }
        if (streaks > 0.0) {
            for (var k = 0u; k < bristles; k++) {
                if (inBristle(stroke, k, i) && inBristle(stroke, k, next)) {
                    // Up close a bristle is big enough to show its corners.
                    let line = vec2u(i, (on << 4u) | (k + 1u));
                    if (widest > 60.0) { addWide(line); } else { addThin(line); }
                }
            }
        }
    }
}
@compute @workgroup_size(64) fn gather(@builtin(global_invocation_id) id: vec3u) {
    if (id.x >= table.strokes) { return; }
    let on = instanceOfStroke(id.x);
    let stroke = strokeOn(table.items[on], id.x - table.items[on].strokeBase + table.items[on].strokeFirst);
    let end = stroke.first + stroke.count;
    var begin = stroke.first;
    for (var i = stroke.first; i < end; i++) {
        if (seen[i].show <= 0.0) {
            if (i > begin) { finish(on, stroke, begin, i); }
            begin = i + 1u;
        }
    }
    if (end > begin) { finish(on, stroke, begin, end); }
}

// The guide, as clay in the light of a lamp by the camera. The way a face
// is turned is read back from the depths around it.
@vertex fn guideVertex(@builtin(vertex_index) i: u32) -> @builtin(position) vec4f {
    return vec4f(f32(i & 1u) * 4.0 - 1.0, f32(i >> 1u) * 4.0 - 1.0, 0.0, 1.0);
}
fn placeAt(at: vec2i) -> vec3f {
    let stored = textureLoad(depths, clamp(at, vec2i(0), vec2i(textureDimensions(depths)) - 1), 0);
    let p = (vec2f(at) + 0.5) / frame.depthScale;
    return vec3f((p.x - frame.cx) / frame.focal, (p.y - frame.cy) / frame.focal, 1.0) * (frame.near / max(stored, 1e-9));
}
// The nearer in depth of the two neighbors, so as not to reach over an edge.
fn slope(at: vec2i, middle: vec3f, step: vec2i) -> vec3f {
    let after = placeAt(at + step) - middle;
    let before = middle - placeAt(at - step);
    return select(before, after, abs(after.z) < abs(before.z));
}
@fragment fn guideFragment(@builtin(position) position: vec4f) -> @location(0) vec4f {
    let size = vec2f(textureDimensions(depths));
    let at = vec2i(position.xy * size / (vec2f(frame.width, frame.height) * frame.pictureScale));
    if (textureLoad(depths, at, 0) <= 0.0) { discard; }
    let middle = placeAt(at);
    let normal = normalize(cross(slope(at, middle, vec2i(1, 0)), slope(at, middle, vec2i(0, 1))));
    let lit = abs(dot(normal, normalize(vec3f(0.35, 0.6, 0.75))));
    return vec4f(vec3f(0.80, 0.78, 0.75) * (0.35 + 0.6 * lit), 1.0);
}

// The edges of the triangles over the guide, where nothing is in front of
// them: how far a pixel is from each side, by the shares of the corners.
struct Wire {
    @builtin(position) position: vec4f,
    @location(0) shares: vec3f,
    @location(1) near: f32,
}
@vertex fn wireVertex(@location(0) position: vec3f, @builtin(vertex_index) i: u32) -> Wire {
    let k = i % 3u;
    let p = turned(position - frame.eye.xyz);
    return Wire(clipped(p),
        vec3f(f32(k == 0u), f32(k == 1u), f32(k == 2u)), p.z);
}
@fragment fn wireFragment(wire: Wire) -> @location(0) vec4f {
    let sides = wire.shares / max(vec3f(length(vec2f(dpdx(wire.shares.x), dpdy(wire.shares.x))),
        length(vec2f(dpdx(wire.shares.y), dpdy(wire.shares.y))), length(vec2f(dpdx(wire.shares.z), dpdy(wire.shares.z)))), vec3f(1e-9));
    let slack = 1.5 * fwidth(wire.near) + 0.002 * wire.near;
    let size = vec2f(textureDimensions(depths));
    let at = vec2i(wire.position.xy * size / (vec2f(frame.width, frame.height) * frame.pictureScale));
    if (frame.near / max(textureLoad(depths, at, 0), 1e-9) < wire.near - slack) { discard; }
    let line = clamp(frame.pictureScale * 0.5 + 0.5 - min(min(sides.x, sides.y), sides.z), 0.0, 1.0) * 0.75;
    return vec4f(vec3f(0.12, 0.20, 0.36) * line, line);
}

@compute @workgroup_size(1) fn settle() {
    let wide = atomicLoad(&draws.wide);
    let thin = atomicLoad(&draws.thin);
    atomicStore(&draws.wide, min(wide, arrayLength(&wideOut)));
    atomicStore(&draws.thin, min(thin, arrayLength(&thinOut)));
    atomicStore(&draws.dropped, max(wide, arrayLength(&wideOut)) - arrayLength(&wideOut)
        + max(thin, arrayLength(&thinOut)) - arrayLength(&thinOut));
}
)wgsl";

/// The model in its own colors, as guidePicture() in painted3d.cpp has it.
constexpr const char* kLookShader = R"wgsl(
@group(0) @binding(8) var picture: texture_2d<f32>;
@group(0) @binding(9) var around: sampler;

struct Point {
    @builtin(position) position: vec4f,
    @location(0) normal: vec3f,
    @location(1) spot: vec2f,
    @location(2) color: vec3f,
    @location(3) depth: f32,
    // Where the picture is less solid than this there is nothing.
    @location(4) @interpolate(flat) cutoff: f32,
}
@vertex fn lookVertex(@location(0) position: vec3f, @location(1) normal: vec4f, @location(2) spot: vec2f,
    @location(3) color: vec4f) -> Point {
    let d = position - frame.eye.xyz;
    let p = vec3f(dot(d, frame.right.xyz), dot(d, frame.down.xyz), dot(d, frame.forward.xyz));
    return Point(clipped(p), normal.xyz, spot, color.rgb, p.z, color.a);
}
// Only where it is, for the depths of a model with pictures cut out.
@fragment fn cutFragment(point: Point) {
    if (textureSample(picture, around, point.spot).a < point.cutoff) { discard; }
}
@fragment fn lookFragment(point: Point) -> @location(0) vec4f {
    let texel = textureSample(picture, around, point.spot);
    if (texel.a < point.cutoff || (frame.nearer > 0.0 && point.depth > frame.nearer)) { discard; }
    var color = point.color * texel.rgb;
    let way = point.normal / max(length(point.normal), 1e-9);
    color *= 0.9 + 0.1 * dot(way, normalize(vec3f(0.7, 0.8, 0.4)));
    if (frame.hazeHalf > 0.0) { color = mix(color, frame.haze.rgb, 1.0 - pow(0.5, point.depth / frame.hazeHalf)); }
    return vec4f(clamp(color, vec3f(0.0), vec3f(1.0)), 1.0);
}
)wgsl";

/// Drawing the pieces: each the hull of two neighboring dabs. Which paint is
/// over which is kept in the depth buffer as its place in the painting, so
/// the pieces can come in any order.
constexpr const char* kPieceShader = R"wgsl(
@group(0) @binding(3) var<storage, read> seen: array<Seen>;
@group(0) @binding(4) var<storage, read> places: array<u32>;
@group(1) @binding(0) var<storage, read> pieces: array<vec2u>;

override kSides: u32 = 16u;

struct Corner {
    @builtin(position) position: vec4f,
    @location(0) @interpolate(flat) color: vec4f,
}

// The farthest point of a dab in direction d.
fn support(dab: Seen, d: vec2f) -> vec2f {
    let c = cos(dab.angle);
    let s = sin(dab.angle);
    let local = vec2f(d.x * c + d.y * s, d.y * c - d.x * s) * dab.size * 0.5;
    let p = local / max(length(local), 1e-9) * dab.size * 0.5;
    return dab.at + vec2f(p.x * c - p.y * s, p.x * s + p.y * c);
}
fn shows(stroke: Stroke, i: u32) -> bool {
    return i >= stroke.first && i < stroke.first + stroke.count && seen[i].show > 0.0;
}
fn hair(stroke: Stroke, i: u32, k: u32) -> Seen {
    var dab = seen[i];
    var last = dab.at;
    var next = dab.at;
    if (i > stroke.first && shows(stroke, i - 1u)) { last = seen[i - 1u].at; }
    if (shows(stroke, i + 1u)) { next = seen[i + 1u].at; }
    let way = next - last;
    let heading = select(vec2f(1.0, 0.0), way / max(length(way), 1e-9), length(way) > 1e-6);
    let across = vec2f(-heading.y, heading.x);
    let c = cos(dab.angle);
    let s = sin(dab.angle);
    let half = 0.5 * length(vec2f(across.x * c + across.y * s, across.y * c - across.x * s) * dab.size);
    let bristles = f32(stroke.traits & 255u);
    let side = (f32(k) + 0.2 + 0.6 * noise(stroke.seed, k * 4u)) / bristles * 1.7 - 0.85;
    let thick = 0.07 + 0.13 * noise(stroke.seed, k * 4u + 1u);
    dab.at += across * half * side;
    dab.size = vec2f(max(0.05, 2.0 * half * thick));
    dab.angle = 0.0;
    return dab;
}

@vertex fn pieceVertex(@builtin(vertex_index) vertex: u32, @builtin(instance_index) instance: u32) -> Corner {
    var out: Corner;
    out.position = vec4f(0.0, 0.0, 2.0, 1.0);
    let i = pieces[instance].x;
    // Which bristle it is, or none for the stroke itself.
    let part = pieces[instance].y & 15u;
    let on = table.items[pieces[instance].y >> 4u];
    let stroke = strokeOn(on, dabs[i - on.seenFirst + on.dabFirst].stroke);
    if (!shows(stroke, i) || places[stroke.part] == 0xffffffffu) { return out; }
    var a = seen[i];
    var b = a;
    var color = unpack4x8unorm(a.color);
    if (part == 0u) {
        if (shows(stroke, i + 1u)) { b = seen[i + 1u]; }
        else if (i > stroke.first && shows(stroke, i - 1u)) { return out; }
    } else {
        let k = part - 1u;
        if (a.depth <= 0.0 || !shows(stroke, i + 1u) || !inBristle(stroke, k, i) || !inBristle(stroke, k, i + 1u)) { return out; }
        let streaks = a.depth;
        a = hair(stroke, i, k);
        b = hair(stroke, i + 1u, k);
        let tone = 1.0 + stroke.grain * (noise(stroke.seed, k * 4u + 3u) - 0.5);
        let shaded = clamp(color.rgb * tone, vec3f(0.0), vec3f(1.0));
        // Over its own stroke, half there is the same as half the color.
        if (stroke.opacity < 1.0) { color = vec4f(shaded, color.a * streaks); }
        else { color = vec4f(mix(color.rgb, shaded, streaks), 1.0); }
    }
    // Round the outline by turns, as a strip.
    var k = 0u;
    if (vertex > 0u) { k = select(kSides - vertex / 2u, (vertex + 1u) / 2u, vertex % 2u == 1u); }
    let around = (f32(k) + 0.5) * 2.0 * kPi / f32(kSides);
    let size = max(a.size + b.size, vec2f(1e-4));
    let angle = (a.angle + b.angle) * 0.5;
    let local = vec2f(cos(around) / size.x, sin(around) / size.y);
    let d = normalize(vec2f(local.x * cos(angle) - local.y * sin(angle), local.x * sin(angle) + local.y * cos(angle)));
    let pa = support(a, d);
    let pb = support(b, d);
    let p = select(pb, pa, dot(pa, d) >= dot(pb, d));
    let place = ((places[stroke.part] & 0x7fffffffu) + stroke.rank) * frame.bristleRanks + part;
    out.position = vec4f(p.x * 2.0 / frame.width - 1.0, 1.0 - p.y * 2.0 / frame.height, f32(place + 1u) / 16777216.0, 1.0);
    out.color = color;
    return out;
}
@fragment fn pieceFragment(corner: Corner) -> @location(0) vec4f {
    return corner.color;
}
)wgsl";

} // namespace painted3d
