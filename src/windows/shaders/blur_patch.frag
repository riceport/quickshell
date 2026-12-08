#version 440

layout(location = 0) in vec2 qt_TexCoord0;
layout(location = 0) out vec4 fragColor;

layout(std140, binding = 0) uniform buf {
    mat4 qt_Matrix;
    float qt_Opacity;
    vec4 patchRect;
    vec2 fullSize;
    float cornerRadius;
    float noise;
    float brightness;
};

layout(binding = 1) uniform sampler2D source;

float hash(vec2 p) {
    vec3 p3 = fract(vec3(p.xyx) * 1689.1984);
    p3 += dot(p3, p3.yzx + 33.33);
    return fract((p3.x + p3.y) * p3.z);
}

void main() {
    vec2 local = qt_TexCoord0 * patchRect.zw;
    vec2 uv = (patchRect.xy + local) / fullSize;
    vec4 pixColor = texture(source, uv);

    float noiseAmount = hash(uv) - 0.5;
    pixColor.rgb += noiseAmount * noise * pixColor.a;
    pixColor.rgb *= min(1.0, brightness);

    vec2 half_ = patchRect.zw * 0.5;
    float r = min(cornerRadius, min(half_.x, half_.y));
    vec2 q = abs(local - half_) - (half_ - vec2(r));
    float dist = length(max(q, 0.0)) + min(max(q.x, q.y), 0.0) - r;
    float coverage = clamp(0.5 - dist, 0.0, 1.0);

    fragColor = pixColor * coverage * qt_Opacity;
}
