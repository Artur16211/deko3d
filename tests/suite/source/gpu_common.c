// Draw helpers shared by the GPU checks (see suite.h)
#include <string.h>

#include "suite.h"
#include "shaders.h"

void gpuBindRect(bool white, bool depthTest, bool depthWrite, DkCompareOp depthOp)
{
	Gpu* g = gpu();
	static DkShader vs, whiteFs, emptyFs;
	static bool loaded;
	if (!loaded)
	{
		gpuShader(&vs, rect_vert_dksh, rect_vert_dksh_size);
		gpuShader(&whiteFs, white_frag_dksh, white_frag_dksh_size);
		gpuShader(&emptyFs, empty_frag_dksh, empty_frag_dksh_size);
		loaded = true;
	}
	DkShader const* shaders[] = { &vs, white ? &whiteFs : &emptyFs };
	dkCmdBufBindShaders(g->cmdbuf, DkStageFlag_GraphicsMask, shaders, 2);
	dkCmdBufBindUniformBuffer(g->cmdbuf, DkStage_Vertex, 0, g->gpu + GPU_RECT_UBO, DK_UNIFORM_BUF_ALIGNMENT);
	DkRasterizerState rast;
	dkRasterizerStateDefaults(&rast);
	rast.cullMode = DkFace_None;
	dkCmdBufBindRasterizerState(g->cmdbuf, &rast);
	DkColorState color;
	dkColorStateDefaults(&color);
	dkCmdBufBindColorState(g->cmdbuf, &color);
	DkColorWriteState colorWrite;
	dkColorWriteStateDefaults(&colorWrite);
	dkCmdBufBindColorWriteState(g->cmdbuf, &colorWrite);
	DkDepthStencilState ds;
	dkDepthStencilStateDefaults(&ds);
	ds.depthTestEnable = depthTest;
	ds.depthWriteEnable = depthWrite;
	ds.depthCompareOp = depthOp;
	dkCmdBufBindDepthStencilState(g->cmdbuf, &ds);
}

void gpuViewport(uint32_t width, uint32_t height)
{
	Gpu* g = gpu();
	DkViewport vp = { 0, 0, (float)width, (float)height, 0.0f, 1.0f };
	DkScissor sc = { 0, 0, width, height };
	dkCmdBufSetViewports(g->cmdbuf, 0, &vp, 1);
	dkCmdBufSetScissors(g->cmdbuf, 0, &sc, 1);
}

void gpuRect(float x0, float y0, float x1, float y1, float z)
{
	Gpu* g = gpu();
	float u[8] = { x0, y0, x1, y1, z, 0, 0, 0 };
	dkCmdBufPushConstants(g->cmdbuf, g->gpu + GPU_RECT_UBO, DK_UNIFORM_BUF_ALIGNMENT, 0, sizeof(u), u);
	dkCmdBufDraw(g->cmdbuf, DkPrimitive_TriangleStrip, 4, 1, 0, 0);
}
