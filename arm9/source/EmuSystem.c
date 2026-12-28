#include "Default.h"
#include <nds.h>
#include <fat.h>
#include <nds/arm9/dldi.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/dir.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <unistd.h>
#include <malloc.h>
#include <string.h>

#include "EmuSystem.h"
#include "NeoSystem.h"
#include "NeoVideo.h"
#include "NeoIPC.h"
#include "NeoAudioStream.h"
#include "LinearHeap.h"
#include "guiConsole.h"

static volatile u32 g_ms;
static TLinearHeap g_slot2Heap;
static TLinearHeap g_ramHeap;
static u8 g_mainRam[1*MB+640*KB] ALIGN(32);

/*int VRAM_CODE vramCodeTest()
{
	volatile int i;
	int j = 0;

	for(i = 0; i < 300; i++) {
		j = (j * i) + 1 + i;
	}
	return j;
}*/

static void timer0Intr()
{
	g_ms++;
}

u32 systemGetMs()
{
	return g_ms;
}

void* systemAlloc(u32 size)
{
	void* pRet = malloc(size);
	ASSERTMSG(pRet, "systemAlloc - failed");
	return pRet;
}

void* systemRealloc(void* p, u32 size)
{
	void* pRet = realloc(p, size);
	ASSERTMSG(pRet, "systemRealloc - failed");
	return pRet;
}


static s32 g_mappedRomFd = -1;
static s32 g_pendingMapFd = -1;
static char g_pendingMapPath[256] = {0};
#define MAX_ROM_EXTENTS 256
typedef struct {
    u32 fileOff;
    u32 lba;
    u32 len;
} TRomExtent;
static TRomExtent g_romExtents[MAX_ROM_EXTENTS];
static u32 g_romExtentCount = 0;
static u32 g_romMappedFileSize = 0;

static inline u16 readLe16(const u8* p) { return (u16)p[0] | ((u16)p[1] << 8); }
static inline u32 readLe32(const u8* p) { return (u32)p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16) | ((u32)p[3] << 24); }

static void unmapFat32Rom(void);
void systemQueueFat32Map(s32 fd, const char* szFileName)
{
    unmapFat32Rom();
    g_pendingMapFd = fd;
    if(szFileName) {
        snprintf(g_pendingMapPath, sizeof(g_pendingMapPath), "%s", szFileName);
    } else {
        g_pendingMapPath[0] = 0;
    }
}

static void unmapFat32Rom(void)
{
    g_pendingMapFd = -1;
    g_pendingMapPath[0] = 0;
    g_mappedRomFd = -1;
    g_romExtentCount = 0;
    g_romMappedFileSize = 0;
}

static void writeDiagLog(const char* msg)
{
	int dfd = open("/neods_diag.txt", O_WRONLY | O_CREAT | O_APPEND);
	if(dfd >= 0) {
		write(dfd, msg, strlen(msg));
		close(dfd);
	}
}

