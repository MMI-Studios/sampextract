#include "extract.hpp"
#include "text_encoding.hpp"
#include <xmp.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <limits>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace samp {
namespace {
namespace fs = std::filesystem;

// Tracker names have no universal encoding. Map bytes to Latin-1 code points
// for valid UTF-8 JSON; retain the decoder's original bytes separately as hex.
template<std::size_t N> std::string name_bytes(const char (&name)[N]) {
    std::size_t size = 0;
    while (size < N && name[size]) ++size;
    return {name, size};
}
std::string hex(const std::string& bytes) {
    std::ostringstream out;
    for (unsigned char c : bytes) out << std::hex << std::setw(2) << std::setfill('0') << unsigned(c);
    return out.str();
}
std::string json(const std::string& text) {
    std::ostringstream out;
    out << '"';
    for (unsigned char c : text) {
        if (c == '"' || c == '\\') out << '\\' << c;
        else if (c < 32) out << "\\u" << std::hex << std::setw(4) << std::setfill('0') << unsigned(c);
        else out << c;
    }
    out << '"';
    return out.str();
}
std::string safe_name(const std::string& text) {
    std::string result;
    for (unsigned char c : text) {
        const bool allowed = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z')
            || (c >= '0' && c <= '9') || c == '-' || c == '_';
        if (allowed) result += static_cast<char>(c);
        else if (result.empty() || result.back() != '_') result += '_';
        if (result.size() == 64) break;
    }
    while (!result.empty() && result.back() == '_') result.pop_back();
    return result.empty() ? "sample" : result;
}
std::string lower(std::string text) {
    for (char& c : text) if (c >= 'A' && c <= 'Z') c = static_cast<char>(c + ('a' - 'A'));
    return text;
}
bool supported_path(const fs::path& path) {
    const auto ext = lower(path.extension().u8string());
    return ext == ".mod" || ext == ".s3m" || ext == ".xm" || ext == ".it" || ext == ".umx";
}

// Read the first serialized music object rather than searching for signatures.
// Giving libxmp a bounded module slice also avoids container-offset assumptions
// in its MOD loader (some tracker-detection seeks use absolute file positions).
std::vector<char> unwrap_umx(const std::vector<char>& bytes) {
    struct Reader {
        const std::vector<char>& bytes;
        std::size_t pos;
        std::size_t end;
        unsigned byte() {
            if (pos >= end) throw std::runtime_error("truncated UMX package");
            return static_cast<unsigned char>(bytes[pos++]);
        }
        void skip(std::size_t n) {
            if (n > end - pos) throw std::runtime_error("invalid UMX object bounds");
            pos += n;
        }
        std::uint32_t word() {
            std::uint32_t value = 0;
            for (int i = 0; i < 4; ++i) value |= byte() << (i * 8);
            return value;
        }
        std::int64_t compact() {
            const unsigned first = byte();
            std::uint64_t value = first & 63;
            bool more = (first & 64) != 0;
            int shift = 6;
            for (int i = 1; more && i < 5; ++i) {
                const unsigned next = byte();
                value |= std::uint64_t(next & (i == 4 ? 31 : 127)) << shift;
                more = (next & 128) != 0;
                if (i == 4 && (next & 0xe0)) throw std::runtime_error("invalid UMX compact index");
                shift += 7;
            }
            return (first & 128) ? -static_cast<std::int64_t>(value) : static_cast<std::int64_t>(value);
        }
    };
    Reader header{bytes, 4, bytes.size()};
    const auto version = header.word() & 65535;
    header.word();
    const auto names = header.word(), name_offset = header.word();
    const auto exports = header.word(), export_offset = header.word();
    if (names == 0 || exports == 0 || name_offset < 36 || name_offset >= bytes.size()
        || export_offset < 36 || export_offset >= bytes.size())
        throw std::runtime_error("invalid UMX tables");
    Reader entry{bytes, export_offset, bytes.size()};
    entry.compact(); entry.compact();
    if (version >= 60) entry.skip(4);
    entry.compact(); entry.skip(4);
    const auto serial_size = entry.compact(), serial_offset = entry.compact();
    if (serial_offset < 0 || serial_size <= 0 || static_cast<std::uint64_t>(serial_offset) >= bytes.size()
        || static_cast<std::uint64_t>(serial_size) > bytes.size() - static_cast<std::size_t>(serial_offset))
        throw std::runtime_error("invalid UMX music object bounds");
    Reader object{bytes, static_cast<std::size_t>(serial_offset), static_cast<std::size_t>(serial_offset + serial_size)};
    if (version < 40) object.skip(8);
    if (version < 60) object.skip(16);
    object.compact();
    const auto type_index = object.compact();
    if (type_index < 0 || static_cast<std::uint64_t>(type_index) >= names)
        throw std::runtime_error("invalid UMX music type index");
    if (version > 61) object.skip(4);
    const auto size = object.compact();
    if (size <= 0 || static_cast<std::uint64_t>(size) > object.end - object.pos)
        throw std::runtime_error("invalid UMX module bounds");
    Reader table{bytes, name_offset, bytes.size()};
    std::string type;
    for (std::int64_t i = 0; i <= type_index; ++i) {
        type.clear();
        if (version >= 64) {
            const auto length = table.byte();
            if (length == 0 || length > 127) throw std::runtime_error("unsupported UMX name encoding");
            for (unsigned j = 0; j < length; ++j) {
                const auto c = table.byte();
                if (j + 1 < length) type += static_cast<char>(c);
                else if (c != 0) throw std::runtime_error("invalid UMX name terminator");
            }
        } else {
            unsigned c;
            while ((c = table.byte()) != 0) {
                if (type.size() >= 255) throw std::runtime_error("invalid UMX name length");
                type += static_cast<char>(c);
            }
        }
        table.skip(4);
    }
    type = lower(type);
    if (type != "it" && type != "s3m" && type != "xm" && type != "mod")
        throw std::runtime_error("UMX music object is not a supported tracker module");
    return {bytes.begin() + static_cast<std::ptrdiff_t>(object.pos),
        bytes.begin() + static_cast<std::ptrdiff_t>(object.pos + static_cast<std::size_t>(size))};
}

class Module {
    xmp_context context_ = nullptr;
public:
    xmp_module* data = nullptr;
    bool umx = false;
    explicit Module(const fs::path& path) {
        std::ifstream file(path, std::ios::binary | std::ios::ate);
        if (!file) throw std::runtime_error("cannot open input");
        auto size = file.tellg();
        // Bound memory usage and the decoder's signed-long input size.
        if (size <= 0 || size > 256LL * 1024 * 1024)
            throw std::runtime_error("input must contain 1 byte to 256 MiB");
        std::vector<char> bytes(static_cast<std::size_t>(size));
        file.seekg(0);
        if (!file.read(bytes.data(), static_cast<std::streamsize>(bytes.size())))
            throw std::runtime_error("cannot read input");
        umx = bytes.size() >= 4 && std::memcmp(bytes.data(), "\xc1\x83\x2a\x9e", 4) == 0;
        if (umx) bytes = unwrap_umx(bytes);
        context_ = xmp_create_context();
        if (!context_) throw std::runtime_error("cannot allocate decoder context");
        const int error = xmp_load_module_from_memory(context_, bytes.data(), static_cast<long>(bytes.size()));
        if (error != 0) {
            xmp_free_context(context_);
            context_ = nullptr;
            throw std::runtime_error("decoder could not load module (libxmp error " + std::to_string(error) + ")");
        }
        xmp_module_info info{};
        xmp_get_module_info(context_, &info);
        data = info.mod;
    }
    ~Module() { if (context_) { xmp_release_module(context_); xmp_free_context(context_); } }
    Module(const Module&) = delete;
    Module& operator=(const Module&) = delete;
};

struct Reference {
    int instrument;
    int subinstrument;
    const xmp_subinstrument* tuning;
};
std::vector<Reference> references(const xmp_module& module, int sample) {
    std::vector<Reference> result;
    for (int i = 0; i < module.ins; ++i)
        for (int j = 0; j < module.xxi[i].nsm; ++j)
            if (module.xxi[i].sub[j].sid == sample)
                result.push_back({i + 1, j + 1, &module.xxi[i].sub[j]});
    return result;
}
std::uint32_t playback_rate(const std::vector<Reference>& refs, const Options& options) {
    if (options.rate) return *options.rate;
    if (refs.empty()) return 8363;
    const auto& tuning = *refs.front().tuning;
    const double rate = 8363.0 * std::exp2((tuning.xpo + tuning.fin / 128.0) / 12.0);
    if (!std::isfinite(rate) || rate < 1 || rate > 384000)
        throw std::runtime_error("derived playback rate is outside 1..384000 Hz; use --rate");
    return static_cast<std::uint32_t>(std::llround(rate));
}
std::string status(const xmp_sample& sample) {
    if (sample.flg & XMP_SAMPLE_SYNTH) return "unsupported_synth";
    if (sample.len <= 0) return "empty";
    if (!sample.data) return "missing_data";
    return "exported";
}
bool has_loop(const xmp_sample& sample) {
    return (sample.flg & XMP_SAMPLE_LOOP) && sample.lps >= 0
        && sample.lpe > sample.lps && sample.lpe <= sample.len;
}
void u16(std::ostream& out, std::uint16_t value) {
    out.put(static_cast<char>(value & 255)); out.put(static_cast<char>(value >> 8));
}
void u32(std::ostream& out, std::uint32_t value) {
    u16(out, static_cast<std::uint16_t>(value & 65535));
    u16(out, static_cast<std::uint16_t>(value >> 16));
}
void write_wav(const fs::path& path, const xmp_sample& sample, std::uint32_t rate) {
    const auto bits = static_cast<std::uint16_t>((sample.flg & XMP_SAMPLE_16BIT) ? 16 : 8);
    const auto channels = static_cast<std::uint16_t>((sample.flg & XMP_SAMPLE_STEREO) ? 2 : 1);
    const std::uint64_t size64 = static_cast<std::uint64_t>(sample.len) * channels * (bits / 8);
    const bool loop = has_loop(sample);
    if (size64 > std::numeric_limits<std::uint32_t>::max() - 128)
        throw std::runtime_error("sample is too large for RIFF WAV");
    const auto size = static_cast<std::uint32_t>(size64);
    std::ofstream out(path, std::ios::binary);
    out.exceptions(std::ios::badbit | std::ios::failbit);
    out.write("RIFF", 4); u32(out, 36 + size + (size & 1) + (loop ? 68 : 0));
    out.write("WAVEfmt ", 8); u32(out, 16); u16(out, 1); u16(out, channels);
    u32(out, rate); u32(out, rate * channels * (bits / 8));
    u16(out, static_cast<std::uint16_t>(channels * (bits / 8))); u16(out, bits);
    out.write("data", 4); u32(out, size);
    // libxmp returns signed PCM, native-endian 16-bit, and interleaved stereo.
    // WAV requires unsigned 8-bit PCM and little-endian 16-bit PCM.
    std::vector<char> pcm(size);
    if (bits == 8) {
        for (std::size_t i = 0; i < size; ++i) pcm[i] = static_cast<char>(sample.data[i] ^ 0x80);
    } else {
        for (std::size_t i = 0; i < size; i += 2) {
            std::uint16_t value;
            std::memcpy(&value, sample.data + i, 2);
            pcm[i] = static_cast<char>(value & 255);
            pcm[i + 1] = static_cast<char>(value >> 8);
        }
    }
    out.write(pcm.data(), static_cast<std::streamsize>(pcm.size()));
    if (size & 1) out.put(0);
    if (loop) {
        out.write("smpl", 4); u32(out, 60);
        u32(out, 0); u32(out, 0); u32(out, static_cast<std::uint32_t>(std::llround(1e9 / rate)));
        u32(out, 60); u32(out, 0); u32(out, 0); u32(out, 0); u32(out, 1); u32(out, 0);
        u32(out, 0);
        u32(out, (sample.flg & XMP_SAMPLE_LOOP_BIDIR) ? 1 : (sample.flg & XMP_SAMPLE_LOOP_REVERSE) ? 2 : 0);
        u32(out, static_cast<std::uint32_t>(sample.lps));
        u32(out, static_cast<std::uint32_t>(sample.lpe - 1)); // WAV loop end is inclusive.
        u32(out, 0); u32(out, 0);
    }
    out.close();
}

// Reserve a new directory exclusively. Failed exports remove only files this
// operation created; never remove an existing user directory or its contents.
class Output {
    fs::path path_;
    std::vector<fs::path> files_;
    bool committed_ = false;
public:
    explicit Output(fs::path path) : path_(std::move(path)) {
        if (!path_.parent_path().empty()) fs::create_directories(path_.parent_path());
        if (!fs::create_directory(path_)) throw std::runtime_error("output already exists: " + path_.u8string());
    }
    fs::path file(const std::string& name) {
        files_.push_back(path_ / fs::u8path(name));
        return files_.back();
    }
    void commit() { committed_ = true; }
    ~Output() {
        if (!committed_) {
            std::error_code ignored;
            for (const auto& file : files_) fs::remove(file, ignored);
            fs::remove(path_, ignored);
        }
    }
};

int extract(const Module& loaded, const fs::path& input, const fs::path& destination, const Options& options) {
    const auto& module = *loaded.data;
    Output output(destination);
    const auto source_bytes = input.u8string();
    const bool source_is_utf8 = valid_utf8(source_bytes);
    std::ostringstream manifest;
    manifest << "{\n  \"schema_version\": 1,\n  \"source\": " << json(source_is_utf8 ? source_bytes : latin1(source_bytes))
        << ",\n  \"source_bytes_hex\": " << json(hex(source_bytes))
        << ",\n  \"source_encoding\": " << json(source_is_utf8 ? "UTF-8" : "Latin-1 fallback")
        << ",\n  \"title\": " << json(latin1(name_bytes(module.name)))
        << ",\n  \"module_type\": " << json(latin1(name_bytes(module.type)))
        << ",\n  \"container\": " << (loaded.umx ? "\"UMX\"" : "null")
        << ",\n  \"decoder\": " << json(std::string("libxmp ") + xmp_version)
        << ",\n  \"name_encoding\": \"decoder bytes interpreted as Latin-1; name_bytes_hex preserves decoder bytes\""
        << ",\n  \"rate_policy\": \"override or 8363 * 2^((transpose + finetune/128)/12), first instrument reference; 8363 if unreferenced; no resampling\""
        << ",\n  \"loop_end_convention\": \"exclusive frames\""
        << ",\n  \"limitations\": [\"Tuning is reconstructed and may be approximate\", "
           "\"Sustain-loop positions are unavailable through libxmp public API\", "
           "\"UMX decoding uses the first music export; WAV/MP2 payloads are unsupported\"]"
        << ",\n  \"samples\": [\n";
    int count = 0;
    for (int i = 0; i < module.smp; ++i) {
        const auto& sample = module.xxs[i];
        const auto refs = references(module, i);
        const auto state = status(sample);
        auto name = name_bytes(sample.name);
        const bool instrument_name = name.empty() && !refs.empty();
        if (instrument_name) name = name_bytes(module.xxi[refs.front().instrument - 1].name);
        std::string filename;
        std::uint32_t rate = 0;
        if (state == "exported") {
            rate = playback_rate(refs, options);
            std::ostringstream numbered;
            numbered << std::setw(3) << std::setfill('0') << i + 1 << '_' << safe_name(name) << ".wav";
            filename = numbered.str();
            write_wav(output.file(filename), sample, rate);
            ++count;
        } else if (state != "empty") {
            std::cerr << input.u8string() << ": sample " << i + 1 << " skipped (" << state << ")\n";
        }
        if (i) manifest << ",\n";
        manifest << "    {\"index\": " << i + 1 << ", \"name\": " << json(latin1(name))
            << ", \"name_source\": " << json(instrument_name ? "instrument" : "sample")
            << ", \"name_bytes_hex\": " << json(hex(name)) << ", \"status\": " << json(state)
            << ", \"file\": " << (filename.empty() ? "null" : json(filename))
            << ", \"frames\": " << sample.len
            << ", \"bits\": " << ((sample.flg & XMP_SAMPLE_16BIT) ? 16 : 8)
            << ", \"channels\": " << ((sample.flg & XMP_SAMPLE_STEREO) ? 2 : 1)
            << ", \"wav_rate_hz\": " << (rate ? std::to_string(rate) : "null")
            << ", \"rate_source\": " << json(options.rate ? "override" : refs.empty() ? "fallback" : "first_instrument_reference")
            << ", \"decoder_flags\": " << sample.flg
            << ", \"loop\": {\"enabled\": " << (has_loop(sample) ? "true" : "false")
            << ", \"start\": " << sample.lps << ", \"end\": " << sample.lpe
            << ", \"bidirectional\": " << ((sample.flg & XMP_SAMPLE_LOOP_BIDIR) ? "true" : "false")
            << ", \"reverse\": " << ((sample.flg & XMP_SAMPLE_LOOP_REVERSE) ? "true" : "false")
            << ", \"play_full_first\": " << ((sample.flg & XMP_SAMPLE_LOOP_FULL) ? "true" : "false") << '}'
            << ", \"sustain_loop\": {\"enabled\": " << ((sample.flg & XMP_SAMPLE_SLOOP) ? "true" : "false")
            << ", \"bidirectional\": " << ((sample.flg & XMP_SAMPLE_SLOOP_BIDIR) ? "true" : "false")
            << ", \"start\": null, \"end\": null}, \"instrument_references\": [";
        for (std::size_t j = 0; j < refs.size(); ++j) {
            const auto& ref = refs[j];
            if (j) manifest << ", ";
            manifest << "{\"instrument\": " << ref.instrument << ", \"subinstrument\": " << ref.subinstrument
                << ", \"instrument_name\": " << json(latin1(name_bytes(module.xxi[ref.instrument - 1].name)))
                << ", \"transpose_semitones\": " << ref.tuning->xpo
                << ", \"finetune_128ths\": " << ref.tuning->fin
                << ", \"volume\": " << ref.tuning->vol << ", \"pan\": " << ref.tuning->pan << '}';
        }
        manifest << "]}";
    }
    manifest << "\n  ],\n  \"exported_samples\": " << count << "\n}\n";
    std::ofstream out(output.file("manifest.json"), std::ios::binary);
    out.exceptions(std::ios::badbit | std::ios::failbit);
    out << manifest.str(); out.close();
    output.commit();
    std::cout << input.u8string() << ": extracted " << count << " samples -> " << destination.u8string() << '\n';
    return count;
}
void list(const Module& loaded, const fs::path& input) {
    const auto& module = *loaded.data;
    std::cout << input.u8string() << " | " << json(latin1(name_bytes(module.name))) << " | "
        << json(latin1(name_bytes(module.type))) << (loaded.umx ? " | UMX" : "") << '\n';
    std::cout << "Index\tFrames\tBits\tChannels\tLoop [start,end)\tState\tName\n";
    for (int i = 0; i < module.smp; ++i) {
        const auto& sample = module.xxs[i];
        auto name = name_bytes(sample.name);
        const auto refs = references(module, i);
        if (name.empty() && !refs.empty()) name = name_bytes(module.xxi[refs.front().instrument - 1].name);
        std::cout << i + 1 << '\t' << sample.len << '\t' << ((sample.flg & XMP_SAMPLE_16BIT) ? 16 : 8)
            << '\t' << ((sample.flg & XMP_SAMPLE_STEREO) ? 2 : 1) << '\t';
        if (has_loop(sample)) std::cout << '[' << sample.lps << ',' << sample.lpe << ')';
        else std::cout << '-';
        std::cout << '\t' << (status(sample) == "exported" ? "PCM" : status(sample))
            << '\t' << json(latin1(name)) << '\n';
    }
}
}

