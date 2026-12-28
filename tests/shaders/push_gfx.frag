#version 450
layout(set = 0, binding = 0) uniform U { vec4 c; } u;
layout(set = 0, binding = 1) uniform sampler2D tex;
layout(location = 0) out vec4 outColor;
void main() {
    outColor = u.c + texelFetch(tex, ivec2(0, 0), 0);
}
