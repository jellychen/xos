#version 450
layout(location = 0) in vec3 position;
layout(location = 1) in vec3 normal;
layout(location = 0) out vec3 color;

vec3 shade(vec3 direction) {
    float light = max(dot(normalize(direction), vec3(0.0, 1.0, 0.0)), 0.0);
    return mix(vec3(0.15, 0.2, 0.3), vec3(0.9, 0.72, 0.45), light);
}

void main() {
    color = shade(normal);
    gl_Position = vec4(position, 1.0);
}
