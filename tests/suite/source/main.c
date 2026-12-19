#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <switch.h>

#include <stdarg.h>

#include "suite.h"

static Check* s_checks;
static uint32_t s_errorCount;
static char s_lastError[256];
static int32_t s_liveAllocations;

static jmp_buf s_checkFailed;
static bool s_inCheck;
static void logWarning(const char* context, const char* message);

// deko3d calls this on an error and, when it returns, its own handler, which ends the program: inside a check the
// error ends the check instead (the half-made objects are left as they are).
static void recordError(void* userData, const char* context, DkResult result, const char* message)
{
	(void)userData;
	if (result == DkResult_Success)
	{
		// A warning (e.g. the details of a GPU fault, one line each): written down, the check goes on
		logWarning(context, message);
		return;
	}
	s_errorCount ++;
	snprintf(s_lastError, sizeof(s_lastError), "%s: %s (DkResult %d)", context, message, (int)result);
	if (s_inCheck)
		longjmp(s_checkFailed, 1);
}

static DkResult countedAlloc(void* userData, size_t alignment, size_t size, void** out)
{
	(void)userData;
	*out = aligned_alloc(alignment, (size + alignment - 1) & ~(alignment - 1));
	if (!*out)
		return DkResult_OutOfMemory;
	s_liveAllocations ++;
	return DkResult_Success;
}

static void countedFree(void* userData, void* mem)
{
	(void)userData;
	if (mem)
		s_liveAllocations --;
	free(mem);
}

uint32_t errorCount(void)
{
	return s_errorCount;
}

const char* lastError(void)
{
	return s_lastError;
}

int32_t liveAllocations(void)
{
	return s_liveAllocations;
}

void registerCheck(Check* check)
{
	// Sorted by name, so the output's order does not depend on the link order
	Check** at = &s_checks;
	while (*at && strcmp((*at)->name, check->name) < 0)
		at = &(*at)->next;
	check->next = *at;
	*at = check;
}

void captureBegin(DkCmdBuf cmdbuf, Capture* cap)
{
	memset(cap, 0, sizeof(*cap));
	dkCmdBufBeginCaptureCmds(cmdbuf, cap->words, MAX_WORDS);
}

bool captureEnd(DkCmdBuf cmdbuf, Capture* cap, char* why, size_t whySize)
{
	cap->numWords = dkCmdBufEndCaptureCmds(cmdbuf);
	for (uint32_t i = 0; i < cap->numWords;)
	{
		uint32_t header = cap->words[i++];
		uint32_t method = header & 0x1FFF, subchannel = (header >> 13) & 7, arg = (header >> 16) & 0x1FFF;
		uint32_t mode = header >> 29;
		if (mode == 4) // inline: the value is in the header
		{
			if (cap->numWrites == MAX_WRITES)
				return snprintf(why, whySize, "more than %u register writes", MAX_WRITES), false;
			cap->writes[cap->numWrites++] = (Write){ subchannel, method, arg };
			continue;
		}
		if (mode != 1 && mode != 3 && mode != 5)
			return snprintf(why, whySize, "word %u, 0x%08x, has submission mode %u", i - 1, header, mode), false;
		if (i + arg > cap->numWords)
			return snprintf(why, whySize, "word %u, 0x%08x, wants %u words and %u are left", i - 1, header, arg,
				cap->numWords - i), false;
		for (uint32_t k = 0; k < arg; k ++)
		{
			if (cap->numWrites == MAX_WRITES)
				return snprintf(why, whySize, "more than %u register writes", MAX_WRITES), false;
			uint32_t m = mode == 1 ? method + k : mode == 3 ? method : method + (k ? 1 : 0);
			cap->writes[cap->numWrites++] = (Write){ subchannel, m, cap->words[i++] };
		}
	}
	return true;
}

bool lastWrite(const Capture* cap, uint32_t subchannel, uint32_t method, uint32_t* value)
{
	for (uint32_t i = cap->numWrites; i --;)
		if (cap->writes[i].subchannel == subchannel && cap->writes[i].method == method)
			return *value = cap->writes[i].value, true;
	return false;
}

// sdmc:/switch/deko3d_test/<name of the NRO>.txt (deko3d_test.txt when it has no name): the lines of the last run
static FILE* s_results;

