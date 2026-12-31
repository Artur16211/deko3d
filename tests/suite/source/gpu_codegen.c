// Shader code generation checked on the GPU (shaders/codegen_*.comp): whole vectors of storage buffers and shared
// memory, floats at odd indices kept apart, a shared read kept before a barrier, and textureGrad with zero gradients
// against the sampler's level clamp. Build the shaders with the uam under test (make UAM=<path to uam>).
#include <stdio.h>
#include <string.h>
#include <switch.h>

#include "suite.h"
#include "shaders.h"

CHECK(gpu_codegen_wide_memory)
{
	(void)device; (void)cmdbuf;
	Gpu* g = gpu();
	// both buffers only 16-byte aligned (DK_STORAGE_BUF_ALIGNMENT), not more
	const uint32_t inOff = GPU_SCRATCH + 0x10, outOff = GPU_SCRATCH + 0x2030;
	memset(g->cpu + GPU_SCRATCH, 0, 0x3000);
	float* m = (float*)(g->cpu + inOff);
	for (int k = 0; k < 192; k ++)
	{
		m[4*k+0] = (float)k;
		m[4*k+1] = (float)k + 0.5f;
		m[4*k+2] = -(float)k;
		m[4*k+3] = 2.0f * (float)k;
	}
	float* f = m + 4*192;
	for (int k = 0; k < 130; k ++)
		f[k] = (float)k * 0.25f;

	DkShader const* shaders[] = { gpuShader(codegen_wide_comp_dksh, codegen_wide_comp_dksh_size) };
	dkCmdBufBindShaders(g->cmdbuf, DkStageFlag_Compute, shaders, 1);
	dkCmdBufBindStorageBuffer(g->cmdbuf, DkStage_Compute, 0, g->gpu + inOff, 192*16 + 130*4);
	dkCmdBufBindStorageBuffer(g->cmdbuf, DkStage_Compute, 1, g->gpu + outOff, 64*16 + 64*4);
	dkCmdBufDispatchCompute(g->cmdbuf, 1, 1, 1);
	dkCmdBufBarrier(g->cmdbuf, DkBarrier_Full, 0);
	gpuSubmit();

	const float* d = (const float*)(g->cpu + outOff);
	const float* e = d + 64*4;
	int bad = 0, first = -1;
	for (int i = 0; i < 64; i ++)
	{
		const int j = i ^ 1;
		for (int c = 0; c < 4; c ++)
		{
			const float s = m[4*(j*3)+c] + m[4*(j*3+1)+c];
			if (d[4*i+c] != s * m[4*(i*3+2)+c]) { bad ++; if (first < 0) first = 4*i+c; }
		}
		if (e[i] != f[i*2+1] + f[i*2+2]) { bad ++; if (first < 0) first = 4*64 + i; }
	}
	report("codegen_wide_memory", bad == 0, "%d of 320 words wrong, first word %d", bad, first);
	if (bad)
		snprintf(why, whySize, "%d words wrong", bad);
	return bad == 0;
}

CHECK(gpu_codegen_read_before_barrier)
{
	(void)device; (void)cmdbuf;
	Gpu* g = gpu();
	enum { Groups = 64 };
	const uint32_t outOff = GPU_SCRATCH;
	memset(g->cpu + outOff, 0, Groups*256*4);

	DkShader const* shaders[] = { gpuShader(codegen_barrier_comp_dksh, codegen_barrier_comp_dksh_size) };
	dkCmdBufBindShaders(g->cmdbuf, DkStageFlag_Compute, shaders, 1);
	dkCmdBufBindStorageBuffer(g->cmdbuf, DkStage_Compute, 0, g->gpu + outOff, Groups*256*4);
	dkCmdBufDispatchCompute(g->cmdbuf, Groups, 1, 1);
	dkCmdBufBarrier(g->cmdbuf, DkBarrier_Full, 0);
	gpuSubmit();

	const float* d = (const float*)(g->cpu + outOff);
	int bad = 0, first = -1;
	for (int k = 0; k < Groups*256; k ++)
		if (d[k] != (float)(255 - (k & 255))) { bad ++; if (first < 0) first = k; }
	report("codegen_read_before_barrier", bad == 0, "%d of %d reads saw a later write, first %d (%.1f)", bad,
		Groups*256, first, first >= 0 ? (double)d[first] : 0.0);
	if (bad)
		snprintf(why, whySize, "%d reads moved past the barrier", bad);
	return bad == 0;
}

