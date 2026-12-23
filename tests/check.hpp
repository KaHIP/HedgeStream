// Minimal test support, to keep the project free of dependencies.
#pragma once

#include <cstdlib>
#include <iostream>

namespace check {
inline int failures = 0;

inline int summary() {
    std::cout << (failures == 0 ? "all checks passed\n" : "some checks failed\n");
    return failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
}  // namespace check

#define CHECK(condition)                                                                    \
    do {                                                                                    \
        if (!(condition)) {                                                                 \
            ++check::failures;                                                              \
            std::cerr << __FILE__ << ":" << __LINE__ << ": failed: " << #condition << "\n"; \
        }                                                                                   \
    } while (false)

#define CHECK_THROWS(expression, exception) \
    do {                                    \
        bool caught = false;                \
        try {                               \
            (void)(expression);             \
        } catch (const exception&) {        \
            caught = true;                  \
        }                                   \
        CHECK(caught);                      \
    } while (false)
