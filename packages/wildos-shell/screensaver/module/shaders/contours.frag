#version 440

// Contours: the lines of a map over ground that is slowly moving, every
// fourth one heavier. The ground is a sum of waves, so how far a pixel is
// from its nearest line follows from the height there and the slope.

layout(location = 0) in vec2 qt_TexCoord0;
layout(location = 0) out vec4 fragColor;

layout(std140, binding = 0) uniform buf {
    mat4 qt_Matrix;
    float qt_Opacity;
    vec2 size;
    // How many of the item's pixels one of the map's covers.
    float unit;
    // The height between one line and the next.
    float interval;
    // Where each of the four waves has got to, 0 to 2 pi.
    vec4 waves;
    vec4 ground;
    vec4 ink;
};

float line(float d, float width, float px)
{
    return clamp(0.5 * (width + px) - d, 0.0, min(width, px)) / px;
}

void main()
{
    // The map's middle is 640, 360, where the ring shaped wave starts.
    vec2 p = (qt_TexCoord0 - 0.5) * size / unit + vec2(960.0, 540.0);
    float px = length(vec2(dFdx(qt_TexCoord0.y), dFdy(qt_TexCoord0.y))) * size.y / unit;

    vec2 out_ = p - vec2(640.0, 360.0);
    // Rounded off in the middle, or the lines would come to a point there.
    float r = sqrt(dot(out_, out_) + 50.0);
    vec4 at = vec4(p.x * 0.0042, p.y * 0.0061, (p.x + p.y) * 0.0031, r * 0.0056) + waves;
    float height = dot(sin(at), vec4(1.0));
    vec4 lean = cos(at) * vec4(0.0042, 0.0061, 0.0031, 0.0056);
    float slope = length(vec2(lean.x + lean.z, lean.y + lean.z) + lean.w * out_ / r);

    float level = floor(height / interval + 0.5);
    float off = abs(height - level * interval);
    // The distance to the line, with the ground curving as it does on
    // average: where it is flat, at the top of a hill, off / slope alone
    // would fill the whole top in.
    const float curve = 5e-5;
    float d = (sqrt(slope * slope + 2.0 * curve * off) - slope) / curve;
    bool major = mod(level, 4.0) < 0.5;
    // In a preview they are kept wide enough to see.
    float cover = line(d, max(major ? 1.6 : 1.0, 0.5 * px), px) * (major ? 0.8 : 0.34);
    fragColor = vec4(mix(ground.rgb, ink.rgb, cover), 1.0) * qt_Opacity;
}
