// dkDeviceRegisterFastClearColor / dkDeviceRegisterFastClearDepth: registering must succeed for the supported
// formats (and say DkResult_NotImplemented for others), and compressed targets cleared to registered values must hold
// them: the color read back by the copy engine, the depth by drawing in front of and behind it.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <switch.h>

#include "suite.h"

#define SIZE 64

static DkMemBlock makeTarget(Gpu* g, DkImage* image, DkImageFormat format)
{
	DkImageLayoutMaker maker;
	dkImageLayoutMakerDefaults(&maker, g->device);
	maker.flags = DkImageFlags_UsageRender | DkImageFlags_HwCompression;
	maker.format = format;
	maker.dimensions[0] = SIZE;
	maker.dimensions[1] = SIZE;
	DkImageLayout layout;
	dkImageLayoutInitialize(&layout, &maker);
	DkMemBlockMaker memMaker;
	dkMemBlockMakerDefaults(&memMaker, g->device,
		(uint32_t)((dkImageLayoutGetSize(&layout) + DK_MEMBLOCK_ALIGNMENT - 1) & ~(uint64_t)(DK_MEMBLOCK_ALIGNMENT - 1)));
	memMaker.flags = DkMemBlockFlags_GpuCached | DkMemBlockFlags_Image;
	DkMemBlock mem = dkMemBlockCreate(&memMaker);
	dkImageInitialize(image, &layout, mem, 0);
	return mem;
}

CHECK(gpu_fast_clear)
{
	(void)device; (void)cmdbuf;
	Gpu* g = gpu();
	bool ok = true, part;

	static const float color[4] = { 0.25f, 0.5f, 0.75f, 1.0f };
	static const float colorF[4] = { 0.1f, 0.2f, 0.3f, 0.4f };
	static const float zero[4] = { 0, 0, 0, 0 };
	DkResult r1 = dkDeviceRegisterFastClearColor(g->device, DkImageFormat_RGBA8_Unorm, color);
	DkResult r2 = dkDeviceRegisterFastClearColor(g->device, DkImageFormat_RGBA32_Float, colorF);
	DkResult r3 = dkDeviceRegisterFastClearColor(g->device, DkImageFormat_RG16_Float, zero);
	DkResult r4 = dkDeviceRegisterFastClearColor(g->device, DkImageFormat_RG16_Float, color);
	DkResult r5 = dkDeviceRegisterFastClearDepth(g->device, 0.25f);
	report("fast_clear_register_rgba8", r1 == DkResult_Success, "DkResult %d", r1);
	report("fast_clear_register_rgba32f", r2 == DkResult_Success, "DkResult %d", r2);
	report("fast_clear_register_zero_any_format", r3 == DkResult_Success, "DkResult %d", r3);
	report("fast_clear_register_unsupported_format", r4 == DkResult_NotImplemented, "DkResult %d", r4);
	report("fast_clear_register_depth", r5 == DkResult_Success, "DkResult %d", r5);
	ok &= r1 == DkResult_Success && r2 == DkResult_Success && r3 == DkResult_Success && r4 == DkResult_NotImplemented &&
		r5 == DkResult_Success;
	if (r5 != DkResult_Success)
	{
		// what the system said (the call deko3d makes, repeated)
		Result rc = nvGpuZbcAddDepth(0.25f);
		u32 slot = 0, mask = 0;
		Result rcMask = nvGpuZbcGetActiveSlotMask(&slot, &mask);
		char line[160];
		snprintf(line, sizeof(line), "fast_clear_system_result_add_depth_0x%x_get_slot_mask_0x%x_slot_%u_mask_0x%x", rc, rcMask, slot, mask);
		report(line, true, NULL);
	}

	// color: clear, copy out, compare
	DkImage colorImage, depthImage;
	DkMemBlock colorMem = makeTarget(g, &colorImage, DkImageFormat_RGBA8_Unorm);
	DkMemBlock depthMem = makeTarget(g, &depthImage, DkImageFormat_Z24S8);
	DkImageView colorView, depthView;
	dkImageViewDefaults(&colorView, &colorImage);
	dkImageViewDefaults(&depthView, &depthImage);
	DkImageView const* colorTargets[] = { &colorView };
	dkCmdBufBindRenderTargets(g->cmdbuf, colorTargets, 1, NULL);
	gpuViewport(SIZE, SIZE);
	dkCmdBufClearColor(g->cmdbuf, 0, DkColorMask_RGBA, color);
	dkCmdBufBarrier(g->cmdbuf, DkBarrier_Fragments, DkInvalidateFlags_Image);
	uint8_t* out = g->cpu + GPU_SCRATCH;
	memset(out, 0, SIZE * SIZE * 4);
	DkImageRect all = { 0, 0, 0, SIZE, SIZE, 1 };
	DkCopyBuf dst = { g->gpu + GPU_SCRATCH, 0, 0 };
	dkCmdBufCopyImageToBuffer(g->cmdbuf, &colorView, &all, &dst, 0);
	gpuSubmit();
	static const uint8_t want[4] = { 64, 128, 191, 255 };
	part = true;
	uint32_t bad = 0;
	for (uint32_t i = 0; i < SIZE * SIZE && part; i ++)
		for (int c = 0; c < 4; c ++)
			if (abs((int)out[4 * i + c] - (int)want[c]) > 1)
				part = false, bad = i;
	report("fast_clear_color_holds_value", part, "texel %u is (%u, %u, %u, %u), wants about (64, 128, 191, 255)", bad,
		out[4 * bad], out[4 * bad + 1], out[4 * bad + 2], out[4 * bad + 3]);
	ok &= part;

	// depth: clear to 0.25; a rectangle at 0.3 is behind it (passes nothing), one at 0.2 in front (passes all)
	uint64_t* rep = (uint64_t*)(g->cpu + GPU_SCRATCH + 0x100000);
	memset(rep, 0, 64);
	dkCmdBufBindRenderTargets(g->cmdbuf, NULL, 0, &depthView);
	gpuViewport(SIZE, SIZE);
	gpuBindRect(false, true, false, DkCompareOp_Less);
	dkCmdBufClearDepthStencil(g->cmdbuf, true, 0.25f, 0xFF, 0);
	dkCmdBufResetCounter(g->cmdbuf, DkCounter_SamplesPassed);
	gpuRect(-1, -1, 1, 1, 0.3f);
	dkCmdBufReportCounter(g->cmdbuf, DkCounter_SamplesPassed, g->gpu + GPU_SCRATCH + 0x100000);
	dkCmdBufResetCounter(g->cmdbuf, DkCounter_SamplesPassed);
	gpuRect(-1, -1, 1, 1, 0.2f);
	dkCmdBufReportCounter(g->cmdbuf, DkCounter_SamplesPassed, g->gpu + GPU_SCRATCH + 0x100010);
	gpuSubmit();
	part = rep[0] == 0 && rep[2] == SIZE * SIZE;
	report("fast_clear_depth_holds_value", part, "behind: %llu samples passed (wants 0), in front: %llu (wants %u)",
		(unsigned long long)rep[0], (unsigned long long)rep[2], SIZE * SIZE);
	ok &= part;

	dkMemBlockDestroy(colorMem);
	dkMemBlockDestroy(depthMem);
	if (!ok)
		snprintf(why, whySize, "a part failed");
	return ok;
}
