#include <string.h>
#include <nds/bios.h>
#include <nds/interrupts.h>
#include <nds/ipc.h>
#include <nds/fifocommon.h>
#include <nds/system.h>
#include "NeoIPC.h"

#ifdef ARM9

#include <nds/arm9/cache.h>
#include "EmuSystem.h"
#include "NeoSystem.h"

STATIC_ASSERT(sizeof(TNeoIPC) <= 2048);

static inline void neoIPCSyncCache()
{
DC_FlushRange((void*)NEOIPC_ADDR, sizeof(TNeoIPC));
DC_InvalidateRange((void*)NEOIPC_ADDR, sizeof(TNeoIPC));
}

#else

#include "NeoSystem7.h"

static inline void neoIPCSyncCache()
{
}

#endif

#define NEOIPC_PACK_COMMAND(command, arg) \
(((command) << NEOIPC_COMMAND_SHIFT) & NEOIPC_COMMAND_MASK) | \
(((arg) << NEOIPC_ARG_SHIFT) & NEOIPC_ARG_MASK)

enum {
IPCSTATE_IDLE,
IPCSTATE_RECVD,
};

static u32 g_ipcState = IPCSTATE_IDLE;

static void neoIPCDelay()
{
swiDelay(100);
}

static void neoIpcSyncHandler(void)
{
}

void neoIPCInit()
{
irqSet(IRQ_IPC_SYNC, neoIpcSyncHandler);
REG_IPC_SYNC |= IPC_SYNC_IRQ_ENABLE;
irqEnable(IRQ_IPC_SYNC);
}

u32 neoIPCSendCommandAsync(TNeoIPCCommand command)
{
const u32 packed = NEOIPC_PACK_COMMAND(command, 0);

#ifdef ARM9
neoIPCSyncCache();
while(NEOIPC->arm9Command != 0) {
neoIPCDelay();
neoIPCSyncCache();
}
NEOIPC->arm9Command = packed;
NEOIPC->arm9FifoSent++;
neoIPCSyncCache();
IPC_SendSync(command);
return NEOIPC->arm9FifoSent;
#else
while(NEOIPC->arm7Command != 0) {
neoIPCDelay();
}
NEOIPC->arm7Command = packed;
NEOIPC->arm7FifoSent++;
IPC_SendSync(command);
return NEOIPC->arm7FifoSent;
#endif
}

void neoIPCSendCommand(TNeoIPCCommand command)
{
const u32 message = neoIPCSendCommandAsync(command);
neoIPCWaitCommandDone(message);
}

bool neoIPCCheckCommandDone(u32 message)
{
#ifdef ARM9
neoIPCSyncCache();
const u32 processed = NEOIPC->arm7FifoProcessed;
#else
const u32 processed = NEOIPC->arm9FifoProcessed;
#endif
if(processed >= message) {
return true;
} else if(message - processed > 0x80000000) {
return true;
} else {
return false;
}
}

void neoIPCWaitCommandDone(u32 message)
{
while(!neoIPCCheckCommandDone(message)) {
neoIPCDelay();
}
}

u32 neoIPCRecvCommand()
{
ASSERT(g_ipcState == IPCSTATE_IDLE);

#ifdef ARM9
neoIPCSyncCache();
u32 command = NEOIPC->arm7Command;
#else
u32 command = NEOIPC->arm9Command;
#endif
if(command != 0) {
g_ipcState = IPCSTATE_RECVD;
}

return command;
}

u32 neoIPCWaitCommand(TNeoIPCCommand command)
{
u32 data = 0;

#ifdef ARM9
systemWriteLine("Waiting for %d...", command);
#endif

while(1) {
data = neoIPCRecvCommand();
if(NEOIPC_GET_COMMAND(data) == command) {
break;
} else if(data != 0) {
#ifdef ARM9
systemWriteLine(" -> Got %d...", data);
#endif
neoIPCAckCommand();
}
neoIPCDelay();
}

#ifdef ARM9
systemWriteLine(" -> done!");
#endif

return data;
}

void neoIPCAckCommand()
{
ASSERT(g_ipcState == IPCSTATE_RECVD);
#ifdef ARM9
NEOIPC->arm7Command = 0;
NEOIPC->arm9FifoProcessed++;
neoIPCSyncCache();
#else
NEOIPC->arm9Command = 0;
NEOIPC->arm7FifoProcessed++;
#endif
IPC_SendSync(0);
g_ipcState = IPCSTATE_IDLE;
}
