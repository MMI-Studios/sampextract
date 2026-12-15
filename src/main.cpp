#include "extract.hpp"

#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
void help() {
    std::cout << "SampExtract " SAMPEXTRACT_VERSION " - extract tracker samples as WAV\n\n"
        "Usage: sampextract <extract|list> <file|directory> [options]\n\n"
        "Formats: MOD, S3M, XM, IT, and tracker music inside Unreal UMX\n\n"
        "Options:\n"
        "  -o, --output DIR    Output folder (extract only)\n"
        "  -r, --recursive     Scan subdirectories\n"
        "      --rate HZ       Set WAV playback rate without resampling (1..384000)\n"
        "  -h, --help          Show this help\n"
        "      --version       Show version\n\n"
        "Exports every nonempty PCM sample, including unused samples.\n"
        "Output folders must not already exist. Exit codes: 0 success,\n"
        "1 extraction/input failure, 2 invalid command line.\n";
}
int cli(const std::vector<std::string>& args) {
    if (args.empty() || (args.size() == 1 && (args[0] == "--help" || args[0] == "-h"))) {
        help();
        return 0;
    }
    if (args.size() == 1 && args[0] == "--version") {
        std::cout << "SampExtract " SAMPEXTRACT_VERSION "\n";
        return 0;
    }
    samp::Options options;
    try {
        if (args[0] != "extract" && args[0] != "list")
            throw std::runtime_error("expected 'extract' or 'list'");
        options.list = args[0] == "list";
        bool positional = false;
        for (std::size_t i = 1; i < args.size(); ++i) {
            const auto& arg = args[i];
            if (!positional && arg == "--") { positional = true; continue; }
            if (!positional && (arg == "--help" || arg == "-h")) { help(); return 0; }
            if (!positional && (arg == "--recursive" || arg == "-r")) {
                options.recursive = true;
            } else if (!positional && (arg == "--output" || arg == "-o")) {
                if (++i == args.size()) throw std::runtime_error("--output requires a directory");
                if (options.output) throw std::runtime_error("--output specified twice");
                options.output = std::filesystem::u8path(args[i]);
            } else if (!positional && arg == "--rate") {
                if (++i == args.size()) throw std::runtime_error("--rate requires a number");
                const auto& value = args[i];
                if (options.rate || value.empty() || value.find_first_not_of("0123456789") != std::string::npos
                    || value.size() > 6)
                    throw std::runtime_error("--rate requires one integer from 1 to 384000");
                auto rate = std::stoul(value);
                if (rate < 1 || rate > 384000) throw std::runtime_error("--rate must be 1..384000");
                options.rate = static_cast<std::uint32_t>(rate);
            } else if (!positional && !arg.empty() && arg[0] == '-') {
                throw std::runtime_error("unknown option: " + arg);
            } else {
                if (!options.input.empty()) throw std::runtime_error("expected a single input file or directory");
                options.input = std::filesystem::u8path(arg);
            }
        }
        if (options.input.empty()) throw std::runtime_error("an input file or directory is required");
        if (options.list && (options.output || options.rate))
            throw std::runtime_error("--output and --rate apply only to extract");
    } catch (const std::exception& e) {
        std::cerr << "sampextract: " << e.what() << "\nUse --help for usage.\n";
        return 2;
    }
    try { return samp::run(options); }
    catch (const std::exception& e) {
        std::cerr << "sampextract: " << e.what() << '\n';
        return 1;
    }
}
}

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
int wmain(int argc, wchar_t** argv) {
    SetConsoleOutputCP(CP_UTF8);
    std::vector<std::string> args;
    for (int i = 1; i < argc; ++i) {
        const int size = WideCharToMultiByte(CP_UTF8, 0, argv[i], -1, nullptr, 0, nullptr, nullptr);
        std::string value(static_cast<std::size_t>(size), '\0');
        WideCharToMultiByte(CP_UTF8, 0, argv[i], -1, value.data(), size, nullptr, nullptr);
        value.pop_back();
        args.push_back(std::move(value));
    }
    return cli(args);
}
#else
int main(int argc, char** argv) { return cli({argv + 1, argv + argc}); }
#endif
