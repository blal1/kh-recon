#include "a11y_backend_config.h"

#include <cstdio>
#include <cstring>

namespace {

int failures = 0;

void expect(const char* input, gbarecomp::A11yBackendPreference expected,
            const char* expected_name) {
    const auto actual = gbarecomp::a11y_parse_backend_preference(input);
    if (actual != expected) {
        std::fprintf(stderr, "parse failed for '%s'\n", input ? input : "<null>");
        ++failures;
    }
    const char* name = gbarecomp::a11y_backend_preference_name(actual);
    if (std::strcmp(name, expected_name) != 0) {
        std::fprintf(stderr, "name failed for '%s': got %s expected %s\n",
                     input ? input : "<null>", name, expected_name);
        ++failures;
    }
}

}  // namespace

int main() {
    using gbarecomp::A11yBackendPreference;
    expect(nullptr, A11yBackendPreference::Auto, "auto");
    expect("", A11yBackendPreference::Auto, "auto");
    expect("auto", A11yBackendPreference::Auto, "auto");
    expect("NVDA", A11yBackendPreference::Nvda, "nvda");
    expect("nvdaclient", A11yBackendPreference::Nvda, "nvda");
    expect("nvda-controller-client", A11yBackendPreference::Nvda, "nvda");
    expect("sapi", A11yBackendPreference::Sapi, "sapi");
    expect("SAPI5", A11yBackendPreference::Sapi, "sapi");
    expect("prism", A11yBackendPreference::Prism, "prism");
    expect("off", A11yBackendPreference::Off, "off");
    expect("none", A11yBackendPreference::Off, "off");
    expect("0", A11yBackendPreference::Off, "off");
    expect("unexpected", A11yBackendPreference::Auto, "auto");
    if (failures) return 1;
    std::puts("a11y_backend_config_tests: PASS");
    return 0;
}