static u32 findFileClusterRecursive(const DISC_INTERFACE* disc, u8* sec, u32 dirClus, u32 dataStartLba, u32 fatStartLba, u32 secPerClus, const char* targetName, u32 targetSize, int depth)
{
    if(depth > 6 || dirClus < 2 || dirClus >= 0x0FFFFFF8) return 0;
    u32 cur = dirClus;
    char lfnBuf[260];
    memset(lfnBuf, 0, sizeof(lfnBuf));
    while(cur >= 2 && cur < 0x0FFFFFF8) {
        u32 dirLba = dataStartLba + (cur - 2) * secPerClus;
        for(u32 s = 0; s < secPerClus; s++) {
            if(!disc->readSectors(dirLba + s, 1, sec)) return 0;
            for(u32 off = 0; off < 512; off += 32) {
                const u8* ent = sec + off;
                if(ent[0] == 0x00) return 0;
                if(ent[0] == 0xE5) { memset(lfnBuf, 0, sizeof(lfnBuf)); continue; }
                u8 attr = ent[11];
                if(attr == 0x0F) {
                    int ord = (ent[0] & 0x1F) - 1;
                    if(ord >= 0 && ord < 20) {
                        int idx = ord * 13;
                        const int map[13] = {1,3,5,7,9,14,16,18,20,22,24,28,30};
                        for(int k = 0; k < 13; k++) {
                            u16 ch = readLe16(ent + map[k]);
                            lfnBuf[idx + k] = (ch == 0 || ch == 0xFFFF) ? 0 : (char)(ch & 0x7F);
                        }
                    }
                    continue;
                }
                if(!(attr & 0x08)) {
                    u32 clus = ((u32)readLe16(ent + 20) << 16) | (u32)readLe16(ent + 26);
                    if(attr & 0x10) {
                        if(ent[0] != '.' && clus >= 2) {
                            u8* subSec = (u8*)memalign(32, 512);
                            if(subSec) {
                                u32 hit = findFileClusterRecursive(disc, subSec, clus, dataStartLba, fatStartLba, secPerClus, targetName, targetSize, depth + 1);
                                free(subSec);
                                if(hit >= 2) return hit;
                            }
                        }
                    } else {
                        u32 entSize = readLe32(ent + 28);
                        if(entSize == targetSize) {
                            char sfn[16];
                            int p = 0;
                            for(int k = 0; k < 8 && ent[k] != ' '; k++) sfn[p++] = (char)ent[k];
                            if(ent[8] != ' ') {
                                sfn[p++] = '.';
                                for(int k = 8; k < 11 && ent[k] != ' '; k++) sfn[p++] = (char)ent[k];
                            }
                            sfn[p] = 0;
                            if((lfnBuf[0] && strcasecmp(lfnBuf, targetName) == 0) ||
                               strcasecmp(sfn, targetName) == 0 ||
                               (ent[8] == 'N' && ent[9] == 'E' && ent[10] == 'O')) {
                                return clus;
                            }
                        }
                    }
                }
                memset(lfnBuf, 0, sizeof(lfnBuf));
            }
        }
        u32 fatSec = fatStartLba + ((cur * 4) / 512);
        u32 fatOff = (cur * 4) % 512;
        if(!disc->readSectors(fatSec, 1, sec)) break;
        cur = readLe32(sec + fatOff) & 0x0FFFFFFF;
    }
    return 0;
}

#define ROM_CACHE_WAYS 32
#define ROM_CACHE_WAY_SIZE (4 * KB)

typedef struct {
u8* data;
s32 file;
u32 start;
u32 len;
u32 age;
} TRomCacheWay;

static TRomCacheWay g_romCache[ROM_CACHE_WAYS];

