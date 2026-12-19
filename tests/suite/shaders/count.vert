#version 460
// Counts its invocations and adds up gl_BaseVertex, gl_BaseInstance and gl_InstanceID, for the multi-draw checks
#extension GL_ARB_shader_draw_parameters : require
layout (std430, binding = 0) buffer Acc { uint count; uint sumBaseVertex; uint sumBaseInstance; uint sumInstanceId; };
void main()
{
	atomicAdd(count, 1u);
	atomicAdd(sumBaseVertex, uint(gl_BaseVertexARB));
	atomicAdd(sumBaseInstance, uint(gl_BaseInstanceARB));
	atomicAdd(sumInstanceId, uint(gl_InstanceID));
	gl_Position = vec4(0.0, 0.0, 0.0, 1.0);
	gl_PointSize = 1.0;
}
