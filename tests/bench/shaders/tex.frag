#version 460
// n.x dependent texture fetches mixed with arithmetic, for texture plus ALU throughput
layout (location = 0) out vec4 color;
layout (std140, binding = 0) uniform Params { vec4 a; ivec4 n; };
layout (binding = 0) uniform sampler2D tex;
void main()
{
	vec2 uv = gl_FragCoord.xy * a.x;
	vec4 sum = vec4(0.0);
	for (int i = 0; i < n.x; i ++)
	{
		vec4 t = textureLod(tex, uv, 0.0);
		sum = sum * a.y + t;
		uv = uv * a.z + t.xy * a.w;
	}
	color = sum;
}
