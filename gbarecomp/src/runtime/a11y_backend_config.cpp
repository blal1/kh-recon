#include "a11y_backend_config.h"

#include <algorithm>
#include <cctype>
#include <string>

namespace gbarecomp {

A11yBackendPreference a11y_parse_backend_preference(const char* value) {
    if (!value || !*value) return A11yBackendPreference::Auto;
    std::string text(value);
    std::transform(text.begin(), text.end(), text.begin(),
                   [](unsigned char ch) {
                       return static_cast<char>(std::tolower(ch));
                   });
    if (text == "nvda" || text == "nvdaclient" ||
        text == "nvda-controller-client")
        return A11yBackendPreference::Nvda;
    if (text == "sapi" || text == "sapi5")
        return A11yBackendPreference::Sapi;
    if (text == "prism") return A11yBackendPreference::Prism;
    if (text == "off" || text == "none" || text == "0")
        return A11yBackendPreference::Off;
    return A11yBackendPreference::Auto;
}

const char* a11y_backend_preference_name(A11yBackendPreference preference) {
    switch (preference) {
        case A11yBackendPreference::Auto: return "auto";
        case A11yBackendPreference::Nvda: return "nvda";
        case A11yBackendPreference::Sapi: return "sapi";
        case A11yBackendPreference::Prism: return "prism";
        case A11yBackendPreference::Off: return "off";
    }
    return "auto";
}

}  // namespace gbarecomp
