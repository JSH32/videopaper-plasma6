#version 440

layout(location = 0) in vec2 v_texCoord;
layout(location = 0) out vec4 fragColor;

layout(std140, binding = 0) uniform buf {
    mat4 qt_Matrix;
    vec4 rowR;
    vec4 rowG;
    vec4 rowB;
    vec4 yMetrics;
    vec4 cMetrics;
} ubuf;

layout(binding = 1) uniform sampler2D texY;
layout(binding = 2) uniform sampler2D texU;
layout(binding = 3) uniform sampler2D texV;

float selectR8(vec4 pack, int lane)
{
    if (lane == 0) return pack.r;
    if (lane == 1) return pack.g;
    if (lane == 2) return pack.b;
    return pack.a;
}

vec2 selectUV(vec4 pack, int lane)
{
    return (lane == 0) ? pack.rg : pack.ba;
}

float samplePackedR8(sampler2D tex, vec2 uv, vec2 planeSize, float texW)
{
    vec2 p = clamp(uv * planeSize - 0.5, vec2(0.0), planeSize - 1.0);
    vec2 p0 = floor(p);
    vec2 f = p - p0;
    vec2 p1 = min(p0 + 1.0, planeSize - 1.0);

    float tx0 = floor(p0.x * 0.25);
    float tx1 = floor(p1.x * 0.25);
    int l0 = int(p0.x - tx0 * 4.0);
    int l1 = int(p1.x - tx1 * 4.0);

    float u0 = (tx0 + 0.5) / texW;
    float v0 = (p0.y + 0.5) / planeSize.y;
    float v1 = (p1.y + 0.5) / planeSize.y;

    vec4 r0a = texture(tex, vec2(u0, v0));
    vec4 r1a = texture(tex, vec2(u0, v1));
    vec4 r0b = (tx1 == tx0) ? r0a : texture(tex, vec2((tx1 + 0.5) / texW, v0));
    vec4 r1b = (tx1 == tx0) ? r1a : texture(tex, vec2((tx1 + 0.5) / texW, v1));

    float s00 = selectR8(r0a, l0);
    float s10 = selectR8(r0b, l1);
    float s01 = selectR8(r1a, l0);
    float s11 = selectR8(r1b, l1);

    return mix(mix(s00, s10, f.x), mix(s01, s11, f.x), f.y);
}

vec2 samplePackedNV12UV(sampler2D tex, vec2 uv, vec2 chromaSize, float uvTexW)
{
    vec2 p = clamp(uv * chromaSize - 0.5, vec2(0.0), chromaSize - 1.0);
    vec2 p0 = floor(p);
    vec2 f = p - p0;
    vec2 p1 = min(p0 + 1.0, chromaSize - 1.0);

    float tx0 = floor(p0.x * 0.5);
    float tx1 = floor(p1.x * 0.5);
    int l0 = int(p0.x - tx0 * 2.0);
    int l1 = int(p1.x - tx1 * 2.0);

    float u0 = (tx0 + 0.5) / uvTexW;
    float v0 = (p0.y + 0.5) / chromaSize.y;
    float v1 = (p1.y + 0.5) / chromaSize.y;

    vec4 r0a = texture(tex, vec2(u0, v0));
    vec4 r1a = texture(tex, vec2(u0, v1));
    vec4 r0b = (tx1 == tx0) ? r0a : texture(tex, vec2((tx1 + 0.5) / uvTexW, v0));
    vec4 r1b = (tx1 == tx0) ? r1a : texture(tex, vec2((tx1 + 0.5) / uvTexW, v1));

    vec2 s00 = selectUV(r0a, l0);
    vec2 s10 = selectUV(r0b, l1);
    vec2 s01 = selectUV(r1a, l0);
    vec2 s11 = selectUV(r1b, l1);

    return mix(mix(s00, s10, f.x), mix(s01, s11, f.x), f.y);
}

void main()
{
    float y;
    vec2 chroma;
    if (ubuf.yMetrics.w > 1.5) {
        y = texture(texY, v_texCoord).r;
        chroma = texture(texU, v_texCoord).rg;
    } else if (ubuf.yMetrics.w < 0.5) {
        y = samplePackedR8(texY, v_texCoord, ubuf.yMetrics.xy, ubuf.yMetrics.z);
        chroma = samplePackedNV12UV(texU, v_texCoord, ubuf.cMetrics.xy, ubuf.cMetrics.z);
    } else {
        y = samplePackedR8(texY, v_texCoord, ubuf.yMetrics.xy, ubuf.yMetrics.z);
        chroma.x = samplePackedR8(texU, v_texCoord, ubuf.cMetrics.xy, ubuf.cMetrics.z);
        chroma.y = samplePackedR8(texV, v_texCoord, ubuf.cMetrics.xy, ubuf.cMetrics.z);
    }

    vec3 yuv = vec3(y, chroma.x, chroma.y);
    vec3 rgb = vec3(
        dot(ubuf.rowR.xyz, yuv) + ubuf.rowR.w,
        dot(ubuf.rowG.xyz, yuv) + ubuf.rowG.w,
        dot(ubuf.rowB.xyz, yuv) + ubuf.rowB.w
    );

    fragColor = vec4(clamp(rgb, 0.0, 1.0), 1.0) * ubuf.cMetrics.w;
}