static bool same4(const char* name, const float* got, const float* want)
{
	bool ok = true;
	for (int c = 0; c < 4; c ++)
		ok &= got[c] == want[c];
	report(name, ok, "(%.3f, %.3f, %.3f, %.3f), wants (%.3f, %.3f, %.3f, %.3f)",
		got[0], got[1], got[2], got[3], want[0], want[1], want[2], want[3]);
	return ok;
}

// A 2x2 image with two levels: every texel of level L of layer y is colors[y*2+L]
static DkMemBlock makeImage(Gpu* g, DkImage* image, bool array, const uint8_t colors[][4])
{
	DkImageLayoutMaker lm;
	dkImageLayoutMakerDefaults(&lm, g->device);
	lm.type = array ? DkImageType_2DArray : DkImageType_2D;
	lm.format = DkImageFormat_RGBA8_Unorm;
	lm.dimensions[0] = 2;
	lm.dimensions[1] = 2;
	lm.dimensions[2] = array ? 2 : 1;
	lm.mipLevels = 2;
	DkImageLayout layout;
	dkImageLayoutInitialize(&layout, &lm);
	DkMemBlockMaker mm;
	dkMemBlockMakerDefaults(&mm, g->device, (uint32_t)((dkImageLayoutGetSize(&layout) + 0xFFF) & ~0xFFFull));
	mm.flags = DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached | DkMemBlockFlags_Image;
	DkMemBlock mem = dkMemBlockCreate(&mm);
	dkImageInitialize(image, &layout, mem, 0);
	for (int y = 0; y < (array ? 2 : 1); y ++)
		for (int l = 0; l < 2; l ++)
		{
			uint8_t texels[16];
			for (int t = 0; t < 4; t ++)
				memcpy(texels + 4*t, colors[y*2+l], 4);
			const uint32_t side = 2 >> l;
			DkImageRect rect = { 0, 0, (uint32_t)y, side, side, 1 };
			dkImageWriteTexels(image, (uint32_t)l, &rect, texels, 0, 0);
		}
	return mem;
}