static FILE* openResults(int argc, char** argv, const char* fallback)
{
	char name[64];
	const char* base = argc > 0 && argv[0] ? strrchr(argv[0], '/') : NULL;
	base = base ? base + 1 : (argc > 0 && argv[0] && argv[0][0] ? argv[0] : fallback);
	snprintf(name, sizeof(name), "%s", base);
	char* dot = strrchr(name, '.');
	if (dot)
		*dot = 0;
	char path[128];
	snprintf(path, sizeof(path), "sdmc:/switch/deko3d_test/%s.txt", name);
	mkdir("sdmc:/switch", 0777);
	mkdir("sdmc:/switch/deko3d_test", 0777);
	return fopen(path, "w");
}

// The failed lines, shown on the screen at the end
#define MAX_SHOWN 40
static char s_failures[MAX_SHOWN][160];
static unsigned s_numFailures, s_passed, s_failed;

static void say(const char* line)
{
	svcOutputDebugString(line, strlen(line));
	if (s_results)
	{
		fputs(line, s_results);
		fflush(s_results);
	}
}

static void result(const char* name, bool ok, const char* why)
{
	char line[640];
	snprintf(line, sizeof(line), "%s %s%s%s\n", ok ? "PASS" : "FAIL", name, why[0] ? ": " : "", why);
	say(line);
	if (ok)
		s_passed ++;
	else
	{
		s_failed ++;
		if (s_numFailures < MAX_SHOWN)
			snprintf(s_failures[s_numFailures++], sizeof(s_failures[0]), "%s", line);
	}
}

static void logWarning(const char* context, const char* message)
{
	char line[400];
	snprintf(line, sizeof(line), "WARN %s: %s\n", context, message);
	say(line);
}

void report(const char* name, bool ok, const char* fmt, ...)
{
	char why[512] = "";
	if (!ok && fmt)
	{
		va_list ap;
		va_start(ap, fmt);
		vsnprintf(why, sizeof(why), fmt, ap);
		va_end(ap);
	}
	result(name, ok, why);
}

static DkDevice s_device;
static Gpu s_gpu;
static bool s_hasGpu;

static void makeQueue(void)
{
	DkQueueMaker queueMaker;
	dkQueueMakerDefaults(&queueMaker, s_device); // graphics and compute, Zcull enabled
	s_gpu.queue = dkQueueCreate(&queueMaker);
}

Gpu* gpu(void)
{
	if (s_hasGpu)
		return &s_gpu;
	s_gpu.device = s_device;
	DkMemBlockMaker memMaker;
	dkMemBlockMakerDefaults(&memMaker, s_device, GPU_DATA_SIZE);
	memMaker.flags = DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached;
	s_gpu.data = dkMemBlockCreate(&memMaker);
	s_gpu.cpu = dkMemBlockGetCpuAddr(s_gpu.data);
	s_gpu.gpu = dkMemBlockGetGpuAddr(s_gpu.data);
	dkMemBlockMakerDefaults(&memMaker, s_device, 0x10000);
	memMaker.flags = DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached | DkMemBlockFlags_Code;
	s_gpu.code = dkMemBlockCreate(&memMaker);
	s_gpu.codeUsed = 0;
	DkCmdBufMaker cmdbufMaker;
	dkCmdBufMakerDefaults(&cmdbufMaker, s_device);
	s_gpu.cmdbuf = dkCmdBufCreate(&cmdbufMaker);
	dkCmdBufAddMemory(s_gpu.cmdbuf, s_gpu.data, 0, GPU_CMD_SIZE);
	makeQueue();
	s_hasGpu = true;
	return &s_gpu;
}

void gpuSubmit(void)
{
	dkQueueSubmitCommands(s_gpu.queue, dkCmdBufFinishList(s_gpu.cmdbuf));
	dkQueueWaitIdle(s_gpu.queue);
	dkCmdBufClear(s_gpu.cmdbuf);
	dkCmdBufAddMemory(s_gpu.cmdbuf, s_gpu.data, 0, GPU_CMD_SIZE);
}

#define MAX_SHADERS 16
static struct { const void* dksh; DkShader shader; } s_shaders[MAX_SHADERS];
static unsigned s_numShaders;

DkShader const* gpuShader(const void* dksh, uint32_t size)
{
	for (unsigned i = 0; i < s_numShaders; i ++)
		if (s_shaders[i].dksh == dksh)
			return &s_shaders[i].shader;
	uint32_t at = (s_gpu.codeUsed + DK_SHADER_CODE_ALIGNMENT - 1) & ~(DK_SHADER_CODE_ALIGNMENT - 1);
	memcpy((uint8_t*)dkMemBlockGetCpuAddr(s_gpu.code) + at, dksh, size);
	s_gpu.codeUsed = at + size;
	DkShaderMaker shaderMaker;
	dkShaderMakerDefaults(&shaderMaker, s_gpu.code, at);
	s_shaders[s_numShaders].dksh = dksh;
	dkShaderInitialize(&s_shaders[s_numShaders].shader, &shaderMaker);
	return &s_shaders[s_numShaders++].shader;
}

