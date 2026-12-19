// dkCmdBufSaveZcull / dkCmdBufRestoreZcull. Depth target A gets a near rectangle, its Zcull data is saved, depth
// target B is bound and drawn, A is bound again and its data restored; then an occluded rectangle must pass no samples
// and one in front must pass all of them. The same runs without saving and restoring, and the Zcull counters of the
// occluded draw are written for both (they show whether the restored data culled).
#include <stdio.h>
#include <string.h>

#include "suite.h"

#define SIZE 256

typedef struct {
	DkMemBlock mem;
	DkImage image;
	DkImageView view;
} Depth;

static void makeDepth(Gpu* g, Depth* d)
{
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
	d->mem = dkMemBlockCreate(&memMaker);
	dkImageInitialize(&d->image, &layout, d->mem, 0);
	dkImageViewDefaults(&d->view, &d->image);
}

static void bindDepth(Gpu* g, Depth* d)
{
	dkCmdBufBindRenderTargets(g->cmdbuf, NULL, 0, &d->view);
	gpuViewport(SIZE, SIZE);
}

typedef struct {
	uint64_t occludedSamples, frontSamples;
	uint32_t zcull[4];
} Measure;

static Measure scenario(Gpu* g, Depth* a, Depth* b, bool saveRestore, uint32_t storageSize)
{
	const uint32_t reportOff = GPU_SCRATCH, storageOff = GPU_SCRATCH + 0x10000;
	DkGpuAddr storage = g->gpu + storageOff;
	uint8_t* rep = g->cpu + reportOff;
	memset(rep, 0, 0x100);

	bindDepth(g, a);
	dkCmdBufClearDepthStencil(g->cmdbuf, true, 1.0f, 0xFF, 0);
	gpuRect(-1, -1, 1, 1, 0.2f);
	if (saveRestore)
		dkCmdBufSaveZcull(g->cmdbuf, storage, storageSize);
	bindDepth(g, b);
	dkCmdBufClearDepthStencil(g->cmdbuf, true, 1.0f, 0xFF, 0);
	gpuRect(-1, -1, 1, 1, 0.5f);
	bindDepth(g, a);
	if (saveRestore)
		dkCmdBufRestoreZcull(g->cmdbuf, storage, storageSize);

	dkCmdBufResetCounter(g->cmdbuf, DkCounter_ZcullStats);
	dkCmdBufResetCounter(g->cmdbuf, DkCounter_SamplesPassed);
	gpuRect(-1, -1, 1, 1, 0.8f); // behind A's rectangle
	dkCmdBufReportCounter(g->cmdbuf, DkCounter_SamplesPassed, g->gpu + reportOff);
	dkCmdBufReportCounter(g->cmdbuf, DkCounter_ZcullStats, g->gpu + reportOff + 0x20);
	dkCmdBufResetCounter(g->cmdbuf, DkCounter_SamplesPassed);
	gpuRect(-1, -1, 1, 1, 0.1f); // in front of it
	dkCmdBufReportCounter(g->cmdbuf, DkCounter_SamplesPassed, g->gpu + reportOff + 0x40);
	gpuSubmit();

	Measure r;
	memcpy(&r.occludedSamples, rep, 8);
	memcpy(r.zcull, rep + 0x20, 16);
	memcpy(&r.frontSamples, rep + 0x40, 8);
	return r;
}

CHECK(gpu_zcull_save_restore)
{
	(void)device; (void)cmdbuf;
	Gpu* g = gpu();
	Depth a, b;
	makeDepth(g, &a);
	makeDepth(g, &b);
	uint32_t storageSize = dkImageGetZcullStorageSize(&a.image);
	gpuBindRect(false, true, true, DkCompareOp_Less);

	const uint64_t all = (uint64_t)SIZE * SIZE;
	Measure withData = scenario(g, &a, &b, true, storageSize);
	Measure without = scenario(g, &a, &b, false, storageSize);
	dkMemBlockDestroy(a.mem);
	dkMemBlockDestroy(b.mem);

	bool ok = true;
	report("zcull_restored_occluded_draw_passes_nothing", withData.occludedSamples == 0, "%llu samples passed",
		(unsigned long long)withData.occludedSamples);
	ok &= withData.occludedSamples == 0;
	report("zcull_restored_front_draw_passes_all", withData.frontSamples == all, "%llu of %llu samples passed",
		(unsigned long long)withData.frontSamples, (unsigned long long)all);
	ok &= withData.frontSamples == all;
	report("zcull_control_occluded_draw_passes_nothing", without.occludedSamples == 0, "%llu samples passed",
		(unsigned long long)without.occludedSamples);
	ok &= without.occludedSamples == 0;
	report("zcull_control_front_draw_passes_all", without.frontSamples == all, "%llu of %llu samples passed",
		(unsigned long long)without.frontSamples, (unsigned long long)all);
	ok &= without.frontSamples == all;

	// Information only: the hardware decides how much Zcull culls
	char line[160];
	snprintf(line, sizeof(line), "zcull_counters_storage_%u_restored_%u_%u_%u_%u_not_restored_%u_%u_%u_%u", storageSize,
		withData.zcull[0], withData.zcull[1], withData.zcull[2], withData.zcull[3],
		without.zcull[0], without.zcull[1], without.zcull[2], without.zcull[3]);
	report(line, true, NULL);
	if (!ok)
		snprintf(why, whySize, "a part failed");
	return ok;
}
