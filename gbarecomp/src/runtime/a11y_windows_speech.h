// a11y_windows_speech.h — Optional native Windows speech backends.
//
// No import library is required.  NVDA Controller Client and SAPI are loaded
// at runtime so accessibility remains optional and headless/non-Windows builds
// keep the faithful code path unchanged.
#pragma once

namespace gbarecomp {

enum class A11yWindowsBackend {
    Auto,
    Nvda,
    Sapi,
};

// Tries the requested native Windows backend. Auto means NVDA first, then SAPI.
// On non-Windows platforms this always returns false.
bool a11y_windows_speech_init(A11yWindowsBackend requested);
void a11y_windows_speech_shutdown();
bool a11y_windows_speech_speak(const char* utf8_text, bool interrupt);
bool a11y_windows_speech_active();
const char* a11y_windows_speech_backend_name();

}  // namespace gbarecomp