CHECK(gpu_codegen_zero_gradients)
{
	(void)device; (void)cmdbuf;
	Gpu* g = gpu();
	const uint32_t imgDescOff = GPU_SCRATCH, smpDescOff = GPU_SCRATCH + 0x100, ssboOff = GPU_SCRATCH + 0x1000;
	memset(g->cpu + GPU_SCRATCH, 0, 0x1100);

	static const uint8_t colors2d[][4] = { { 255,0,0,255 }, { 0,255,0,255 } };
	static const uint8_t colorsArray[][4] = { { 255,0,0,255 }, { 0,255,0,255 }, { 0,0,255,255 }, { 255,255,0,255 } };
	DkImage image2d, imageArray;
	DkMemBlock mem2d = makeImage(g, &image2d, false, colors2d);
	DkMemBlock memArray = makeImage(g, &imageArray, true, colorsArray);

	DkImageView view;
	dkImageViewDefaults(&view, &image2d);
	dkImageDescriptorInitialize((DkImageDescriptor*)(g->cpu + imgDescOff), &view, false, false);
	dkImageViewDefaults(&view, &imageArray);
	dkImageDescriptorInitialize((DkImageDescriptor*)(g->cpu + imgDescOff) + 1, &view, false, false);
	// sampler 0: levels from 0, sampler 1: levels clamped to 1 and above
	DkSampler sampler;
	dkSamplerDefaults(&sampler);
	sampler.mipFilter = DkMipFilter_Nearest;
	dkSamplerDescriptorInitialize((DkSamplerDescriptor*)(g->cpu + smpDescOff), &sampler);
	sampler.lodClampMin = 1.0f;
	dkSamplerDescriptorInitialize((DkSamplerDescriptor*)(g->cpu + smpDescOff) + 1, &sampler);

	dkCmdBufBindImageDescriptorSet(g->cmdbuf, g->gpu + imgDescOff, 2);
	dkCmdBufBindSamplerDescriptorSet(g->cmdbuf, g->gpu + smpDescOff, 2);
	dkCmdBufBarrier(g->cmdbuf, DkBarrier_None, DkInvalidateFlags_Descriptors | DkInvalidateFlags_Image);
	const DkResHandle handles[4] = {
		dkMakeTextureHandle(0, 0), dkMakeTextureHandle(0, 1), dkMakeTextureHandle(1, 0), dkMakeTextureHandle(1, 1),
	};
	DkShader const* shaders[] = { gpuShader(codegen_grad_comp_dksh, codegen_grad_comp_dksh_size) };
	dkCmdBufBindShaders(g->cmdbuf, DkStageFlag_Compute, shaders, 1);
	dkCmdBufBindTextures(g->cmdbuf, DkStage_Compute, 0, handles, 4);
	dkCmdBufBindStorageBuffer(g->cmdbuf, DkStage_Compute, 0, g->gpu + ssboOff, 64);
	dkCmdBufDispatchCompute(g->cmdbuf, 1, 1, 1);
	dkCmdBufBarrier(g->cmdbuf, DkBarrier_Full, 0);
	gpuSubmit();
	dkMemBlockDestroy(mem2d);
	dkMemBlockDestroy(memArray);

	const float* o = (const float*)(g->cpu + ssboOff);
	static const float red[4] = { 1, 0, 0, 1 }, green[4] = { 0, 1, 0, 1 }, blue[4] = { 0, 0, 1, 1 },
		yellow[4] = { 1, 1, 0, 1 };
	bool ok = same4("codegen_zero_gradients_2d_level0", o + 0, red);
	ok &= same4("codegen_zero_gradients_2d_clamped_level1", o + 4, green);
	ok &= same4("codegen_zero_gradients_array_level0", o + 8, blue);
	ok &= same4("codegen_zero_gradients_array_clamped_level1", o + 12, yellow);
	if (!ok)
		snprintf(why, whySize, "a part failed");
	return ok;
}

CHECK(gpu_codegen_shared_rounds)
{
	(void)device; (void)cmdbuf;
	Gpu* g = gpu();
	enum { Groups = 256, Rounds = 200 };
	const uint32_t outOff = GPU_SCRATCH;
	memset(g->cpu + outOff, 0, Groups*256*4);

	DkShader const* shaders[] = { gpuShader(codegen_membar_comp_dksh, codegen_membar_comp_dksh_size) };
	dkCmdBufBindShaders(g->cmdbuf, DkStageFlag_Compute, shaders, 1);
	dkCmdBufBindStorageBuffer(g->cmdbuf, DkStage_Compute, 0, g->gpu + outOff, Groups*256*4);
	for (int k = 0; k < 8; k ++)
		dkCmdBufDispatchCompute(g->cmdbuf, Groups, 1, 1);
	dkCmdBufBarrier(g->cmdbuf, DkBarrier_Full, 0);
	const uint64_t t0 = armGetSystemTick();
	gpuSubmit();
	const uint64_t t = armGetSystemTick() - t0;
	info("codegen_shared_rounds: 8 x %d groups of %d rounds: %.3f ms", Groups, Rounds, (double)armTicksToNs(t) / 1e6);

	const uint32_t* d = (const uint32_t*)(g->cpu + outOff);
	int bad = 0, first = -1;
	for (int k = 0; k < Groups*256; k ++)
		if (d[k] != (uint32_t)(((k & 255) + Rounds) & 255) + Rounds) { bad ++; if (first < 0) first = k; }
	report("codegen_shared_rounds", bad == 0, "%d of %d wrong, first %d (%u)", bad, Groups*256, first,
		first >= 0 ? d[first] : 0);
	if (bad)
		snprintf(why, whySize, "%d words wrong", bad);
	return bad == 0;
}
