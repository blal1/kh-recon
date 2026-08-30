// Stand-alone Windows speech probe for KHRecomp accessibility backends.
#include "a11y_prism.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <string>
#include <thread>

int main(int argc, char** argv) {
    const char* text = argc > 1
        ? argv[1]
        : "KHRecomp accessibility test. Speech output is working.";

    if (!gbarecomp::a11y_init()) {
        std::fprintf(stderr,
                     "a11y_probe=FAILED backend=none. Set GBARECOMP_A11Y_BACKEND to nvda, sapi, or prism for diagnostics.\n");
        return 2;
    }

    std::printf("a11y_probe=READY backend=%s\n",
                gbarecomp::a11y_backend_name());
    std::fflush(stdout);
    gbarecomp::a11y_speak(text, true);

    // SAPI speech is asynchronous. Keep the COM voice alive long enough for a
    // useful test sentence, while capping the probe delay for accidental long
    // command-line input.
    const std::size_t text_length = std::strlen(text);
    const int seconds = std::clamp<int>(
        static_cast<int>(text_length / 12u) + 2, 3, 15);
    std::this_thread::sleep_for(std::chrono::seconds(seconds));
    gbarecomp::a11y_shutdown();
    std::puts("a11y_probe=DONE");
    return 0;
}
