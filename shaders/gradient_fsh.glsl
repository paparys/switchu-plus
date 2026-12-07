// Animated gradient background patterns — deko3d / uam
//
// One full-screen pass evaluates the selected mode per pixel over the graded
// field and vignette the renderer already drew, adding the shared key light.
// The CPU submits a single quad instead of thousands of band triangles.
//
// Every mode is built from the same primitives (palette ramp, console grade,
// soft falloff and premultiplied compositor), so their edges and colour range
// match instead of each style inventing its own. Fine structure comes from one
// per-style "detail" value, which also lets the cheapest settings skip work.
#version 460

layout (location = 0) in vec2 fragUV;

layout (std140, binding = 1) uniform FsUniforms {
    int   uUseTexture;   // unused, but keeps the std140 offsets of FsUniforms
    float uPhase;        // ambient clock, 0..20
    float uStyle;        // 0..8, matches switchu::ui::GradientStyle
        float uAlpha;        // pattern strength incl. wallpaper compensation
    vec4  uPalette[5];   // accent colours (raw for Mesh, harmonised otherwise)
    vec4  uParams;       // x = scale, y = colour count, z = width, w = height
    vec4  uTune;         // x = key-light alpha, y = detail, z = closeness, w = variation
    vec4  uBackdrop;     // rgb = main colour, a = how much it covers the field
};

layout (location = 0) out vec4 outColor;

const float TAU = 6.28318530718;
const vec3  kDeep = vec3(0.018, 0.028, 0.055);
const vec3  kLuma = vec3(0.2126, 0.7152, 0.0722);
const vec3  kCrest = vec3(0.86, 0.90, 1.0);

// Pool centres are fixed for a session; hashing them per pixel only repeated
// the same arithmetic. Each entry is xy centre, z depth/tone, w base radius.
// A Mitchell best-candidate distribution keeps the field even without rows:
// the old hashed table clumped pools together and left large empty corners,
// which read as noise rather than as a placed light field. Sizes are tiered
// by hand so the large defocused orbs never sit in a visible pattern either.
const vec4 kDots[20] = vec4[20](
    vec4(0.2119, 0.6632, 0.2040, 0.020),
    vec4(0.8982, 0.0709, 0.5000, 0.040),
    vec4(0.9257, 0.8965, 0.7960, 0.020),
    vec4(0.2435, 0.0784, 0.2920, 0.072),
    vec4(0.6591, 0.5004, 0.5880, 0.020),
    vec4(0.5265, 0.8885, 0.8840, 0.040),
    vec4(0.5726, 0.1925, 0.3800, 0.072),
    vec4(0.0734, 0.3854, 0.6760, 0.020),
    vec4(0.9145, 0.3890, 0.1720, 0.020),
    vec4(0.0945, 0.9298, 0.4680, 0.040),
    vec4(0.3842, 0.4236, 0.7640, 0.020),
    vec4(0.7490, 0.7257, 0.2600, 0.040),
    vec4(0.4822, 0.6582, 0.5560, 0.020),
    vec4(0.9199, 0.5972, 0.8520, 0.020),
    vec4(0.2785, 0.8527, 0.3480, 0.072),
    vec4(0.7301, 0.9253, 0.6440, 0.020),
    vec4(0.7630, 0.2497, 0.1400, 0.040),
    vec4(0.3889, 0.2389, 0.4360, 0.020),
    vec4(0.0759, 0.1587, 0.7320, 0.040),
    vec4(0.5650, 0.3620, 0.2280, 0.020)
);

// Splotches are broad, very soft colour clouds rather than small hard blobs:
// the old rims read as polygon stains at the low pattern resolution.
const vec4 kSplotches[6] = vec4[6](
    vec4(0.5069, 0.5031, 1.00, 0.24),
    vec4(0.3495, 0.2032, 0.64, 0.28),
    vec4(0.1744, 0.5880, 0.86, 0.26),
    vec4(0.6928, 0.3058, 0.52, 0.22),
    vec4(0.5190, 0.6858, 0.92, 0.27),
    vec4(0.3642, 0.3959, 0.60, 0.30)
);

// Cheap interleaved gradient noise: two fracts and one dot instead of the old
// vec3 hash. One LSB is all the 8-bit swapchain needs; a smoother noise field
// also survives the 0.45x pattern target better than hashed white noise.
float ditherNoise(vec2 p) {
    return fract(52.9829189 * fract(dot(p, vec2(0.06711056, 0.00583715))));
}