void systemMapFat32File(s32 fd, const char* szFileName)
{
    unmapFat32Rom();
    if(fd < 0 || !szFileName || !io_dldi_data) { writeDiagLog("FAT32 step=1_dldi_null\n"); return; }

    const DISC_INTERFACE* disc = &io_dldi_data->ioInterface;
    if(!disc || !disc->readSectors) { writeDiagLog("FAT32 step=2_no_readSectors\n"); return; }

    u8* sec = (u8*)memalign(32, 512);
    if(!sec) { writeDiagLog("FAT32 step=3_oom\n"); return; }

    if(!disc->readSectors(0, 1, sec)) { writeDiagLog("FAT32 step=4_read0_fail\n"); free(sec); return; }
    u32 vbrLba = 0;
    if(!(sec[0] == 0xEB || sec[0] == 0xE9) || readLe16(sec + 11) != 512) {
        for(int p = 0; p < 4; p++) {
            u8 ptype = sec[446 + p * 16 + 4];
            if(ptype == 0x0B || ptype == 0x0C || ptype == 0x0E || ptype == 0x06) {
                vbrLba = readLe32(sec + 446 + p * 16 + 8);
                break;
            }
        }
        if(vbrLba == 0 || !disc->readSectors(vbrLba, 1, sec)) {
            char b[96];
            snprintf(b, sizeof(b), "FAT32 step=5_mbr_fail p0=0x%02X vbr=%u\n", sec[450], (unsigned)vbrLba);
            writeDiagLog(b);
            free(sec);
            return;
        }
    }

    u32 bytesPerSec = readLe16(sec + 11);
    u32 secPerClus  = sec[13];
    u32 rsvdSecs    = readLe16(sec + 14);
    u32 numFats     = sec[16];
    u32 fatSz32     = readLe32(sec + 36);
    u32 rootClus    = readLe32(sec + 44);
    if(bytesPerSec != 512 || secPerClus == 0 || (secPerClus & (secPerClus - 1)) != 0 || fatSz32 == 0) {
        char b[128];
        snprintf(b, sizeof(b), "FAT32 step=6_bpb_fail bps=%u spc=%u fat32=%u\n", (unsigned)bytesPerSec, (unsigned)secPerClus, (unsigned)fatSz32);
        writeDiagLog(b);
        free(sec);
        return;
    }

    u32 fatStartLba  = vbrLba + rsvdSecs;
    u32 dataStartLba = fatStartLba + numFats * fatSz32;
    u32 clusBytes    = secPerClus * 512;
    u32 clusShift    = 0;
    while((1u << clusShift) < clusBytes) clusShift++;

    off_t savedPos = lseek(fd, 0, SEEK_CUR);
    off_t endPos = lseek(fd, 0, SEEK_END);
    if(savedPos >= 0) lseek(fd, savedPos, SEEK_SET);
    if(endPos <= 0) { writeDiagLog("FAT32 step=6b_lseek_fail\n"); free(sec); return; }
    u32 fileSize = (u32)endPos;

    const char* base = strrchr(szFileName, '/');
    base = base ? (base + 1) : szFileName;
    if(strchr(base, ':')) base = strchr(base, ':') + 1;

    u32 startClus = findFileClusterRecursive(disc, sec, rootClus, dataStartLba, fatStartLba, secPerClus, base, fileSize, 0);
    if(startClus < 2 || startClus >= 0x0FFFFFF8) {
        char b[160];
        snprintf(b, sizeof(b), "FAT32 step=7_not_found sz=%u root=%u\n", (unsigned)fileSize, (unsigned)rootClus);
        writeDiagLog(b);
        free(sec);
        return;
    }

    u32 maxClusters = (fileSize + clusBytes - 1) / clusBytes;
    u32 fatBufSecs = 1;
    u8* activeFatBuf = sec;
    if(g_romCache[0].data && ROM_CACHE_WAY_SIZE >= 512) {
        fatBufSecs = ROM_CACHE_WAY_SIZE / 512;
        activeFatBuf = g_romCache[0].data;
        g_romCache[0].file = -1;
        g_romCache[0].len = 0;
    }

    u32 curClus = startClus;
    u32 cachedFatStart = 0xFFFFFFFF;
    u32 cachedFatEnd = 0;
    u32 count = 0;
    u32 extCount = 0;
    u32 prevClus = 0;
    while(curClus >= 2 && curClus < 0x0FFFFFF8 && count < maxClusters) {
        u32 lba = dataStartLba + (curClus - 2) * secPerClus;
        if(extCount > 0 && curClus == prevClus + 1) {
            g_romExtents[extCount - 1].len += clusBytes;
        } else {
            if(extCount >= MAX_ROM_EXTENTS) break;
            g_romExtents[extCount].fileOff = count * clusBytes;
            g_romExtents[extCount].lba = lba;
            g_romExtents[extCount].len = clusBytes;
            extCount++;
        }
        prevClus = curClus;
        count++;
        u32 fatSec = fatStartLba + ((curClus * 4) / 512);
        if(fatSec < cachedFatStart || fatSec >= cachedFatEnd) {
            if(!disc->readSectors(fatSec, fatBufSecs, activeFatBuf)) break;
            cachedFatStart = fatSec;
            cachedFatEnd = fatSec + fatBufSecs;
        }
        u32 fatOff = ((fatSec - cachedFatStart) * 512) + ((curClus * 4) % 512);
        curClus = readLe32(activeFatBuf + fatOff) & 0x0FFFFFFF;
    }

    free(sec);
    if(count == maxClusters && extCount > 0) {
        g_romExtentCount = extCount;
        g_romMappedFileSize = fileSize;
        g_mappedRomFd = fd;
        systemWriteLine("FAT32 fast-map: %d clusters in %d extents (%d KB/clus)", count, extCount, clusBytes / 1024);
        char b[160];
        snprintf(b, sizeof(b), "FAT32 LBA OK: clusters=%u extents=%u clusKB=%u\n",
            (unsigned)count, (unsigned)extCount, (unsigned)(clusBytes / 1024));
        writeDiagLog(b);
    } else {
        char b[160];
        snprintf(b, sizeof(b), "FAT32 step=8_chain_mismatch count=%u max=%u ext=%u lastClus=0x%08X\n",
            (unsigned)count, (unsigned)maxClusters, (unsigned)extCount, (unsigned)curClus);
        writeDiagLog(b);
    }
}

