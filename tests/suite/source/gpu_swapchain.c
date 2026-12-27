// dkSwapchainSetNumActiveImages: a 3 image swapchain on the default window, with 2 active images, must hand out only
// slots 0 and 1; with 3 again, all three slots come back.
#include <stdio.h>
#include <string.h>
#include <switch.h>

#include "suite.h"

#define WIDTH 1280
#define HEIGHT 720
#define FRAMES 9

// Presents FRAMES frames (each cleared to a gray) and returns the slots acquired, as a bit mask
static uint32_t presentFrames(Gpu* g, DkSwapchain swapchain, DkImageView const views[], float gray)
{
	uint32_t slots = 0;
	for (int f = 0; f < FRAMES; f ++)
	{
		int slot = dkQueueAcquireImage(g->queue, swapchain);
		if (slot >= 0 && slot < 32)
			slots |= 1u << slot;
		DkImageView const* targets[] = { &views[slot >= 0 && slot < 3 ? slot : 0] };
		dkCmdBufBindRenderTargets(g->cmdbuf, targets, 1, NULL);
		gpuViewport(WIDTH, HEIGHT);
		float color[4] = { gray, gray, gray, 1.0f };
		dkCmdBufClearColor(g->cmdbuf, 0, DkColorMask_RGBA, color);
		dkQueueSubmitCommands(g->queue, dkCmdBufFinishList(g->cmdbuf));
		dkQueuePresentImage(g->queue, swapchain, slot);
		dkCmdBufClear(g->cmdbuf);
		dkCmdBufAddMemory(g->cmdbuf, g->data, 0, GPU_CMD_SIZE);
	}
	dkQueueWaitIdle(g->queue);
	return slots;
}

CHECK(gpu_swapchain_active_images)
{
	(void)device; (void)cmdbuf;
	Gpu* g = gpu();
	DkImageLayoutMaker maker;
	dkImageLayoutMakerDefaults(&maker, g->device);
	maker.flags = DkImageFlags_UsageRender | DkImageFlags_UsagePresent | DkImageFlags_HwCompression;
	maker.format = DkImageFormat_RGBA8_Unorm;
	maker.dimensions[0] = WIDTH;
	maker.dimensions[1] = HEIGHT;
	DkImageLayout layout;
	dkImageLayoutInitialize(&layout, &maker);
	uint32_t imageSize = (uint32_t)((dkImageLayoutGetSize(&layout) + dkImageLayoutGetAlignment(&layout) - 1) &
		~(uint64_t)(dkImageLayoutGetAlignment(&layout) - 1));
	DkMemBlockMaker memMaker;
	dkMemBlockMakerDefaults(&memMaker, g->device, (3 * imageSize + DK_MEMBLOCK_ALIGNMENT - 1) & ~(DK_MEMBLOCK_ALIGNMENT - 1));
	memMaker.flags = DkMemBlockFlags_GpuCached | DkMemBlockFlags_Image;
	DkMemBlock mem = dkMemBlockCreate(&memMaker);
	DkImage images[3];
	DkImageView views[3];
	DkImage const* pImages[3];
	for (int i = 0; i < 3; i ++)
	{
		dkImageInitialize(&images[i], &layout, mem, i * imageSize);
		dkImageViewDefaults(&views[i], &images[i]);
		pImages[i] = &images[i];
	}
	DkSwapchainMaker swapchainMaker;
	dkSwapchainMakerDefaults(&swapchainMaker, g->device, nwindowGetDefault(), pImages, 3);
	DkSwapchain swapchain = dkSwapchainCreate(&swapchainMaker);

	bool ok = true, part;
	report("swapchain_step_1_created_presenting_3", true, NULL); // the last step line shows where an error stopped it
	uint32_t all3 = presentFrames(g, swapchain, views, 0.1f);
	uint32_t active = dkSwapchainGetNumActiveImages(swapchain);
	dkSwapchainSetNumActiveImages(swapchain, 2);
	uint32_t active2 = dkSwapchainGetNumActiveImages(swapchain);
	report("swapchain_step_2_presenting_2", true, NULL);
	uint32_t two = presentFrames(g, swapchain, views, 0.2f);
	dkSwapchainSetNumActiveImages(swapchain, 3);
	report("swapchain_step_3_presenting_3_again", true, NULL);
	uint32_t three = presentFrames(g, swapchain, views, 0.3f);
	dkSwapchainDestroy(swapchain);

	// The window after a swapchain: another swapchain on it presents, then a libnx framebuffer dequeues from it
	report("swapchain_step_4_second_swapchain", true, NULL);
	dkSwapchainMakerDefaults(&swapchainMaker, g->device, nwindowGetDefault(), pImages, 2);
	swapchain = dkSwapchainCreate(&swapchainMaker);
	uint32_t again = presentFrames(g, swapchain, views, 0.4f);
	dkSwapchainDestroy(swapchain);
	dkMemBlockDestroy(mem);
	report("swapchain_step_5_framebuffer_after", true, NULL);
	Framebuffer fb;
	Result fbCreate = framebufferCreate(&fb, nwindowGetDefault(), WIDTH, HEIGHT, PIXEL_FORMAT_RGB_565, 2);
	Result fbDequeue = 1;
	if (R_SUCCEEDED(fbCreate))
	{
		s32 slot;
		fbDequeue = nwindowDequeueBuffer(nwindowGetDefault(), &slot, NULL);
		if (R_SUCCEEDED(fbDequeue))
			nwindowCancelBuffer(nwindowGetDefault(), slot, NULL);
		framebufferClose(&fb);
	}

	part = active == 3 && active2 == 2;
	report("swapchain_active_image_count", part, "%u active at first (wants 3), %u after setting 2", active, active2);
	ok &= part;
	part = two != 0 && (two & ~3u) == 0;
	report("swapchain_two_active_images_use_slots_0_1", part, "slots acquired 0x%x", two);
	ok &= part;
	part = (three & ~7u) == 0 && (three & 4u) != 0;
	report("swapchain_three_active_images_again", part, "slots acquired 0x%x (at first 0x%x)", three, all3);
	ok &= part;
	part = again != 0 && (again & ~3u) == 0;
	report("swapchain_second_swapchain_after_destroy", part, "slots acquired 0x%x", again);
	ok &= part;
	part = R_SUCCEEDED(fbCreate) && R_SUCCEEDED(fbDequeue);
	report("swapchain_then_libnx_framebuffer_dequeues", part, "framebufferCreate 0x%x, nwindowDequeueBuffer 0x%x",
		fbCreate, fbDequeue);
	ok &= part;
	if (!ok)
		snprintf(why, whySize, "a part failed");
	return ok;
}