static DkDevice makeDevice(void);
static bool s_gpuFaulted;

// After a check ended on an error: record from the start again. After a GPU fault the process's GPU channels stop
// working, so the next checks get a new device (its own address space) and new GPU objects; the old ones are left.
static void recoverGpu(void)
{
	if (!s_hasGpu)
		return;
	if (!dkQueueIsInErrorState(s_gpu.queue))
	{
		dkCmdBufClear(s_gpu.cmdbuf);
		dkCmdBufAddMemory(s_gpu.cmdbuf, s_gpu.data, 0, GPU_CMD_SIZE);
		return;
	}
	s_gpuFaulted = true;
	s_hasGpu = false;
	s_numShaders = 0;
	s_device = makeDevice();
}

static DkDevice makeDevice(void)
{
	DkDeviceMaker deviceMaker;
	dkDeviceMakerDefaults(&deviceMaker);
	deviceMaker.cbDebug = recordError;
	deviceMaker.cbAlloc = countedAlloc;
	deviceMaker.cbFree = countedFree;
	return dkDeviceCreate(&deviceMaker);
}

int main(int argc, char** argv)
{
	s_results = openResults(argc, argv, "deko3d_test");

	{
		// How the program runs decides its GPU service and memory: a game runs as an application
		AppletType type = appletGetAppletType();
		char line[128];
		snprintf(line, sizeof(line), "INFO applet type %d (%s)\n", (int)type,
			type == AppletType_Application || type == AppletType_SystemApplication ? "application, like a game" : "applet");
		say(line);
	}
	s_device = makeDevice();
	DkDevice device = s_device;
	DkCmdBufMaker cmdbufMaker;
	dkCmdBufMakerDefaults(&cmdbufMaker, device);
	DkCmdBuf cmdbuf = dkCmdBufCreate(&cmdbufMaker);

	// The console comes after the checks: one of them presents to the default window itself
	for (Check* c = s_checks; c; c = c->next)
	{
		char why[512] = "";
		if (device != s_device)
		{
			// remade after a GPU fault: the capture checks move to it too
			device = s_device;
			dkCmdBufMakerDefaults(&cmdbufMaker, device);
			cmdbuf = dkCmdBufCreate(&cmdbufMaker);
		}
		bool ok;
		s_inCheck = true;
		if (setjmp(s_checkFailed))
		{
			// The command buffer may still be capturing: the next checks get a new one
			snprintf(why, sizeof(why), "deko3d error, %s", s_lastError);
			ok = false;
			cmdbuf = dkCmdBufCreate(&cmdbufMaker);
			s_inCheck = false;
			recoverGpu();
		}
		else
			ok = c->run(device, cmdbuf, why, sizeof(why));
		s_inCheck = false;
		result(c->name, ok, why);
		if (s_hasGpu && dkQueueIsInErrorState(s_gpu.queue))
			recoverGpu(); // a GPU fault: the next checks get a new queue
	}
	char summary[96];
	snprintf(summary, sizeof(summary), "SUMMARY %u passed, %u failed\n", s_passed, s_failed);
	say(summary);
	if (s_results)
		fclose(s_results), s_results = NULL;

	if (s_hasGpu)
	{
		dkQueueDestroy(s_gpu.queue);
		dkCmdBufDestroy(s_gpu.cmdbuf);
		dkMemBlockDestroy(s_gpu.code);
		dkMemBlockDestroy(s_gpu.data);
	}
	dkCmdBufDestroy(cmdbuf);
	if (!s_gpuFaulted)
		dkDeviceDestroy(device);

	// The summary and the failed lines stay on the screen until + is pressed
	consoleInit(NULL);
	printf("deko3d_test: %u passed, %u failed\n\n", s_passed, s_failed);
	for (unsigned i = 0; i < s_numFailures; i ++)
		printf("%s", s_failures[i]);
	if (s_failed > s_numFailures)
		printf("... and %u more\n", s_failed - s_numFailures);
	printf("\nAll lines: sdmc:/switch/deko3d_test/<name of the NRO>.txt\nPress + to exit\n");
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
	return s_failed ? 1 : 0;
}
