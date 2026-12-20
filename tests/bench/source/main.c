// deko3d_bench.nro: measurements, not checks. GPU times come from timestamp reports around the work (each one waits
// for the work before it), CPU times from the system tick. Each line: what was measured, then the numbers.
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <switch.h>
#include <deko3d.h>

#include "shaders.h"

#define WIDTH 1280
#define HEIGHT 720
#define DATA_SIZE (4u << 20)
#define CMD_SIZE (1u << 20)
#define REC_SIZE (8u << 20)
// offsets in the data block
#define REPORT_OFF 0x100000u
#define UBO_OFF 0x101000u   // rect.vert
#define PARAMS_OFF 0x102000u // fragment shader params
#define DESC_OFF 0x103000u   // image and sampler descriptors
#define INDIRECT_OFF 0x110000u
#define ZCULL_OFF 0x200000u
#define READBACK_OFF 0x300000u // two 256x256 rgba8 copies

static FILE* s_results;
static char s_lines[64][128];
static unsigned s_numLines;

static void say(const char* fmt, ...)
{
	char line[256];
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(line, sizeof(line), fmt, ap);
	va_end(ap);
	svcOutputDebugString(line, strlen(line));
	if (s_results)
	{
		fputs(line, s_results);
		fflush(s_results);
	}
	if (s_numLines < 64)
		snprintf(s_lines[s_numLines++], sizeof(s_lines[0]), "%s", line);
}

static void onError(void* userData, const char* context, DkResult result, const char* message)
{
	(void)userData;
	if (result == DkResult_Success)
		return; // a warning
	say("deko3d error: %s: %s (DkResult %d)\n", context, message, (int)result);
	if (s_results)
		fclose(s_results);
	exit(1);
}

static DkDevice s_device;
static DkQueue s_queue;
static DkCmdBuf s_cmdbuf;
static DkMemBlock s_data, s_code;
static uint8_t* s_cpu;
static DkGpuAddr s_gpu;
static uint32_t s_codeUsed;

static void submit(void)
{
	dkQueueSubmitCommands(s_queue, dkCmdBufFinishList(s_cmdbuf));
	dkQueueWaitIdle(s_queue);
	dkCmdBufClear(s_cmdbuf);
	dkCmdBufAddMemory(s_cmdbuf, s_data, 0, CMD_SIZE);
}

static DkShader loadShader(const void* dksh, uint32_t size)
{
	uint32_t at = (s_codeUsed + DK_SHADER_CODE_ALIGNMENT - 1) & ~(DK_SHADER_CODE_ALIGNMENT - 1);
	memcpy((uint8_t*)dkMemBlockGetCpuAddr(s_code) + at, dksh, size);
	s_codeUsed = at + size;
	DkShaderMaker maker;
	dkShaderMakerDefaults(&maker, s_code, at);
	DkShader shader;
	dkShaderInitialize(&shader, &maker);
	return shader;
}

// GPU nanoseconds of what record() adds, between two timestamp reports; also the CPU's wall time of the submission
static uint64_t gpuTime(void (*record)(void*), void* arg, uint64_t* cpuNs)
{
	memset(s_cpu + REPORT_OFF, 0, 32);
	dkCmdBufReportCounter(s_cmdbuf, DkCounter_Timestamp, s_gpu + REPORT_OFF);
	record(arg);
	dkCmdBufReportCounter(s_cmdbuf, DkCounter_Timestamp, s_gpu + REPORT_OFF + 16);
	uint64_t t0 = armGetSystemTick();
	submit();
	if (cpuNs)
		*cpuNs = armTicksToNs(armGetSystemTick() - t0);
	uint64_t a, b;
	memcpy(&a, s_cpu + REPORT_OFF + 8, 8);
	memcpy(&b, s_cpu + REPORT_OFF + 24, 8);
	return dkTimestampToNs(b - a);
}

// The GPU clock in MHz (0 if clkrst cannot be read): the GPU's own scaling changes short measurements
static uint32_t gpuMHz(void)
{
	static bool tried, ok;
	if (!tried)
		tried = true, ok = R_SUCCEEDED(clkrstInitialize());
	if (!ok)
		return 0;
	ClkrstSession session;
	if (R_FAILED(clkrstOpenSession(&session, PcvModuleId_GPU, 3)))
		return 0;
	u32 hz = 0;
	if (R_FAILED(clkrstGetClockRate(&session, &hz)))
		hz = 0;
	clkrstCloseSession(&session);
	return hz / 1000000;
}

