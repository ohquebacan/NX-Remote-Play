#include "HostThreads.h"
#include "../core.h"
#include "UsbAuto.h"
#include "Viewers.h"
#include <stdatomic.h>
#include <string.h>

// Left free for everybody else when ours are created. The error screen alone needs eight: with fewer, any failure anywhere ends in
// fatal 0100000000000034 without a report.
#define LEAVE_FREE 8
#define LINGER_NS 3000000000ULL // the capture threads outlive their last use this long, so a quick off and on reuses them
#define RETRY_NS 2000000000ULL

bool NxrpThreadsToSpare(u32 wanted, u32 leave); // nxrp_video/applet_mitm_service.cpp

typedef struct
{
    Thread *thread;
    ThreadFunc function;
    void *stack;
    u32 stackSize, priority;
    bool (*create)(void);
    bool (*ended)(void);
    void (*close)(void);
    bool defined;
    bool leaving; // it was told to go and will not ask again
    atomic_bool wanted, running;
} Slot;

static Slot g_slots[HostThread_Count];
static Mutex g_lock; // never held while another lock of the module is wanted
static bool g_ready, g_room;
static u64 g_captureUntil, g_retryAt;

void HostThreads_Define(HostThread which, Thread *thread, ThreadFunc function, void *stack, u32 stackSize, u32 priority)
{
    mutexLock(&g_lock);
    Slot *s = &g_slots[which];
    s->thread = thread;
    s->function = function;
    s->stack = stack;
    s->stackSize = stackSize;
    s->priority = priority;
    s->defined = true;
    mutexUnlock(&g_lock);
}

void HostThreads_DefineOs(HostThread which, bool (*create)(void), bool (*ended)(void), void (*close)(void))
{
    mutexLock(&g_lock);
    Slot *s = &g_slots[which];
    s->create = create;
    s->ended = ended;
    s->close = close;
    s->defined = true;
    mutexUnlock(&g_lock);
}

static bool Create(Slot *s)
{
    if (s->create)
        return s->create();
    Result rc = threadCreate(s->thread, s->function, NULL, s->stack, s->stackSize, s->priority, 3);
    if (R_SUCCEEDED(rc) && R_FAILED(rc = threadStart(s->thread)))
        threadClose(s->thread);
    if (R_FAILED(rc))
        memset(s->thread, 0, sizeof(*s->thread));
    return R_SUCCEEDED(rc);
}

static bool Ended(const Slot *s)
{
    return s->ended ? s->ended() : R_SUCCEEDED(svcWaitSynchronizationSingle(s->thread->handle, 0));
}

// The system counts a thread until its handle is closed, not until it returns.
static void Close(Slot *s)
{
    if (s->close)
        s->close();
    else
        JoinThread(s->thread);
    s->leaving = false;
    atomic_store(&s->running, false);
}

static bool StartLocked(Slot *s)
{
    if (atomic_load(&s->running) && s->leaving)
        Close(s); // on its way out: a matter of milliseconds
    atomic_store(&s->wanted, true);
    if (atomic_load(&s->running))
        return true;
    // set before it runs, so that its first question already finds both
    atomic_store(&s->running, true);
    if (Create(s))
        return true;
    atomic_store(&s->running, false);
    atomic_store(&s->wanted, false);
    return false;
}

static u32 MissingLocked(HostThread first, HostThread last)
{
    u32 missing = 0;
    for (int i = first; i <= (int)last; i++)
        if (g_slots[i].defined && !atomic_load(&g_slots[i].running))
            missing++;
    return missing;
}

// All of them or none. libstratosphere aborts the module when the limit is reached, so there has to be room before asking.
static bool StartGroupLocked(HostThread first, HostThread last)
{
    static bool said; // it is tried again and again
    const u32 missing = MissingLocked(first, last);
    if (missing && !NxrpThreadsToSpare(missing, LEAVE_FREE))
    {
        if (!said)
            NetworkSupportLine("threads: %u needed and the system has too few left", (unsigned)missing);
        said = true;
        return false;
    }
    said = false;
    bool before[HostThread_Count];
    for (int i = first; i <= (int)last; i++)
        before[i] = atomic_load(&g_slots[i].wanted);
    for (int i = first; i <= (int)last; i++)
        if (g_slots[i].defined && !StartLocked(&g_slots[i]))
        {
            NetworkSupportLine("threads: number %d was not created", i);
            for (int j = first; j < i; j++)
                if (!before[j])
                    atomic_store(&g_slots[j].wanted, false); // those leave by themselves
            return false;
        }
    return true;
}

