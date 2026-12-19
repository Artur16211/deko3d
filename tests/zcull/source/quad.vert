#version 460
// A triangle over the whole viewport at the depth in z.x
layout (std140, binding = 0) uniform Depth { vec4 z; };
void main()
{
	vec2 p = vec2(float(gl_VertexID & 1) * 4.0 - 1.0, float(gl_VertexID & 2) * 2.0 - 1.0);
	gl_Position = vec4(p, z.x, 1.0);
}