// Repeats a measurement: the fastest and the slowest of reps runs
static uint64_t gpuTimeMin(void (*record)(void*), void* arg, int reps, uint64_t* slowest)
{
	uint64_t lo = ~0ull, hi = 0;
	for (int i = 0; i < reps; i ++)
	{
		uint64_t ns = gpuTime(record, arg, NULL);
		lo = ns < lo ? ns : lo;
		hi = ns > hi ? ns : hi;
	}
	if (slowest)
		*slowest = hi;
	return lo;
}

typedef struct {
	DkMemBlock mem;
	DkImage image;
	DkImageView view;
} Image;

static void makeImage(Image* t, DkImageFormat format, uint32_t w, uint32_t h, uint32_t flags)
{
	DkImageLayoutMaker maker;
	dkImageLayoutMakerDefaults(&maker, s_device);
	maker.flags = flags;
	maker.format = format;
	maker.dimensions[0] = w;
	maker.dimensions[1] = h;
	DkImageLayout layout;
	dkImageLayoutInitialize(&layout, &maker);
	DkMemBlockMaker memMaker;
	dkMemBlockMakerDefaults(&memMaker, s_device,
		(uint32_t)((dkImageLayoutGetSize(&layout) + DK_MEMBLOCK_ALIGNMENT - 1) & ~(uint64_t)(DK_MEMBLOCK_ALIGNMENT - 1)));
	memMaker.flags = DkMemBlockFlags_GpuCached | DkMemBlockFlags_Image | DkMemBlockFlags_CpuUncached;
	t->mem = dkMemBlockCreate(&memMaker);
	dkImageInitialize(&t->image, &layout, t->mem, 0);
	dkImageViewDefaults(&t->view, &t->image);
}

static DkShader s_rectVs, s_whiteFs, s_aluFs, s_texFs, s_rectRefVs, s_rectNoFlagVs, s_aluDiFs, s_texDiFs;

static DkShader const* s_vs = &s_rectVs;

static void bindDraw(DkShader const* fs, bool depthTest, bool depthWrite)
{
	DkShader const* shaders[] = { s_vs, fs };
	dkCmdBufBindShaders(s_cmdbuf, DkStageFlag_GraphicsMask, shaders, 2);
	dkCmdBufBindUniformBuffer(s_cmdbuf, DkStage_Vertex, 0, s_gpu + UBO_OFF, DK_UNIFORM_BUF_ALIGNMENT);
	dkCmdBufBindUniformBuffer(s_cmdbuf, DkStage_Fragment, 0, s_gpu + PARAMS_OFF, DK_UNIFORM_BUF_ALIGNMENT);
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
	ds.depthTestEnable = depthTest;
	ds.depthWriteEnable = depthWrite;
	ds.depthCompareOp = DkCompareOp_Less;
	dkCmdBufBindDepthStencilState(s_cmdbuf, &ds);
	DkViewport vp = { 0, 0, WIDTH, HEIGHT, 0.0f, 1.0f };
	DkScissor sc = { 0, 0, WIDTH, HEIGHT };
	dkCmdBufSetViewports(s_cmdbuf, 0, &vp, 1);
	dkCmdBufSetScissors(s_cmdbuf, 0, &sc, 1);
}

static void rect(float x0, float y0, float x1, float y1, float z)
{
	float u[8] = { x0, y0, x1, y1, z, 0, 0, 0 };
	dkCmdBufPushConstants(s_cmdbuf, s_gpu + UBO_OFF, DK_UNIFORM_BUF_ALIGNMENT, 0, sizeof(u), u);
	dkCmdBufDraw(s_cmdbuf, DkPrimitive_TriangleStrip, 4, 1, 0, 0);
}

static void setParams(float a, float b, float c, float d, int n)
{
	struct { float a[4]; int n[4]; } p = { { a, b, c, d }, { n, 0, 0, 0 } };
	dkCmdBufPushConstants(s_cmdbuf, s_gpu + PARAMS_OFF, DK_UNIFORM_BUF_ALIGNMENT, 0, sizeof(p), &p);
}

