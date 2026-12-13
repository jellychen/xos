#version 450
layout(location=0) flat in vec4 tint;
layout(location=1) in float weight;
layout(location=0) out vec4 color;

/**
 * @brief Round the coverage byte before applying it to the premultiplied tint.
 */
void main() {
    color = floor((tint * round(weight) + 127.0) / 255.0) / 255.0;
}
