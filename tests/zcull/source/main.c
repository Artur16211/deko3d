// zcull.nro: dkCmdBufSaveZcull / dkCmdBufRestoreZcull. Depth target A gets a near triangle, its Zcull data is saved,
// depth target B is bound and drawn, A is bound again and its data restored; then an occluded triangle must pass no
// samples and one in front must pass all of them. The same runs without saving and restoring, and the Zcull counters
// of the occluded draw are printed for both.
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <switch.h>
#include <deko3d.h>

#include "shaders.h"

#define SIZE 256

static FILE* s_results;
static unsigned s_passed, s_failed;
static DkDevice s_device;
static DkQueue s_queue;
static DkCmdBuf s_cmdbuf;
static DkMemBlock s_data;
static uint8_t* s_cpu;
static DkGpuAddr s_gpu;
static const uint32_t CMD_OFF = 0, UBO_OFF = 0x20000, REPORT_OFF = 0x21000, ZCULL_OFF = 0x40000;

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
	base = base ? base + 1 : (argc > 0 && argv[0] && argv[0][0] ? argv[0] : "zcull");
	snprintf(name, sizeof(name), "%s", base);
	char* dot = strrchr(name, '.');
	if (dot)
		*dot = 0;
	snprintf(path, sizeof(path), "sdmc:/switch/deko3d_test/%s.txt", name);
	mkdir("sdmc:/switch", 0777);
	mkdir("sdmc:/switch/deko3d_test", 0777);
	s_results = fopen(path, "w");
}

static void report(const char* name, bool ok, const char* why)
{
	say("%s %s%s%s\n", ok ? "PASS" : "FAIL", name, ok ? "" : ": ", ok ? "" : why);
	ok ? s_passed ++ : s_failed ++;
}

typedef struct {
	DkMemBlock mem;
	DkImage image;
	DkImageView view;
} Depth;

static void makeDepth(Depth* d)
{
	DkImageLayoutMaker maker;
	dkImageLayoutMakerDefaults(&maker, s_device);
	maker.flags = DkImageFlags_UsageRender | DkImageFlags_HwCompression;
	maker.format = DkImageFormat_Z24S8;
	maker.dimensions[0] = SIZE;
	maker.dimensions[1] = SIZE;
	DkImageLayout layout;
	dkImageLayoutInitialize(&layout, &maker);
	DkMemBlockMaker memMaker;
	dkMemBlockMakerDefaults(&memMaker, s_device,
		(uint32_t)((dkImageLayoutGetSize(&layout) + DK_MEMBLOCK_ALIGNMENT - 1) & ~(uint64_t)(DK_MEMBLOCK_ALIGNMENT - 1)));
	memMaker.flags = DkMemBlockFlags_GpuCached | DkMemBlockFlags_Image;
	d->mem = dkMemBlockCreate(&memMaker);
	dkImageInitialize(&d->image, &layout, d->mem, 0);
	dkImageViewDefaults(&d->view, &d->image);
}

static void bindDepth(Depth* d)
{
	dkCmdBufBindRenderTargets(s_cmdbuf, NULL, 0, &d->view);
	DkViewport vp = { 0, 0, SIZE, SIZE, 0.0f, 1.0f };
	DkScissor sc = { 0, 0, SIZE, SIZE };
	dkCmdBufSetViewports(s_cmdbuf, 0, &vp, 1);
	dkCmdBufSetScissors(s_cmdbuf, 0, &sc, 1);
}

static void drawAt(float z)
{
	float u[4] = { z, 0, 0, 0 };
	dkCmdBufPushConstants(s_cmdbuf, s_gpu + UBO_OFF, DK_UNIFORM_BUF_ALIGNMENT, 0, sizeof(u), u);
	dkCmdBufDraw(s_cmdbuf, DkPrimitive_Triangles, 3, 1, 0, 0);
}

static void submit(void)
{
	dkQueueSubmitCommands(s_queue, dkCmdBufFinishList(s_cmdbuf));
	dkQueueWaitIdle(s_queue);
	dkCmdBufClear(s_cmdbuf);
	dkCmdBufAddMemory(s_cmdbuf, s_data, CMD_OFF, 0x20000);
}

