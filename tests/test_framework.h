#pragma once

#include <cassert>
#include <iostream>
#include <string>
#include <vector>

// ============================================================================
// Minimal Test Framework
// ============================================================================

struct TestCase {
    const char* name;
    void (*func)();
};

// Global test registry — uses function-local static to avoid
// static initialization order fiasco across translation units.
inline std::vector<TestCase>& get_tests() {
    static std::vector<TestCase> tests;
    return tests;
}

// ============================================================================
// Test Registration Macro
// ============================================================================

#define TEST(name) \
    static void test_##name(); \
    static struct Register_##name { \
        Register_##name() { get_tests().push_back({#name, test_##name}); } \
    } reg_##name; \
    static void test_##name()

// ============================================================================
// Assertion Macros
// ============================================================================

#define ASSERT_EQ(a, b) do { \
    if ((a) != (b)) { \
        std::cerr << "  FAIL: " << #a << " != " << #b \
                  << " (line " << __LINE__ << ")" << std::endl; \
        assert(false); \
    } \
} while(0)

#define ASSERT_TRUE(expr) do { \
    if (!(expr)) { \
        std::cerr << "  FAIL: " << #expr << " is false" \
                  << " (line " << __LINE__ << ")" << std::endl; \
        assert(false); \
    } \
} while(0)

#define ASSERT_FALSE(expr) ASSERT_TRUE(!(expr))
