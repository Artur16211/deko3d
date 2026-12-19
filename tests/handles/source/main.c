// handles.nro: an image handle and a sampler handle combined in a shader at run time. The compute shader
// (handles.comp) ORs dkMakeImageHandle(0) with dkMakeSamplerHandle(0) (nearest) or dkMakeSamplerHandle(1) (linear),
// both read from a uniform buffer, and samples a 2x2 image through each.
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <switch.h>
#include <deko3d.h>

#include "handles_dksh.h"

static FILE* s_results;
static unsigned s_passed, s_failed;

static void say(const char* fmt, ...)
{
	char line[640];
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(line, sizeof(line), fmt, ap);
	va_end(ap);
	fputs(line, stdout);
	svcOutputDebugString(line, strlen(line));
	if (s_results)
	{
		fputs(line, s_results);
		fflush(s_results);
	}
}

static void onError(void* userData, const char* context, DkResult result, const char* message)
{
	(void)userData;
	say("deko3d error: %s: %s (DkResult %d)\n", context, message, (int)result);
	exit(1);
}

static void openResults(int argc, char** argv)
{
	char name[64], path[128];
	const char* base = argc > 0 && argv[0] ? strrchr(argv[0], '/') : NULL;
	base = base ? base + 1 : (argc > 0 && argv[0] && argv[0][0] ? argv[0] : "handles");
	snprintf(name, sizeof(name), "%s", base);
	char* dot = strrchr(name, '.');
	if (dot)
		*dot = 0;
	snprintf(path, sizeof(path), "sdmc:/switch/deko3d_test/%s.txt", name);
	mkdir("sdmc:/switch", 0777);
	mkdir("sdmc:/switch/deko3d_test", 0777);
	s_results = fopen(path, "w");
}

static void check(const char* name, const float* got, const float* want)
{
	bool ok = true;
	for (int i = 0; i < 4; i ++)
		if (fabsf(got[i] - want[i]) > 1.5f / 255.0f)
			ok = false;
	if (ok)
		say("PASS %s\n", name), s_passed ++;
	else
		say("FAIL %s: (%.3f, %.3f, %.3f, %.3f), wants (%.3f, %.3f, %.3f, %.3f)\n", name,
			got[0], got[1], got[2], got[3], want[0], want[1], want[2], want[3]), s_failed ++;
}