typedef struct {
	uint64_t occludedSamples, frontSamples;
	uint32_t zcull[4];
} Measure;

// A: near triangle (save its Zcull data); B: another; A again (restore); measured draws on A
static Measure scenario(Depth* a, Depth* b, bool saveRestore, uint32_t storageSize)
{
	DkGpuAddr storage = s_gpu + ZCULL_OFF;
	uint8_t* rep = s_cpu + REPORT_OFF;
	memset(rep, 0, 0x100);

	bindDepth(a);
	dkCmdBufClearDepthStencil(s_cmdbuf, true, 1.0f, 0xFF, 0);
	drawAt(0.2f);
	if (saveRestore)
		dkCmdBufSaveZcull(s_cmdbuf, storage, storageSize);
	bindDepth(b);
	dkCmdBufClearDepthStencil(s_cmdbuf, true, 1.0f, 0xFF, 0);
	drawAt(0.5f);
	bindDepth(a);
	if (saveRestore)
		dkCmdBufRestoreZcull(s_cmdbuf, storage, storageSize);

	dkCmdBufResetCounter(s_cmdbuf, DkCounter_ZcullStats);
	dkCmdBufResetCounter(s_cmdbuf, DkCounter_SamplesPassed);
	drawAt(0.8f); // behind A's triangle
	dkCmdBufReportCounter(s_cmdbuf, DkCounter_SamplesPassed, s_gpu + REPORT_OFF);
	dkCmdBufReportCounter(s_cmdbuf, DkCounter_ZcullStats, s_gpu + REPORT_OFF + 0x20);
	dkCmdBufResetCounter(s_cmdbuf, DkCounter_SamplesPassed);
	drawAt(0.1f); // in front of it
	dkCmdBufReportCounter(s_cmdbuf, DkCounter_SamplesPassed, s_gpu + REPORT_OFF + 0x40);
	submit();

	Measure r;
	memcpy(&r.occludedSamples, rep, 8);
	memcpy(r.zcull, rep + 0x20, 16);
	memcpy(&r.frontSamples, rep + 0x40, 8);
	return r;
}

