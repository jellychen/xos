#version 450
layout(set=0, binding=0) uniform sampler2D source;
layout(push_constant) uniform Parameters { vec2 stepSize; } params;
layout(location=0) in vec2 texcoord;
layout(location=0) out vec4 outputColor;

float luma(vec2 offset) {
    return dot(textureLod(source, texcoord + params.stepSize * offset, 0).rgb,
               vec3(0.299, 0.587, 0.114));
}

void main() {
    vec4 center = textureLod(source, texcoord, 0);
    float mid = dot(center.rgb, vec3(0.299, 0.587, 0.114));
    float a = luma(vec2(-1, -1));
    float b = luma(vec2(1, -1));
    float c = luma(vec2(-1, 1));
    float d = luma(vec2(1, 1));
    float low = min(mid, min(min(a, b), min(c, d)));
    float high = max(mid, max(max(a, b), max(c, d)));
    if (high - low < max(0.03125, high * 0.125)) {
        outputColor = center;
        return;
    }

    // Sample parallel to the estimated edge. Reject offsets that overshoot local contrast.
    vec2 edge = vec2(c + d - a - b, a + c - b - d);
    float reduce = max((a + b + c + d) / 32, 1.0 / 128.0);
    edge /= min(abs(edge.x), abs(edge.y)) + reduce;
    edge = clamp(edge, vec2(-8), vec2(8)) * params.stepSize;
    vec4 inner = 0.5 * (textureLod(source, texcoord + edge / 6, 0) +
                        textureLod(source, texcoord - edge / 6, 0));
    vec4 outer = inner * 0.5 + 0.25 * (textureLod(source, texcoord + edge * 0.5, 0) +
                                        textureLod(source, texcoord - edge * 0.5, 0));
    float filtered = dot(outer.rgb, vec3(0.299, 0.587, 0.114));
    outputColor = filtered < low || filtered > high ? inner : outer;
}
