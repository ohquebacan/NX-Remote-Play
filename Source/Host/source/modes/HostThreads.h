// Copyright (C) 2026 OH! QUÉ BACÁN - https://github.com/ohquebacan
// Part of OQB Remote Play, based on NX Remote Play by ElectroTamp.
// Free software under the GNU GPL version 2 (see LICENSE). Copies and modified versions must keep this notice.
#pragma once
#include <stdbool.h>
#include <switch.h>
// All system modules share one limit of 608 threads and a console with several of them sits a few below it. The threads that
// only streaming needs are created when the room opens (or a computer starts a USB session) and given back when it closes.
// What stays for good: the service loops that HOME, games and applets are connected through, the log and the watch thread.
#ifdef __cplusplus
extern "C"
{
#endif

typedef enum
{
    // capture and controls: while the room is open, somebody is connected or a USB session runs
    HostThread_Audio,
    HostThread_Video,
    HostThread_AppletWatch,
    HostThread_Mirror,
    // the room itself
    HostThread_Lan,
    HostThread_Codes,
    // a computer on the USB cable, with the room open or closed
    HostThread_Usb,
    HostThread_UsbInput,
    HostThread_Count
} HostThread;

// Say how each thread is made; nothing is created yet. A thread that was never defined is never needed.
void HostThreads_Define(HostThread which, Thread *thread, ThreadFunc function, void *stack, u32 stackSize, u32 priority);
// For threads that belong to libstratosphere. create: false when there was none to give; close: waits for its end.
void HostThreads_DefineOs(HostThread which, bool (*create)(void), bool (*ended)(void), void (*close)(void));

// From here on threads may be created; an OpenRoom from before is carried out now. False: that room could not be opened.
bool HostThreads_Begin(void);
// False: the system has too few threads left. Nothing is left behind and the room stays closed.
bool HostThreads_OpenRoom(void);
void HostThreads_CloseRoom(void);
// A USB computer is about to start a session: the capture threads, for as long as it lasts. False as above.
bool HostThreads_OpenUsbSession(void);

// Each thread asks at a point where it holds nothing. False: it has to return now, without calling anything here again.
bool HostThreads_Stay(HostThread which);
// The same question without the commitment, to get out of a long wait.
bool HostThreads_Wanted(HostThread which);
bool HostThreads_Running(HostThread which);

// Every 100 ms from the watch thread: ends what is no longer needed and gives it back to the system, starts USB's when a computer
// is attached. True once after the number of threads changed.
bool HostThreads_Tick(void);

// Every 100 ms, from the same thread. open: a program is running; opened: it was just started; recorder: threads of the console's
// own recorder right now. With no room for both that program and the stream, the room is closed and everybody in it leaves, before the console
// runs out and stops.
void HostThreads_MakeWay(bool open, bool opened, u32 recorder);

#ifdef __cplusplus
}
#endif
