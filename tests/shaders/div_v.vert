#version 450
layout(location=0) in vec2 pos;
layout(location=1) in vec4 instPos;
layout(location=2) in vec4 instColor;
layout(location=0) out vec4 col;
void main() { gl_Position = vec4(pos + instPos.xy, 0.0, 1.0); col = instColor; }
