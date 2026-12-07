#version 440

layout(location = 0) in vec4 qt_Vertex;
layout(location = 1) in vec2 qt_MultiTexCoord0;

layout(location = 0) out vec2 v_texCoord;

layout(std140, binding = 0) uniform buf {
    mat4 qt_Matrix;
    vec4 rowR;
    vec4 rowG;
    vec4 rowB;
    vec4 yMetrics;
    vec4 cMetrics;
} ubuf;

void main()
{
    v_texCoord = qt_MultiTexCoord0;
    gl_Position = ubuf.qt_Matrix * qt_Vertex;
}
