#pragma once

// Minimal test harness: no external dependency, one process per test binary.
// A test returns 77 to signal "skipped" (CTest SKIP_RETURN_CODE).

#include <cstdio>
#include <cstdlib>
#include <string>
#include <string_view>
#include <string_view>

inline int g_testFailures = 0;

#define CHECK(condition)                                                                          \
    do {                                                                                          \
        if (!(condition)) {                                                                       \
            std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #condition);    \
            ++g_testFailures;                                                                     \
        }                                                                                         \
    } while (false)

#define CHECK_EQ(actual, expected)                                                                \
    do {                                                                                          \
        const auto& actualValue = (actual);                                                       \
        const auto& expectedValue = (expected);                                                   \
        if (!(actualValue == expectedValue)) {                                                    \
            std::fprintf(stderr, "%s:%d: CHECK_EQ failed: %s != %s\n", __FILE__, __LINE__,        \
                         #actual, #expected);                                                     \
            ++g_testFailures;                                                                     \
        }                                                                                         \
    } while (false)

#define CHECK_MSG(condition, message)                                                             \
    do {                                                                                          \
        if (!(condition)) {                                                                       \
            std::fprintf(stderr, "%s:%d: CHECK failed: %s (%s)\n", __FILE__, __LINE__,            \
                         #condition, std::string(message).c_str());                               \
            ++g_testFailures;                                                                     \
        }                                                                                         \
    } while (false)

inline int testResult(const char* name)
{
    if (g_testFailures == 0) {
        std::printf("%s: ok\n", name);
        return 0;
    }
    std::printf("%s: %d failure(s)\n", name, g_testFailures);
    return 1;
}

inline double svgRootHeight(const std::string& svg)
{
    constexpr std::string_view marker = "height=\"";
    const std::size_t start = svg.find(marker);
    if (start == std::string::npos) {
        return 0.0;
    }
    const std::size_t valueStart = start + marker.size();
    const std::size_t end = svg.find('"', valueStart);
    if (end == std::string::npos) {
        return 0.0;
    }
    try {
        return std::stod(svg.substr(valueStart, end - valueStart));
    } catch (...) {
        return 0.0;
    }
}

inline bool fileExists(const std::string& path)
{
    if (FILE* file = std::fopen(path.c_str(), "rb"); file != nullptr) {
        std::fclose(file);
        return true;
    }
    return false;
}

inline std::string readFile(const std::string& path)
{
    std::string data;
    FILE* file = std::fopen(path.c_str(), "rb");
    if (file == nullptr) {
        return data;
    }
    char buffer[65536];
    while (true) {
        const std::size_t size = std::fread(buffer, 1, sizeof(buffer), file);
        if (size > 0) {
            data.append(buffer, size);
        }
        if (size < sizeof(buffer)) {
            break;
        }
    }
    std::fclose(file);
    return data;
}

inline bool copyFile(const std::string& from, const std::string& to)
{
    const std::string data = readFile(from);
    if (data.empty()) {
        return false;
    }
    FILE* file = std::fopen(to.c_str(), "wb");
    if (file == nullptr) {
        return false;
    }
    const std::size_t written = std::fwrite(data.data(), 1, data.size(), file);
    std::fclose(file);
    return written == data.size();
}

inline int skipTest(const char* name, const std::string& reason)
{
    std::printf("%s: SKIP (%s)\n", name, reason.c_str());
    return 77;
}
