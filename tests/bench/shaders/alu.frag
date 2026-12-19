#version 460
// A chain of 4 * 2 * n.x dependent multiply-adds per pixel, for ALU throughput
layout (location = 0) out vec4 color;
layout (std140, binding = 0) uniform Params { vec4 a; ivec4 n; };
void main()
{
	vec4 x = gl_FragCoord.xyxy * a.x;
	for (int i = 0; i < n.x; i ++)
	{
		x = x * a.y + a.z;
		x = x * a.w + a.y;
	}
	color = x;
}