static int readMappedRomAligned(u32 alignedOffset, u8* pDst, u32 bytesToRead)
{
    if(g_romExtentCount == 0 || alignedOffset >= g_romMappedFileSize) return -1;
    if(alignedOffset + bytesToRead > g_romMappedFileSize) {
        bytesToRead = g_romMappedFileSize - alignedOffset;
    }
    u32 totalRead = 0;
    const DISC_INTERFACE* disc = &io_dldi_data->ioInterface;
    while(bytesToRead > 0) {
        const TRomExtent* ext = NULL;
        for(u32 e = 0; e < g_romExtentCount; e++) {
            if(alignedOffset >= g_romExtents[e].fileOff &&
               alignedOffset < g_romExtents[e].fileOff + g_romExtents[e].len) {
                ext = &g_romExtents[e];
                break;
            }
        }
        if(!ext) break;
        u32 offInExt = alignedOffset - ext->fileOff;
        u32 availInExt = ext->len - offInExt;
        u32 chunk = (bytesToRead < availInExt) ? bytesToRead : availInExt;
        u32 numSecs = (chunk + 511) >> 9;
        u32 lba = ext->lba + (offInExt >> 9);
        if(!disc->readSectors(lba, numSecs, pDst)) {
            return -1;
        }
        pDst += chunk;
        alignedOffset += chunk;
        bytesToRead -= chunk;
        totalRead += chunk;
    }
    return (int)totalRead;
}

static u32 g_romCacheClock = 0;
static u32 g_romFilePos = 0xffffffff;

static inline void invalidateRomCache(void)
{
for(int i = 0; i < ROM_CACHE_WAYS; i++) {
g_romCache[i].file = -1;
g_romCache[i].start = 0xffffffff;
g_romCache[i].len = 0;
g_romCache[i].age = 0;
}
g_romFilePos = 0xffffffff;
}

s32 systemOpen(const char* szFileName, bool write)
{
int mode = write ? O_WRONLY | O_CREAT | O_TRUNC : O_RDONLY;
irqDisable(IRQ_VBLANK | IRQ_VCOUNT);
int fd = open(szFileName, mode);
irqEnable(IRQ_VBLANK | IRQ_VCOUNT);
if(!write && fd >= 0) {
invalidateRomCache();
}
neoResetContext();
return fd;
}