// ---- CPU: recording cost ------------------------------------------------------------------------------------------

static void benchRecording(void)
{
	DkMemBlockMaker memMaker;
	dkMemBlockMakerDefaults(&memMaker, s_device, REC_SIZE);
	memMaker.flags = DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached;
	DkMemBlock mem = dkMemBlockCreate(&memMaker);
	DkCmdBufMaker cmdbufMaker;
	dkCmdBufMakerDefaults(&cmdbufMaker, s_device);
	DkCmdBuf cb = dkCmdBufCreate(&cmdbufMaker);
	const uint32_t n = 20000;
	DkResHandle handle = dkMakeTextureHandle(0, 0);
	float u[16] = { 0 };

	for (int kind = 0; kind < 3; kind ++)
	{
		dkCmdBufClear(cb);
		dkCmdBufAddMemory(cb, mem, 0, REC_SIZE);
		uint64_t t0 = armGetSystemTick();
		for (uint32_t i = 0; i < n; i ++)
		{
			if (kind == 1)
				dkCmdBufPushConstants(cb, s_gpu + UBO_OFF, DK_UNIFORM_BUF_ALIGNMENT, 0, sizeof(u), u);
			else if (kind == 2)
				dkCmdBufBindTextures(cb, DkStage_Fragment, 0, &handle, 1);
			dkCmdBufDraw(cb, DkPrimitive_Triangles, 3, 1, 0, 0);
		}
		uint64_t ns = armTicksToNs(armGetSystemTick() - t0);
		static const char* names[] = { "draw", "push 64 bytes + draw", "bind texture + draw" };
		say("cpu record %s: %llu ns each (%u calls)\n", names[kind], (unsigned long long)(ns / n), n);
	}
	dkCmdBufClear(cb);
	dkCmdBufDestroy(cb);
	dkMemBlockDestroy(mem);
}

// ---- GPU ----------------------------------------------------------------------------------------------------------

typedef struct {
	Image* target;
	Image* depth;
	const float* color;
	int count;
	int n;
} Work;

static void recClears(void* p)
{
	Work* w = p;
	for (int i = 0; i < w->count; i ++)
		dkCmdBufClearColor(s_cmdbuf, 0, DkColorMask_RGBA, w->color);
}

static void benchClears(Image* compressed, Image* plain)
{
	static const float zbc[4] = { 0.25f, 0.5f, 0.75f, 1.0f };
	static const float other[4] = { 0.3f, 0.6f, 0.1f, 1.0f };
	DkResult reg = dkDeviceRegisterFastClearColor(s_device, DkImageFormat_RGBA8_Unorm, zbc);
	say("fast clear value registered: %s\n", reg == DkResult_Success ? "yes" : "no");
	const int count = 200;
	const double bytes = (double)WIDTH * HEIGHT * 4;
	struct { Image* img; const float* color; const char* name; } cases[] = {
		{ compressed, zbc,   "compressed, registered value" },
		{ compressed, other, "compressed, other value" },
		{ plain,      other, "uncompressed" },
	};
	for (int c = 0; c < 3; c ++)
	{
		DkImageView const* targets[] = { &cases[c].img->view };
		dkCmdBufBindRenderTargets(s_cmdbuf, targets, 1, NULL);
		Work w = { cases[c].img, NULL, cases[c].color, count, 0 };
		uint64_t ns = gpuTime(recClears, &w, NULL);
		say("gpu clear 1280x720 rgba8 %s: %llu ns each, %.1f GB/s equivalent\n", cases[c].name,
			(unsigned long long)(ns / count), bytes * count / (double)ns);
	}
}

static void recRects(void* p)
{
	Work* w = p;
	for (int i = 0; i < w->count; i ++)
		rect(-1, -1, 1, 1, 0.5f);
}