bool HostThreads_Begin(void)
{
    mutexLock(&g_lock);
    g_ready = true;
    const bool ok = !g_room || StartGroupLocked(HostThread_Audio, HostThread_Codes);
    if (!ok)
        g_room = false;
    mutexUnlock(&g_lock);
    return ok;
}

bool HostThreads_OpenRoom(void)
{
    mutexLock(&g_lock);
    const bool before = g_room;
    g_room = true;
    const bool ok = !g_ready || StartGroupLocked(HostThread_Audio, HostThread_Codes);
    if (!ok)
        g_room = before;
    mutexUnlock(&g_lock);
    return ok;
}

void HostThreads_CloseRoom(void)
{
    mutexLock(&g_lock);
    g_room = false;
    mutexUnlock(&g_lock);
}

bool HostThreads_OpenUsbSession(void)
{
    mutexLock(&g_lock);
    const bool ok = StartGroupLocked(HostThread_Audio, HostThread_Mirror) &&
                    StartGroupLocked(HostThread_UsbInput, HostThread_UsbInput);
    if (ok)
        g_captureUntil = svcGetSystemTick() + armNsToTicks(LINGER_NS);
    mutexUnlock(&g_lock);
    return ok;
}

bool HostThreads_Stay(HostThread which)
{
    Slot *s = &g_slots[which];
    if (atomic_load(&s->wanted))
        return true;
    mutexLock(&g_lock);
    const bool stay = atomic_load(&s->wanted);
    if (!stay)
        s->leaving = true;
    mutexUnlock(&g_lock);
    return stay;
}

bool HostThreads_Wanted(HostThread which)
{
    return atomic_load(&g_slots[which].wanted);
}

bool HostThreads_Running(HostThread which)
{
    return atomic_load(&g_slots[which].running);
}

bool HostThreads_Tick(void)
{
    static int reported = -1, seen = -1;
    static u64 changedAt;

    Viewers_ReapThreads();
    const bool busy = Viewers_Busy(), usb = UsbAuto_HostAttached(); // they have locks of their own
    mutexLock(&g_lock);
    if (!g_ready)
    {
        mutexUnlock(&g_lock);
        return false;
    }
    const u64 now = svcGetSystemTick();
    if (g_room || busy)
        g_captureUntil = now + armNsToTicks(LINGER_NS);
    const bool capture = now < g_captureUntil;
    // Whoever watches for applets that need the capture memory leaves after the thread that takes it.
    bool need[HostThread_Count];
    for (int i = 0; i < HostThread_Count; i++)
        need[i] = i <= HostThread_Mirror ? capture : i <= HostThread_Codes ? g_room : usb;
    need[HostThread_AppletWatch] = capture || atomic_load(&g_slots[HostThread_Video].running);
    need[HostThread_UsbInput] = atomic_load(&g_slots[HostThread_Usb].running); // UsbAuto starts it

    if (now >= g_retryAt)
    {
        bool ok = true;
        if (g_room && MissingLocked(HostThread_Audio, HostThread_Codes))
            ok = StartGroupLocked(HostThread_Audio, HostThread_Codes);
        else if (capture && MissingLocked(HostThread_Audio, HostThread_Mirror))
            ok = StartGroupLocked(HostThread_Audio, HostThread_Mirror);
        if (usb && MissingLocked(HostThread_Usb, HostThread_Usb))
            ok = StartGroupLocked(HostThread_Usb, HostThread_Usb) && ok;
        if (!ok)
            g_retryAt = now + armNsToTicks(RETRY_NS);
    }
    int count = 0;
    for (int i = 0; i < HostThread_Count; i++)
    {
        Slot *s = &g_slots[i];
        // needed again before it noticed: it simply stays
        if (atomic_load(&s->running) && !s->leaving)
            atomic_store(&s->wanted, need[i]);
        if (atomic_load(&s->running) && s->leaving && Ended(s))
            Close(s);
        count += atomic_load(&s->running);
    }
    const bool room = g_room;
    mutexUnlock(&g_lock);

    if (count != seen)
    {
        seen = count;
        changedAt = now;
    }
    if (seen == reported || now - changedAt < armNsToTicks(1000000000ULL))
        return false;
    reported = seen;
    NetworkSupportLine("threads: %d for streaming, room %s", seen, room ? "open" : "closed");
    return true;
}