// Same cycle as WaraWaraBackground::gradientColorAt: two colours breathe
// A-B-A, three or more walk every slot and include the last-to-first leg.
// The explicit selector keeps the uniform array free of dynamic indexing.
vec3 paletteAt(float t) {
    int count = int(uParams.y + 0.5);
    if (count <= 1) return uPalette[0].rgb;

    float wrapped = fract(t);
    if (count == 2) {
        float wave = 0.5 - 0.5 * cos(wrapped * TAU);
        return mix(uPalette[0].rgb, uPalette[1].rgb, wave);
    }

    float scaled = wrapped * float(count);
    float raw = scaled - floor(scaled);
    float frac = raw * raw * (3.0 - 2.0 * raw);
    // Dynamic integer modulo is emulated on the GPU; a float wrap costs one
    // instruction and stays exact for these tiny indices.
    int i0 = int(mod(floor(scaled), float(count)));
    int i1 = i0 + 1;
    if (i1 >= count) i1 = 0;

    vec3 a = uPalette[0].rgb;
    vec3 b = uPalette[0].rgb;
    if (i0 == 1) a = uPalette[1].rgb;
    else if (i0 == 2) a = uPalette[2].rgb;
    else if (i0 == 3) a = uPalette[3].rgb;
    else if (i0 == 4) a = uPalette[4].rgb;
    if (i1 == 1) b = uPalette[1].rgb;
    else if (i1 == 2) b = uPalette[2].rgb;
    else if (i1 == 3) b = uPalette[3].rgb;
    else if (i1 == 4) b = uPalette[4].rgb;
    return mix(a, b, frac);
}

// Console grade: pull toward neutral, then into the deep navy so every mode
// sits in one lighting range instead of reading as bright demo colour. The
// coefficients match WaraWaraBackground::consoleGrade so the CPU fallbacks and
// the shader keep the same depth.
vec3 grade(vec3 c, float depth) {
    c = mix(c, vec3(dot(c, kLuma)), 0.18);
    return mix(c, kDeep, clamp(depth, 0.0, 1.0));
}

// Closeness reshapes a 0..1 coordinate without moving its ends: interior
// features pack toward the centre while the outer field stays populated. At
// 1.0 this is exactly the identity, so the tuned look is unchanged.
float closenessWarp(float t, float closeness) {
    float x = clamp(t, 0.0, 1.0);
    float k = 2.0 * (1.0 - closeness);
    return x + k * x * (1.0 - x) * (x - 0.5);
}

// Warp inside a mode's real coordinate range. The outer extremes stay where
// they are at every closeness, so raising it packs the interior instead of
// pulling the whole field inward and leaving empty edges.
float closenessWarpRange(float t, float closeness, float lo, float hi) {
    // Keep the tuned 100% exactly bit-for-bit, including drift outside the
    // nominal range; the clamp only exists to bound the warped extremes.
    if (abs(closeness - 1.0) <= 0.0001) return t;
    float span = max(hi - lo, 0.0001);
    float u = clamp((t - lo) / span, 0.0, 1.0);
    return lo + closenessWarp(u, closeness) * span;
}

// Premultiplied source-over while building the pattern. Keeping the
// accumulator premultiplied removes five to six divides per pixel and converts
// back to straight alpha once at the end.
void overPremul(inout vec3 acc, inout float accA, vec3 rgb, float alpha) {
    // At 150% strength a bright pool can exceed 1 before compositing; clamp
    // coverage to a real alpha so the colour weighting stays physical.
    alpha = clamp(alpha, 0.0, 1.0);
    acc = rgb * alpha + acc * (1.0 - alpha);
    accA = alpha + accA * (1.0 - alpha);
}

// The full-resolution key light used to be two 32-segment radial fans. Their
// combined profile is a wider, faint falloff plus a tighter core; evaluating
// that profile here at a fraction of the pixels removes a full-screen pass and
// keeps the same broad backlight behind every pattern.
void addKeyLight(inout vec3 acc, inout float accA, vec2 uv, float aspect,
                 float keyAlpha) {
    if (keyAlpha <= 0.0001) return;
    vec2 q = (uv - vec2(0.52, 0.44)) * vec2(aspect, 1.0);
    float r = length(q);
    float focus = max(aspect, 1.0) * 0.62;
    float outer = max(0.0, 1.0 - r / (focus * 1.45)) * 0.035 * keyAlpha;
    float inner = max(0.0, 1.0 - r / focus) * 0.125 * keyAlpha;
    float a = inner + outer * (1.0 - inner);
    // With an explicit main colour the key light keeps that hue instead of
    // drifting with the animated palette; a slight lift keeps the glow visible
    // over the matching background. uBackdrop.a is how much the main colour
    // covers the field, so a faint backdrop keeps more of the palette light.
    vec3 mainLight = mix(uBackdrop.rgb, vec3(1.0), 0.10);
    vec3 light = mix(paletteAt(0.16 + uPhase * 0.05), mainLight, uBackdrop.a);
    overPremul(acc, accA, grade(light, 0.04), a);
}

// Resolve the premultiplied accumulator to the straight-alpha output the
// offscreen target and its SrcAlpha/InvSrcAlpha composite expect. One LSB of
// screen-space noise keeps wide soft ramps from banding in the 8-bit chain.
vec4 resolve(vec3 acc, float accA) {
    float dither = (ditherNoise(gl_FragCoord.xy) - 0.5) * (0.7 / 255.0);
    vec3 rgb = accA > 1e-4 ? acc / accA : vec3(0.0);
    return vec4(clamp(rgb, 0.0, 1.0), clamp(accA + dither, 0.0, 1.0));
}

