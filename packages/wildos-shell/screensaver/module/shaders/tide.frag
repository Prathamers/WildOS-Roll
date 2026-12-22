#version 440

// Tide: open sea under a low moon. The water is real swell, twelve waves
// each dragging the next, so the moonlight breaks up on it by itself.
// Everything that grows with time comes in already wrapped, so it moves as
// smoothly after a day as in the first minute.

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
    // A new pattern of film grain for each frame.
    float grain;
    // How steep the waves are: 1 for a normal sea.
    float swell;
    // 1 with cloud, 0 with a clear sky.
    float cloud;
    // How far each wave has come, 0 to 2 pi.
    vec4 wavesA;
    vec4 wavesB;
    vec4 wavesC;
    // How far the cloud has drifted, for each of its five layers of noise,
    // 0 to 1024.
    vec4 driftA;
    vec4 driftB;
    vec2 driftC;
};

vec3 MD;

float sq(float x) { return x * x; }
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

// The same noise repeating every 1024 each way, for the drift to run round
// in.
vec2 tile(vec2 i) { return i - 1024.0 * floor((i + 200.0) / 1024.0); }
float vnTiled(vec2 p)
{
    vec2 i = floor(p), f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    vec2 a = tile(i), b = tile(i + 1.0);
    return mix(mix(h2(a), h2(vec2(b.x, a.y)), f.x), mix(h2(vec2(a.x, b.y)), h2(b), f.x), f.y);
}
float clouds(vec2 p)
{
    float s = 0.5 * vnTiled(p + driftA.xy);
    p = p * 2.03 + vec2(17.1, 9.2);
    s += 0.25 * vnTiled(p + driftA.zw);
    p = p * 2.03 + vec2(17.1, 9.2);
    s += 0.125 * vnTiled(p + driftB.xy);
    p = p * 2.03 + vec2(17.1, 9.2);
    s += 0.0625 * vnTiled(p + driftB.zw);
    p = p * 2.03 + vec2(17.1, 9.2);
    return s + 0.03125 * vnTiled(p + driftC);
}

// 1 up to a, falling to 0 at b.
float fall(float a, float b, float x) { return 1.0 - smoothstep(a, b, x); }

vec3 sky(vec3 rd, bool full)
{
    float y = max(rd.y, 0.0);
    vec3 c = mix(vec3(0.062, 0.094, 0.195), vec3(0.006, 0.012, 0.042), pow(y, 0.45));
    float m = max(dot(rd, MD), 0.0);
    c += vec3(0.30, 0.38, 0.62) * pow(m, 6.0) * 0.24;
    c += vec3(0.55, 0.63, 0.88) * pow(m, 60.0) * 0.36;
    if (full) {
        vec2 sp = rd.xy / rd.z * 70.0, id = floor(sp);
        float r = h2(id), b = smoothstep(0.86, 1.0, r);
        float d = length(fract(sp) - 0.5 - (vec2(h2(id + 3.1), h2(id + 7.7)) - 0.5) * 0.7);
        // In steps of a hundredth, so each star twinkles a whole number of
        // times before time starts again.
        float rate = floor((1.0 + r * 3.0) * 100.0 + 0.5) / 100.0;
        c += vec3(0.85, 0.9, 1.0) * sq(fall(0.0, max(0.05, 95.0 / size.y), d)) * b * (1.0 - pow(m, 5.0)) * smoothstep(0.02, 0.25, rd.y) * (0.8 + 0.2 * sin(time * rate + r * 60.0));
        float rr = 0.031, ang = acos(clamp(dot(rd, MD), -1.0, 1.0));
        if (ang < rr) {
            vec2 mu = (rd.xy - MD.xy) / rr;
            vec3 mc = vec3(1.0, 0.99, 0.94) * (0.72 + 0.38 * fbm(mu * 2.1 + 4.0)) * (1.0 - 0.16 * dot(mu, mu));
            c = mix(c, mc, fall(rr * 0.94, rr, ang));
        }
    }
    c += vec3(0.9, 0.93, 1.0) * pow(m, 700.0) * (full ? 0.0 : 0.55);
    if (cloud > 0.5 && rd.y > 0.004) {
        vec2 cp = rd.xz / (rd.y + 0.09) * 0.85;
        float cl = smoothstep(0.46, 0.76, clouds(cp * vec2(1.0, 2.3))) * smoothstep(0.0, 0.07, rd.y) * fall(0.22, 0.55, rd.y);
        c = mix(c, vec3(0.045, 0.064, 0.125) + vec3(0.60, 0.66, 0.86) * pow(m, 9.0) * 0.62, cl * 0.72);
    }
    return c;
}

float phase(int i)
{
    return i < 4 ? wavesA[i] : i < 8 ? wavesB[i - 4] : wavesC[i - 8];
}

// The height of the water.
float wh(vec2 pos)
{
    float it = 0.0, fr = 1.0, w = 1.0, sv = 0.0, sw = 0.0;
    for (int i = 0; i < 12; i++) {
        vec2 d = vec2(sin(it), cos(it));
        float x = dot(d, pos) * fr + phase(i), e = exp(sin(x) - 1.0);
        pos -= d * e * cos(x) * w * 0.38;
        sv += e * w;
        sw += w;
        w *= 0.82;
        fr *= 1.18;
        it += 1232.399963;
    }
    return sv / sw;
}

void main()
{
    // Pixels counted from the bottom, whichever way up the graphics API is.
    vec2 pixel = vec2(qt_TexCoord0.x, 1.0 - qt_TexCoord0.y) * size;
    vec2 p = (pixel - 0.5 * size) / size.y;
    // On an upright screen the moon comes in from the edge.
    MD = normalize(vec3(min(0.21, 0.18 * size.x / size.y), 0.20, 1.0));
    vec3 rd = normalize(vec3(p.x, p.y - 0.03, 1.5)), c;
    if (rd.y < 0.0) {
        float dist = 1.2 / (-rd.y);
        vec2 pos = rd.xz * dist * 1.3;
        float e = 0.012 + dist * 0.0040;
        float h0 = wh(pos), hx = wh(pos + vec2(e, 0.0)), hz = wh(pos + vec2(0.0, e));
        float amp = swell * 1.25 / (1.0 + dist * 0.020);
        vec3 n = normalize(vec3(-(hx - h0) / e * amp, 1.0, -(hz - h0) / e * amp));
        float F = 0.02 + 0.98 * pow(1.0 - max(dot(n, -rd), 0.0), 5.0);
        vec3 rf = reflect(rd, n);
        rf.y = abs(rf.y);
        vec3 base = vec3(0.004, 0.012, 0.030) + vec3(0.0, 0.018, 0.032) * h0;
        c = mix(base, sky(rf, false), F) + vec3(1.0, 0.97, 0.90) * pow(max(dot(rf, MD), 0.0), 900.0) * 1.5;
        c = mix(sky(normalize(vec3(rd.x, 0.002, rd.z)), false), c, exp(-dist * 0.004));
    } else {
        c = sky(rd, true);
    }
    vec2 q = p * vec2(0.8, 1.1);
    c *= 1.0 - 0.30 * dot(q, q);
    c = c * 1.15 + (h2(pixel + grain * 7.0) - 0.5) / 200.0;
    fragColor = vec4(clamp(c, 0.0, 1.0), 1.0) * qt_Opacity;
}
