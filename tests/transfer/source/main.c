// transfer.nro: deko3d's CPU texel access (dkImageWriteTexels, dkImageReadTexels), dkCmdBufClearImage and
// dkCmdBufFillBuffer, checked on the GPU. The CPU's tiling is checked against the copy engine's: texels the CPU
// writes must come out of dkCmdBufCopyImageToBuffer as written, and texels dkCmdBufCopyBufferToImage writes must
// read back on the CPU as copied.
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <switch.h>
#include <deko3d.h>

static DkDevice s_device;
static DkQueue s_queue;
static DkCmdBuf s_cmdbuf;
static DkMemBlock s_cmdmem, s_bufmem;
static uint8_t* s_buf;   // CPU view of s_bufmem
static DkGpuAddr s_bufAddr;
#define BUF_SIZE (8u << 20)
static unsigned s_passed, s_failed;
static char s_why[512];
static FILE* s_results; // sdmc:/switch/deko3d_test/<name of the NRO>.txt: the lines of the last run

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

static void report(const char* name, bool ok)
{
	say("%s %s%s%s\n", ok ? "PASS" : "FAIL", name, ok ? "" : ": ", ok ? "" : s_why);
	ok ? s_passed ++ : s_failed ++;
	s_why[0] = 0;
}

// Records into s_cmdbuf from the start of its memory, then submits and waits
static void submit(void)
{
	DkCmdList list = dkCmdBufFinishList(s_cmdbuf);
	dkQueueSubmitCommands(s_queue, list);
	dkQueueWaitIdle(s_queue);
	dkCmdBufClear(s_cmdbuf);
	dkCmdBufAddMemory(s_cmdbuf, s_cmdmem, 0, 0x10000);
}

static uint8_t pattern(uint32_t seed, uint32_t i)
{
	uint32_t x = (seed + 1) * 0x9E3779B1u ^ i * 0x85EBCA77u;
	x ^= x >> 15;
	return (uint8_t)(x * 0x2C1B3C6Du >> 24);
}

typedef struct {
	DkMemBlock mem;
	DkImage image;
	uint32_t w, h, d, levels;
	DkImageType type;
	DkImageFormat format;
	uint32_t blockW, blockH, bytesPerBlock;
} Img;

static void makeImage(Img* t, DkImageType type, DkImageFormat format, uint32_t w, uint32_t h, uint32_t d, uint32_t levels,
	uint32_t blockW, uint32_t blockH, uint32_t bytesPerBlock)
{
	DkImageLayoutMaker maker;
	dkImageLayoutMakerDefaults(&maker, s_device);
	maker.type = type;
	maker.format = format;
	maker.dimensions[0] = w;
	maker.dimensions[1] = h;
	maker.dimensions[2] = d;
	maker.mipLevels = levels;
	DkImageLayout layout;
	dkImageLayoutInitialize(&layout, &maker);
	uint32_t size = (uint32_t)((dkImageLayoutGetSize(&layout) + DK_MEMBLOCK_ALIGNMENT - 1) & ~(uint64_t)(DK_MEMBLOCK_ALIGNMENT - 1));
	DkMemBlockMaker memMaker;
	dkMemBlockMakerDefaults(&memMaker, s_device, size);
	memMaker.flags = DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached | DkMemBlockFlags_Image;
	t->mem = dkMemBlockCreate(&memMaker);
	memset(dkMemBlockGetCpuAddr(t->mem), 0, size);
	dkImageInitialize(&t->image, &layout, t->mem, 0);
	t->w = w; t->h = h; t->d = d; t->levels = levels; t->type = type; t->format = format;
	t->blockW = blockW; t->blockH = blockH; t->bytesPerBlock = bytesPerBlock;
}

static uint32_t mip(uint32_t v, uint32_t level) { v >>= level; return v ? v : 1; }

// The level's rect (all of it) and its packed size in bytes
static uint32_t levelRect(const Img* t, uint32_t level, DkImageRect* r)
{
	bool is3D = t->type == DkImageType_3D;
	*r = (DkImageRect){ 0, 0, 0, mip(t->w, level), t->type == DkImageType_1D ? 1 : mip(t->h, level),
		is3D ? mip(t->d, level) : t->d };
	uint32_t bw = (r->width + t->blockW - 1) / t->blockW, bh = (r->height + t->blockH - 1) / t->blockH;
	return bw * bh * t->bytesPerBlock * r->depth;
}

