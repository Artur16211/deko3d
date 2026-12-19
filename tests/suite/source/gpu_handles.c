// An image handle and a sampler handle combined in a shader at run time: shaders/handles.comp ORs
// dkMakeImageHandle(0) with dkMakeSamplerHandle(0) (nearest) or dkMakeSamplerHandle(1) (linear), both read from a
// uniform buffer, and samples a 2x2 image through each.
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "suite.h"
#include "shaders.h"

static bool near4(const float* got, const float* want)
{
	for (int i = 0; i < 4; i ++)
		if (fabsf(got[i] - want[i]) > 1.5f / 255.0f)
			return false;
	return true;
}

static bool part(const char* name, const float* got, const float* want)
{
	bool ok = near4(got, want);
	report(name, ok, "(%.3f, %.3f, %.3f, %.3f), wants (%.3f, %.3f, %.3f, %.3f)",
		got[0], got[1], got[2], got[3], want[0], want[1], want[2], want[3]);
	return ok;
}

CHECK(gpu_texture_handles)
{
	(void)device; (void)cmdbuf;
	Gpu* g = gpu();
	const uint32_t imgDescOff = GPU_SCRATCH, smpDescOff = GPU_SCRATCH + 0x100, uboOff = GPU_SCRATCH + 0x1000,
		ssboOff = GPU_SCRATCH + 0x2000;
	memset(g->cpu + GPU_SCRATCH, 0, 0x3000);

	static DkShader shader;
	static bool loaded;
	if (!loaded)
		gpuShader(&shader, handles_comp_dksh, handles_comp_dksh_size), loaded = true;

	// the 2x2 image: red, green / blue, white
	DkImageLayoutMaker layoutMaker;
	dkImageLayoutMakerDefaults(&layoutMaker, g->device);
	layoutMaker.format = DkImageFormat_RGBA8_Unorm;
	layoutMaker.dimensions[0] = 2;
	layoutMaker.dimensions[1] = 2;
	DkImageLayout layout;
	dkImageLayoutInitialize(&layout, &layoutMaker);
	DkMemBlockMaker memMaker;
	dkMemBlockMakerDefaults(&memMaker, g->device, (uint32_t)((dkImageLayoutGetSize(&layout) + 0xFFF) & ~0xFFFull));
	memMaker.flags = DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached | DkMemBlockFlags_Image;
	DkMemBlock imageMem = dkMemBlockCreate(&memMaker);
	DkImage image;
	dkImageInitialize(&image, &layout, imageMem, 0);
	static const uint8_t texels[16] = { 255,0,0,255, 0,255,0,255, 0,0,255,255, 255,255,255,255 };
	DkImageRect all = { 0, 0, 0, 2, 2, 1 };
	dkImageWriteTexels(&image, 0, &all, texels, 0, 0);

	DkImageView view;
	dkImageViewDefaults(&view, &image);
	dkImageDescriptorInitialize((DkImageDescriptor*)(g->cpu + imgDescOff), &view, false, false);
	DkSampler sampler;
	dkSamplerDefaults(&sampler); // nearest
	dkSamplerDescriptorInitialize((DkSamplerDescriptor*)(g->cpu + smpDescOff), &sampler);
	sampler.minFilter = DkFilter_Linear;
	sampler.magFilter = DkFilter_Linear;
	dkSamplerDescriptorInitialize((DkSamplerDescriptor*)(g->cpu + smpDescOff) + 1, &sampler);

	uint32_t* handles = (uint32_t*)(g->cpu + uboOff);
	handles[0] = dkMakeImageHandle(0);
	handles[1] = dkMakeSamplerHandle(0);
	handles[2] = dkMakeSamplerHandle(1);

	dkCmdBufBindImageDescriptorSet(g->cmdbuf, g->gpu + imgDescOff, 1);
	dkCmdBufBindSamplerDescriptorSet(g->cmdbuf, g->gpu + smpDescOff, 2);
	dkCmdBufBarrier(g->cmdbuf, DkBarrier_None, DkInvalidateFlags_Descriptors | DkInvalidateFlags_Image);
	DkShader const* shaders[] = { &shader };
	dkCmdBufBindShaders(g->cmdbuf, DkStageFlag_Compute, shaders, 1);
	dkCmdBufBindUniformBuffer(g->cmdbuf, DkStage_Compute, 0, g->gpu + uboOff, DK_UNIFORM_BUF_ALIGNMENT);
	dkCmdBufBindStorageBuffer(g->cmdbuf, DkStage_Compute, 0, g->gpu + ssboOff, 64);
	dkCmdBufDispatchCompute(g->cmdbuf, 1, 1, 1);
	dkCmdBufBarrier(g->cmdbuf, DkBarrier_Full, 0);
	gpuSubmit();
	dkMemBlockDestroy(imageMem);

	const float* o = (const float*)(g->cpu + ssboOff);
	static const float red[4] = { 1, 0, 0, 1 }, white[4] = { 1, 1, 1, 1 }, green[4] = { 0, 1, 0, 1 };
	static const float average[4] = { 0.5f, 0.5f, 0.5f, 1.0f };
	bool ok = part("texture_handles_nearest_texel_00", o + 0, red);
	ok &= part("texture_handles_nearest_texel_11", o + 4, white);
	ok &= part("texture_handles_linear_average", o + 8, average);
	ok &= part("texture_handles_texel_fetch_10", o + 12, green);
	if (!ok)
		snprintf(why, whySize, "a part failed");
	return ok;
}