static void benchShading(Image* target, Image* texture)
{
	DkImageView const* targets[] = { &target->view };
	dkCmdBufBindRenderTargets(s_cmdbuf, targets, 1, NULL);
	const double pixels = (double)WIDTH * HEIGHT;

	// fill rate: a plain shader
	bindDraw(&s_whiteFs, false, false);
	Work w = { target, NULL, NULL, 100, 0 };
	uint64_t ns = gpuTime(recRects, &w, NULL);
	say("gpu fill (white, 100 full screen rects): %.2f Gpixel/s\n", pixels * w.count / (double)ns);

	// ALU: 4 * 2 * n multiply-adds a pixel, 2 flops each; default code, then dual issue code
	const int n = 64;
	for (int v = 0; v < 2; v ++)
	{
		bindDraw(v ? &s_aluDiFs : &s_aluFs, false, false);
		setParams(0.001f, 0.999f, 0.001f, 1.0001f, n);
		w.count = 10;
		ns = gpuTimeMin(recRects, &w, 5, NULL);
		say("gpu alu%s (%d fma a pixel, 10 rects): %.1f GFLOPS\n", v ? " dual issue" : "", 4 * 2 * n,
			pixels * w.count * 4 * 2 * n * 2 / (double)ns);
	}

	// texture: n dependent fetches a pixel
	DkImageDescriptor* img = (DkImageDescriptor*)(s_cpu + DESC_OFF);
	DkSamplerDescriptor* smp = (DkSamplerDescriptor*)(s_cpu + DESC_OFF + 0x100);
	dkImageDescriptorInitialize(img, &texture->view, false, false);
	DkSampler sampler;
	dkSamplerDefaults(&sampler);
	sampler.minFilter = sampler.magFilter = DkFilter_Linear;
	dkSamplerDescriptorInitialize(smp, &sampler);
	dkCmdBufBindImageDescriptorSet(s_cmdbuf, s_gpu + DESC_OFF, 1);
	dkCmdBufBindSamplerDescriptorSet(s_cmdbuf, s_gpu + DESC_OFF + 0x100, 1);
	dkCmdBufBarrier(s_cmdbuf, DkBarrier_None, DkInvalidateFlags_Descriptors);
	DkResHandle handle = dkMakeTextureHandle(0, 0);
	const int fetches = 16;
	for (int v = 0; v < 2; v ++)
	{
		bindDraw(v ? &s_texDiFs : &s_texFs, false, false);
		dkCmdBufBindTextures(s_cmdbuf, DkStage_Fragment, 0, &handle, 1);
		setParams(1.0f / 256, 0.5f, 1.0001f, 0.01f, fetches);
		w.count = 10;
		ns = gpuTimeMin(recRects, &w, 5, NULL);
		say("gpu texture%s (%d dependent bilinear fetches a pixel, 10 rects): %.2f Gtexel/s\n", v ? " dual issue" : "",
			fetches, pixels * w.count * fetches / (double)ns);
	}
}

// Renders one rect with each shader into the uncompressed target and compares a 256x256 corner byte for byte
static void compareVariants(Image* plain, DkShader const* a, DkShader const* b, bool textured, const char* name)
{
	DkImageView const* targets[] = { &plain->view };
	DkImageRect corner = { 0, 0, 0, 256, 256, 1 };
	for (int v = 0; v < 2; v ++)
	{
		dkCmdBufBindRenderTargets(s_cmdbuf, targets, 1, NULL);
		bindDraw(v ? b : a, false, false);
		if (textured)
		{
			DkResHandle handle = dkMakeTextureHandle(0, 0);
			dkCmdBufBindTextures(s_cmdbuf, DkStage_Fragment, 0, &handle, 1);
			setParams(1.0f / 256, 0.5f, 1.0001f, 0.01f, 16);
		}
		else
			setParams(0.001f, 0.999f, 0.001f, 1.0001f, 64);
		rect(-1, -1, 1, 1, 0.5f);
		dkCmdBufBarrier(s_cmdbuf, DkBarrier_Fragments, DkInvalidateFlags_Image);
		DkCopyBuf dst = { s_gpu + READBACK_OFF + v * 0x40000, 0, 0 };
		dkCmdBufCopyImageToBuffer(s_cmdbuf, &plain->view, &corner, &dst, 0);
		submit();
	}
	const uint32_t* pa = (const uint32_t*)(s_cpu + READBACK_OFF);
	const uint32_t* pb = (const uint32_t*)(s_cpu + READBACK_OFF + 0x40000);
	uint32_t diff = 0, first = 0;
	for (uint32_t i = 0; i < 256 * 256; i ++)
		if (pa[i] != pb[i] && !diff++)
			first = i;
	if (diff)
		say("SAME IMAGE? %s: NO, %u of 65536 pixels differ (first at %u: 0x%08x vs 0x%08x)\n", name, diff, first,
			pa[first], pb[first]);
	else
		say("same image %s: yes\n", name);
}

