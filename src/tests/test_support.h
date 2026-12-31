#pragma once
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <stdexcept>
#include <string>
#include <string_view>

namespace dragon_test
{
// KYS_GAME overrides the path supplied by CTest for direct local runs.
inline const char* gameDirectory()
{
    if (const auto* root = std::getenv("KYS_GAME"); root && *root) return root;
    if (const auto* root = std::getenv("KYS_TEST_GAME_DIR"); root && *root) return root;
    return "game-data";
}

inline const char* requireGame(const char* path)
{
    const std::filesystem::path root(path);
    if (!std::filesystem::exists(root / "kysmod.ini")) SKIP("Dragon game data required at " << root.string());
    return path;
}

// Claim a fresh directory atomically, even when tests run in parallel.
class Scratch
{
    static std::filesystem::path create()
    {
        const auto parent = std::filesystem::temp_directory_path();
        const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
        for (unsigned attempt = 0;; ++attempt)
        {
            auto path = parent / ("kys-test-" + std::to_string(stamp) + "-" + std::to_string(attempt));
            if (std::filesystem::create_directory(path)) return path;
        }
    }

public:
    const std::filesystem::path dir = create();
    Scratch() = default;
    Scratch(const Scratch&) = delete;
    Scratch& operator=(const Scratch&) = delete;

    ~Scratch()
    {
        std::error_code ignored;
        std::filesystem::remove_all(dir, ignored);
    }
};
}    // namespace dragon_test
