#version 440

// Drift: a strand, as much of each pixel as it covers.

layout(location = 0) in float across;
layout(location = 1) in vec4 tint;
layout(location = 0) out vec4 fragColor;

layout(std140, binding = 0) uniform buf {
    mat4 qt_Matrix;
    float qt_Opacity;
    // In the screen's own pixels.
    float width;
};

void main()
{
    fragColor = tint * clamp(0.5 * (width + 1.0) - abs(across), 0.0, min(width, 1.0));
}
