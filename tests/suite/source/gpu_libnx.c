// The window and ZBC calls of libnx itself (the fixed fork: ZBC_SET_TABLE as a write, the window's format unset
// after releasing its buffers, nwindowUnconfigureBuffer), next to deko3d's own versions checked elsewhere.
#include <stdio.h>
#include <string.h>
#include <switch.h>

#include "suite.h"

#define WIDTH 1280
#define HEIGHT 720
#define FRAMES 9

CHECK(gpu_libnx_zbc)
{
	(void)device; (void)cmdbuf;
	gpu();
	const u32 l2[4] = { 0xFF406080u, 0, 0, 0 }; // A8B8G8R8 of (0.5, 0.375, 0.25, 1.0)
	const u32 ds[4] = { 0x3F000000u, 0x3EC00000u, 0x3E800000u, 0x3F800000u };
	Result rcColor = nvGpuZbcAddColor(l2, ds, 0x28);
	Result rcDepth = nvGpuZbcAddDepth(0.75f);
	bool ok = R_SUCCEEDED(rcColor) && R_SUCCEEDED(rcDepth);
	report("libnx_zbc_add_color", R_SUCCEEDED(rcColor), "0x%x", rcColor);
	report("libnx_zbc_add_depth", R_SUCCEEDED(rcDepth), "0x%x", rcDepth);
	if (!ok)
		snprintf(why, whySize, "a part failed (stock libnx refuses these: build against the fork)");
	return ok;
}

typedef struct {
	DkMemBlock mem;
	DkImage images[3];
	DkImageView views[3];
	DkSwapchain swapchain;
} Chain;

static void makeChain(Gpu* g, Chain* c)
{
	DkImageLayoutMaker maker;
	dkImageLayoutMakerDefaults(&maker, g->device);
	maker.flags = DkImageFlags_UsageRender | DkImageFlags_UsagePresent | DkImageFlags_HwCompression;
	maker.format = DkImageFormat_RGBA8_Unorm;
	maker.dimensions[0] = WIDTH;
	maker.dimensions[1] = HEIGHT;
	DkImageLayout layout;
	dkImageLayoutInitialize(&layout, &maker);
	uint32_t align = dkImageLayoutGetAlignment(&layout);
	uint32_t size = (uint32_t)((dkImageLayoutGetSize(&layout) + align - 1) & ~(uint64_t)(align - 1));
	DkMemBlockMaker memMaker;
	dkMemBlockMakerDefaults(&memMaker, g->device, (3 * size + DK_MEMBLOCK_ALIGNMENT - 1) & ~(DK_MEMBLOCK_ALIGNMENT - 1));
	memMaker.flags = DkMemBlockFlags_GpuCached | DkMemBlockFlags_Image;
	c->mem = dkMemBlockCreate(&memMaker);
	DkImage const* pImages[3];
	for (int i = 0; i < 3; i ++)
	{
		dkImageInitialize(&c->images[i], &layout, c->mem, i * size);
		dkImageViewDefaults(&c->views[i], &c->images[i]);
		pImages[i] = &c->images[i];
	}
	DkSwapchainMaker swapchainMaker;
	dkSwapchainMakerDefaults(&swapchainMaker, g->device, nwindowGetDefault(), pImages, 3);
	c->swapchain = dkSwapchainCreate(&swapchainMaker);
}

static uint32_t present(Gpu* g, Chain* c, float gray)
{
	uint32_t slots = 0;
	for (int f = 0; f < FRAMES; f ++)
	{
		int slot = dkQueueAcquireImage(g->queue, c->swapchain);
		if (slot >= 0 && slot < 32)
			slots |= 1u << slot;
		DkImageView const* targets[] = { &c->views[slot >= 0 && slot < 3 ? slot : 0] };
		dkCmdBufBindRenderTargets(g->cmdbuf, targets, 1, NULL);
		gpuViewport(WIDTH, HEIGHT);
		float color[4] = { gray, gray, gray, 1.0f };
		dkCmdBufClearColor(g->cmdbuf, 0, DkColorMask_RGBA, color);
		dkQueueSubmitCommands(g->queue, dkCmdBufFinishList(g->cmdbuf));
		dkQueuePresentImage(g->queue, c->swapchain, slot);
		dkCmdBufClear(g->cmdbuf);
		dkCmdBufAddMemory(g->cmdbuf, g->data, 0, GPU_CMD_SIZE);
	}
	dkQueueWaitIdle(g->queue);
	return slots;
}

// A swapchain made again on the same window (as when the resolution changes) must present
CHECK(gpu_libnx_window_recreate)
{
	(void)device; (void)cmdbuf;
	Gpu* g = gpu();
	Chain c;
	makeChain(g, &c);
	present(g, &c, 0.1f);
	dkSwapchainDestroy(c.swapchain);
	dkMemBlockDestroy(c.mem);
	report("libnx_window_recreate_step_made_again", true, NULL);
	makeChain(g, &c);
	uint32_t slots = present(g, &c, 0.4f);
	dkSwapchainDestroy(c.swapchain);
	dkMemBlockDestroy(c.mem);
	bool ok = slots != 0;
	if (!ok)
		snprintf(why, whySize, "no frame presented");
	return ok;
}

// nwindowUnconfigureBuffer: with slot 2 taken out, only slots 0 and 1 come back
CHECK(gpu_libnx_window_unconfigure_buffer)
{
	(void)device; (void)cmdbuf;
	Gpu* g = gpu();
	Chain c;
	makeChain(g, &c);
	present(g, &c, 0.1f);
	Result rc = nwindowUnconfigureBuffer(nwindowGetDefault(), 2);
	report("libnx_window_unconfigure_buffer_result", R_SUCCEEDED(rc), "0x%x", rc);
	uint32_t slots = R_SUCCEEDED(rc) ? present(g, &c, 0.25f) : 0;
	dkSwapchainDestroy(c.swapchain);
	dkMemBlockDestroy(c.mem);
	bool ok = R_SUCCEEDED(rc) && slots != 0 && (slots & ~3u) == 0;
	if (!ok)
		snprintf(why, whySize, "result 0x%x, slots acquired 0x%x (wants only 0 and 1)", rc, slots);
	return ok;
}
