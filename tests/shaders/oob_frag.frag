#version 450
layout(set = 0, binding = 0) uniform sampler2D texRG;
layout(location = 0) out vec4 outColor;
void main() {
    outColor = texelFetch(texRG, ivec2(-3, 999), 0);
}
