#version 440

// Night sky: the Milky Way over a mountain lake. The sky turns about one
// fixed star, the lake carries its reflection, and now and then a shooting
// star crosses. Everything that grows with time comes in already wrapped,
// so it moves as smoothly after a day as in the first minute.

layout(location = 0) in vec2 qt_TexCoord0;
layout(location = 0) out vec4 fragColor;

layout(std140, binding = 0) uniform buf {
    mat4 qt_Matrix;
    float qt_Opacity;
    // The size this is drawn at, which on a large screen is less than the
    // screen's.
    vec2 size;
    // Seconds, starting again every 200 pi.
    float time;
    // How far the sky has turned, 0 to 2 pi.
    float turn;
    // Which shooting star is next, and how far it has got (0 to 1 while it
    // shows).
    vec2 meteor;
    // The lake's two sets of ripples: 0 to 2 pi, and 0 to 1024.
    float ripple;
    float lap;
    // A new pattern of film grain for each frame.
    float grain;
    // 1 with the lake, 0 with only the mountains, which then sit lower.
    float lake;
};

const float LAKE = -0.27;
const vec2 POLE = vec2(0.30, 0.30);

float sq(float x) { return x * x; }
float h1(float n) { return fract(sin(n) * 43758.5453123); }
float h2(vec2 p) { p = fract(p * vec2(123.34, 456.21)); p += dot(p, p + 45.32); return fract(p.x * p.y); }
float vn(vec2 p)
{
    vec2 i = floor(p), f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    return mix(mix(h2(i), h2(i + vec2(1.0, 0.0)), f.x), mix(h2(i + vec2(0.0, 1.0)), h2(i + vec2(1.0, 1.0)), f.x), f.y);
}
float fbm(vec2 p)
{
    float a = 0.5, s = 0.0;
    for (int i = 0; i < 5; i++) {
        s += a * vn(p);
        p = p * 2.03 + vec2(17.1, 9.2);
        a *= 0.5;
    }
    return s;
}

// The same noise, repeating every 1024 upwards, for lap to run round in.
float row(float y) { return y - 1024.0 * floor((y + 960.0) / 1024.0); }
float vnLap(vec2 p)
{
    vec2 i = floor(p), f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    float y0 = row(i.y), y1 = row(i.y + 1.0);
    return mix(mix(h2(vec2(i.x, y0)), h2(vec2(i.x + 1.0, y0)), f.x), mix(h2(vec2(i.x, y1)), h2(vec2(i.x + 1.0, y1)), f.x), f.y);
}

// 1 up to a, falling to 0 at b.
float fall(float a, float b, float x) { return 1.0 - smoothstep(a, b, x); }

vec3 stars(vec2 q, float dens)
{
    vec3 c = vec3(0.0);
    for (int l = 0; l < 4; l++) {
        float fl = float(l), s = 9.0 + fl * fl * 13.0;
        vec2 g = q * s + fl * 17.3, id = floor(g), f = fract(g) - 0.5;
        float r = h2(id + fl * 71.3);
        float thr = (l == 0) ? 0.80 : mix(0.74, 0.16, dens);
        float b = smoothstep(thr, 1.0, r);
        if (b <= 0.0) {
            continue;
        }
        vec2 o = (vec2(h2(id + 3.1), h2(id + 7.7)) - 0.5) * 0.72;
        float d = length(f - o);
        float px = s / size.y;
        float rad = (mix(1.0, 1.9, b) + ((l == 0) ? 1.3 : 0.0)) * px;
        // In steps of a hundredth, so each star twinkles a whole number of
        // times before time starts again.
        float rate = floor((1.2 + r * 3.0) * 100.0 + 0.5) / 100.0;
        float tw = 0.78 + 0.22 * sin(time * rate + r * 90.0);
        float core = fall(0.0, rad, d);
        core *= core;
        float glow = (l == 0) ? b * 0.0012 / (d * d + 0.0012) * fall(0.1, 0.5, d) : 0.0;
        vec3 tint = mix(vec3(1.0), mix(vec3(1.0, 0.78, 0.58), vec3(0.66, 0.80, 1.0), h2(id + 11.0)), 0.75);
        c += tint * (core * (0.10 + 1.7 * b * b) * step(0.0001, b) + glow * 0.55) * tw * ((l == 0) ? 1.7 : 1.15 - fl * 0.2);
    }
    return c;
}

