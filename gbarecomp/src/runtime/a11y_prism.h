// a11y_prism.h — Optional screen-reader/TTS bridge.
//
// The historical filename is retained for source compatibility. The public
// API now coordinates direct NVDA Controller Client, Windows SAPI, and Prism.
// Activated with Shift+A (see host_window.cpp HK_ACCESSIBILITY).
#pragma once

namespace gbarecomp {

// Returns true if at least one speech backend initialized successfully.
bool a11y_init();
void a11y_shutdown();

// Speak UTF-8 text. interrupt=true purges/cancels pending speech first.
void a11y_speak(const char* text, bool interrupt);

// True once a11y_init() succeeded. No-op calls are safe before init.
bool a11y_active();

// Stable diagnostic identifier: nvda-controller-client, sapi, a Prism backend
// name, or none.
const char* a11y_backend_name();

}  // namespace gbarecomp
