// a11y_backend_config.h — Pure backend-selection parsing for tests/runtime.
#pragma once

namespace gbarecomp {

enum class A11yBackendPreference {
    Auto,
    Nvda,
    Sapi,
    Prism,
    Off,
};

A11yBackendPreference a11y_parse_backend_preference(const char* value);
const char* a11y_backend_preference_name(A11yBackendPreference preference);

}  // namespace gbarecomp
