#include "Default.h"
#include <nds/arm9/background.h>
#include <nds/arm9/video.h>
#include <nds/interrupts.h>
#include <nds/timers.h>
#include <fcntl.h>
#include <unistd.h>
#include <stdio.h>
#include <string.h>
#include "EmuSystem.h"
#include "NeoSystem.h"
#include "NeoProfiler.h"

#ifndef NEO_SHIPPING

#define PROFILER_STACK_DEPTH 16
#define PROFILER_FLUSH_FRAMES 120
#define PROFILER_BUF_SIZE (16 * 1024)
#define PERF_CSV_PATH "/neods_perf.csv"

// DS bus clock = 33,513,982 Hz -> ticks * 1000 / 33514 = microseconds
#define TICKS_TO_US(t) ((u32)(((u64)(t) * 1000ULL) / 33514ULL))

static TNeoProfileSection g_stack[PROFILER_STACK_DEPTH];
static s32 g_stackPos = 0;
static u32 g_lastTick = 0;
static bool g_timerRunning = false;

static u32 g_frameTicks[NEOPROFILE_SECTION_COUNT];
static u32 g_romReadCalls = 0;
static u32 g_romReadBytes = 0;
extern volatile u32 g_diagAdpcmSkips;
extern volatile u32 g_diagAdpcmMisses;

static char g_perfBuf[PROFILER_BUF_SIZE];
static u32 g_perfBufPos = 0;
static u32 g_bufferedFrames = 0;

static const u16 g_sectionColor[NEOPROFILE_SECTION_COUNT] = {
	RGB15(0, 0, 0),
	RGB15(31, 0, 0),
	RGB15(0, 31, 0),
	RGB15(0, 0, 31),
	RGB15(15, 15, 15),
	RGB15(31, 0, 31),
	RGB15(0, 31, 31),
	RGB15(31, 31, 0),
	RGB15(31, 31, 31),
	RGB15(8, 0, 8),
};

static inline u32 readHardwareTicks(void)
{
	u16 hi1 = TIMER_DATA(2);
	u16 lo  = TIMER_DATA(1);
	u16 hi2 = TIMER_DATA(2);
	if(hi1 != hi2) {
		lo = TIMER_DATA(1);
	}
	return ((u32)hi2 << 16) | (u32)lo;
}

static inline void accumulateCurrentSection(void)
{
	if(!g_timerRunning) return;
	const u32 now = readHardwareTicks();
	const u32 delta = now - g_lastTick;
	g_lastTick = now;
	if(g_stackPos > 0) {
		g_frameTicks[g_stack[g_stackPos - 1]] += delta;
	}
}

static void appendPerfChunk(const void* data, u32 size)
{
	if(size == 0) return;
	irqDisable(IRQ_VBLANK | IRQ_VCOUNT);
	int fd = open(PERF_CSV_PATH, O_WRONLY | O_CREAT | O_APPEND);
	if(fd >= 0) {
		const u8* p = (const u8*)data;
		u32 rem = size;
		while(rem > 0) {
			u32 chunk = rem > 512 ? 512 : rem;
			ssize_t w = write(fd, p, chunk);
			if(w <= 0) break;
			p += (u32)w;
			rem -= (u32)w;
		}
		close(fd);
	}
	irqEnable(IRQ_VBLANK | IRQ_VCOUNT);
	neoResetContext();
}

static void flushPerfBuffer(void)
{
	if(g_perfBufPos > 0) {
		appendPerfChunk(g_perfBuf, g_perfBufPos);
        {
            char dline[96];
            int dn = snprintf(dline, sizeof(dline), "diag: skips=%u misses=%u\n",
                (unsigned)g_diagAdpcmSkips, (unsigned)g_diagAdpcmMisses);
            int dfd = open("/neods_diag.txt", O_WRONLY | O_CREAT | O_APPEND);
            if(dfd >= 0 && dn > 0) {
                write(dfd, dline, (size_t)dn);
                close(dfd);
            }
        }
		g_perfBufPos = 0;
		g_bufferedFrames = 0;
		// Reset baseline so FAT flush time is excluded from frame profiling
		g_lastTick = readHardwareTicks();
	}
}

