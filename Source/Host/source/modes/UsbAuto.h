// Modified by OH! QUÉ BACÁN (https://github.com/ohquebacan) in December 2026 for OQB Remote Play; see CAMBIOS-OQB.md.
#pragma once
#include "../core.h"
// Enumerate USB independently of the selected network mode. Capture starts
// only after a client sends a valid NxRemotePlay request and claims the session gate.
void UsbAuto_Start(void);
// A computer (not a charger) is on the cable, or was until a moment ago. Asked by the watch thread every 100 ms.
bool UsbAuto_HostAttached(void);
