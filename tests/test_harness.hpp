#pragma once

// Minimal test harness shared by the test executables: a failed CHECK throws,
// which fails the current test; runTests() reports results and returns the
// process exit code.

#include <cstddef>
#include <cstdlib>
#include <exception>
#include <functional>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace visionflow::test {

struct CheckFailure : std::runtime_error {
    using std::runtime_error::runtime_error;
};

struct TestCase {
    const char* name;
    std::function<void()> run;
};

inline int runTests(const std::vector<TestCase>& tests) {
    int failures = 0;
    for (const auto& test : tests) {
        // Flushed so that if a test hangs, the timeout output shows which one.
        std::cout << "[RUN ] " << test.name << std::endl;
        try {
            test.run();
            std::cout << "[PASS] " << test.name << std::endl;
        } catch (const std::exception& e) {
            ++failures;
            std::cout << "[FAIL] " << test.name << ": " << e.what() << std::endl;
        }
    }

    std::cout << (tests.size() - static_cast<std::size_t>(failures)) << "/" << tests.size()
              << " tests passed\n";
    return failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}

}  // namespace visionflow::test

#define CHECK(condition)                                                                    \
    do {                                                                                    \
        if (!(condition)) {                                                                 \
            throw ::visionflow::test::CheckFailure(std::string(__FILE__) + ":" +           \
                                                   std::to_string(__LINE__) +              \
                                                   ": CHECK(" #condition ") failed");      \
        }                                                                                   \
    } while (false)
