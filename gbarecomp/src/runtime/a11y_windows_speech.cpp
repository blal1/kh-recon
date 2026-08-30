// a11y_windows_speech.cpp — Direct NVDA Controller Client + SAPI backends.
#include "a11y_windows_speech.h"

#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <oleauto.h>

#ifndef LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR
#define LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR 0x00000100
#endif
#ifndef LOAD_LIBRARY_SEARCH_SYSTEM32
#define LOAD_LIBRARY_SEARCH_SYSTEM32 0x00000800
#endif

namespace gbarecomp {
namespace {

using NvdaTestIfRunning = unsigned long(WINAPI*)();
using NvdaSpeakText = unsigned long(WINAPI*)(const wchar_t*);
using NvdaCancelSpeech = unsigned long(WINAPI*)();

enum class ActiveBackend {
    None,
    Nvda,
    Sapi,
};

struct NvdaState {
    HMODULE module = nullptr;
    NvdaTestIfRunning test_if_running = nullptr;
    NvdaSpeakText speak_text = nullptr;
    NvdaCancelSpeech cancel_speech = nullptr;
    std::wstring loaded_path;
};

struct SapiState {
    HMODULE module = nullptr;
    IDispatch* voice = nullptr;
    DISPID speak_id = DISPID_UNKNOWN;
    bool owns_com_initialization = false;
};

struct SpeechState {
    ActiveBackend active = ActiveBackend::None;
    NvdaState nvda;
    SapiState sapi;
};

SpeechState g_;

std::wstring utf8_to_wide(const char* text) {
    if (!text || !*text) return {};
    int count = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text, -1,
                                    nullptr, 0);
    UINT code_page = CP_UTF8;
    DWORD flags = MB_ERR_INVALID_CHARS;
    if (count <= 0) {
        // Source interception is UTF-8, but accepting the active ANSI page is
        // safer than dropping an announcement produced by an older plugin.
        code_page = CP_ACP;
        flags = 0;
        count = MultiByteToWideChar(code_page, flags, text, -1, nullptr, 0);
    }
    if (count <= 1) return {};
    std::wstring out(static_cast<std::size_t>(count), L'\0');
    if (MultiByteToWideChar(code_page, flags, text, -1, out.data(), count) <= 0)
        return {};
    out.pop_back();
    return out;
}

std::string wide_to_utf8(const std::wstring& text) {
    if (text.empty()) return {};
    const int count = WideCharToMultiByte(CP_UTF8, 0, text.c_str(), -1,
                                          nullptr, 0, nullptr, nullptr);
    if (count <= 1) return {};
    std::string out(static_cast<std::size_t>(count), '\0');
    if (WideCharToMultiByte(CP_UTF8, 0, text.c_str(), -1, out.data(), count,
                            nullptr, nullptr) <= 0)
        return {};
    out.pop_back();
    return out;
}

std::wstring executable_directory() {
    std::vector<wchar_t> path(32768, L'\0');
    const DWORD length = GetModuleFileNameW(nullptr, path.data(),
                                            static_cast<DWORD>(path.size()));
    if (length == 0 || length >= path.size()) return {};
    std::wstring result(path.data(), length);
    const std::size_t slash = result.find_last_of(L"\\/");
    if (slash == std::wstring::npos) return {};
    result.resize(slash);
    return result;
}

bool is_absolute_path(const std::wstring& path) {
    if (path.size() >= 3 &&
        ((path[0] >= L'A' && path[0] <= L'Z') ||
         (path[0] >= L'a' && path[0] <= L'z')) &&
        path[1] == L':' && (path[2] == L'\\' || path[2] == L'/'))
        return true;
    return path.size() >= 2 && path[0] == L'\\' && path[1] == L'\\';
}

std::wstring join_path(const std::wstring& base, const std::wstring& child) {
    if (base.empty()) return child;
    if (child.empty()) return base;
    if (is_absolute_path(child)) return child;
    std::wstring out = base;
    if (out.back() != L'\\' && out.back() != L'/') out.push_back(L'\\');
    out += child;
    return out;
}

std::wstring environment_wide(const wchar_t* name) {
    const DWORD needed = GetEnvironmentVariableW(name, nullptr, 0);
    if (!needed) return {};
    std::wstring value(static_cast<std::size_t>(needed), L'\0');
    if (GetEnvironmentVariableW(name, value.data(), needed) == 0) return {};
    value.pop_back();
    return value;
}

HMODULE load_exact_dll(const std::wstring& path) {
    if (path.empty()) return nullptr;
    HMODULE module = LoadLibraryExW(
        path.c_str(), nullptr,
        LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!module && GetLastError() == ERROR_INVALID_PARAMETER) {
        // Windows 7 without KB2533623 does not understand the safe-search
        // flags. The path is absolute, so this fallback does not search CWD.
        module = LoadLibraryW(path.c_str());
    }
    return module;
}

FARPROC get_export(HMODULE module, const char* plain,
                   const char* decorated32 = nullptr) {
    if (!module) return nullptr;
    if (FARPROC p = GetProcAddress(module, plain)) return p;
#if !defined(_WIN64)
    if (decorated32) return GetProcAddress(module, decorated32);
#else
    (void)decorated32;
#endif
    return nullptr;
}

void clear_nvda() {
    if (g_.nvda.cancel_speech) g_.nvda.cancel_speech();
    if (g_.nvda.module) FreeLibrary(g_.nvda.module);
    g_.nvda = {};
}

bool bind_nvda_module(HMODULE module, const std::wstring& path) {
    if (!module) return false;
    auto test = reinterpret_cast<NvdaTestIfRunning>(get_export(
        module, "nvdaController_testIfRunning",
        "_nvdaController_testIfRunning@0"));
    auto speak = reinterpret_cast<NvdaSpeakText>(get_export(
        module, "nvdaController_speakText", "_nvdaController_speakText@4"));
    auto cancel = reinterpret_cast<NvdaCancelSpeech>(get_export(
        module, "nvdaController_cancelSpeech",
        "_nvdaController_cancelSpeech@0"));
    if (!test || !speak || !cancel) {
        FreeLibrary(module);
        return false;
    }
    const unsigned long status = test();
    if (status != ERROR_SUCCESS) {
        FreeLibrary(module);
        return false;
    }
    g_.nvda.module = module;
    g_.nvda.test_if_running = test;
    g_.nvda.speak_text = speak;
    g_.nvda.cancel_speech = cancel;
    g_.nvda.loaded_path = path;
    g_.active = ActiveBackend::Nvda;
    std::fprintf(stderr, "[a11y] active backend: NVDA Controller Client (%s)\n",
                 wide_to_utf8(path).c_str());
    return true;
}

bool init_nvda() {
    const std::wstring app_dir = executable_directory();
    std::vector<std::wstring> candidates;
    const std::wstring override_path =
        environment_wide(L"GBARECOMP_NVDA_CLIENT_DLL");
    if (!override_path.empty())
        candidates.push_back(join_path(app_dir, override_path));

    // nvdaclient.dll is accepted for existing accessible-game packages. The
    // official NVDA Controller Client names are also recognized, including
    // the unsuffixed name used by current releases.
    const wchar_t* names[] = {
        L"nvdaclient.dll",
        L"nvdaControllerClient.dll",
#if defined(_WIN64)
        L"nvdaControllerClient64.dll",
#else
        L"nvdaControllerClient32.dll",
#endif
    };
    for (const wchar_t* name : names) {
        candidates.push_back(join_path(app_dir, name));
        candidates.push_back(join_path(join_path(app_dir, L"accessibility"),
                                       name));
    }

    for (const std::wstring& path : candidates) {
        if (GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES)
            continue;
        if (bind_nvda_module(load_exact_dll(path), path)) return true;
        std::fprintf(stderr,
                     "[a11y] ignored NVDA client '%s': missing exports or NVDA is not running\n",
                     wide_to_utf8(path).c_str());
    }
    clear_nvda();
    return false;
}

HMODULE load_system_sapi() {
    HMODULE module = LoadLibraryExW(L"sapi.dll", nullptr,
                                    LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (module) return module;
    wchar_t system_dir[MAX_PATH + 1]{};
    const UINT length = GetSystemDirectoryW(system_dir, MAX_PATH);
    if (!length || length >= MAX_PATH) return nullptr;
    return load_exact_dll(join_path(system_dir, L"sapi.dll"));
}

bool sapi_invoke_speak(const std::wstring& text, bool interrupt) {
    if (!g_.sapi.voice || g_.sapi.speak_id == DISPID_UNKNOWN) return false;

    VARIANTARG args[2];
    VariantInit(&args[0]);
    VariantInit(&args[1]);
    // IDispatch arguments are stored right-to-left: Flags, then Text.
    args[0].vt = VT_I4;
    args[0].lVal = 1L | (interrupt ? 2L : 0L);  // Async | PurgeBeforeSpeak
    args[1].vt = VT_BSTR;
    args[1].bstrVal = SysAllocStringLen(text.data(),
                                       static_cast<UINT>(text.size()));
    if (!args[1].bstrVal) return false;

    DISPPARAMS params{};
    params.rgvarg = args;
    params.cArgs = 2;
    VARIANT result;
    VariantInit(&result);
    EXCEPINFO exception{};
    UINT argument_error = 0;
    const HRESULT hr = g_.sapi.voice->Invoke(
        g_.sapi.speak_id, IID_NULL, LOCALE_USER_DEFAULT, DISPATCH_METHOD,
        &params, &result, &exception, &argument_error);
    VariantClear(&result);
    SysFreeString(args[1].bstrVal);
    if (exception.bstrSource) SysFreeString(exception.bstrSource);
    if (exception.bstrDescription) SysFreeString(exception.bstrDescription);
    if (exception.bstrHelpFile) SysFreeString(exception.bstrHelpFile);
    return SUCCEEDED(hr);
}

void clear_sapi() {
    if (g_.sapi.voice) {
        sapi_invoke_speak(L"", true);
        g_.sapi.voice->Release();
    }
    if (g_.sapi.owns_com_initialization) CoUninitialize();
    if (g_.sapi.module) FreeLibrary(g_.sapi.module);
    g_.sapi = {};
}

bool init_sapi() {
    g_.sapi.module = load_system_sapi();
    if (!g_.sapi.module) return false;

    const HRESULT init_hr =
        CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if (SUCCEEDED(init_hr)) {
        g_.sapi.owns_com_initialization = true;
    } else if (init_hr != RPC_E_CHANGED_MODE) {
        clear_sapi();
        return false;
    }

    CLSID voice_clsid{};
    if (FAILED(CLSIDFromProgID(L"SAPI.SpVoice", &voice_clsid))) {
        clear_sapi();
        return false;
    }
    if (FAILED(CoCreateInstance(voice_clsid, nullptr, CLSCTX_INPROC_SERVER,
                                IID_IDispatch,
                                reinterpret_cast<void**>(&g_.sapi.voice)))) {
        clear_sapi();
        return false;
    }

    LPOLESTR method_name = const_cast<LPOLESTR>(L"Speak");
    if (FAILED(g_.sapi.voice->GetIDsOfNames(
            IID_NULL, &method_name, 1, LOCALE_USER_DEFAULT,
            &g_.sapi.speak_id))) {
        clear_sapi();
        return false;
    }
    g_.active = ActiveBackend::Sapi;
    std::fprintf(stderr,
                 "[a11y] active backend: Windows SAPI.SpVoice (system sapi.dll)\n");
    return true;
}

}  // namespace

bool a11y_windows_speech_init(A11yWindowsBackend requested) {
    if (g_.active != ActiveBackend::None) return true;
    switch (requested) {
        case A11yWindowsBackend::Nvda:
            return init_nvda();
        case A11yWindowsBackend::Sapi:
            return init_sapi();
        case A11yWindowsBackend::Auto:
            return init_nvda() || init_sapi();
    }
    return false;
}

void a11y_windows_speech_shutdown() {
    clear_nvda();
    clear_sapi();
    g_.active = ActiveBackend::None;
}

bool a11y_windows_speech_speak(const char* utf8_text, bool interrupt) {
    const std::wstring text = utf8_to_wide(utf8_text);
    if (text.empty()) return false;
    if (g_.active == ActiveBackend::Nvda) {
        if (!g_.nvda.test_if_running ||
            g_.nvda.test_if_running() != ERROR_SUCCESS) {
            std::fprintf(stderr, "[a11y] NVDA is no longer running\n");
            return false;
        }
        if (interrupt && g_.nvda.cancel_speech) g_.nvda.cancel_speech();
        const unsigned long status = g_.nvda.speak_text(text.c_str());
        if (status != ERROR_SUCCESS) {
            std::fprintf(stderr, "[a11y] NVDA speak error %lu\n", status);
            return false;
        }
        return true;
    }
    if (g_.active == ActiveBackend::Sapi) {
        if (!sapi_invoke_speak(text, interrupt)) {
            std::fprintf(stderr, "[a11y] SAPI Speak invocation failed\n");
            return false;
        }
        return true;
    }
    return false;
}

bool a11y_windows_speech_active() {
    return g_.active != ActiveBackend::None;
}

const char* a11y_windows_speech_backend_name() {
    switch (g_.active) {
        case ActiveBackend::Nvda: return "nvda-controller-client";
        case ActiveBackend::Sapi: return "sapi";
        case ActiveBackend::None: return "none";
    }
    return "none";
}

}  // namespace gbarecomp

#else

namespace gbarecomp {
bool a11y_windows_speech_init(A11yWindowsBackend) { return false; }
void a11y_windows_speech_shutdown() {}
bool a11y_windows_speech_speak(const char*, bool) { return false; }
bool a11y_windows_speech_active() { return false; }
const char* a11y_windows_speech_backend_name() { return "none"; }
}  // namespace gbarecomp

#endif
