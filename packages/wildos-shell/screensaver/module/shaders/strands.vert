#version 440

layout(location = 0) in vec4 vertex;
layout(location = 1) in float side;
layout(location = 2) in vec4 colour;

layout(location = 0) out float across;
layout(location = 1) out vec4 tint;

layout(std140, binding = 0) uniform buf {
    mat4 qt_Matrix;
    float qt_Opacity;
    float width;
};

void main()
{
    across = side;
    tint = colour * qt_Opacity;
    gl_Position = qt_Matrix * vertex;
}
