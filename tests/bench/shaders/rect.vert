#version 460
// A rectangle (a 4 vertex triangle strip) from (r.x, r.y) to (r.z, r.w) in clip space, at depth z.x
layout (std140, binding = 0) uniform Rect { vec4 r; vec4 z; };
void main()
{
	vec2 p = vec2((gl_VertexID & 1) != 0 ? r.z : r.x, (gl_VertexID & 2) != 0 ? r.w : r.y);
	gl_Position = vec4(p, z.x, 1.0);
}