static void recOccluded(void* p)
{
	Work* w = p;
	for (int i = 0; i < w->count; i ++)
		rect(-1, -1, 1, 1, 0.8f);
}

static void benchZcull(Image* target, Image* depthA, Image* depthB)
{
	DkImageView const* targets[] = { &target->view };
	uint32_t storageSize = dkImageGetZcullStorageSize(&depthA->image);
	const int n = 64;
	Work w = { target, depthA, NULL, 20, n };
	static const char* names[] = { "fresh Zcull data", "after another depth target, no restore",
		"after another depth target, restored" };
	for (int c = 0; c < 3; c ++)
	{
		dkCmdBufBindRenderTargets(s_cmdbuf, targets, 1, &depthA->view);
		bindDraw(&s_whiteFs, true, true);
		dkCmdBufClearDepthStencil(s_cmdbuf, true, 1.0f, 0xFF, 0);
		rect(-1, -1, 1, 1, 0.2f); // occluder
		if (c > 0)
		{
			if (c == 2)
				dkCmdBufSaveZcull(s_cmdbuf, s_gpu + ZCULL_OFF, storageSize);
			dkCmdBufBindRenderTargets(s_cmdbuf, targets, 1, &depthB->view);
			dkCmdBufClearDepthStencil(s_cmdbuf, true, 1.0f, 0xFF, 0);
			rect(-1, -1, 1, 1, 0.5f);
			dkCmdBufBindRenderTargets(s_cmdbuf, targets, 1, &depthA->view);
			if (c == 2)
				dkCmdBufRestoreZcull(s_cmdbuf, s_gpu + ZCULL_OFF, storageSize);
		}
		bindDraw(&s_aluFs, true, false);
		setParams(0.001f, 0.999f, 0.001f, 1.0001f, n);
		submit();
		uint64_t ns = gpuTime(recOccluded, &w, NULL);
		say("gpu 20 occluded alu rects, %s: %llu us\n", names[c], (unsigned long long)(ns / 1000));
	}
}

static void recManyDraws(void* p)
{
	Work* w = p;
	for (int i = 0; i < w->count; i ++)
		dkCmdBufDraw(s_cmdbuf, DkPrimitive_Triangles, 3, 1, 0, 0);
}

static void recManyDrawsBaseInstance(void* p)
{
	Work* w = p;
	for (int i = 0; i < w->count; i ++)
		dkCmdBufDraw(s_cmdbuf, DkPrimitive_Triangles, 3, 1, 0, 1);
}

static void recMultiDraw(void* p)
{
	Work* w = p;
	dkCmdBufDrawIndirectCount(s_cmdbuf, DkPrimitive_Triangles, s_gpu + INDIRECT_OFF, sizeof(DkDrawIndirectData),
		s_gpu + INDIRECT_OFF - 16, w->count);
}

