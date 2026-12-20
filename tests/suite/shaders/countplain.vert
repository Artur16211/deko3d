#version 460
// Counts its invocations and adds up gl_VertexID and gl_InstanceID, reading no draw parameters (gl_BaseVertex,
// gl_BaseInstance, gl_DrawID): a compiler that marks such programs lets the draw macros skip updating them
layout (std430, binding = 0) buffer Acc { uint count; uint sumVertexId; uint unused; uint sumInstanceId; };
void main()
{
	atomicAdd(count, 1u);
	atomicAdd(sumVertexId, uint(gl_VertexID));
	atomicAdd(sumInstanceId, uint(gl_InstanceID));
	gl_Position = vec4(0.0, 0.0, 0.0, 1.0);
	gl_PointSize = 1.0;
}
