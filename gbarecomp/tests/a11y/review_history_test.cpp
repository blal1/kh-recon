#include "a11y_review_history.h"

#include <cstdio>
#include <cstring>
#include <string>

// CHECK() always runs; assert is a no-op under -DNDEBUG (Release builds).
int g_check_failures = 0;
#define CHECK(expr)                                                         \
    do {                                                                    \
        if (!(expr)) {                                                      \
            std::printf("FAIL %s (line %d)\n", #expr, __LINE__);           \
            ++g_check_failures;                                             \
        }                                                                   \
    } while (0)

int main() {
    gbarecomp::A11yReviewHistory history(3);
    std::string spoken;
    CHECK(!history.latest(&spoken));
    CHECK(!history.previous(&spoken));

    history.record(10, "source", "First");
    history.record(11, "source", "First");  // consecutive duplicate collapses
    history.record(12, "tiles", "Second");
    history.record(13, "source", "Third");
    history.record(14, "source", "Fourth"); // evicts First
    CHECK(history.size() == 3);
    CHECK(history.latest(&spoken) && spoken == "Fourth");

    CHECK(history.previous(&spoken));
    CHECK(spoken == "History 3 of 3. Fourth");
    CHECK(history.previous(&spoken));
    CHECK(spoken == "History 2 of 3. Third");
    CHECK(history.previous(&spoken));
    CHECK(spoken == "History 1 of 3. Second");
    CHECK(!history.previous(&spoken));

    CHECK(history.next(&spoken));
    CHECK(spoken == "History 2 of 3. Third");
    CHECK(history.next(&spoken));
    CHECK(spoken == "History 3 of 3. Fourth");
    CHECK(!history.next(&spoken));

    history.clear();
    CHECK(history.size() == 0);
    CHECK(std::strstr(gbarecomp::A11yReviewHistory::help_text(), "Shift V") !=
          nullptr);
    CHECK(std::strstr(gbarecomp::A11yReviewHistory::help_text(),
                      "Coverage is partial") != nullptr);
    if (g_check_failures) {
        std::printf("a11y review history tests: %d failure(s)\n",
                    g_check_failures);
        return 1;
    }
    std::puts("a11y review history tests: ok");
    return 0;
}