vec3 sky(vec2 p)
{
    float s = clamp((p.y - LAKE) / 0.77, 0.0, 1.0);
    vec3 c = mix(vec3(0.050, 0.080, 0.170), vec3(0.006, 0.010, 0.034), pow(s, 0.55));
    float ct = cos(turn), st0 = sin(turn);
    vec2 b = mat2(ct, -st0, st0, ct) * (p - POLE);
    float d = b.y - 0.10 + 0.07 * sin(b.x * 1.9 + 1.0);
    float mask = exp(-d * d / 0.030);
    float st = fbm(b * vec2(2.2, 5.5) + 3.0);
    float dust = fbm(b * vec2(3.5, 10.0) + 21.0);
    float lane = exp(-sq((d + 0.06 * (dust - 0.5)) / 0.045)) * smoothstep(0.36, 0.60, dust);
    float core = exp(-sq(b.x - 0.55) / 0.20) + 0.55 * exp(-sq(b.x + 0.75) / 0.30);
    float mw = mask * (0.28 + 1.9 * st * st) * (1.0 - 0.78 * lane);
    vec3 mwc = mix(vec3(0.30, 0.40, 0.74), vec3(1.0, 0.80, 0.58), clamp(core * mask * 1.2, 0.0, 1.0));
    c += mwc * mw * (0.22 + 0.34 * core);
    c += vec3(0.80, 0.22, 0.44) * smoothstep(0.56, 0.80, fbm(b * 4.0 + 50.0)) * mask * 0.13;
    c += stars(b, clamp(mask * (0.35 + st), 0.0, 1.0));
    float hz = exp(-(p.y - LAKE) * 7.0);
    c += vec3(0.05, 0.14, 0.13) * hz * 0.60;
    c += vec3(0.60, 0.32, 0.12) * exp(-(sq(p.x + 0.42) * 5.0 + sq(p.y + 0.20) * 55.0)) * 0.34;
    float k = meteor.x, u = meteor.y;
    if (u < 1.0) {
        vec2 a = vec2(mix(-0.7, 0.45, h1(k * 3.1 + 1.0)), mix(0.12, 0.45, h1(k * 5.7 + 2.0)));
        vec2 dr = normalize(vec2(mix(0.5, 1.0, h1(k * 9.1 + 3.0)) * ((h1(k + 4.0) > 0.5) ? 1.0 : -1.0), -mix(0.25, 0.6, h1(k * 2.3 + 5.0))));
        vec2 pa = p - (a + dr * u * 0.5);
        float hh = clamp(dot(pa, -dr) / 0.17, 0.0, 1.0);
        c += vec3(0.9, 0.95, 1.0) * fall(0.0, 0.0032, length(pa + dr * 0.17 * hh)) * (1.0 - hh) * sin(u * 3.14159) * 1.4;
    }
    return c;
}

vec3 scene(vec2 p)
{
    float px = 1.5 / size.y;
    float m1 = -0.215 + 0.215 * fbm(vec2(p.x * 1.5 + 4.0, 1.0));
    // The sky is most of the work: none where the mountains hide it.
    vec3 c = p.y > m1 - px ? sky(p) : vec3(0.0);
    c = mix(c, mix(vec3(0.066, 0.088, 0.160), vec3(0.030, 0.044, 0.098), smoothstep(LAKE, m1, p.y)), fall(m1 - px, m1 + px, p.y));
    float m2 = -0.255 + 0.135 * fbm(vec2(p.x * 2.6 + 30.0, 2.0));
    c = mix(c, mix(vec3(0.044, 0.060, 0.112), vec3(0.018, 0.027, 0.060), smoothstep(LAKE, m2, p.y)), fall(m2 - px, m2 + px, p.y));
    float tx = p.x * 150.0, th = h1(floor(tx) + 9.0);
    float m3 = -0.270 + 0.070 * fbm(vec2(p.x * 4.0 + 70.0, 3.0)) + (1.0 - abs(fract(tx) - 0.5) * 2.0) * (0.005 + 0.013 * th) * step(0.22, th);
    c = mix(c, vec3(0.006, 0.009, 0.022), fall(m3 - px, m3 + px, p.y));
    return c;
}

void main()
{
    // Pixels counted from the bottom, whichever way up the graphics API is.
    vec2 pixel = vec2(qt_TexCoord0.x, 1.0 - qt_TexCoord0.y) * size;
    vec2 p = (pixel - 0.5 * size) / size.y;
    vec3 c;
    if (lake < 0.5) {
        c = scene(p + vec2(0.0, 0.16));
    } else {
        if (p.y < LAKE) {
            float d = LAKE - p.y;
            float w = sin(d * 240.0 - ripple + sin(p.x * 7.0) * 1.5) * 0.0016 * (1.0 + d * 10.0) + (vnLap(vec2(p.x * 24.0, d * 160.0 - lap)) - 0.5) * 0.010 * (0.3 + d * 4.0);
            c = scene(vec2(p.x + w, LAKE + d + abs(w) * 0.5)) * 0.62 + vec3(0.003, 0.006, 0.014);
            c *= 1.0 - d * 0.8;
        } else {
            c = scene(p);
        }
        c = mix(c, vec3(0.085, 0.108, 0.175), exp(-abs(p.y - LAKE) * 70.0) * 0.42);
    }
    vec2 q = p * vec2(0.8, 1.1);
    c *= 1.0 - 0.32 * dot(q, q);
    c = c * 1.22 + (h2(pixel + grain * 7.0) - 0.5) / 200.0;
    fragColor = vec4(clamp(c, 0.0, 1.0), 1.0) * qt_Opacity;
}