void profilerInit(void)
{
	TIMER_CR(1) = 0;
	TIMER_CR(2) = 0;
	TIMER_DATA(1) = 0;
	TIMER_DATA(2) = 0;
	TIMER_CR(2) = TIMER_CASCADE | TIMER_ENABLE;
	TIMER_CR(1) = TIMER_DIV_1 | TIMER_ENABLE;

	memset(g_frameTicks, 0, sizeof(g_frameTicks));
	g_romReadCalls = 0;
	g_romReadBytes = 0;
	g_perfBufPos = 0;
	g_bufferedFrames = 0;

	const char* header =
		"frame,fps,total_us,cpu_us,sprites_us,fixed_us,romread_us,rom_calls,rom_bytes,gui_us,audiowait_us\n";
	s32 fd = systemOpen(PERF_CSV_PATH, true);
	if(fd >= 0) {
		systemWrite(fd, header, strlen(header));
		systemClose(fd);
	}

	g_lastTick = readHardwareTicks();
	g_timerRunning = true;
}

void profilerClose(void)
{
	flushPerfBuffer();
	g_timerRunning = false;
}

void profilerPush(TNeoProfileSection section)
{
	ASSERT(g_stackPos < PROFILER_STACK_DEPTH);
	accumulateCurrentSection();
	g_stack[g_stackPos++] = section;
	BG_PALETTE_SUB[0] = g_sectionColor[section];
}

void profilerPop(void)
{
	ASSERT(g_stackPos > 0);
	accumulateCurrentSection();
	g_stackPos--;
	BG_PALETTE_SUB[0] = (g_stackPos > 0)
		? g_sectionColor[g_stack[g_stackPos - 1]]
		: g_sectionColor[NEOPROFILE_ROOT];
}

void profilerRecordRomRead(u32 bytes)
{
	g_romReadCalls++;
	g_romReadBytes += bytes;
}

void profilerEndFrame(u32 frameNum, u32 fps)
{
	if(!g_timerRunning) return;

	accumulateCurrentSection();

	const u32 cpuUs       = TICKS_TO_US(g_frameTicks[NEOPROFILE_CPU]);
	const u32 spritesUs   = TICKS_TO_US(g_frameTicks[NEOPROFILE_VIDEO_SPRITES]);
	const u32 fixedUs     = TICKS_TO_US(g_frameTicks[NEOPROFILE_VIDEO_FIXED]);
	const u32 romReadUs   = TICKS_TO_US(g_frameTicks[NEOPROFILE_ROMREAD]);
	const u32 guiUs       = TICKS_TO_US(g_frameTicks[NEOPROFILE_GUI]);
	const u32 audioWaitUs = TICKS_TO_US(g_frameTicks[NEOPROFILE_AUDIOWAIT]);
	const u32 rootUs      = TICKS_TO_US(g_frameTicks[NEOPROFILE_ROOT]);
	const u32 totalUs     = rootUs + cpuUs + spritesUs + fixedUs + romReadUs + guiUs + audioWaitUs;

	if(g_perfBufPos + 160 >= PROFILER_BUF_SIZE) {
		flushPerfBuffer();
	}

	const int written = snprintf(
		g_perfBuf + g_perfBufPos,
		PROFILER_BUF_SIZE - g_perfBufPos,
		"%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u\n",
		(unsigned)frameNum,
		(unsigned)fps,
		(unsigned)totalUs,
		(unsigned)cpuUs,
		(unsigned)spritesUs,
		(unsigned)fixedUs,
		(unsigned)romReadUs,
		(unsigned)g_romReadCalls,
		(unsigned)g_romReadBytes,
		(unsigned)guiUs,
		(unsigned)audioWaitUs
	);
	if(written > 0) {
		g_perfBufPos += (u32)written;
	}

	memset(g_frameTicks, 0, sizeof(g_frameTicks));
	g_romReadCalls = 0;
	g_romReadBytes = 0;
	g_bufferedFrames++;

	if(g_bufferedFrames >= PROFILER_FLUSH_FRAMES) {
		flushPerfBuffer();
	}
}

#endif
