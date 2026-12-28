// Modified by OH! QUÉ BACÁN (https://github.com/ohquebacan) in December 2026 for OQB Remote Play; see CAMBIOS-OQB.md.
#pragma once
#include <switch.h>
#include <stdbool.h>
#include "../capture.h"
#include "ViewersWire.h"

// Each network viewer has its own video queue, audio cursor, socket and controller slot.
// The encoder submits video directly to the viewer queues.
//
// The release accepts up to VIEWER_MAX simultaneous viewers.
// USB bridge hosting is exclusive with network viewer sessions.
#define VIEWER_MAX 3

typedef enum
{
    ViewerKind_Punch,
    ViewerKind_Lan
} ViewerKind;

typedef struct Viewer Viewer;

void Viewers_Init(void); // installs the socket send hook; safe to call more than once
void Viewers_LoadConfig(FsFileSystem *sd);
int Viewers_Max(void);

// ---- session places -------------------------------------------------------------------------------
bool Viewers_UsbTryAcquire(void);
// USB wins over network viewers: asks every reserved viewer to end its session. A kicked client may
// reconnect by itself or manually once USB is released; while USB is attached new viewers are refused.
void Viewers_KickAll(void);
void Viewers_UsbRelease(void);
// Reserves a place for a session that is about to start. NULL if USB is attached, every place is taken, or (Punch)
// another punch attempt is still registering/waiting for its connector (the rendezvous server keeps one waiting host
// per id).
Viewer *Viewers_Reserve(ViewerKind kind);
void Viewers_Release(Viewer *v);        // end of the session; also detaches it if it was streaming
void Viewers_PunchPhaseDone(Viewer *v); // the punch attempt got its peer (or gave up): another attempt may now start
bool Viewers_PunchWaiting(void);        // some punch attempt is still waiting for a connector
bool Viewers_Busy(void);                // somebody is in (network or USB), or a place is waiting for them
int Viewers_Count(void);                // places in use (waiting + streaming)
bool Viewers_UsbActive(void);           // a computer on the cable has the picture
bool Viewers_Kicked(const Viewer *v);   // its session has to end
void Viewers_SetKind(Viewer *v, ViewerKind kind); // a guest from the mailbox may turn out to be on this network
int Viewers_Slot(const Viewer *v);

// ---- who is connected --------------------------------------------------------------------------------------
// Wire struct of CMD_GET_VIEWERS (modes/ViewersWire.h, shared with the NRO).
// Fills out for this slot (present = 0 when nobody is streaming there).
void Viewers_Info(int slot, ViewerInfo *out);
// Ends the session in this slot and refuses the same network address for KICK_COOLDOWN_SECONDS. False when the slot is not streaming.
bool Viewers_Kick(int slot);
// True when this connection comes from an address that was kicked a moment ago (checked before the handshake answers).
bool Viewers_OriginRefused(int socket);
// A viewer's own name message arrived (raw bytes as sent; cleaned here).
void Viewers_SetName(Viewer *v, const u8 *name, u32 length);
// The NRO's Viewers screen: VIEWER_FLAG_NO_CONTROLS / VIEWER_FLAG_NO_HOME for the viewer in this slot, remembered by its
// device ID (or name) for its next visit. False when the slot is not streaming.
bool Viewers_SetPermissions(int slot, u32 flags);
// The NRO reports it is (or is no longer) the app in front; while it is, and for up to 3 s after its last report, no
// viewer's controller, touch or HOME input reaches the console. The Lite's own controls are not affected.
void Viewers_NroFront(bool front);
bool Viewers_NroFrontBlocking(void);
// Device keys and trusted devices (net/device_key.h). The handshake's challenge is set before input starts.
void Viewers_SetChallenge(Viewer *v, const u8 *challenge);
// The NRO's Trust toggle: only for a viewer that proved its key this session. False otherwise.
bool Viewers_SetTrusted(int slot, bool on);
void Viewers_TrustedInfo(u32 index, TrustedInfo *out);
// key: NUL-terminated 32-hex key ID. False when it was not in the list.
bool Viewers_ForgetTrusted(const char *key);