void systemReadOffset(s32 file, void* pDst, u32 offset, u32 size)
{
if(size == 0) return;

if(g_romCache[0].data && size <= ROM_CACHE_WAY_SIZE) {
g_romCacheClock++;
// 1. Check all 4 cache ways for a hit
for(int i = 0; i < ROM_CACHE_WAYS; i++) {
if(g_romCache[i].file == file &&
   offset >= g_romCache[i].start &&
   (offset + size) <= (g_romCache[i].start + g_romCache[i].len)) {
g_romCache[i].age = g_romCacheClock;
memcpy(pDst, &g_romCache[i].data[offset - g_romCache[i].start], size);
return;
}
}

// 2. Pick least-recently-used way
int victim = 0;
u32 oldestAge = g_romCache[0].age;
for(int i = 1; i < ROM_CACHE_WAYS; i++) {
if(g_romCache[i].file < 0) {
victim = i;
break;
}
if(g_romCache[i].age < oldestAge) {
oldestAge = g_romCache[i].age;
victim = i;
}
}

const u32 alignedOffset = offset & ~511u;
irqDisable(IRQ_VBLANK | IRQ_VCOUNT);
if(g_pendingMapFd >= 0 && file == g_pendingMapFd && g_frameCount >= 5) {
    s32 mapFd = g_pendingMapFd;
    g_pendingMapFd = -1;
    {
				char dbg[320];
				snprintf(dbg, sizeof(dbg), "Lazy FAT32 map trigger at frame=%u path=%s\n",
					(unsigned)g_frameCount, g_pendingMapPath);
				writeDiagLog(dbg);
			}
			systemMapFat32File(mapFd, g_pendingMapPath);
			if(g_mappedRomFd < 0) {
				writeDiagLog("FAT32 LBA FAILED (g_mappedRomFd == -1)\n");
			}
}
int n = -1;
if(file == g_mappedRomFd && g_romExtentCount > 0) {
n = readMappedRomAligned(alignedOffset, g_romCache[victim].data, ROM_CACHE_WAY_SIZE);
}
if(n < 0) {
if(g_romFilePos != alignedOffset) {
lseek(file, alignedOffset, SEEK_SET);
}
n = read(file, g_romCache[victim].data, ROM_CACHE_WAY_SIZE);
}
irqEnable(IRQ_VBLANK | IRQ_VCOUNT);
neoResetContext();

if(n > 0) {
g_romCache[victim].file = file;
g_romCache[victim].start = alignedOffset;
g_romCache[victim].len = (u32)n;
g_romCache[victim].age = g_romCacheClock;
g_romFilePos = alignedOffset + (u32)n;

if(offset >= g_romCache[victim].start &&
   (offset + size) <= (g_romCache[victim].start + g_romCache[victim].len)) {
memcpy(pDst, &g_romCache[victim].data[offset - g_romCache[victim].start], size);
return;
}
} else {
g_romCache[victim].file = -1;
g_romCache[victim].len = 0;
g_romFilePos = 0xffffffff;
}
}

// Fallback for large initial loads (> 16KB)
irqDisable(IRQ_VBLANK | IRQ_VCOUNT);
if(g_romFilePos != offset) {
lseek(file, offset, SEEK_SET);
}
int n = read(file, pDst, size);
irqEnable(IRQ_VBLANK | IRQ_VCOUNT);
if(n > 0) {
g_romFilePos = offset + (u32)n;
} else {
g_romFilePos = 0xffffffff;
}
neoResetContext();
}

void systemRead(s32 file, void* pDst, u32 size)
{
	irqDisable(IRQ_VBLANK | IRQ_VCOUNT);
	int n = read(file, pDst, size);
	irqEnable(IRQ_VBLANK | IRQ_VCOUNT);
	if(file >= 0) {
		g_romFilePos = (n > 0 && g_romFilePos != 0xffffffff) ? (g_romFilePos + (u32)n) : 0xffffffff;
	}
	neoResetContext();
}

void systemSeek(s32 file, s32 offset, bool relative)
{
	irqDisable(IRQ_VBLANK | IRQ_VCOUNT);
	off_t pos = lseek(file, offset, relative ? SEEK_CUR : SEEK_SET);
	irqEnable(IRQ_VBLANK | IRQ_VCOUNT);
	if(file >= 0) {
		g_romFilePos = (pos >= 0) ? (u32)pos : 0xffffffff;
	}
	neoResetContext();
}