static void levelView(const Img* t, uint32_t level, DkImageView* v)
{
	dkImageViewDefaults(v, &t->image);
	v->mipLevelOffset = (uint8_t)level;
	v->mipLevelCount = 1;
}

// CPU writes every level, the copy engine copies each to the buffer: the bytes must match
static bool cpuWriteGpuRead(const Img* t, uint32_t seed)
{
	for (uint32_t level = 0; level < t->levels; level ++)
	{
		DkImageRect r;
		uint32_t size = levelRect(t, level, &r);
		uint8_t* src = malloc(size);
		for (uint32_t i = 0; i < size; i ++)
			src[i] = pattern(seed + level, i);
		dkImageWriteTexels(&t->image, level, &r, src, 0, 0);
		memset(s_buf, 0xCD, size + 64);
		DkImageView v;
		levelView(t, level, &v);
		DkCopyBuf dst = { s_bufAddr, 0, 0 };
		dkCmdBufCopyImageToBuffer(s_cmdbuf, &v, &r, &dst, 0);
		submit();
		for (uint32_t i = 0; i < size; i ++)
			if (s_buf[i] != src[i])
			{
				snprintf(s_why, sizeof(s_why), "level %u: byte %u of %u is 0x%02x from the copy engine, the CPU wrote 0x%02x",
					level, i, size, s_buf[i], src[i]);
				free(src);
				return false;
			}
		free(src);
	}
	return true;
}

// The copy engine writes every level from the buffer, the CPU reads it back: the bytes must match
static bool gpuWriteCpuRead(const Img* t, uint32_t seed)
{
	for (uint32_t level = 0; level < t->levels; level ++)
	{
		DkImageRect r;
		uint32_t size = levelRect(t, level, &r);
		for (uint32_t i = 0; i < size; i ++)
			s_buf[i] = pattern(seed + 100 + level, i);
		DkImageView v;
		levelView(t, level, &v);
		DkCopyBuf src = { s_bufAddr, 0, 0 };
		dkCmdBufCopyBufferToImage(s_cmdbuf, &src, &v, &r, 0);
		submit();
		uint8_t* got = malloc(size);
		dkImageReadTexels(&t->image, level, &r, got, 0, 0);
		for (uint32_t i = 0; i < size; i ++)
			if (got[i] != s_buf[i])
			{
				snprintf(s_why, sizeof(s_why), "level %u: byte %u of %u reads 0x%02x on the CPU, the copy engine wrote 0x%02x",
					level, i, size, got[i], s_buf[i]);
				free(got);
				return false;
			}
		free(got);
	}
	return true;
}

typedef struct {
	const char* name;
	DkImageType type;
	DkImageFormat format;
	uint32_t w, h, d, levels, blockW, blockH, bytesPerBlock;
} Case;

static const Case s_cases[] = {
	{ "2d_rgba8_mips",      DkImageType_2D,      DkImageFormat_RGBA8_Unorm,  61, 37, 1, 6, 1, 1, 4 },
	{ "2d_r8_mips",         DkImageType_2D,      DkImageFormat_R8_Unorm,    130, 70, 1, 8, 1, 1, 1 },
	{ "2d_rgba16f",         DkImageType_2D,      DkImageFormat_RGBA16_Float, 33, 300, 1, 1, 1, 1, 8 },
	{ "2d_rgba32f_mips",    DkImageType_2D,      DkImageFormat_RGBA32_Float, 20, 9, 1, 5, 1, 1, 16 },
	{ "2d_bc1_mips",        DkImageType_2D,      DkImageFormat_RGBA_BC1,     64, 32, 1, 5, 4, 4, 8 },
	{ "2d_bc3_small",       DkImageType_2D,      DkImageFormat_RGBA_BC3,     28, 24, 1, 3, 4, 4, 16 },
	{ "2darray_rgba8_mips", DkImageType_2DArray, DkImageFormat_RGBA8_Unorm,  45, 70, 3, 4, 1, 1, 4 },
	{ "3d_rgba8_mips",      DkImageType_3D,      DkImageFormat_RGBA8_Unorm,  17, 9, 5, 3, 1, 1, 4 },
	{ "3d_r8_deep",         DkImageType_3D,      DkImageFormat_R8_Unorm,     64, 64, 40, 1, 1, 1, 1 },
};

