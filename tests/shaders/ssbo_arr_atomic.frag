#version 460 core
#extension GL_EXT_nonuniform_qualifier : require
layout(set = 0, binding = 0, std140) uniform UBO { vec4 scale; } ubo;
layout(set = 0, binding = 1) uniform sampler2D tex;
layout(set = 0, binding = 2, std430) restrict buffer E { uint arr[]; } e[256];
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 fragColor;
void main() {
    uint slot = nonuniformEXT(2u + (uint(gl_FragCoord.x) & 3u));
    atomicAdd(e[slot].arr[0u], 1u);
    uint v = e[2].arr[1u];
    vec4 t = texture(tex, vUv);
    fragColor = vec4(t.r, float(v) / 255.0, ubo.scale.z, 1.0);
}
