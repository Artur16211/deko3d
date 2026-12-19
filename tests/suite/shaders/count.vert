#version 460
// Counts its invocations and adds up gl_BaseVertex and gl_BaseInstance, for the multi-draw checks
#extension GL_ARB_shader_draw_parameters : require
layout (std430, binding = 0) buffer Acc { uint count; uint sumBaseVertex; uint sumBaseInstance; uint pad; };
void main()
{
	atomicAdd(count, 1u);
	atomicAdd(sumBaseVertex, uint(gl_BaseVertexARB));
	atomicAdd(sumBaseInstance, uint(gl_BaseInstanceARB));
	gl_Position = vec4(0.0, 0.0, 0.0, 1.0);
	gl_PointSize = 1.0;
}