static void checkTexels(void)
{
	for (uint32_t c = 0; c < sizeof(s_cases) / sizeof(s_cases[0]); c ++)
	{
		const Case* k = &s_cases[c];
		Img t;
		makeImage(&t, k->type, k->format, k->w, k->h, k->d, k->levels, k->blockW, k->blockH, k->bytesPerBlock);
		char name[96];
		snprintf(name, sizeof(name), "texels_cpu_write_%s", k->name);
		report(name, cpuWriteGpuRead(&t, c));
		snprintf(name, sizeof(name), "texels_cpu_read_%s", k->name);
		report(name, gpuWriteCpuRead(&t, c));
		dkMemBlockDestroy(t.mem);
	}
}

static void checkFillBuffer(void)
{
	static const uint32_t sizes[] = { 4, 4000, 0x8000 * 4, 0x8000 * 4 * 3 + 12 };
	for (uint32_t s = 0; s < sizeof(sizes) / sizeof(sizes[0]); s ++)
	{
		uint32_t size = sizes[s], value = 0x12345678u + s;
		memset(s_buf, 0xAA, size + 256);
		dkCmdBufFillBuffer(s_cmdbuf, s_bufAddr + 16, size, value);
		submit();
		bool ok = true;
		for (uint32_t i = 0; i < 16 && ok; i ++)
			if (s_buf[i] != 0xAA)
				ok = false, snprintf(s_why, sizeof(s_why), "byte %u before the fill changed", i);
		for (uint32_t i = 0; i < size / 4 && ok; i ++)
		{
			uint32_t got;
			memcpy(&got, s_buf + 16 + 4 * i, 4);
			if (got != value)
				ok = false, snprintf(s_why, sizeof(s_why), "word %u of %u is 0x%08x, wants 0x%08x", i, size / 4, got, value);
		}
		for (uint32_t i = 0; i < 64 && ok; i ++)
			if (s_buf[16 + size + i] != 0xAA)
				ok = false, snprintf(s_why, sizeof(s_why), "byte %u after the fill changed", i);
		char name[64];
		snprintf(name, sizeof(name), "fill_buffer_%u_bytes", size);
		report(name, ok);
	}
}

// Clears a rect of level 1 (layer 1 when layered): inside reads the value, the rest keeps what the CPU wrote
static bool clearCase(const Case* k, uint32_t seed)
{
	Img t;
	uint32_t levels = k->levels > 1 ? k->levels : 1;
	makeImage(&t, k->type, k->format, k->w, k->h, k->d, levels, k->blockW, k->blockH, k->bytesPerBlock);
	uint32_t level = levels > 1 ? 1 : 0;
	DkImageRect all;
	uint32_t size = levelRect(&t, level, &all);
	uint8_t* before = malloc(size);
	uint8_t* got = malloc(size);
	for (uint32_t i = 0; i < size; i ++)
		before[i] = pattern(seed, i);
	dkImageWriteTexels(&t.image, level, &all, before, 0, 0);

	uint32_t bw = (all.width + t.blockW - 1) / t.blockW, bh = (all.height + t.blockH - 1) / t.blockH;
	uint32_t x0 = bw / 4, y0 = bh / 3, cw = bw / 2 ? bw / 2 : 1, ch = bh / 2 ? bh / 2 : 1;
	uint32_t z0 = all.depth > 1 ? 1 : 0, cd = 1;
	DkImageRect rect = { x0 * t.blockW, y0 * t.blockH, z0, cw * t.blockW, ch * t.blockH, cd };
	uint8_t value[16];
	for (uint32_t i = 0; i < t.bytesPerBlock; i ++)
		value[i] = pattern(seed + 7, i) | 1;
	DkImageView v;
	levelView(&t, level, &v);
	dkCmdBufClearImage(s_cmdbuf, &v, &rect, value);
	submit();
	dkImageReadTexels(&t.image, level, &all, got, 0, 0);

	bool ok = true;
	for (uint32_t z = 0; z < all.depth && ok; z ++)
		for (uint32_t y = 0; y < bh && ok; y ++)
			for (uint32_t x = 0; x < bw && ok; x ++)
			{
				bool inside = x >= x0 && x < x0 + cw && y >= y0 && y < y0 + ch && z >= z0 && z < z0 + cd;
				size_t at = ((size_t)z * bh + y) * bw * t.bytesPerBlock + (size_t)x * t.bytesPerBlock;
				const uint8_t* want = inside ? value : before + at;
				if (memcmp(got + at, want, t.bytesPerBlock))
					ok = false, snprintf(s_why, sizeof(s_why), "block (%u, %u, %u), %s the cleared rect, is not %s",
						x, y, z, inside ? "inside" : "outside", inside ? "the clear value" : "what the CPU wrote");
			}
	free(before);
	free(got);
	dkMemBlockDestroy(t.mem);
	return ok;
}