// Thread storage for the viewer's own session thread (the caller launches it with LaunchThread).
Thread *Viewers_Thread(Viewer *v);
void *Viewers_StackBase(Viewer *v);
u32 Viewers_StackSize(void);
bool Viewers_ThreadStarted(const Viewer *v);
void Viewers_MarkThreadStarted(Viewer *v);
// Gives back the threads of the viewers that left. Called every 100 ms (HostThreads_Tick).
void Viewers_ReapThreads(void);

// ---- streaming ------------------------------------------------------------------------------------
// Call once the handshake succeeds; batching and audio codec follow the request.
void Viewers_Attach(Viewer *v, int socket, bool wantAudio, int audioBatching, bool opusAudio);
void Viewers_Detach(Viewer *v);
// Next queued frame as wire bytes (header + payload); waits up to waitMs when none is queued.
bool Viewers_NextVideo(Viewer *v, const u8 **wire, u32 *wireSize, u32 waitMs);
// Next audio batch for this viewer, if one is ready (never blocks).
bool Viewers_NextAudio(Viewer *v, const u8 **wire, u32 *wireSize);
// True when nothing decodable arrived for 20 s while viewers were attached (the old "no video frame for 20s" rule).
bool Viewers_StreamStale(void);
// Raw capture can advance when the fastest active viewer has no queued frame.
bool Viewers_VideoCanProduce(void);
// complete AUs go directly to bounded per-viewer mailboxes. A ticket is
// complete only after one participating sender has written the full wire packet.
bool Viewers_VideoActive(void);
bool Viewers_VideoSubmit(const void *data, u32 size, u64 timestamp);
bool Viewers_VideoWaitDelivery(void);
u32 Viewers_VideoBudgetBps(void);
void Viewers_EnableFeedback(Viewer *v, bool enabled, bool udp);
// ---- control places -------------------------------------------------------------------------------
// A guest of a computer that is already watching: a place with a name and a controller, no video and no audio. It has no thread of its
// own (the system's threads are nearly used up): the input worker of whoever is streaming serves it, and it ends when nobody streams.
bool Viewers_ControlReady(void); // somebody is streaming, so a control place would be served
bool Viewers_ControlRefused(int socket); // like Viewers_OriginRefused, counting control places that were kicked too
bool Viewers_AttachControl(Viewer *v, int socket); // on success the place owns the socket and releases itself
// Existing session thread becomes media-only; this worker exclusively owns input.
bool Viewers_VideoStartInput(Viewer *v);
bool Viewers_VideoInputAlive(Viewer *v);
bool Viewers_VideoSend(Viewer *v, const void *wire, u32 size, bool video);
// NXRP: same completion/feedback accounting as NxrpSend, video sent over UDPM (UdpmVideo.c).
bool Viewers_VideoSendUdp(Viewer *v, const void *wire, u32 size);
// ---- a guest in a browser (modes/DirectoWeb.c) -------------------------------------------------------
// It has no stream of bytes: its messages come whole, on its session's only thread, which does the input worker's job too.
bool Viewers_WebAllowed(const Viewer *v, const u8 *packet, u32 size); // may it send this controller, touch or HOME packet now?
void Viewers_WebInput(Viewer *v, const u8 *packet, u32 size);
void Viewers_WebKey(Viewer *v, const u8 *packet);             // a device key's message (net/device_key.h)
bool Viewers_WebService(Viewer *v);                           // to be called every few ms. False: its session has to end
void Viewers_WebVideoSent(Viewer *v);                         // the picture Viewers_NextVideo gave has left
void Viewers_WebTarget(Viewer *v, u32 bps);                   // what its connection takes
// Reads this viewer's pending controller/touch bytes and services held touch/HOME. False once the peer is gone.
bool Viewers_ServiceInput(Viewer *v);