void systemWrite(s32 file, const void* pSrc, u32 size)
{
	irqDisable(IRQ_VBLANK | IRQ_VCOUNT);
	while(size > 0) {
		u32 sizeToWrite = size;
		if(sizeToWrite > 512) sizeToWrite = 512;
		write(file, pSrc, sizeToWrite);
		size -= sizeToWrite;
		pSrc = (const u8*)pSrc + sizeToWrite;
	}
	irqEnable(IRQ_VBLANK | IRQ_VCOUNT);
	neoResetContext();
}

void systemClose(s32 file)
{
	if(file >= 0) {
		if(file == g_mappedRomFd) unmapFat32Rom();
		invalidateRomCache();
	}
	irqDisable(IRQ_VBLANK | IRQ_VCOUNT);
	close(file);
	irqEnable(IRQ_VBLANK | IRQ_VCOUNT);
	neoResetContext();
}

s32 systemRawOpenRead(const char* szFileName)
{
	if(!szFileName) {
		return -1;
	}
	irqDisable(IRQ_VBLANK | IRQ_VCOUNT);
	int fd = open(szFileName, O_RDONLY);
	irqEnable(IRQ_VBLANK | IRQ_VCOUNT);
	neoResetContext();
	return fd;
}

s32 systemRawRead(s32 file, void* pDst, u32 size)
{
	if(file < 0 || !pDst) {
		return -1;
	}
	if(size == 0) {
		return 0;
	}

	u8* out = (u8*)pDst;
	u32 total = 0;

	irqDisable(IRQ_VBLANK | IRQ_VCOUNT);
	while(total < size) {
		int n = read(file, out + total, size - total);
		if(n < 0) {
			irqEnable(IRQ_VBLANK | IRQ_VCOUNT);
			neoResetContext();
			return (total > 0) ? (s32)total : -1;
		}
		if(n == 0) {
			break; // EOF
		}
		total += (u32)n;
	}
	irqEnable(IRQ_VBLANK | IRQ_VCOUNT);
	neoResetContext();
	return (s32)total;
}

void systemRawSeek(s32 file, u32 offset)
{
	if(file < 0) {
		return;
	}
	irqDisable(IRQ_VBLANK | IRQ_VCOUNT);
	lseek(file, (off_t)offset, SEEK_SET);
	irqEnable(IRQ_VBLANK | IRQ_VCOUNT);
	neoResetContext();
}

void systemRawClose(s32 file)
{
	if(file >= 0) {
		irqDisable(IRQ_VBLANK | IRQ_VCOUNT);
		close(file);
		irqEnable(IRQ_VBLANK | IRQ_VCOUNT);
		neoResetContext();
	}
}

u32 systemFileSize(s32 file)
{
	struct stat fileStat;
	irqDisable(IRQ_VBLANK | IRQ_VCOUNT);
	fstat(file, &fileStat);
	irqEnable(IRQ_VBLANK | IRQ_VCOUNT);
	neoResetContext();
	return fileStat.st_size;
}

bool systemInit()
{
	irqSet(IRQ_TIMER0, timer0Intr);
	irqEnable(IRQ_TIMER0);

	TIMER_DATA(0) = TIMER_FREQ_1024(1000);
	TIMER_CR(0) = TIMER_DIV_1024 | TIMER_ENABLE | TIMER_IRQ_REQ;

	powerOn(POWER_ALL);

	bool ramOk = peripheralSlot2Init(SLOT2_PERIPHERAL_EXTRAM);
	if (ramOk) {
		peripheralSlot2Open(SLOT2_PERIPHERAL_EXTRAM);
		peripheralSlot2EnableCache(true);

		volatile void* pSlot2Ram = peripheralSlot2RamStart();
		u32 slot2Size = peripheralSlot2RamSize();
		linearHeapInit(&g_slot2Heap, (void*)pSlot2Ram, slot2Size);
		systemWriteLine("Found %d bytes of slot2ram", slot2Size);
		peripheralSlot2Close();
	} else {
		systemWriteLine("No slot2ram");
		linearHeapInit(&g_slot2Heap, 0, 0);
	}

	systemWriteLine("fatInit...");
	bool fatOk = fatInitDefault();
	if(!fatOk) {
		guiConsoleLog("fatInit failed!");
		return false;
	}

	if(isDSiMode()) {
		void* pDsiRam = memalign(32, 10 * MB);
		if(pDsiRam) {
			linearHeapInit(&g_ramHeap, pDsiRam, 10 * MB);
		} else {
			linearHeapInit(&g_ramHeap, g_mainRam, sizeof(g_mainRam));
		}
	} else {
		linearHeapInit(&g_ramHeap, g_mainRam, sizeof(g_mainRam));
	}
	for(int i = 0; i < ROM_CACHE_WAYS; i++) {
		g_romCache[i].data = (u8*)memalign(32, ROM_CACHE_WAY_SIZE);
		g_romCache[i].file = -1;
		g_romCache[i].start = 0xffffffff;
		g_romCache[i].len = 0;
		g_romCache[i].age = 0;
	}

	return true;
}

