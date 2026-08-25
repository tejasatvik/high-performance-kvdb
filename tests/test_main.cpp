#include "test_framework.h"

#include <iostream>
#include <string>

int main(int argc, char* argv[]) {
    auto& tests = get_tests();

    // Optional filter: ./kvdb_tests <filter>
    std::string filter = "";
    if (argc > 1) {
        filter = argv[1];
    }

    int passed = 0;
    int failed = 0;
    int skipped = 0;

    std::cout << "╔══════════════════════════════════════════╗" << std::endl;
    std::cout << "║         KVDB Test Suite                  ║" << std::endl;
    std::cout << "╠══════════════════════════════════════════╣" << std::endl;
    std::cout << "║  Tests registered: " << tests.size();
    int pad = 21 - static_cast<int>(std::to_string(tests.size()).size());
    for (int i = 0; i < pad; ++i) std::cout << " ";
    std::cout << "║" << std::endl;
    std::cout << "╚══════════════════════════════════════════╝" << std::endl;
    std::cout << std::endl;

    for (const auto& test : tests) {
        // Apply filter if provided
        if (!filter.empty()) {
            std::string name(test.name);
            if (name.find(filter) == std::string::npos) {
                ++skipped;
                continue;
            }
        }

        std::cout << "  [ RUN  ] " << test.name << std::endl;
        try {
            test.func();
            std::cout << "  [ PASS ] " << test.name << std::endl;
            ++passed;
        } catch (const std::exception& e) {
            std::cout << "  [ FAIL ] " << test.name
                      << " - " << e.what() << std::endl;
            ++failed;
        } catch (...) {
            std::cout << "  [ FAIL ] " << test.name
                      << " - unknown exception" << std::endl;
            ++failed;
        }
    }

    std::cout << std::endl;
    std::cout << "════════════════════════════════════════════" << std::endl;
    std::cout << "  Results: " << passed << " passed, "
              << failed << " failed";
    if (skipped > 0) std::cout << ", " << skipped << " skipped";
    std::cout << std::endl;
    std::cout << "════════════════════════════════════════════" << std::endl;

    return failed > 0 ? 1 : 0;
}
