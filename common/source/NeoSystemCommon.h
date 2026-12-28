#ifndef _NEO_SYSTEM_COMMON_H
#define _NEO_SYSTEM_COMMON_H

#define RoundUp4B(x) (((u32)(x) & ~3) + 4)
#define RoundUp2B(x) (((u32)(x) & ~1) + 2)

#define MAIN_CLOCK (24*1000*1000)

#define PIXEL_CLOCK_DIVIDE 4

#define PIXELS_PER_SCANLINE 384
#define SCANLINES_PER_FRAME 264
#define SCANLINES_PER_VBLANK 8
#define SCANLINES_TOP 16
#define SCANLINES_BOTTOM 16
#define SCANLINES_ACTIVE 224
#define PIXELS_PER_FRAME (PIXELS_PER_SCANLINE * SCANLINES_PER_FRAME)

#define TOKEN_PASTE2(a, b) TOKEN_PASTE2_INTERNAL(a, b)
#define TOKEN_PASTE2_INTERNAL(a, b) a ## b

#define TOKEN_PASTE3(a, b, c) TOKEN_PASTE3_INTERNAL(a, b, c)
#define TOKEN_PASTE3_INTERNAL(a, b, c) a ## b ## c

#define STATIC_ASSERT(x) _Static_assert((x), #x)

// Compile-time master switch for NPCM v1 LPCM music sidecar support.
// Runtime gating still restricts activation to 4 MB DS/DS Lite without Slot-2
// expansion RAM so higher-memory platforms keep native ADPCM-B behavior until
// future builds tune and test those profiles.
#define NEO_ENABLE_LPCM_SIDECAR 1

// ADPCM-A/B cache sizing (4 KB entries)
#define ADPCM_CACHE_COUNT_FULL  96
#define ADPCM_CACHE_COUNT_LPCM  16  // Reclaims (96 - 16) * 4 KB = 320 KB for sprite cache2

// NPCM v1 sidecar spec and LPCM buffer constants
#define NPCM_MAGIC          0x4D43504Eu  // "NPCM" little-endian
#define NPCM_VERSION        1
#define NPCM_TRACK_COUNT    256
#define NPCM_ONE_SHOT       0xFFFFFFFFu

#define LPCM_HALF_SIZE      8192u
#define LPCM_RING_SIZE      (LPCM_HALF_SIZE * 2u)   // 16 KB
#define LPCM_CMD_QUEUE_SIZE 16u                     // Power of 2

#ifndef NEO_IN_ASM
// Hardware memory tiers (single .nds binary detects profile at runtime on ARM9).
// Future builds can branch per-profile for larger buffers or full original accuracy:
//   - NEO_HW_DSLITE_4MB: !isDSiMode() && !systemIsSlot2Active() (active LPCM target)
//   - NEO_HW_SLOT2_RAM:  !isDSiMode() && systemIsSlot2Active()  (future test target)
//   - NEO_HW_DSI_16MB:   isDSiMode()                            (future test target)
typedef enum {
	NEO_HW_DSLITE_4MB = 0,
	NEO_HW_SLOT2_RAM  = 1,
	NEO_HW_DSI_16MB   = 2,
} ENeoHwProfile;

typedef enum {
	LPCM_CMD_NONE  = 0,
	LPCM_CMD_START = 1,
	LPCM_CMD_STOP  = 2,
} ELpcmCmd;

typedef struct __attribute__((packed)) {
	char magic[4];      // "NPCM"
	u16  version;       // 1
	u16  sampleRate;    // e.g., 22050
	u8   bitDepth;      // 8 or 16
	u8   channels;      // 1 (mono)
	u16  trackCount;    // 256
	u32  reserved;      // 0
} TNpcmHeader;          // 16 bytes

typedef struct __attribute__((packed)) {
	u32 dataOffset;     // Byte offset in .pcm file (0 = no track / SFX command)
	u32 byteLength;     // Total PCM byte length
	u32 loopOffset;     // Byte offset relative to dataOffset (0xFFFFFFFF = one-shot)
} TNpcmTrackEntry;      // 12 bytes

STATIC_ASSERT(sizeof(TNpcmHeader) == 16);
STATIC_ASSERT(sizeof(TNpcmTrackEntry) == 12);
STATIC_ASSERT((LPCM_CMD_QUEUE_SIZE & (LPCM_CMD_QUEUE_SIZE - 1u)) == 0u);
#endif //NEO_IN_ASM

#endif
