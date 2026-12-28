#version 450
layout(std430, set = 0, binding = 0) buffer Out {
    uint counter;
    uint vals[8];
} outb;
void main() {
    uint idx = uint(gl_VertexIndex);
    if (idx < 8u) {
        outb.vals[idx] = idx * 7u + 3u;
    }
    atomicAdd(outb.counter, 1u);
    vec2 p = vec2((gl_VertexIndex << 1) & 2, gl_VertexIndex & 2);
    gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);
}
