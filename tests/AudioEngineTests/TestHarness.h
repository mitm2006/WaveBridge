#pragma once

#include <cmath>
#include <functional>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace wbtest {

struct TestCase {
    std::string name;
    std::function<void()> fn;
};

inline std::vector<TestCase>& registry() {
    static std::vector<TestCase> cases;
    return cases;
}

struct Registrar {
    Registrar(const char* name, std::function<void()> fn) {
        registry().push_back({name, std::move(fn)});
    }
};

class AssertionFailure : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

} // namespace wbtest

#define WB_CONCAT_INNER(a, b) a##b
#define WB_CONCAT(a, b) WB_CONCAT_INNER(a, b)

#define TEST(suite, name) \
    static void WB_CONCAT(test_fn_, __LINE__)(); \
    static ::wbtest::Registrar WB_CONCAT(test_reg_, __LINE__)(#suite "." #name, WB_CONCAT(test_fn_, __LINE__)); \
    static void WB_CONCAT(test_fn_, __LINE__)()

#define EXPECT_TRUE(cond) \
    do { \
        if (!(cond)) { \
            std::ostringstream oss; \
            oss << __FILE__ << ":" << __LINE__ << " EXPECT_TRUE failed: " << #cond; \
            throw ::wbtest::AssertionFailure(oss.str()); \
        } \
    } while (false)

#define EXPECT_FALSE(cond) EXPECT_TRUE(!(cond))

#define EXPECT_EQ(a, b) \
    do { \
        auto va = (a); \
        auto vb = (b); \
        if (!(va == vb)) { \
            std::ostringstream oss; \
            oss << __FILE__ << ":" << __LINE__ << " EXPECT_EQ failed: " << #a << " vs " << #b; \
            throw ::wbtest::AssertionFailure(oss.str()); \
        } \
    } while (false)

#define EXPECT_NEAR(a, b, tol) \
    do { \
        double va = static_cast<double>(a); \
        double vb = static_cast<double>(b); \
        double vt = static_cast<double>(tol); \
        if (std::fabs(va - vb) > vt) { \
            std::ostringstream oss; \
            oss << __FILE__ << ":" << __LINE__ << " EXPECT_NEAR failed: " << va << " vs " << vb << " (tol=" << vt << ")"; \
            throw ::wbtest::AssertionFailure(oss.str()); \
        } \
    } while (false)
