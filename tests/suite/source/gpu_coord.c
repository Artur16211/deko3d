// dkCmdBufSetCoordinateModes: a rectangle over the upper half of clip space lands in the image's first rows with the
// device's upper left origin and in its last rows with a lower left origin (images are stored upside down then);
// a rectangle at depth -0.5 is clipped with depth 0 to 1 and drawn with depth -1 to 1.
#include <stdio.h>
#include <string.h>

#include "suite.h"

#define SIZE 8

// Rows of the image with white texels, as a bit mask
static uint32_t whiteRows(DkImage const* image)
{
	uint8_t texels[SIZE * SIZE * 4];
	DkImageRect all = { 0, 0, 0, SIZE, SIZE, 1 };
	dkImageReadTexels(image, 0, &all, texels, 0, 0);
	uint32_t rows = 0;
	for (uint32_t y = 0; y < SIZE; y ++)
	{
		bool white = true;
		for (uint32_t x = 0; x < SIZE; x ++)
			if (texels[(y * SIZE + x) * 4] != 255)
				white = false;
		if (white)
			rows |= 1u << y;
	}
	return rows;
}

static uint32_t drawUpperHalf(Gpu* g, DkImageView const* view, DkImage const* image, uint32_t modes)
{
	DkImageView const* targets[] = { view };
	dkCmdBufSetCoordinateModes(g->cmdbuf, modes);
	dkCmdBufBindRenderTargets(g->cmdbuf, targets, 1, NULL);
	gpuViewport(SIZE, SIZE);
	gpuBindRect(true, false, false, DkCompareOp_Always);
	static const float black[4] = { 0, 0, 0, 0 };
	dkCmdBufClearColor(g->cmdbuf, 0, DkColorMask_RGBA, black);
	gpuRect(-1, 0, 1, 1, 0.5f);
	dkCmdBufBarrier(g->cmdbuf, DkBarrier_Full, 0);
	gpuSubmit();
	return whiteRows(image);
}

static uint64_t samplesAtMinusHalf(Gpu* g, DkImageView const* view, uint32_t modes)
{
	uint64_t* rep = (uint64_t*)(g->cpu + GPU_SCRATCH);
	memset(rep, 0, 16);
	DkImageView const* targets[] = { view };
	dkCmdBufSetCoordinateModes(g->cmdbuf, modes);
	dkCmdBufBindRenderTargets(g->cmdbuf, targets, 1, NULL);
	gpuViewport(SIZE, SIZE);
	gpuBindRect(true, false, false, DkCompareOp_Always);
	dkCmdBufResetCounter(g->cmdbuf, DkCounter_SamplesPassed);
	gpuRect(-1, -1, 1, 1, -0.5f);
	dkCmdBufReportCounter(g->cmdbuf, DkCounter_SamplesPassed, g->gpu + GPU_SCRATCH);
	gpuSubmit();
	return rep[0];
}

CHECK(gpu_coordinate_modes)
{
	(void)device; (void)cmdbuf;
	Gpu* g = gpu();
	DkImageLayoutMaker maker;
	dkImageLayoutMakerDefaults(&maker, g->device);
	maker.flags = DkImageFlags_UsageRender;
	maker.format = DkImageFormat_RGBA8_Unorm;
	maker.dimensions[0] = SIZE;
	maker.dimensions[1] = SIZE;
	DkImageLayout layout;
	dkImageLayoutInitialize(&layout, &maker);
	DkMemBlockMaker memMaker;
	dkMemBlockMakerDefaults(&memMaker, g->device,
		(uint32_t)((dkImageLayoutGetSize(&layout) + DK_MEMBLOCK_ALIGNMENT - 1) & ~(uint64_t)(DK_MEMBLOCK_ALIGNMENT - 1)));
	memMaker.flags = DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached | DkMemBlockFlags_Image;
	DkMemBlock mem = dkMemBlockCreate(&memMaker);
	DkImage image;
	dkImageInitialize(&image, &layout, mem, 0);
	DkImageView view;
	dkImageViewDefaults(&view, &image);

	uint32_t upper = drawUpperHalf(g, &view, &image, DkDeviceFlags_OriginUpperLeft);
	uint32_t lower = drawUpperHalf(g, &view, &image, DkDeviceFlags_OriginLowerLeft);
	uint64_t clipped = samplesAtMinusHalf(g, &view, DkDeviceFlags_DepthZeroToOne);
	uint64_t drawn = samplesAtMinusHalf(g, &view, DkDeviceFlags_DepthMinusOneToOne);
	dkCmdBufSetCoordinateModes(g->cmdbuf, 0); // the device's modes again
	gpuSubmit();
	dkMemBlockDestroy(mem);

	bool ok = true, part;
	part = upper == 0x0F;
	report("coordinate_modes_upper_left_origin", part, "white rows 0x%02x, wants 0x0f (the first four)", upper);
	ok &= part;
	part = lower == 0xF0;
	report("coordinate_modes_lower_left_origin", part, "white rows 0x%02x, wants 0xf0 (the last four)", lower);
	ok &= part;
	part = clipped == 0;
	report("coordinate_modes_depth_zero_to_one_clips", part, "%llu samples passed, wants 0", (unsigned long long)clipped);
	ok &= part;
	part = drawn == SIZE * SIZE;
	report("coordinate_modes_depth_minus_one_to_one_draws", part, "%llu samples passed, wants %u",
		(unsigned long long)drawn, SIZE * SIZE);
	ok &= part;
	if (!ok)
		snprintf(why, whySize, "a part failed");
	return ok;
}