int main(int argc, char** argv)
{
	consoleInit(NULL);
	openResults(argc, argv);

	DkDeviceMaker deviceMaker;
	dkDeviceMakerDefaults(&deviceMaker);
	deviceMaker.cbDebug = onError;
	s_device = dkDeviceCreate(&deviceMaker);

	DkMemBlockMaker memMaker;
	dkMemBlockMakerDefaults(&memMaker, s_device, 0x100000);
	memMaker.flags = DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached;
	s_data = dkMemBlockCreate(&memMaker);
	s_cpu = dkMemBlockGetCpuAddr(s_data);
	s_gpu = dkMemBlockGetGpuAddr(s_data);

	dkMemBlockMakerDefaults(&memMaker, s_device, 0x1000);
	memMaker.flags = DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached | DkMemBlockFlags_Code;
	DkMemBlock code = dkMemBlockCreate(&memMaker);
	uint8_t* codeCpu = dkMemBlockGetCpuAddr(code);
	uint32_t fragOff = (quad_vert_dksh_size + DK_SHADER_CODE_ALIGNMENT - 1) & ~(DK_SHADER_CODE_ALIGNMENT - 1);
	memcpy(codeCpu, quad_vert_dksh, quad_vert_dksh_size);
	memcpy(codeCpu + fragOff, empty_frag_dksh, empty_frag_dksh_size);
	DkShader vs, fs;
	DkShaderMaker shaderMaker;
	dkShaderMakerDefaults(&shaderMaker, code, 0);
	dkShaderInitialize(&vs, &shaderMaker);
	dkShaderMakerDefaults(&shaderMaker, code, fragOff);
	dkShaderInitialize(&fs, &shaderMaker);

	DkCmdBufMaker cmdbufMaker;
	dkCmdBufMakerDefaults(&cmdbufMaker, s_device);
	s_cmdbuf = dkCmdBufCreate(&cmdbufMaker);
	dkCmdBufAddMemory(s_cmdbuf, s_data, CMD_OFF, 0x20000);

	DkQueueMaker queueMaker;
	dkQueueMakerDefaults(&queueMaker, s_device); // Zcull enabled by default
	s_queue = dkQueueCreate(&queueMaker);

	Depth a, b;
	makeDepth(&a);
	makeDepth(&b);
	uint32_t storageSize = dkImageGetZcullStorageSize(&a.image);
	say("Zcull storage for a %ux%u Z24S8 target: %u bytes\n", SIZE, SIZE, storageSize);

	// state for every draw
	DkShader const* shaders[] = { &vs, &fs };
	dkCmdBufBindShaders(s_cmdbuf, DkStageFlag_GraphicsMask, shaders, 2);
	dkCmdBufBindUniformBuffer(s_cmdbuf, DkStage_Vertex, 0, s_gpu + UBO_OFF, DK_UNIFORM_BUF_ALIGNMENT);
	DkRasterizerState rast;
	dkRasterizerStateDefaults(&rast);
	rast.cullMode = DkFace_None;
	dkCmdBufBindRasterizerState(s_cmdbuf, &rast);
	DkColorState color;
	dkColorStateDefaults(&color);
	dkCmdBufBindColorState(s_cmdbuf, &color);
	DkColorWriteState colorWrite;
	dkColorWriteStateDefaults(&colorWrite);
	dkCmdBufBindColorWriteState(s_cmdbuf, &colorWrite);
	DkDepthStencilState ds;
	dkDepthStencilStateDefaults(&ds);
	ds.depthTestEnable = 1;
	ds.depthWriteEnable = 1;
	ds.depthCompareOp = DkCompareOp_Less;
	dkCmdBufBindDepthStencilState(s_cmdbuf, &ds);

	char why[256];
	const uint64_t all = (uint64_t)SIZE * SIZE;
	Measure withData = scenario(&a, &b, true, storageSize);
	Measure without = scenario(&a, &b, false, storageSize);

	snprintf(why, sizeof(why), "%llu samples passed", (unsigned long long)withData.occludedSamples);
	report("restored_occluded_draw_passes_nothing", withData.occludedSamples == 0, why);
	snprintf(why, sizeof(why), "%llu of %llu samples passed", (unsigned long long)withData.frontSamples, (unsigned long long)all);
	report("restored_front_draw_passes_all", withData.frontSamples == all, why);
	snprintf(why, sizeof(why), "%llu samples passed", (unsigned long long)without.occludedSamples);
	report("control_occluded_draw_passes_nothing", without.occludedSamples == 0, why);
	snprintf(why, sizeof(why), "%llu of %llu samples passed", (unsigned long long)without.frontSamples, (unsigned long long)all);
	report("control_front_draw_passes_all", without.frontSamples == all, why);
	say("INFO zcull counters of the occluded draw, restored: %u %u %u %u\n",
		withData.zcull[0], withData.zcull[1], withData.zcull[2], withData.zcull[3]);
	say("INFO zcull counters of the occluded draw, not restored: %u %u %u %u\n",
		without.zcull[0], without.zcull[1], without.zcull[2], without.zcull[3]);
	bool differ = memcmp(withData.zcull, without.zcull, sizeof(withData.zcull)) != 0;
	report("restore_changes_zcull_counters", differ, "the counters are the same with and without the restored data");
	say("SUMMARY %u passed, %u failed\n", s_passed, s_failed);
	if (s_results)
		fclose(s_results), s_results = NULL;

	dkQueueDestroy(s_queue);
	dkCmdBufDestroy(s_cmdbuf);
	dkMemBlockDestroy(a.mem);
	dkMemBlockDestroy(b.mem);
	dkMemBlockDestroy(code);
	dkMemBlockDestroy(s_data);
	dkDeviceDestroy(s_device);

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