static void benchDraws(Image* target)
{
	DkImageView const* targets[] = { &target->view };
	dkCmdBufBindRenderTargets(s_cmdbuf, targets, 1, NULL);
	bindDraw(&s_whiteFs, false, false);
	// a small rect: each draw's 3 vertices make one small triangle
	float u[8] = { -0.01f, -0.01f, 0.01f, 0.01f, 0.5f, 0, 0, 0 };
	dkCmdBufPushConstants(s_cmdbuf, s_gpu + UBO_OFF, DK_UNIFORM_BUF_ALIGNMENT, 0, sizeof(u), u);
	const int count = 1000;
	DkDrawIndirectData* entries = (DkDrawIndirectData*)(s_cpu + INDIRECT_OFF);
	for (int i = 0; i < count; i ++)
		entries[i] = (DkDrawIndirectData){ 3, 1, 0, 0 };
	*(uint32_t*)(s_cpu + INDIRECT_OFF - 16) = count;
	Work w = { target, NULL, NULL, count, 0 };

	uint64_t t0 = armGetSystemTick();
	recManyDraws(&w);
	uint64_t recMany = armTicksToNs(armGetSystemTick() - t0);
	submit();
	t0 = armGetSystemTick();
	recMultiDraw(&w);
	uint64_t recMulti = armTicksToNs(armGetSystemTick() - t0);
	submit();

	static const char* const vsNames[] = { "rect.vert with the reference compiler", "rect.vert, no draw parameter flag" };
	DkShader const* vsVariants[] = { &s_rectRefVs, &s_rectNoFlagVs };
	for (int v = 0; v < 2; v ++)
	{
		s_vs = vsVariants[v];
		bindDraw(&s_whiteFs, false, false);
		uint64_t aMax, bMax;
		uint64_t a = gpuTimeMin(recManyDraws, &w, 9, &aMax);
		uint64_t b = gpuTimeMin(recManyDrawsBaseInstance, &w, 9, &bMax);
		say("1000 draws one by one, %s: gpu %llu us (up to %llu), with first instance 1 %llu us (up to %llu)\n",
			vsNames[v], (unsigned long long)(a / 1000), (unsigned long long)(aMax / 1000), (unsigned long long)(b / 1000),
			(unsigned long long)(bMax / 1000));
	}
	s_vs = &s_rectVs;
	bindDraw(&s_whiteFs, false, false);
	uint64_t manyMax, manyBaseMax, multiMax;
	uint64_t many = gpuTimeMin(recManyDraws, &w, 9, &manyMax);
	uint64_t manyBase = gpuTimeMin(recManyDrawsBaseInstance, &w, 9, &manyBaseMax);
	uint64_t multi = gpuTimeMin(recMultiDraw, &w, 9, &multiMax);
	say("1000 draws one by one: cpu %llu us to record, gpu %llu us (up to %llu)\n", (unsigned long long)(recMany / 1000),
		(unsigned long long)(many / 1000), (unsigned long long)(manyMax / 1000));
	say("1000 draws one by one with first instance 1: gpu %llu us (up to %llu)\n", (unsigned long long)(manyBase / 1000),
		(unsigned long long)(manyBaseMax / 1000));
	say("1000 draws in one multi-draw: cpu %llu us to record, gpu %llu us (up to %llu)\n",
		(unsigned long long)(recMulti / 1000), (unsigned long long)(multi / 1000), (unsigned long long)(multiMax / 1000));
	say("gpu clock after the draws: %u MHz\n", gpuMHz());
}