int run(const Options& options) {
    const bool directory = fs::is_directory(options.input);
    std::vector<fs::path> inputs;
    if (directory) {
        auto collect = [&](const auto& entry) {
            if (entry.is_regular_file() && supported_path(entry.path())) inputs.push_back(entry.path());
        };
        if (options.recursive) for (const auto& entry : fs::recursive_directory_iterator(options.input)) collect(entry);
        else for (const auto& entry : fs::directory_iterator(options.input)) collect(entry);
        std::sort(inputs.begin(), inputs.end());
    } else {
        if (!fs::is_regular_file(options.input)) throw std::runtime_error("input is not a file or directory");
        inputs.push_back(options.input); // Explicit files are detected by content, regardless of extension.
    }
    if (inputs.empty()) throw std::runtime_error("no supported module files found");
    const auto root = options.output.value_or(directory
        ? options.input / "samples"
        : options.input.parent_path() / fs::u8path(options.input.filename().u8string() + ".samples"));
    int failed = 0, completed = 0, samples = 0;
    for (const auto& input : inputs) {
        try {
            Module module(input);
            if (options.list) list(module, input);
            else {
                const auto relative = directory ? input.lexically_relative(options.input) : fs::path{};
                const auto destination = directory
                    ? root / relative.parent_path() / fs::u8path(relative.filename().u8string() + ".samples") : root;
                samples += extract(module, input, destination, options);
            }
            ++completed;
        } catch (const std::exception& e) {
            std::cerr << input.u8string() << ": " << e.what() << '\n';
            ++failed;
        }
    }
    std::cout << "Processed " << completed << " file(s), " << failed << " failed";
    if (!options.list) std::cout << ", " << samples << " sample(s) exported";
    std::cout << ".\n";
    return failed ? 1 : 0;
}
}
