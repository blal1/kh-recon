#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include "kh_widescreen.h"

namespace {

using gbarecomp::ExtendedViewFrameState;

[[noreturn]] void fail(const char* message) {
    std::fprintf(stderr, "%s\n", message);
    std::exit(1);
}

void set_profile_env(const char* path) {
#ifdef _WIN32
    if (_putenv_s("GBARECOMP_KH_WS_PROFILE", path) != 0)
        fail("failed to set GBARECOMP_KH_WS_PROFILE");
#else
    if (setenv("GBARECOMP_KH_WS_PROFILE", path, 1) != 0)
        fail("failed to set GBARECOMP_KH_WS_PROFILE");
#endif
}

ExtendedViewFrameState safe_state(std::uint64_t frame) {
    ExtendedViewFrameState state;
    state.frame_index = frame;
    state.view_width = 284;
    state.extra_left = 22;
    state.extra_right = 22;
    state.dispcnt = 0x0300;  // mode 0, BG0 + BG1 enabled
    state.bgcnt[0] = static_cast<std::uint16_t>((24u << 8) | (1u << 14));
    state.bgcnt[1] = static_cast<std::uint16_t>((26u << 8) | (1u << 14));
    return state;
}

std::vector<std::string> split_csv(const std::string& line) {
    std::vector<std::string> fields;
    std::stringstream stream(line);
    std::string field;
    while (std::getline(stream, field, ',')) fields.push_back(field);
    return fields;
}

}  // namespace

int main() {
    const char* path = "kh_widescreen_profile_test.csv";
    std::remove(path);
    set_profile_env(path);

    ExtendedViewFrameState state = safe_state(10);
    state.bghofs[0] = 5;
    state.bgvofs[0] = 12;
    (void)khrecomp::extended_view_policy(state);

    state.frame_index = 11;
    state.bghofs[0] = 9;
    state.bgvofs[0] = 15;
    (void)khrecomp::extended_view_policy(state);

    // A native window changes the decision signature and closes the first
    // segment. This second segment must be recorded as fail-closed.
    state.frame_index = 12;
    state.dispcnt |= 0x2000;
    (void)khrecomp::extended_view_policy(state);

    khrecomp::finish_widescreen_profile();

    std::ifstream input(path);
    if (!input) fail("profile CSV was not created");

    std::string header;
    std::string first;
    std::string second;
    std::getline(input, header);
    std::getline(input, first);
    std::getline(input, second);
    if (header.find("start_frame,end_frame,samples,policy,reason") != 0)
        fail("unexpected profile header");
    if (first.empty() || second.empty())
        fail("expected two profile segments");

    const auto row1 = split_csv(first);
    const auto row2 = split_csv(second);
    if (row1.size() != 39 || row2.size() != 39)
        fail("unexpected profile column count");

    if (row1[0] != "10" || row1[1] != "11" || row1[2] != "2" ||
        row1[3] != "render" ||
        row1[4] != "safe-512px-text-backgrounds")
        fail("first profile segment did not aggregate correctly");

    // BG0 ranges start at column 23.
    if (row1[23] != "5" || row1[24] != "9" ||
        row1[25] != "12" || row1[26] != "15")
        fail("scroll ranges were not aggregated correctly");

    if (row2[0] != "12" || row2[1] != "12" || row2[2] != "1" ||
        row2[3] != "pillarbox" || row2[4] != "native-window-mask")
        fail("second profile segment did not preserve fail-closed reason");

    input.close();
    std::remove(path);
    std::puts("kh_widescreen_profile_tests: PASS");
    return 0;
}