int main(int argc, char** argv)
{
	{
		char name[64], path[128];
		const char* base = argc > 0 && argv[0] ? strrchr(argv[0], '/') : NULL;
		base = base ? base + 1 : (argc > 0 && argv[0] && argv[0][0] ? argv[0] : "deko3d_bench");
		snprintf(name, sizeof(name), "%s", base);
		char* dot = strrchr(name, '.');
		if (dot)
			*dot = 0;
		snprintf(path, sizeof(path), "sdmc:/switch/deko3d_test/%s.txt", name);
		mkdir("sdmc:/switch", 0777);
		mkdir("sdmc:/switch/deko3d_test", 0777);
		s_results = fopen(path, "w");
	}
	say("deko3d_bench: %s mode, applet type %d\n", appletGetOperationMode() == AppletOperationMode_Console ? "docked" : "handheld",
		(int)appletGetAppletType());

	DkDeviceMaker deviceMaker;
	dkDeviceMakerDefaults(&deviceMaker);
	deviceMaker.cbDebug = onError;
	s_device = dkDeviceCreate(&deviceMaker);
	DkMemBlockMaker memMaker;
	dkMemBlockMakerDefaults(&memMaker, s_device, DATA_SIZE);
	memMaker.flags = DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached;
	s_data = dkMemBlockCreate(&memMaker);
	s_cpu = dkMemBlockGetCpuAddr(s_data);
	s_gpu = dkMemBlockGetGpuAddr(s_data);
	dkMemBlockMakerDefaults(&memMaker, s_device, 0x10000);
	memMaker.flags = DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached | DkMemBlockFlags_Code;
	s_code = dkMemBlockCreate(&memMaker);
	DkCmdBufMaker cmdbufMaker;
	dkCmdBufMakerDefaults(&cmdbufMaker, s_device);
	s_cmdbuf = dkCmdBufCreate(&cmdbufMaker);
	dkCmdBufAddMemory(s_cmdbuf, s_data, 0, CMD_SIZE);
	DkQueueMaker queueMaker;
	dkQueueMakerDefaults(&queueMaker, s_device);
	s_queue = dkQueueCreate(&queueMaker);

	s_rectVs = loadShader(rect_vert_dksh, rect_vert_dksh_size);
	s_whiteFs = loadShader(white_frag_dksh, white_frag_dksh_size);
	s_aluFs = loadShader(alu_frag_dksh, alu_frag_dksh_size);
	s_texFs = loadShader(tex_frag_dksh, tex_frag_dksh_size);
	s_rectRefVs = loadShader(rect_vert_ref_dksh, rect_vert_ref_dksh_size);
	{
		// the same rect.vert without the no draw parameters flag (program header word 15)
		static uint8_t copy[0x1000] __attribute__((aligned(256)));
		memcpy(copy, rect_vert_dksh, rect_vert_dksh_size);
		uint32_t programsOff = ((uint32_t*)copy)[4];
		((uint32_t*)(copy + programsOff))[15] &= ~1u;
		s_rectNoFlagVs = loadShader(copy, rect_vert_dksh_size);
	}
	s_aluDiFs = loadShader(alu_frag_di_dksh, alu_frag_di_dksh_size);
	s_texDiFs = loadShader(tex_frag_di_dksh, tex_frag_di_dksh_size);

	Image compressed, plain, depthA, depthB, texture;
	makeImage(&compressed, DkImageFormat_RGBA8_Unorm, WIDTH, HEIGHT, DkImageFlags_UsageRender | DkImageFlags_HwCompression);
	makeImage(&plain, DkImageFormat_RGBA8_Unorm, WIDTH, HEIGHT, DkImageFlags_UsageRender);
	makeImage(&depthA, DkImageFormat_Z24S8, WIDTH, HEIGHT, DkImageFlags_UsageRender | DkImageFlags_HwCompression);
	makeImage(&depthB, DkImageFormat_Z24S8, WIDTH, HEIGHT, DkImageFlags_UsageRender | DkImageFlags_HwCompression);
	makeImage(&texture, DkImageFormat_RGBA8_Unorm, 256, 256, 0);
	{
		uint8_t* texels = malloc(256 * 256 * 4);
		for (int i = 0; i < 256 * 256 * 4; i ++)
			texels[i] = (uint8_t)(i * 37 + 11);
		DkImageRect all = { 0, 0, 0, 256, 256, 1 };
		dkImageWriteTexels(&texture.image, 0, &all, texels, 0, 0);
		free(texels);
	}

	say("gpu clock at start: %u MHz (0: not readable)\n", gpuMHz());
	benchRecording();
	benchClears(&compressed, &plain);
	benchShading(&compressed, &texture);
	compareVariants(&plain, &s_aluFs, &s_aluDiFs, false, "alu default vs dual issue");
	compareVariants(&plain, &s_texFs, &s_texDiFs, true, "texture default vs dual issue");
	benchZcull(&compressed, &depthA, &depthB);
	benchDraws(&compressed);
	say("done\n");
	if (s_results)
		fclose(s_results), s_results = NULL;

	dkQueueDestroy(s_queue);
	dkCmdBufDestroy(s_cmdbuf);
	Image* images[] = { &compressed, &plain, &depthA, &depthB, &texture };
	for (int i = 0; i < 5; i ++)
		dkMemBlockDestroy(images[i]->mem);
	dkMemBlockDestroy(s_code);
	dkMemBlockDestroy(s_data);
	dkDeviceDestroy(s_device);

	consoleInit(NULL);
	for (unsigned i = 0; i < s_numLines; i ++)
		printf("%s", s_lines[i]);
	printf("\nPress + to exit\n");
	PadState pad;
	padConfigureInput(1, HidNpadStyleSet_NpadStandard);
	padInitializeDefault(&pad);
	while (appletMainLoop())
	{
		padUpdate(&pad);
		if (padGetButtonsDown(&pad) & HidNpadButton_Plus)
			break;
		consoleUpdate(NULL);
	}
	consoleExit(NULL);
	return 0;
}