int main(int argc, char** argv)
{
	consoleInit(NULL);
	openResults(argc, argv);

	DkDeviceMaker deviceMaker;
	dkDeviceMakerDefaults(&deviceMaker);
	deviceMaker.cbDebug = onError;
	DkDevice device = dkDeviceCreate(&deviceMaker);

	// one CPU-visible block: command memory, descriptors, uniform and storage buffers
	DkMemBlockMaker memMaker;
	dkMemBlockMakerDefaults(&memMaker, device, 0x10000);
	memMaker.flags = DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached;
	DkMemBlock data = dkMemBlockCreate(&memMaker);
	uint8_t* cpu = dkMemBlockGetCpuAddr(data);
	DkGpuAddr gpu = dkMemBlockGetGpuAddr(data);
	memset(cpu, 0, 0x10000);
	const uint32_t cmdOff = 0, imgDescOff = 0x8000, smpDescOff = 0x8100, uboOff = 0x9000, ssboOff = 0xA000;

	dkMemBlockMakerDefaults(&memMaker, device, (handles_dksh_size + 0xFFF) & ~0xFFFu);
	memMaker.flags = DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached | DkMemBlockFlags_Code;
	DkMemBlock code = dkMemBlockCreate(&memMaker);
	memcpy(dkMemBlockGetCpuAddr(code), handles_dksh, handles_dksh_size);
	DkShaderMaker shaderMaker;
	dkShaderMakerDefaults(&shaderMaker, code, 0);
	DkShader shader;
	dkShaderInitialize(&shader, &shaderMaker);

	// the 2x2 image: red, green / blue, white
	DkImageLayoutMaker layoutMaker;
	dkImageLayoutMakerDefaults(&layoutMaker, device);
	layoutMaker.format = DkImageFormat_RGBA8_Unorm;
	layoutMaker.dimensions[0] = 2;
	layoutMaker.dimensions[1] = 2;
	DkImageLayout layout;
	dkImageLayoutInitialize(&layout, &layoutMaker);
	dkMemBlockMakerDefaults(&memMaker, device, (uint32_t)((dkImageLayoutGetSize(&layout) + 0xFFF) & ~0xFFFull));
	memMaker.flags = DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached | DkMemBlockFlags_Image;
	DkMemBlock imageMem = dkMemBlockCreate(&memMaker);
	DkImage image;
	dkImageInitialize(&image, &layout, imageMem, 0);
	static const uint8_t texels[16] = { 255,0,0,255, 0,255,0,255, 0,0,255,255, 255,255,255,255 };
	DkImageRect all = { 0, 0, 0, 2, 2, 1 };
	dkImageWriteTexels(&image, 0, &all, texels, 0, 0);

	DkImageView view;
	dkImageViewDefaults(&view, &image);
	dkImageDescriptorInitialize((DkImageDescriptor*)(cpu + imgDescOff), &view, false, false);
	DkSampler sampler;
	dkSamplerDefaults(&sampler); // nearest
	dkSamplerDescriptorInitialize((DkSamplerDescriptor*)(cpu + smpDescOff), &sampler);
	sampler.minFilter = DkFilter_Linear;
	sampler.magFilter = DkFilter_Linear;
	dkSamplerDescriptorInitialize((DkSamplerDescriptor*)(cpu + smpDescOff) + 1, &sampler);

	uint32_t* handles = (uint32_t*)(cpu + uboOff);
	handles[0] = dkMakeImageHandle(0);
	handles[1] = dkMakeSamplerHandle(0);
	handles[2] = dkMakeSamplerHandle(1);

	DkCmdBufMaker cmdbufMaker;
	dkCmdBufMakerDefaults(&cmdbufMaker, device);
	DkCmdBuf cmdbuf = dkCmdBufCreate(&cmdbufMaker);
	dkCmdBufAddMemory(cmdbuf, data, cmdOff, 0x8000);
	dkCmdBufBindImageDescriptorSet(cmdbuf, gpu + imgDescOff, 1);
	dkCmdBufBindSamplerDescriptorSet(cmdbuf, gpu + smpDescOff, 2);
	dkCmdBufBarrier(cmdbuf, DkBarrier_None, DkInvalidateFlags_Descriptors | DkInvalidateFlags_Image);
	DkShader const* shaders[] = { &shader };
	dkCmdBufBindShaders(cmdbuf, DkStageFlag_Compute, shaders, 1);
	dkCmdBufBindUniformBuffer(cmdbuf, DkStage_Compute, 0, gpu + uboOff, DK_UNIFORM_BUF_ALIGNMENT);
	dkCmdBufBindStorageBuffer(cmdbuf, DkStage_Compute, 0, gpu + ssboOff, 64);
	dkCmdBufDispatchCompute(cmdbuf, 1, 1, 1);
	dkCmdBufBarrier(cmdbuf, DkBarrier_Full, 0);

	DkQueueMaker queueMaker;
	dkQueueMakerDefaults(&queueMaker, device);
	DkQueue queue = dkQueueCreate(&queueMaker);
	dkQueueSubmitCommands(queue, dkCmdBufFinishList(cmdbuf));
	dkQueueWaitIdle(queue);

	const float* o = (const float*)(cpu + ssboOff);
	static const float red[4] = { 1, 0, 0, 1 }, white[4] = { 1, 1, 1, 1 }, green[4] = { 0, 1, 0, 1 };
	static const float average[4] = { 0.5f, 0.5f, 0.5f, 1.0f };
	check("image_with_nearest_sampler_texel_00", o + 0, red);
	check("image_with_nearest_sampler_texel_11", o + 4, white);
	check("image_with_linear_sampler_average", o + 8, average);
	check("image_texel_fetch_10", o + 12, green);
	say("SUMMARY %u passed, %u failed\n", s_passed, s_failed);
	if (s_results)
		fclose(s_results), s_results = NULL;

	dkQueueDestroy(queue);
	dkCmdBufDestroy(cmdbuf);
	dkMemBlockDestroy(imageMem);
	dkMemBlockDestroy(code);
	dkMemBlockDestroy(data);
	dkDeviceDestroy(device);

	PadState pad;
	padConfigureInput(1, HidNpadStyleSet_NpadStandard);
	padInitializeDefault(&pad);
	say("Press + to exit\n");
	while (appletMainLoop())
	{
		padUpdate(&pad);
		if (padGetButtonsDown(&pad) & HidNpadButton_Plus)
			break;
		consoleUpdate(NULL);
	}
	consoleExit(NULL);
	return s_failed ? 1 : 0;
}
