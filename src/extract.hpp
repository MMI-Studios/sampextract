#pragma once

#include <filesystem>
#include <optional>
#include <cstdint>

namespace samp {
struct Options {
    bool list = false;
    bool recursive = false;
    std::filesystem::path input;
    std::optional<std::filesystem::path> output;
    std::optional<std::uint32_t> rate;
};
int run(const Options& options);
}
