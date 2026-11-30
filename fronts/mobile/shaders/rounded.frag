#version 440

// A picture with rounded corners, cut as it's drawn (CrossfadeImage): the
// picture itself stays square, so the radius is the item's at any size, and
// nothing rounded is kept. Without a layer of its own, for a list's worth of
// covers to scroll for free.

layout(location = 0) in vec2 qt_TexCoord0;
layout(location = 0) out vec4 fragColor;

layout(std140, binding = 0) uniform buf {
    mat4 qt_Matrix;
    float qt_Opacity;
    float radius;        // in item pixels
    vec2 size;           // the item, in item pixels
    vec4 qt_SubRect_source;
};

layout(binding = 1) uniform sampler2D source;

// Signed distance to a rounded box centered on 0 with half-size b.
float roundedBox(vec2 p, vec2 b, float r)
{
    vec2 q = abs(p) - b + r;
    return length(max(q, 0.0)) + min(max(q.x, q.y), 0.0) - r;
}

void main()
{
    vec2 px = qt_TexCoord0 * size;
    float d = roundedBox(px - size * 0.5, size * 0.5, min(radius, min(size.x, size.y) * 0.5));
    // One screen pixel of antialiasing, whatever the item is scaled by.
    float aa = max(fwidth(d), 0.0001);
    float coverage = clamp(0.5 - d / aa, 0.0, 1.0);
    vec2 uv = qt_SubRect_source.xy + qt_TexCoord0 * qt_SubRect_source.zw;
    // Premultiplied, as the texture is.
    fragColor = texture(source, uv) * coverage * qt_Opacity;
}
