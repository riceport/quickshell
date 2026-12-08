#version 440

layout(location = 0) in vec2 qt_TexCoord0;
layout(location = 0) out vec4 fragColor;

layout(std140, binding = 0) uniform buf {
    mat4 qt_Matrix;
    float qt_Opacity;
    float radius;
    vec2 halfpixel;
};

layout(binding = 1) uniform sampler2D source;

void main() {
    vec2 uv = qt_TexCoord0 / 2.0;
    vec4 sum = texture(source, uv + vec2(-halfpixel.x * 2.0, 0.0) * radius);
    sum += texture(source, uv + vec2(-halfpixel.x, halfpixel.y) * radius) * 2.0;
    sum += texture(source, uv + vec2(0.0, halfpixel.y * 2.0) * radius);
    sum += texture(source, uv + vec2(halfpixel.x, halfpixel.y) * radius) * 2.0;
    sum += texture(source, uv + vec2(halfpixel.x * 2.0, 0.0) * radius);
    sum += texture(source, uv + vec2(halfpixel.x, -halfpixel.y) * radius) * 2.0;
    sum += texture(source, uv + vec2(0.0, -halfpixel.y * 2.0) * radius);
    sum += texture(source, uv + vec2(-halfpixel.x, -halfpixel.y) * radius) * 2.0;
    fragColor = sum / 12.0;
}
