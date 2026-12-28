#version 450
layout(std430, set = 0, binding = 0) buffer Out {
    uint m[2][64];
} outb;
layout(push_constant) uniform PC { uint slot; } pc;
void main() {
    uint px = uint(gl_FragCoord.y) * 8u + uint(gl_FragCoord.x);
    outb.m[pc.slot][px] = uint(gl_SampleMaskIn[0]);
}
