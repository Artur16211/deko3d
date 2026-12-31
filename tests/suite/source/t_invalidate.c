#include <stdio.h>

#include "suite.h"

// The 3D class's InvalidateShaderCaches (source/maxwell/engine_3d.def): bit 0 code, 4 global data, 12 constants
#define SUBCHANNEL_3D 0
#define INVALIDATE_SHADER_CACHES 0x369

static bool caches(DkCmdBuf cmdbuf, uint32_t flags, bool written, uint32_t want, char* why, size_t whySize)
{
	static Capture cap;
	captureBegin(cmdbuf, &cap);
	dkCmdBufBarrier(cmdbuf, DkBarrier_None, flags);
	if (!captureEnd(cmdbuf, &cap, why, whySize))
		return false;
	uint32_t got = 0;
	const bool found = lastWrite(&cap, SUBCHANNEL_3D, INVALIDATE_SHADER_CACHES, &got);
	if (found != written)
		return snprintf(why, whySize, "flags 0x%x: InvalidateShaderCaches %s", flags,
			written ? "not written" : "written"), false;
	if (found && got != want)
		return snprintf(why, whySize, "flags 0x%x: InvalidateShaderCaches 0x%x, wants 0x%x", flags, got, want), false;
	return true;
}

CHECK(invalidate_shader_caches)
{
	(void)device;
	return caches(cmdbuf, DkInvalidateFlags_Shader, true, 0x1011, why, whySize) &&
		caches(cmdbuf, DkInvalidateFlags_ShaderCode, true, 0x1, why, whySize) &&
		caches(cmdbuf, DkInvalidateFlags_ShaderData, true, 0x1010, why, whySize) &&
		caches(cmdbuf, DkInvalidateFlags_ShaderCode | DkInvalidateFlags_ShaderData, true, 0x1011, why, whySize) &&
		caches(cmdbuf, DkInvalidateFlags_Image, false, 0, why, whySize);
}

// A uniform buffer read by a dispatch (so in the constant cache), then written by the GPU: dropping only the shader
// data caches (DkInvalidateFlags_ShaderData) is enough for the next dispatch to read the new value.
#include <string.h>
#include "shaders.h"

CHECK(gpu_invalidate_shader_data)
{
	(void)device; (void)cmdbuf;
	Gpu* g = gpu();
	const uint32_t uboOff = GPU_SCRATCH, ssboOff = GPU_SCRATCH + 0x1000;
	memset(g->cpu + GPU_SCRATCH, 0, 0x1100);
	float* u = (float*)(g->cpu + uboOff);
	u[0] = 1; u[1] = 2; u[2] = 3; u[3] = 4;

	DkShader const* shaders[] = { gpuShader(ubo_copy_comp_dksh, ubo_copy_comp_dksh_size) };
	dkCmdBufBindShaders(g->cmdbuf, DkStageFlag_Compute, shaders, 1);
	dkCmdBufBindUniformBuffer(g->cmdbuf, DkStage_Compute, 0, g->gpu + uboOff, DK_UNIFORM_BUF_ALIGNMENT);
	dkCmdBufBindStorageBuffer(g->cmdbuf, DkStage_Compute, 0, g->gpu + ssboOff, 64);
	dkCmdBufDispatchCompute(g->cmdbuf, 1, 1, 1);
	dkCmdBufBarrier(g->cmdbuf, DkBarrier_Full, 0);
	dkCmdBufFillBuffer(g->cmdbuf, g->gpu + uboOff, 16, 0x41000000u); // 8.0f
	dkCmdBufBarrier(g->cmdbuf, DkBarrier_Full, DkInvalidateFlags_ShaderData);
	dkCmdBufBindUniformBuffer(g->cmdbuf, DkStage_Compute, 0, g->gpu + uboOff, DK_UNIFORM_BUF_ALIGNMENT);
	dkCmdBufBindStorageBuffer(g->cmdbuf, DkStage_Compute, 0, g->gpu + ssboOff + 16, 48);
	dkCmdBufDispatchCompute(g->cmdbuf, 1, 1, 1);
	dkCmdBufBarrier(g->cmdbuf, DkBarrier_Full, 0);
	gpuSubmit();

	const float* o = (const float*)(g->cpu + ssboOff);
	const bool first = o[0] == 1 && o[1] == 2 && o[2] == 3 && o[3] == 4;
	const bool second = o[4] == 8 && o[5] == 8 && o[6] == 8 && o[7] == 8;
	report("invalidate_shader_data_first", first, "(%.1f, %.1f, %.1f, %.1f), wants (1, 2, 3, 4)", o[0], o[1], o[2], o[3]);
	report("invalidate_shader_data_after_write", second, "(%.1f, %.1f, %.1f, %.1f), wants (8, 8, 8, 8)",
		o[4], o[5], o[6], o[7]);
	if (!first || !second)
		snprintf(why, whySize, "a part failed");
	return first && second;
}
