// a11y_prism.cpp — Screen-reader/TTS backend coordinator.
#include "a11y_prism.h"

#include <cstdio>
#include <cstdlib>
#include <string>

#include "a11y_backend_config.h"
#include "a11y_windows_speech.h"

#if defined(GBARECOMP_HAVE_PRISM)
#include "prism.h"
#endif

namespace gbarecomp {
namespace {

enum class ActiveBackend {
    None,
    WindowsNative,
    Prism,
};

ActiveBackend g_active = ActiveBackend::None;

#if defined(GBARECOMP_HAVE_PRISM)
struct PrismHandles {
    PrismContext* ctx = nullptr;
    PrismBackend* backend = nullptr;
};

PrismHandles g_prism;

constexpr PrismBackendId kPreferredPrismBackends[] = {
    PRISM_BACKEND_NVDA,
    PRISM_BACKEND_ONE_CORE,
    PRISM_BACKEND_SAPI,
};

bool try_acquire_and_init(PrismContext* ctx, PrismBackendId id) {
    PrismBackend* be = prism_registry_acquire(ctx, id);
    if (!be) return false;
    if (!prism_registry_exists(ctx, id)) {
        prism_backend_free(be);
        return false;
    }
    const PrismError error = prism_backend_initialize(be);
    if (error != PRISM_OK) {
        std::fprintf(stderr, "[a11y] Prism backend %s init error %d (%s)\n",
                     prism_registry_name(ctx, id), static_cast<int>(error),
                     prism_error_string(error));
        prism_backend_free(be);
        return false;
    }
    g_prism.backend = be;
    return true;
}

bool init_prism() {
    PrismContext* ctx = prism_init(nullptr);
    if (!ctx) {
        std::fprintf(stderr, "[a11y] prism_init failed\n");
        return false;
    }
    g_prism.ctx = ctx;

    for (PrismBackendId id : kPreferredPrismBackends) {
        if (prism_registry_exists(ctx, id) && try_acquire_and_init(ctx, id)) {
            g_active = ActiveBackend::Prism;
            std::fprintf(stderr, "[a11y] active backend: Prism/%s\n",
                         prism_backend_name(g_prism.backend));
            return true;
        }
    }

    PrismBackend* best = prism_registry_acquire_best(ctx);
    if (best) {
        g_prism.backend = best;  // acquire_best returns an initialized backend.
        g_active = ActiveBackend::Prism;
        std::fprintf(stderr, "[a11y] active backend: Prism/%s\n",
                     prism_backend_name(best));
        return true;
    }
    std::fprintf(stderr, "[a11y] no Prism backend available\n");
    return false;
}

void shutdown_prism() {
    if (g_prism.backend) {
        prism_backend_stop(g_prism.backend);
        prism_backend_free(g_prism.backend);
    }
    if (g_prism.ctx) prism_shutdown(g_prism.ctx);
    g_prism = {};
}
#else
bool init_prism() { return false; }
void shutdown_prism() {}
#endif

bool init_windows_backend(A11yWindowsBackend backend) {
    if (!a11y_windows_speech_init(backend)) return false;
    g_active = ActiveBackend::WindowsNative;
    return true;
}

}  // namespace

bool a11y_init() {
    if (g_active != ActiveBackend::None) return true;

    const char* requested_text = std::getenv("GBARECOMP_A11Y_BACKEND");
    const A11yBackendPreference preference =
        a11y_parse_backend_preference(requested_text);
    switch (preference) {
        case A11yBackendPreference::Off:
            std::fprintf(stderr, "[a11y] speech backend disabled by environment\n");
            return false;
        case A11yBackendPreference::Nvda:
            if (init_windows_backend(A11yWindowsBackend::Nvda)) return true;
            std::fprintf(stderr,
                         "[a11y] requested NVDA backend is unavailable\n");
            return false;
        case A11yBackendPreference::Sapi:
            if (init_windows_backend(A11yWindowsBackend::Sapi)) return true;
            std::fprintf(stderr,
                         "[a11y] requested SAPI backend is unavailable\n");
            return false;
        case A11yBackendPreference::Prism:
            if (init_prism()) return true;
            std::fprintf(stderr,
                         "[a11y] requested Prism backend is unavailable\n");
            return false;
        case A11yBackendPreference::Auto:
            // Prefer direct NVDA. If the client DLL was not packaged, retain
            // the existing Prism path (which may itself select NVDA) before
            // falling back to the Windows SAPI voice.
            if (init_windows_backend(A11yWindowsBackend::Nvda)) return true;
            if (init_prism()) return true;
            if (init_windows_backend(A11yWindowsBackend::Sapi)) return true;
            std::fprintf(stderr,
                         "[a11y] no NVDA, Prism, or SAPI backend available; text tracing remains available\n");
            return false;
    }
    return false;
}

void a11y_shutdown() {
    // Both helpers tolerate an inactive/partially initialized state.
    a11y_windows_speech_shutdown();
    shutdown_prism();
    g_active = ActiveBackend::None;
}

void a11y_speak(const char* text, bool interrupt) {
    if (!text || !*text) return;
    if (g_active == ActiveBackend::WindowsNative) {
        a11y_windows_speech_speak(text, interrupt);
        return;
    }
#if defined(GBARECOMP_HAVE_PRISM)
    if (g_active == ActiveBackend::Prism && g_prism.backend) {
        const PrismError error =
            prism_backend_speak(g_prism.backend, text, interrupt);
        if (error != PRISM_OK) {
            std::fprintf(stderr, "[a11y] Prism speak error %d (%s)\n",
                         static_cast<int>(error), prism_error_string(error));
        }
    }
#else
    (void)interrupt;
#endif
}

bool a11y_active() {
    return g_active != ActiveBackend::None;
}

const char* a11y_backend_name() {
    if (g_active == ActiveBackend::WindowsNative)
        return a11y_windows_speech_backend_name();
#if defined(GBARECOMP_HAVE_PRISM)
    if (g_active == ActiveBackend::Prism && g_prism.backend)
        return prism_backend_name(g_prism.backend);
#endif
    return "none";
}

}  // namespace gbarecomp
