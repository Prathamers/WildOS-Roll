#version 440

// Sunset: a sun with slits moving down it, hills, a few stars and a grid
// floor running towards them. Lengths given in pixels are those of a screen
// 1080 pixels high; "unit" is how many of the item's pixels one of them
// covers, so every size of screen shows the same picture.

layout(location = 0) in vec2 qt_TexCoord0;
layout(location = 0) out vec4 fragColor;

layout(std140, binding = 0) uniform buf {
    mat4 qt_Matrix;
    float qt_Opacity;
    vec2 size;
    float unit;
    // How far the floor has moved, in lines (0 to 1).
    float road;
    // How far the slits have moved, in slits (0 to 1).
    float slits;
    // Seconds, starting again every 200 pi: each star's twinkle runs a whole
    // number of times in that, so the restart does not show.
    float twinkle;
    float hills;
    vec4 skyTop;
    vec4 skyMiddle;
    vec4 skyLow;
    vec4 sunTop;
    vec4 sunMiddle;
    vec4 sunLow;
    vec4 glow;
    vec4 hill;
    vec4 ground;
    vec4 hazeNear;
    vec4 hazeFar;
    vec4 grid;
    vec4 horizon;
};

float hash(vec2 p)
{
    p = fract(p * vec2(123.34, 456.21));
    p += dot(p, p + 45.32);
    return fract(p.x * p.y);
}

vec3 three(vec3 a, vec3 b, vec3 c, float at, float t)
{
    return t < at ? mix(a, b, clamp(t / at, 0.0, 1.0)) : mix(b, c, clamp((t - at) / (1.0 - at), 0.0, 1.0));
}

// How much of a pixel this size a line this wide covers, its middle this far
// from the pixel's.
float line(float d, float width, float px)
{
    return clamp(0.5 * (width + px) - abs(d), 0.0, min(width, px)) / px;
}

// The same line blurred: the grid's glow.
float blurred(float d, float width, float sigma)
{
    return width / (sigma * 2.5066283) * exp(-0.5 * d * d / (sigma * sigma));
}

// How much of the pixel around p lies between a and b.
float between(float p, float a, float b, float px)
{
    return clamp(min(p + 0.5 * px, b) - max(p - 0.5 * px, a), 0.0, px) / px;
}

float erf(float x)
{
    float a = abs(x);
    float t = 1.0 + a * (0.278393 + a * (0.230389 + a * (0.000972 + a * 0.078108)));
    t *= t;
    return sign(x) * (1.0 - 1.0 / (t * t));
}

float hillHeight(float corner)
{
    float x = corner * size.x / 60.0;
    float away = abs(x - 0.5 * size.x) / (0.5 * size.x);
    x /= unit;
    return (sin(x * 0.011) * 0.5 + sin(x * 0.027 + 2.0) * 0.3 + 1.0) * size.y * 0.05 * (0.25 + away * 1.3);
}

vec3 stars(vec3 c, vec2 p, float px)
{
    // The top half in 70 squares with two stars in each.
    vec2 cell = size * vec2(0.1, 0.5 / 7.0);
    vec2 id = floor(p / cell);
    if (id.y > 6.0) {
        return c;
    }
    for (int i = 0; i < 2; ++i) {
        vec2 n = id + float(i) * vec2(31.0, 17.0) + 1.0;
        float width = mix(0.4, 1.4, hash(n + 5.3));
        vec2 at = id * cell + vec2(hash(n), hash(n + 9.7)) * (cell - width * unit);
        float cover = between(p.x, at.x, at.x + width * unit, px) * between(p.y, at.y, at.y + width * unit, px);
        float rate = floor(width * 100.0 + 0.5) / 100.0;
        c = mix(c, vec3(1.0), cover * (0.35 + 0.35 * sin(twinkle * rate + hash(n + 3.1) * 40.0)));
    }
    return c;
}