void main() {
    vec2 uv = fragUV;
    float phase = uPhase;
    float scale = max(uParams.x, 0.25);
    float aspect = uParams.z / max(uParams.w, 1.0);
    int style = int(uStyle + 0.5);
    // 1.0 is the tuned look. Below it each mode fades secondary structure
    // out; above it adds or enriches features where the pattern has room.
    float detail = clamp(uTune.y, 0.25, 1.75);
    // Closeness packs each mode's features tighter without resizing them;
    // variation regularises the tuned irregularity at 0 and exaggerates it
    // above 1. Both are 1.0 at the tuned look.
    float closeness = clamp(uTune.z, 0.25, 2.0);
    float variation = clamp(uTune.w, 0.0, 2.0);
    vec3 acc = vec3(0.0);
    float accA = 0.0;
    addKeyLight(acc, accA, uv, aspect, uTune.x);

    // A zero pattern strength still needs the backdrop key light, but none of
    // the nine pattern loops. The uniform branch is coherent across the draw,
    // so the whole pass collapses to the key-light math.
    if (uAlpha <= 0.001) {
        outColor = resolve(acc, accA);
        return;
    }

    if (style == 0) {
        // Silk sweep: soft bands crossing the field at different speeds. Slots
        // are fixed, so changing detail fades bands in or out where they sit
        // instead of re-spacing the whole pattern under the slider.
        float flow = phase * TAU * 0.20;
        float ends = smoothstep(0.0, 0.08, uv.x)
            * (1.0 - smoothstep(0.92, 1.0, uv.x));
        float midGate = smoothstep(0.45, 0.85, detail);
        float extraGate = smoothstep(1.00, 1.35, detail);
        for (int i = 0; i < 7; ++i) {
            float gate = (i == 1 || i == 3) ? midGate
                : (i >= 5 ? extraGate : 1.0);
            if (gate <= 0.001) continue;
            float fi = float(i);
            float lane = i == 5 ? 0.20 : (i == 6 ? 0.80 : 0.10 + 0.20 * fi);
            // The base lanes are already an even 0.1..0.9 spread; variation 0
            // makes every band parallel and equal-width. The warp range goes
            // past the outer lanes so the three bands left at minimum detail
            // (0.1, 0.5, 0.9) still move; a range ending exactly on 0.1/0.9
            // would pin all three and make the slider look dead there.
            lane = closenessWarpRange(lane, closeness, 0.04, 0.96);
            float y = lane
                + sin(uv.x * 5.4 + flow + fi * 1.30 * variation) * 0.058
                    * (0.75 + 0.30 * scale)
                + sin(uv.x * 10.1 - flow * 0.5 + fi * 2.10 * variation) * 0.018
                    * scale * detail * variation;
            float halfW = (0.027 + 0.006 * sin(fi * 1.7 + 0.6) * variation)
                * (0.88 + 0.30 * scale);
            float d = abs(uv.y - y);
            // Beyond three half-widths every term is zero at 8-bit precision.
            if (d > halfW * 3.0) continue;
            float invR2 = 1.0 / (halfW * halfW);
            float k2 = d * d * invR2;
            float core = exp(-k2);
            float skirt = max(0.0, 1.0 - k2 * 0.1111111);
            float a = (core * 0.30 + skirt * skirt * 0.085)
                * ends * uAlpha * gate;
            if (a <= 0.002) continue;
            vec3 c = grade(
                paletteAt(0.10 + fi * 0.13 + uv.x * 0.16 + phase * 0.05),
                0.09 + 0.025 * fi);
            // A narrow polished crest, softer than a lit wire so the band
            // still reads as silk.
            float crestT = max(0.0, 1.0 - k2 * 12.5);
            c = mix(c, kCrest, crestT * crestT * 0.20);
            overPremul(acc, accA, c, a);
        }
    } else if (style == 1) {
        // Hoops: elliptical ripples that drift outward into a soft wake.
        vec2 q = uv - vec2(0.52, 0.47);
        q.y /= 0.74;
        float t0 = length(q) / 0.68;
        float wob = 0.045 * t0 * t0 * (0.60 + 0.40 * detail) * variation;
        q += vec2(sin(t0 * 4.2 + phase * TAU * 0.05),
                  cos(t0 * 3.4 + phase * TAU * 0.05)) * wob;
        float t = clamp(length(q) / 0.68, 0.0, 1.0);
        float env = smoothstep(0.02, 0.20, t)
            * (1.0 - smoothstep(0.48, 0.95, t));
        // Fixed frequency: detail deforms the rings smoothly instead of
        // sliding every ring when the slider moves.
        float wave = 0.5 + 0.5 * cos(
            t * TAU * (3.0 + 2.2 * scale) * closeness - phase * TAU * 0.05);
        // Squaring the wave gives clean, separated rings; the previous linear
        // mix left a bright wash between them that muddied the centre.
        float rings = wave * wave;
        float a = env * (0.20 + 0.80 * rings) * 0.28
            * (0.85 + 0.15 * detail) * uAlpha;
        vec3 c = grade(paletteAt(0.04 + t * 0.42 + phase * 0.05), 0.09);
        overPremul(acc, accA, c, a);
        float core = (1.0 - smoothstep(0.0, 0.20, t)) * 0.16 * uAlpha;
        overPremul(acc, accA, grade(paletteAt(0.06), 0.04), core);
    } else if (style == 2) {
        // Dots: three tiers of light pools on an even lattice. Most pixels are
        // outside almost every pool, so skip those before any palette work;
        // squared distances avoid 20 sqrts, and one premultiplied accumulator
        // avoids 20 straight-alpha divisions.
        vec2 drift = vec2(sin(phase * TAU * 0.05), cos(phase * TAU * 0.05))
            * vec2(0.012, 0.015) * variation;
        float glowScale = 0.92 + 0.14 * detail;
        float livePools = 20.0 * clamp(0.50 + 0.50 * detail, 0.0, 1.0);
        for (int i = 0; i < 20; ++i) {
            float gate = clamp(livePools - float(i), 0.0, 1.0);
            if (gate <= 0.001) continue;
            vec4 e = kDots[i];
            // Variation 0 lays the pools on an even 5x4 lattice and equalises
            // their size tiers; closeness then packs the interior while the
            // outer pools stay in the field.
            float fi = float(i);
            vec2 center = e.xy + drift;
            vec2 lattice = vec2(0.1 + 0.2 * mod(fi, 5.0),
                                0.125 + 0.25 * floor(fi / 5.0));
            center = clamp(mix(lattice, center, variation), 0.0, 1.0);
            // Use the full field as the warp range: high variation can put a
            // pool outside any narrower range, and clamping that on a small
            // slider move would snap pools onto the range edge.
            center = vec2(closenessWarpRange(center.x, closeness, 0.0, 1.0),
                          closenessWarpRange(center.y, closeness, 0.0, 1.0));
            vec2 p = (uv - center) * vec2(aspect, 1.0);
            float d2 = dot(p, p);
            float depth = clamp(mix(0.5, e.z, variation), 0.0, 1.0);
            float dotSize = clamp(mix(0.042, e.w, variation), 0.012, 0.090);
            float radius = dotSize * (0.85 + 0.30 * depth) * scale * glowScale;
            float reach = radius * 3.4;
            if (d2 > reach * reach) continue;
            float r2 = radius * radius;
            float heart = max(0.0, 1.0 - d2 / (r2 * 0.3025));
            float halo = max(0.0, 1.0 - d2 / (r2 * 11.56));
            bool large = dotSize >= 0.050;
            float peak = large ? 0.37 : (dotSize >= 0.030 ? 0.45 : 0.53);
            float a = clamp((halo * halo * 0.65 + heart * heart * 0.75)
                * peak * uAlpha * gate, 0.0, 1.0);
            if (a <= 0.002) continue;
            vec3 c = grade(
                paletteAt(0.04 + e.z * 0.38 + phase * 0.05), 0.07);
            // Small pools keep the occasional white pin-prick glint; detail
            // above 100 makes those sparkles a little stronger.
            if (!large) {
                float glint = max(0.0, 1.0 - d2 / (r2 * 0.0484));
                c = mix(c, vec3(1.0),
                        glint * glint * (0.28 + 0.22 * detail) * variation);
            }
            overPremul(acc, accA, c, a);
        }
    } else if (style == 3) {
        // Curves: five filaments with a hero through the middle. Slots are
        // fixed, so detail fades the outer filaments without moving the rest.
        float ends = smoothstep(0.0, 0.07, uv.x)
            * (1.0 - smoothstep(0.93, 1.0, uv.x));
        float midGate = smoothstep(0.45, 0.85, detail);
        float extraGate = smoothstep(1.00, 1.35, detail);
        // Curves respond vertically: raising closeness scales every filament
        // toward the centre, so neighbouring strands cross and their glows
        // overlap instead of only moving interior slots. At 200% the five
        // tuned filaments sit within about 42..58% of the height.
        float curveGap = closeness >= 1.0
            ? 1.0 - 0.75 * (closeness - 1.0)
            : 1.0 + 0.30 * (1.0 - closeness);
        for (int i = 0; i < 7; ++i) {
            float gate = (i == 1 || i == 3) ? midGate
                : (i >= 5 ? extraGate : 1.0);
            if (gate <= 0.001) continue;
            float fi = float(i);
            float base = i == 5 ? 0.10 : (i == 6 ? 0.90 : 0.16 + 0.17 * fi);
            base = 0.5 + (base - 0.5) * curveGap;
            float shaped = 0.7 + (abs(sin(fi * 1.7 + 0.4)) - 0.7) * variation;
            float amp = (0.030 + 0.022 * shaped) * scale;
            float y = base
                + sin(uv.x * TAU * (0.95 + 0.22 * fi)
                      + phase * TAU + fi * 0.8 * variation) * amp
                + sin(uv.x * TAU * (1.90 + 0.30 * fi)
                      - phase * TAU * 0.6 + fi * 1.7 * variation) * 0.012
                    * scale * detail * variation;
            float d = abs(uv.y - y);
            float halfW = (0.0095 + 0.0028 * float(i % 3) * variation) * scale;
            // The glow polynomial is zero past three half-widths.
            if (d > halfW * 3.0) continue;
            // The middle filament is the hero; extra echo filaments above
            // 100 stay faint so the mode gains depth, not a rainbow web.
            float weight = (0.75 + 0.06 * fi) * (i == 2 ? 1.25 : 0.90);
            if (i >= 5) weight *= 0.42;
            float a = (exp(-d * d / (halfW * halfW))
                    * (0.50 + 0.05 * max(0.0, detail - 1.0))
                + max(0.0, 1.0 - d * d / (halfW * halfW * 9.0)) * 0.10)
                * weight * ends * uAlpha * gate;
            if (a <= 0.002) continue;
            vec3 c = grade(
                paletteAt(0.04 + fi * 0.095 + uv.x * 0.03 + phase * 0.05),
                0.07);
            overPremul(acc, accA, c, a);
        }
    } else if (style == 4) {
        // Lines: depth-graded architectural beams plus a soft wash. The grid
        // is fixed; detail changes how defined each beam is, so dragging the
        // slider never slides the beams sideways.
        float sweep = 0.5 - 0.5 * cos(phase * TAU);
        float u = uv.x - 0.32 * uv.y + sweep * 0.05;
        float beamCount = 16.0 * closeness;
        float cell = (u + 0.22) * (beamCount / 1.44);
        float f = fract(cell) - 0.5;
        float id = floor(cell);
        float lineT = fract(id / beamCount);
        float depth = clamp(mix(0.5, fract(lineT * 1.618 + 0.17), variation),
                            0.0, 1.0);
        float du = abs(f) * (1.44 / beamCount);
        float halfW = (0.0040 + 0.0095 * depth) * scale * 1.25
            * (0.65 + 0.35 * detail);
        float a = (1.0 - smoothstep(0.0, halfW, du))
            * (0.07 + 0.23 * depth) * (0.75 + 0.25 * detail) * uAlpha;
        vec3 c = grade(
            paletteAt(lineT * 0.36 + phase * 0.05), 0.07 + 0.035 * depth);
        if (a > 0.002) overPremul(acc, accA, c, a);
        float wash = (1.0 - smoothstep(
            0.0, 0.18, abs(uv.x - 0.52 - sweep * 0.10))) * 0.028 * uAlpha;
        if (wash > 0.002)
            overPremul(acc, accA, grade(paletteAt(0.22 + phase * 0.05), 0.10),
                       wash);
    } else if (style == 5) {
        // Splotches: weighted ambient blobs with organically warped rims.
        vec2 drift = vec2(sin(phase * TAU * 0.05), cos(phase * TAU * 0.05))
            * vec2(0.012, 0.014) * variation;
        float liveBlobs = 4.0 + 2.0 * min(detail, 1.0);
        float warp = 0.07 * (0.70 + 0.50 * detail) * variation;
        for (int i = 0; i < 6; ++i) {
            float gate = clamp(liveBlobs - float(i), 0.0, 1.0);
            if (gate <= 0.001) continue;
            float fi = float(i);
            vec4 e = kSplotches[i];
            // Variation 0 lays the clouds on an even 3x2 lattice and equalises
            // their radius, opacity and warp; closeness then packs the interior
            // while the outer clouds stay in the field.
            vec2 pos = e.xy + drift;
            vec2 lattice = vec2(0.20 + 0.24 * mod(fi, 3.0),
                                0.22 + 0.44 * floor(fi / 3.0));
            pos = clamp(mix(lattice, pos, variation), 0.0, 1.0);
            // The full field avoids a one-percent slider move snapping a
            // high-variation cloud onto a narrower range edge.
            pos = vec2(closenessWarpRange(pos.x, closeness, 0.0, 1.0),
                       closenessWarpRange(pos.y, closeness, 0.0, 1.0));
            vec2 q = (uv - pos) * vec2(aspect, 1.0);
            float d2 = dot(q, q);
            float sizeMix = clamp(0.255 + (e.w - 0.255) * variation,
                                  0.10, 0.55);
            float radBase = sizeMix * (0.85 + 0.25 * scale);
            // The warped rim can grow by warp; outside that it is invisible.
            float reach = radBase * (1.0 + warp);
            if (d2 > reach * reach) continue;
            float d = sqrt(d2);
            float ang = atan(q.y, q.x);
            float rad = radBase * (1.0
                + warp * sin(ang * 3.0 + phase * TAU * 0.05 + fi * 1.7));
            if (d >= rad) continue;
            float edge = 1.0 - smoothstep(rad * 0.10, rad, d);
            // A soft inner lobe keeps the cloud readable as a shaped mass
            // instead of a flat colour wash, without bringing back a hard rim.
            float core = 1.0 - smoothstep(0.0, rad * 0.45, d);
            // Above 100 the blobs gain a firmer rim and a hotter core, so
            // raising detail adds light as well as warp.
            float toneMix = clamp(0.80 + (e.z - 0.80) * variation,
                                  0.0, 1.0);
            float a = (edge * edge * (0.11 + 0.02 * max(0.0, detail - 1.0))
                    + core * core * (0.06 + 0.04 * max(0.0, detail - 1.0)))
                * (0.85 + 0.55 * toneMix) * uAlpha * gate;
            if (a <= 0.002) continue;
            vec3 c = grade(
                paletteAt(0.05 + fi * 0.14 + phase * 0.05),
                0.08 + 0.02 * fi);
            overPremul(acc, accA, c, a);
        }
    } else if (style == 6) {
        // Spiral: a dominant arm plus a shorter, fainter echo around a nucleus.
        vec2 q = (uv - vec2(0.52, 0.47)) * vec2(aspect, 1.0);
        float r = length(q);
        float ang = atan(q.y, q.x);
        float wob = (0.16 + 0.05 * detail) * variation
            * sin(ang * 3.0 + phase * TAU * 0.05);
        float spiral = ang * 2.0
            - r * 18.0 * scale * closeness * (0.82 + 0.18 * detail)
            + phase * TAU + wob;
        float taper = smoothstep(0.015, 0.14, r)
            * (1.0 - smoothstep(0.55, 0.78, r));
        float armA = 0.5 + 0.5 * sin(spiral);
        float echoA = 0.5 + 0.5 * sin(spiral + 2.4);
        // pow() is an SFU call per pixel; the exponents are constant and the
        // repeated multiplies preserve the curve exactly at this precision.
        float arm2 = armA * armA;
        float arm4 = arm2 * arm2;
        float arm7 = arm4 * arm2 * armA;
        float echo2 = echoA * echoA;
        float echo4 = echo2 * echo2;
        float echo8 = echo4 * echo4;
        float echo10 = echo8 * echo2;
        float a = (arm7 * 0.44 + echo10 * (0.14 + 0.04 * detail))
            * taper * uAlpha;
        vec3 c = grade(paletteAt(0.08 + r * 0.50 + phase * 0.05), 0.09);
        overPremul(acc, accA, c, a);
        float core = (1.0 - smoothstep(0.0, 0.10, r)) * 0.16 * uAlpha;
        overPremul(acc, accA, grade(paletteAt(0.06), 0.04), core);
    } else if (style == 7) {
        // PS3: the XMB wave is a long, low silk shelf on the left that rises
        // into a broad fold on the upper right, over a smoky violet field with
        // a mauve floor bloom. The reference has a soft leading edge, a wide
        // translucent body, several fine folds and a faint lower veil, so the
        // sheet is built in layers rather than as one ribbon. It stays fully
        // palette-driven; the seeded purple/violet pair is only a starting
        // point and every gradient colour can replace it.
        //
        // All phase terms complete an integer number of cycles across the
        // 20-unit ambient clock, so frame 20 is frame 0 exactly.
        float u = uv.x;
        float flow = phase * TAU * 0.20;

        // XMB's field is not a flat wash: the left/top falls into a deep smoky
        // violet while a wide mauve bloom lifts the lower centre. These overlays
        // are part of the style, fade with Pattern strength, and still derive
        // their colour from the active palette.
        // The reference field sits a stop darker than a plain theme wash, so
        // the wave can carry the light. This layer is still palette-derived.
        vec3 darkField = mix(grade(paletteAt(0.02), 0.80),
                             vec3(0.07, 0.05, 0.13), 0.35);
        overPremul(acc, accA, darkField, 0.18 * uAlpha);
        float leftMask = 1.0 - smoothstep(0.0, 0.66, u);
        float topMask = 1.0 - smoothstep(0.0, 0.58, uv.y);
        float shade = min(1.0, leftMask * 0.92 + topMask * 0.42);
        vec3 shadeCol = mix(grade(paletteAt(0.30), 0.72),
                            vec3(0.10, 0.12, 0.19), 0.52);
        overPremul(acc, accA, shadeCol, 0.52 * shade * uAlpha);

        vec2 floorQ = vec2((u - 0.38) / 0.50, (uv.y - 0.80) / 0.40);
        float floorGlow = exp(-dot(floorQ, floorQ) * 2.8);
        overPremul(acc, accA,
                   mix(paletteAt(0.18), vec3(1.0), 0.38),
                   0.34 * floorGlow * uAlpha);
        float floorMask = smoothstep(0.38, 1.0, uv.y);
        overPremul(acc, accA,
                   mix(paletteAt(0.10), vec3(1.0), 0.14),
                   0.16 * floorMask * uAlpha);
        float bottomMask = smoothstep(0.72, 1.0, uv.y);
        overPremul(acc, accA,
                   mix(paletteAt(0.26), vec3(1.0), 0.24),
                   0.20 * bottomMask * uAlpha);
        vec2 edgeQ = (uv - vec2(0.5)) * vec2(0.86, 1.06);
        float edgeMask = smoothstep(0.46, 1.0, length(edgeQ));
        overPremul(acc, accA, grade(paletteAt(0.10), 0.34),
                   0.24 * edgeMask * uAlpha);

        // A low left shelf bends upward between 30% and 95% of the width.
        // The small travelling terms give the silk its slow, non-mechanical
        // undulation without changing the reference silhouette.
        float bend = smoothstep(0.30, 0.95, u);
        float center = 0.760 - 0.210 * bend;
        center += scale * (0.012 * sin(u * TAU * 0.70 + flow)
            + 0.007 * sin(u * TAU * 1.45 - phase * TAU * 0.20 + 0.9)
                * variation
            + 0.003 * sin(u * TAU * 2.90 + phase * TAU * 0.40 + 2.1)
                * variation * detail);
        float halfW = 0.126 * (1.0 - 0.08 * u)
            * (0.94 + 0.06 * variation
                * sin(u * TAU * 0.60 - phase * TAU * 0.10 + 1.4))
            * (0.88 + 0.12 * scale);
        float edgeGain = smoothstep(0.0, 0.18, u)
            * (0.72 + 0.28 * (1.0 - smoothstep(0.65, 1.0, u)));
        float q = (uv.y - center) / max(halfW, 0.0001);

        float shimmer = 0.5 + 0.5
            * sin(u * TAU * 0.80 - phase * TAU * 0.30 + 1.0);
        float grain = 1.0
            + 0.06 * sin(q * 9.0 + u * TAU * 1.70 + phase * TAU * 0.30)
                * (0.75 + 0.25 * detail)
            + 0.035 * sin(q * 17.0 - u * TAU * 0.90 + phase * TAU * 0.20)
                * (0.65 + 0.35 * detail);
        // Broad silk creases inside the sheet, not just the fine fold lines.
        // They are deliberately low frequency so they survive the 288x162
        // pattern target without aliasing into a dotted texture.
        float crease = 0.88 + 0.12
            * sin(q * 8.0 + u * TAU * 1.20 + flow * 0.50);
        float dSheet = (q - 0.16) / 1.25;
        float dCrest = (q + 0.45) / 0.36;
        float dHalo = (q + 0.05) / 1.25;
        float dBloom = (q - 0.16) / 1.90;
        float dSheet2 = (q - 0.78) / 0.72;
        float dUnder = (q - 0.40) / 0.62;
        float sheet = exp(-dSheet * dSheet) * grain * crease;
        float crest = exp(-dCrest * dCrest);
        float halo = exp(-dHalo * dHalo);
        float bloom = exp(-dBloom * dBloom);
        float sheet2 = exp(-dSheet2 * dSheet2);
        float under = exp(-dUnder * dUnder);
        float cloud = 0.72 + 0.28
            * sin(u * TAU * 1.10 + q * 3.2 + flow * 0.50);

        vec3 base = grade(paletteAt(0.04 + u * 0.36 + phase * 0.05), 0.05);
        vec3 body = mix(base, vec3(1.0), 0.50 + 0.08 * shimmer);
        vec3 haloCol = mix(base, vec3(1.0), 0.18);
        vec3 bloomCol = mix(base, vec3(1.0), 0.34);
        vec3 lowerCol = mix(base, vec3(1.0), 0.22);
        vec3 underCol = mix(base, vec3(1.0), 0.34);
        vec3 crestCol = mix(base, vec3(1.0), 0.72 + 0.05 * shimmer);

        // A wide translucent body, a bright upper fold, a lower veil and a
        // second soft under-fold. The sheet fades at the left edge the way the
        // reference wave emerges from the dark field, and eases back slightly
        // on the right without disappearing.
        overPremul(acc, accA, bloomCol,
                   bloom * 0.10 * edgeGain * uAlpha);
        overPremul(acc, accA, body,
                   sheet * 0.56 * cloud * edgeGain * uAlpha);
        overPremul(acc, accA, haloCol,
                   halo * 0.18 * edgeGain * uAlpha);
        overPremul(acc, accA, lowerCol,
                   sheet2 * 0.20 * edgeGain * uAlpha);
        overPremul(acc, accA, underCol,
                   under * 0.18 * edgeGain * uAlpha);
        overPremul(acc, accA, crestCol,
                   crest * 0.44 * edgeGain * uAlpha);

        // Five fine folds at the tuned detail, seven above 100, three below
        // 45%. Their positions are biased below the leading edge and drift
        // independently, so they read as silk creases instead of parallel
        // rails. Closeness packs them toward the crest; low values spread them
        // across the sheet rather than off it.
        float foldScale = closeness >= 1.0
            ? 1.0 - 0.65 * min(closeness - 1.0, 1.0)
            : 1.0 + 0.25 * (1.0 - closeness) / 0.75;
        float midGate = smoothstep(0.45, 0.85, detail);
        float extraGate = smoothstep(1.00, 1.35, detail);
        for (int i = 0; i < 7; ++i) {
            float gate = (i == 1 || i == 5) ? midGate
                : ((i == 0 || i == 6) ? extraGate : 1.0);
            if (gate <= 0.001) continue;
            float fi = float(i);
            float pos = (-0.62 + fi * 0.24
                    + 0.035 * sin(fi * 2.3 + 0.7))
                    * foldScale * (1.0 - 0.16 * u)
                + 0.12 * sin(fi * 1.7 + u * 7.3 + flow)
                + 0.035 * sin(u * 3.2 + fi * 2.1);
            float lineW = 0.044 + 0.013 * (2.0 - abs(fi - 3.0));
            float d = (q - pos) / lineW;
            float line = exp(-d * d);
            float lineSheen = max(0.0, 1.0 - abs(pos + 0.45) / 0.95);
            lineSheen *= lineSheen;
            float a = line * (0.26 + 0.11 * lineSheen + 0.03 * shimmer)
                * gate * edgeGain * uAlpha;
            if (a <= 0.002) continue;
            vec3 lineBase = grade(
                paletteAt(0.05 + u * 0.36 + fi * 0.055 + phase * 0.05),
                0.055);
            vec3 c = mix(lineBase, vec3(1.0),
                         0.40 + 0.18 * lineSheen + 0.05 * shimmer);
            overPremul(acc, accA, c, a);
        }
    } else if (style == 8) {
        // Mesh: a full-screen colour field made from four broad palette pools.
        // The upper-left pool stays warm, the centre is magenta, the right
        // cools into blue and the lower bloom sinks into navy. A slow domain
        // warp drifts the pools without ever exposing a hard boundary; all
        // colours still come from Gradient color 1..5, and the saturation lift
        // keeps the harmonised palette as vivid as the reference.
        // Two and four exact cycles across the 20-unit ambient clock: enough
        // drift to read as a living field, with no snap at the phase wrap.
        float flow = phase * TAU * 0.10;
        float flow2 = phase * TAU * 0.20;
        float va = variation;
        float drift = 0.021 * (0.70 + 0.30 * scale);
        vec2 c0 = vec2(0.04, 0.02)
            + vec2(sin(flow + 0.20 * va), cos(flow + 0.90 * va)) * drift;
        vec2 c1 = vec2(0.39, 0.25)
            + vec2(sin(flow + 1.70 + 0.40 * va),
                   cos(flow2 + 0.40 - 0.30 * va)) * drift * 0.90;
        vec2 c2 = vec2(1.02, 0.40)
            + vec2(sin(flow2 + 2.40 + 0.30 * va),
                   cos(flow + 1.10 + 0.50 * va)) * drift;
        vec2 c3 = vec2(0.47, 1.03)
            + vec2(sin(flow + 0.80 + 0.20 * va),
                   cos(flow2 + 2.00 - 0.40 * va)) * drift * 0.80;

        float warp = (0.024 + 0.012 * detail)
            * (0.15 + 0.85 * min(va, 1.0))
            * (0.80 + 0.20 * scale);
        vec2 q = uv;
        q.x += sin(uv.y * 3.2 + flow + 0.5) * warp
            + sin(uv.y * 6.4 - flow2 + 1.4) * warp * 0.35;
        q.y += cos(uv.x * 3.0 - flow + 1.1) * warp
            + cos(uv.x * 6.2 + flow2 + 0.3) * warp * 0.35;

        // Higher closeness narrows the pools around their centres; lower
        // spreads their influence farther across the field. 1.0 is tuned.
        float pack = clamp(closeness - 1.0, 0.0, 1.0);
        float spread = clamp((1.0 - closeness) / 0.75, 0.0, 1.0);
        float sharp = 2.55 + 0.90 * pack - 0.55 * spread;
        float broad = 0.78 + 0.22 * scale;
        float r0x = 0.46 * broad;
        float r0y = 0.40 * broad;
        float r1x = 0.40 * broad;
        float r1y = 0.36 * broad;
        float r2x = 0.40 * broad;
        float r2y = 0.40 * broad;
        float r3x = 0.55 * broad;
        float r3y = 0.38 * broad;
        float d0x = (q.x - c0.x) / r0x;
        float d0y = (q.y - c0.y) / r0y;
        float d1x = (q.x - c1.x) / r1x;
        float d1y = (q.y - c1.y) / r1y;
        float d2x = (q.x - c2.x) / r2x;
        float d2y = (q.y - c2.y) / r2y;
        float d3x = (q.x - c3.x) / r3x;
        float d3y = (q.y - c3.y) / r3y;
        float w0 = 1.20 * exp(-(d0x * d0x + d0y * d0y) * sharp);
        float w1 = 0.95 * exp(-(d1x * d1x + d1y * d1y) * sharp);
        float w2 = 1.05 * exp(-(d2x * d2x + d2y * d2y) * sharp);
        float w3 = 1.05 * exp(-(d3x * d3x + d3y * d3y) * sharp);
        float sum = w0 + w1 + w2 + w3 + 1e-4;
        vec3 c = (paletteAt(0.00) * w0 + paletteAt(0.18) * w1
            + paletteAt(0.40) * w2 + paletteAt(0.76) * w3) / sum;

        // A very low-frequency veil stops the pools reading as clean bands.
        float cloud = 0.5 + 0.5
            * sin(q.x * TAU * 0.80 + q.y * TAU * 0.50 + flow)
            * sin(q.x * TAU * 0.45 - q.y * TAU * 0.75 + 1.3);
        c = mix(c, paletteAt(0.28), 0.08 * cloud * min(va, 1.0));

        float luma = dot(c, kLuma);
        c = clamp(mix(vec3(luma), c, 1.32), 0.0, 1.0);

        // Darken the lower centre more than the blue right edge, so the floor
        // is a soft navy island instead of a straight horizontal band.
        float darkCentre = (q.x - 0.35) / 0.30;
        float darkRight = (q.x - 0.90) / 0.25;
        float darkThreshold = 0.62
            - 0.15 * exp(-darkCentre * darkCentre)
            + 0.08 * exp(-darkRight * darkRight);
        float dark = smoothstep(darkThreshold, 1.10, q.y);
        c = mix(c, kDeep, clamp(0.04 + 0.18 * dark, 0.0, 1.0));

        float warmX = (q.x - 0.15) / 0.42;
        float warmY = (q.y - 0.10) / 0.40;
        float warm = exp(-(warmX * warmX + warmY * warmY) * 4.0);
        c = mix(c, paletteAt(0.00), 0.10 * warm);

        // Mesh does not receive the wallpaper compensation boost, so this
        // keeps the wallpaper visible at 100%; Pattern strength can still
        // raise the field to fully opaque.
        float a = (0.80 + 0.05 * (detail - 1.0)) * uAlpha;
        overPremul(acc, accA, c, a);
    }

    outColor = resolve(acc, accA);
}