bool systemIsSlot2Active()
{
	return peripheralSlot2RamSize() > 0;
}

void* systemRamAlloc(u32 size)
{
	return linearHeapAlloc(&g_ramHeap, size);
}

u32 systemGetRamFree()
{
	return linearHeapGetFree(&g_ramHeap);
}

void systemRamReset()
{
	linearHeapReset(&g_ramHeap);
}

void* systemSlot2Alloc(u32 size)
{
	return linearHeapAlloc(&g_slot2Heap, size);
}

u32 systemGetSlot2Free()
{
	return linearHeapGetFree(&g_slot2Heap);
}

void systemSlot2Reset()
{
	linearHeapReset(&g_slot2Heap);
	systemWriteLine("Slot2 reset: %d bytes", systemGetSlot2Free());
}

void systemSlot2Unlock()
{
	peripheralSlot2Open(SLOT2_PERIPHERAL_EXTRAM);
}

void systemSlot2Lock()
{
	peripheralSlot2Close();
}


#ifndef NEO_SHIPPING
void systemWriteLine(const char* szLine, ...)
{
	va_list v;

	va_start(v, szLine);
	guiConsoleLogfv(szLine, v);
	va_end(v);
}
#endif

void systemPanic_d(const char* szFile, u32 line, const char* szMessage, ...)
{
	va_list v;

	guiConsoleLog("*** PANIC ***");
	guiConsoleLogf("%s: %d", szFile, line);
	va_start(v, szMessage);
	guiConsoleLogfv(szMessage, v);
	va_end(v);

	guiConsoleDump();
	guiConsoleSavePanic();

	REG_IME = 0;
	while(1) continue;
}

void systemWaitKey(const char* szText)
{
	u32 keys = 0;

	scanKeys();
	keysDown();
	systemWriteLine("%s: Wait", szText);
	while(keys == 0) {
		swiWaitForVBlank();
		scanKeys();
		keys = keysDown();
		if(keys & KEY_START) {
			g_neo->debug = false;
		}
	}
	systemWriteLine(" -> Pressed");
}

/*void smallVsprintf(char* szBuffer, u32 bufferSize, const char* szFormat, va_list v)
{
	const char* pFormat = szFormat;
	char* pBuffer = szBuffer;
	char* pBufferEnd = pBuffer + bufferSize;
	const char* vs;
	int vd;

	while(1) {
		char c = *pFormat++;
		if(c == 0) {
			break;
		} else if(c == '%') {
			char command = *pFormat++;
			switch(command) {
			case 's':
				vs = va_arg(v, const char*);
				while(1) {
					char c0 = *vs++;
					if(c0 == 0) break;
					*pBuffer++ = c0;
					if(pBuffer >= pBufferEnd) {
						break;
					}
				}
				break;
			case 'd':



			}
		} else {
			*pBuffer++ = c;
			if(pBuffer >= pBufferEnd) {
				break;
			}
		}
	}
}*/