vec3 above(vec2 p, float px, float far)
{
    vec3 c = three(skyTop.rgb, skyMiddle.rgb, skyLow.rgb, 0.55, p.y / far);
    c = stars(c, p, px);

    vec2 centre = vec2(0.5 * size.x, far - 0.26 * 0.42 * size.y);
    float r = 0.26 * size.y;
    float out_ = length(p - centre) - r;
    float sigma = 30.0 * unit;
    c = mix(c, glow.rgb, 0.5 - 0.5 * erf((out_ + 0.5 * sigma * sigma / r) / (sigma * 1.4142136)));
    vec3 sun = three(sunTop.rgb, sunMiddle.rgb, sunLow.rgb, 0.5, (p.y - centre.y + r) / (2.0 * r));
    c = mix(c, sun, clamp(0.5 - out_ / px, 0.0, 1.0));
    float across = between(p.x, centre.x - r - 2.0 * unit, centre.x + r + 2.0 * unit, px);
    if (across > 0.0) {
        // Those further down are below the horizon.
        for (int i = 0; i < 5; ++i) {
            float k = (float(i) + slits) / 7.0;
            float top = centre.y + r * (-0.05 + k * 1.05);
            c = mix(c, skyMiddle.rgb, across * between(p.y, top, top + r * (0.012 + k * 0.07), px));
        }
    }

    if (hills > 0.5) {
        float corner = p.x / size.x * 60.0;
        float a = hillHeight(floor(corner));
        float b = hillHeight(floor(corner) + 1.0);
        float slope = (b - a) * 60.0 / size.x;
        float under = p.y - (far - mix(a, b, fract(corner)));
        c = mix(c, hill.rgb, clamp(under / (px * sqrt(1.0 + slope * slope)) + 0.5, 0.0, 1.0));
    }
    return c;
}

// The grid's lines (x) and their glow (y).
vec2 lines(vec2 p, float px, float far)
{
    float deep = size.y - far;
    float q = max(p.y - far, 0.0) / deep;
    float width = 1.3 * unit;
    float sigma = 4.0 * unit;
    vec2 sideways = vec2(0.0);
    vec2 away = vec2(0.0);

    float n = floor(16.0 * pow(q, 1.0 / 2.4) - road + 0.5);
    for (int i = -3; i <= 3; ++i) {
        float k = n + float(i);
        if (k < 0.0 || k > 15.0) {
            continue;
        }
        float d = p.y - (far + deep * pow((k + road) / 16.0, 2.4));
        sideways += vec2(line(d, width, px), blurred(d, width, sigma));
    }

    float gap = size.x * (0.012 + 0.148 * q);
    float x = p.x - 0.5 * size.x;
    n = clamp(floor(x / gap + 0.5), -18.0, 18.0);
    // Their glow stops where they do, at the horizon.
    float end = 0.5 + 0.5 * erf((p.y - far) / (sigma * 1.4142136));
    for (int i = -5; i <= 5; ++i) {
        float k = n + float(i);
        if (abs(k) > 18.5) {
            continue;
        }
        float lean = k * size.x * 0.148 / deep;
        float d = (x - k * gap) / sqrt(1.0 + lean * lean);
        away += vec2(p.y > far ? line(d, width, px) : 0.0, end * blurred(d, width, sigma));
    }
    sideways = min(sideways, 1.0);
    away = min(away, 1.0);
    return sideways + away - sideways * away;
}

void main()
{
    vec2 p = qt_TexCoord0 * size;
    // The size of one of the screen's own pixels.
    float px = size.y * length(vec2(dFdx(qt_TexCoord0.y), dFdy(qt_TexCoord0.y)));
    float far = 0.58 * size.y;

    vec3 c;
    if (p.y < far) {
        c = above(p, px, far);
    } else {
        float q = (p.y - far) / (size.y - far);
        // Pink at the horizon, violet half way down, nothing at the bottom.
        vec4 haze = q < 0.5 ? mix(vec4(hazeNear.rgb, 0.45), vec4(hazeFar.rgb, 0.1), q * 2.0)
                            : mix(vec4(hazeFar.rgb, 0.1), vec4(0.0), q * 2.0 - 1.0);
        c = mix(ground.rgb, haze.rgb, haze.a);
    }
    if (p.y > far - 16.0 * unit) {
        vec2 net = lines(p, px, far);
        c = mix(c, grid.rgb, 0.75 * net.y);
        c = mix(c, grid.rgb, 0.75 * net.x);
        c = mix(c, horizon.rgb, 0.9 * line(p.y - far, 2.0 * unit, px));
    }
    // Half a step of noise, so the dark sky shows no bands.
    c += (hash(floor(p / px)) - 0.5) / 255.0;
    fragColor = vec4(clamp(c, 0.0, 1.0), 1.0) * qt_Opacity;
}
