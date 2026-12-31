// 32 vertex attributes, the most Maxwell has (DK_MAX_VERTEX_ATTRIBS): shaders/attribs32.vert reads locations 0 to 31
// from one vertex buffer and stores them; each must be its own word of the vertex.
#include <stdio.h>
#include <string.h>

#include "suite.h"
#include "shaders.h"

CHECK(gpu_vertex_attribs_32)
{
	(void)device; (void)cmdbuf;
	Gpu* g = gpu();
	enum { Verts = 3 };
	const uint32_t vtxOff = GPU_SCRATCH, outOff = GPU_SCRATCH + 0x1000;
	memset(g->cpu + GPU_SCRATCH, 0, 0x2000);
	uint32_t* vtx = (uint32_t*)(g->cpu + vtxOff);
	for (uint32_t v = 0; v < Verts; v ++)
		for (uint32_t k = 0; k < 32; k ++)
			vtx[v*32 + k] = 0x1000u * (v + 1) + k * 7u + 1u;

	DkVtxAttribState attribs[32];
	memset(attribs, 0, sizeof(attribs));
	for (uint32_t k = 0; k < 32; k ++)
	{
		attribs[k].bufferId = 0;
		attribs[k].offset = k * 4;
		attribs[k].size = DkVtxAttribSize_1x32;
		attribs[k].type = DkVtxAttribType_Uint;
	}
	const DkVtxBufferState buffer = { 32 * 4, 0 };

	DkShader const* vs = gpuShader(attribs32_vert_dksh, attribs32_vert_dksh_size);
	gpuBindRect(false, false, false, DkCompareOp_Always);
	dkCmdBufBindShaders(g->cmdbuf, DkStageFlag_Vertex, &vs, 1);
	DkRasterizerState rast;
	dkRasterizerStateDefaults(&rast);
	rast.rasterizerEnable = 0;
	dkCmdBufBindRasterizerState(g->cmdbuf, &rast);
	dkCmdBufBindVtxAttribState(g->cmdbuf, attribs, 32);
	dkCmdBufBindVtxBufferState(g->cmdbuf, &buffer, 1);
	dkCmdBufBindVtxBuffer(g->cmdbuf, 0, g->gpu + vtxOff, Verts * 32 * 4);
	dkCmdBufBindStorageBuffer(g->cmdbuf, DkStage_Vertex, 0, g->gpu + outOff, Verts * 32 * 4);
	dkCmdBufDraw(g->cmdbuf, DkPrimitive_Points, Verts, 1, 0, 0);
	dkCmdBufBarrier(g->cmdbuf, DkBarrier_Full, 0);
	gpuSubmit();

	const uint32_t* o = (const uint32_t*)(g->cpu + outOff);
	int bad = 0, first = -1;
	for (int w = 0; w < Verts * 32; w ++)
		if (o[w] != vtx[w]) { bad ++; if (first < 0) first = w; }
	report("vertex_attribs_32", bad == 0, "%d of %d words wrong, first word %d (0x%x, wants 0x%x)", bad, Verts * 32,
		first, first >= 0 ? o[first] : 0, first >= 0 ? vtx[first] : 0);
	if (bad)
		snprintf(why, whySize, "%d words wrong", bad);
	return bad == 0;
}