static void checkClearImage(void)
{
	for (uint32_t c = 0; c < sizeof(s_cases) / sizeof(s_cases[0]); c ++)
	{
		char name[96];
		snprintf(name, sizeof(name), "clear_image_%s", s_cases[c].name);
		report(name, clearCase(&s_cases[c], 50 + c));
	}
}

int main(int argc, char** argv)
{
	consoleInit(NULL);
	{
		char name[64], path[128];
		const char* base = argc > 0 && argv[0] ? strrchr(argv[0], '/') : NULL;
		base = base ? base + 1 : (argc > 0 && argv[0] && argv[0][0] ? argv[0] : "transfer");
		snprintf(name, sizeof(name), "%s", base);
		char* dot = strrchr(name, '.');
		if (dot)
			*dot = 0;
		snprintf(path, sizeof(path), "sdmc:/switch/deko3d_test/%s.txt", name);
		mkdir("sdmc:/switch", 0777);
		mkdir("sdmc:/switch/deko3d_test", 0777);
		s_results = fopen(path, "w");
	}

	DkDeviceMaker deviceMaker;
	dkDeviceMakerDefaults(&deviceMaker);
	deviceMaker.cbDebug = onError;
	s_device = dkDeviceCreate(&deviceMaker);

	DkMemBlockMaker memMaker;
	dkMemBlockMakerDefaults(&memMaker, s_device, 0x10000);
	memMaker.flags = DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached;
	s_cmdmem = dkMemBlockCreate(&memMaker);
	dkMemBlockMakerDefaults(&memMaker, s_device, BUF_SIZE);
	memMaker.flags = DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached;
	s_bufmem = dkMemBlockCreate(&memMaker);
	s_buf = dkMemBlockGetCpuAddr(s_bufmem);
	s_bufAddr = dkMemBlockGetGpuAddr(s_bufmem);

	DkCmdBufMaker cmdbufMaker;
	dkCmdBufMakerDefaults(&cmdbufMaker, s_device);
	s_cmdbuf = dkCmdBufCreate(&cmdbufMaker);
	dkCmdBufAddMemory(s_cmdbuf, s_cmdmem, 0, 0x10000);

	DkQueueMaker queueMaker;
	dkQueueMakerDefaults(&queueMaker, s_device);
	queueMaker.flags = DkQueueFlags_Graphics;
	s_queue = dkQueueCreate(&queueMaker);

	checkTexels();
	checkFillBuffer();
	checkClearImage();
	say("SUMMARY %u passed, %u failed\n", s_passed, s_failed);
	if (s_results)
		fclose(s_results), s_results = NULL;

	dkQueueDestroy(s_queue);
	dkCmdBufDestroy(s_cmdbuf);
	dkMemBlockDestroy(s_bufmem);
	dkMemBlockDestroy(s_cmdmem);
	dkDeviceDestroy(s_device);

	// keep the results on screen until + is pressed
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
