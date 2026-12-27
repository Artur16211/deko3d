// Stencil operations on depth fail with Zcull enabled. A near rectangle fills the depth target (and its Zcull data);
// a rectangle behind it, with the depth test on and stencil incrementing on depth fail, must increment every
// sample's stencil even though all of its fragments fail the depth test: Zcull must not reject them first. Then a
// rectangle with the depth test off and the stencil test "equal 1" must pass every sample. A second pass checks
// that ordinary depth culling still works afterwards (an occluded rectangle passes no samples).
#include <stdio.h>
#include <string.h>

#include "suite.h"

#define SIZE 256
#define SUBCHANNEL_3D 0
#define SET_ZCULL 0x65A // the 3D class's SET_ZCULL (byte 0x1968): bit 0 depth culling, bit 4 stencil culling

static void bindStencil(Gpu* g, bool depthTest, DkCompareOp stencilOp, DkStencilOp depthFail)
{
	DkDepthStencilState ds;
	dkDepthStencilStateDefaults(&ds);
	ds.depthTestEnable = depthTest;
	ds.depthWriteEnable = false;
	ds.depthCompareOp = DkCompareOp_Less;
	ds.stencilTestEnable = true;
	ds.stencilFrontFailOp = ds.stencilBackFailOp = DkStencilOp_Keep;
	ds.stencilFrontPassOp = ds.stencilBackPassOp = DkStencilOp_Keep;
	ds.stencilFrontDepthFailOp = ds.stencilBackDepthFailOp = depthFail;
	ds.stencilFrontCompareOp = ds.stencilBackCompareOp = stencilOp;
	dkCmdBufBindDepthStencilState(g->cmdbuf, &ds);
	dkCmdBufSetStencil(g->cmdbuf, DkFace_FrontAndBack, 0xFF, 1, 0xFF);
}

// Binding a depth-stencil state with a depth-fail stencil operation turns Zcull culling off, any other state on.
CHECK(zcull_off_for_depth_fail_stencil)
{
	(void)device;
	static Capture cap;
	DkDepthStencilState ds;
	dkDepthStencilStateDefaults(&ds);
	ds.stencilTestEnable = true;
	ds.stencilFrontDepthFailOp = DkStencilOp_IncrWrap;
	captureBegin(cmdbuf, &cap);
	dkCmdBufBindDepthStencilState(cmdbuf, &ds);
	if (!captureEnd(cmdbuf, &cap, why, whySize))
		return false;
	uint32_t value;
	if (!lastWrite(&cap, SUBCHANNEL_3D, SET_ZCULL, &value) || value != 0)
		return snprintf(why, whySize, "a depth-fail stencil operation left SET_ZCULL at 0x%x", value), false;
	ds.stencilFrontDepthFailOp = DkStencilOp_Keep;
	captureBegin(cmdbuf, &cap);
	dkCmdBufBindDepthStencilState(cmdbuf, &ds);
	if (!captureEnd(cmdbuf, &cap, why, whySize))
		return false;
	if (!lastWrite(&cap, SUBCHANNEL_3D, SET_ZCULL, &value) || value != 0x11)
		return snprintf(why, whySize, "a state without depth-fail stencil operations wrote SET_ZCULL 0x%x", value), false;
	return true;
}

CHECK(gpu_zcull_depth_fail_stencil)
{
	(void)device; (void)cmdbuf;
	Gpu* g = gpu();
	DkImageLayoutMaker maker;
	dkImageLayoutMakerDefaults(&maker, g->device);
	maker.flags = DkImageFlags_UsageRender | DkImageFlags_HwCompression;
	maker.format = DkImageFormat_Z24S8;
	maker.dimensions[0] = SIZE;
	maker.dimensions[1] = SIZE;
	DkImageLayout layout;
	dkImageLayoutInitialize(&layout, &maker);
	DkMemBlockMaker memMaker;
	dkMemBlockMakerDefaults(&memMaker, g->device,
		(uint32_t)((dkImageLayoutGetSize(&layout) + DK_MEMBLOCK_ALIGNMENT - 1) & ~(uint64_t)(DK_MEMBLOCK_ALIGNMENT - 1)));
	memMaker.flags = DkMemBlockFlags_GpuCached | DkMemBlockFlags_Image;
	DkMemBlock mem = dkMemBlockCreate(&memMaker);
	DkImage image;
	dkImageInitialize(&image, &layout, mem, 0);
	DkImageView view;
	dkImageViewDefaults(&view, &image);

	uint64_t* rep = (uint64_t*)(g->cpu + GPU_SCRATCH);
	memset(rep, 0, 0x40);
	dkCmdBufBindRenderTargets(g->cmdbuf, NULL, 0, &view);
	gpuViewport(SIZE, SIZE);
	dkCmdBufClearDepthStencil(g->cmdbuf, true, 1.0f, 0xFF, 0);
	gpuBindRect(false, true, true, DkCompareOp_Less);
	for (int i = 0; i < 4; i++) // enough work for Zcull to hold the near depth
		gpuRect(-1, -1, 1, 1, 0.2f);

	bindStencil(g, true, DkCompareOp_Always, DkStencilOp_IncrWrap);
	gpuRect(-1, -1, 1, 1, 0.8f); // fails the depth test everywhere: stencil 0 -> 1

	bindStencil(g, false, DkCompareOp_Equal, DkStencilOp_Keep);
	dkCmdBufResetCounter(g->cmdbuf, DkCounter_SamplesPassed);
	gpuRect(-1, -1, 1, 1, 0.5f);
	dkCmdBufReportCounter(g->cmdbuf, DkCounter_SamplesPassed, g->gpu + GPU_SCRATCH);

	gpuBindRect(false, true, false, DkCompareOp_Less);
	dkCmdBufResetCounter(g->cmdbuf, DkCounter_SamplesPassed);
	gpuRect(-1, -1, 1, 1, 0.9f); // occluded
	dkCmdBufReportCounter(g->cmdbuf, DkCounter_SamplesPassed, g->gpu + GPU_SCRATCH + 0x10);
	gpuSubmit();
	uint64_t counted = rep[0], occluded = rep[2];
	dkMemBlockDestroy(mem);

	const uint64_t all = (uint64_t)SIZE * SIZE;
	bool ok = true;
	report("zcull_depth_fail_stencil_counted_every_sample", counted == all, "%llu of %llu samples have stencil 1",
		(unsigned long long)counted, (unsigned long long)all);
	ok &= counted == all;
	report("zcull_depth_fail_then_occluded_draw_passes_nothing", occluded == 0, "%llu samples passed",
		(unsigned long long)occluded);
	ok &= occluded == 0;
	if (!ok)
		snprintf(why, whySize, "a part failed");
	return ok;
}
