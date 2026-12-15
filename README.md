# SampExtract

![Static Badge](https://img.shields.io/badge/Version-0.1.0-orange)

A command-line tool that extracts embedded samples from MOD, S3M, XM, IT,
and tracker music in Unreal UMX files. Built with C++17 and libxmp.

## Usage

```powershell
sampextract extract song.it
sampextract extract music.umx --output ./samples
sampextract extract ./music --recursive --output ./extracted
sampextract list song.xm
sampextract extract song.mod --rate 8287
```

Every nonempty PCM sample is exported, even if the song never plays it.
There is no normalization, resampling, mixing, or instrument-envelope rendering.
Original sample numbers prefix safe filenames, such as `003_Deep_Bass.wav`.
Samples with identical names or audio remain separate.

For a single file, the default output is `<filename>.samples` alongside the
input, for example `song.it.samples`. `--output` replaces that destination.
For a directory, the default output root is `<input>/samples`; each source gets
its own `<filename>.samples` folder, retaining subdirectory structure. Keeping
the original extension avoids collisions between `song.it` and `song.mod`.
Directory scans match the five extensions case-insensitively. Explicit file
inputs are detected by content, regardless of extension.

Existing destination folders are refused, so rerunning cannot overwrite exports.
Ordinary write failures remove files created during that failed export. Batch
processing continues after a failed file and reports a summary. Exit codes are
`0` for success, `1` for input/extraction failures, and `2` for invalid arguments.
Empty slots are recorded in the manifest but produce no WAV. Unsupported synth
patches and missing sample data are reported as skipped, with warnings.

## Audio and metadata

WAV files preserve the decoded 8-bit or 16-bit PCM and mono/stereo channel count.
Signed tracker 8-bit samples are converted to WAV's unsigned representation;
16-bit PCM is written little-endian, with stereo interleaved. Normal forward,
reverse, and ping-pong loops are included in WAV `smpl` chunks.

Each output directory contains `manifest.json` with source, module title/type,
UMX container detection, decoder version, sample names, lengths, loop flags,
instrument references, transpose, finetune, volume, and pan. Sample indices are
one-based; frame positions are zero-based. Manifest loop ends are exclusive;
WAV loop ends are inclusive. Tracker name bytes are interpreted as Latin-1 for
display, with the decoder's name bytes also recorded in hexadecimal.

Source paths retain valid UTF-8 text. On POSIX, paths containing other byte
sequences use a Latin-1 fallback for display so the manifest remains valid UTF-8.
`source_encoding` identifies the interpretation, and `source_bytes_hex` preserves
the original path bytes (UTF-8 on Windows, native filename bytes on POSIX).

The default WAV rate is rounded from
`8363 * 2^((transpose + finetune / 128) / 12)`, using the first instrument reference.
An unreferenced sample falls back to 8363 Hz. This provides a consistent reference
pitch; it is not a claim about the original recording rate. Libxmp quantizes
some format-specific tuning into transpose/finetune, so the reconstructed rate
may differ slightly from an original C-speed. Classic Amiga MOD playback may
instead warrant `--rate 8287`. All exposed instrument tuning references are
retained in the manifest. `--rate` changes only the WAV playback-rate header;
it never resamples the audio.

Current limits:

- IT sustain-loop flags are recorded, but sustain-loop positions are unavailable
  through libxmp's public API and are represented as `null`. They are not written
  to WAV. The MOD full-sample-first loop flag is recorded only in the manifest.
- UMX support parses the first music export and decodes its bounded payload. Packages containing multiple
  distinct music objects are not fully enumerated. WAV/MP2 UMX payloads are not
  tracker modules and are unsupported.
- S3M FM/synth instruments are not PCM samples and cannot be exported as WAV.
- Decoding follows libxmp's interpretation, including its handling of malformed
  files; this is not a byte-for-byte archival unpacker. Compressed IT and delta
  encoded XM samples are decoded to PCM.
- Inputs are limited to 256 MiB. Archive depacking and ProWizard packed-format
  conversion are disabled. Instruments, key maps, and envelopes are not exported
  as playable sampler presets.

## Build

Requires CMake 3.24+, a C++17 compiler, and Python 3.8+ for tests. The first
configuration downloads libxmp 4.7.3 at a pinned commit and verifies its SHA-256.
Python is not needed to run SampExtract. Use `-DBUILD_TESTING=OFF` to build without it.

On Windows, install Visual Studio 2022 or newer / Build Tools with **Desktop
development with C++** and CMake tools. From PowerShell:

```powershell
./scripts/build.ps1
./build-ninja/sampextract.exe --help
```

Or from a Visual Studio developer shell, Linux, or macOS:

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release --parallel
ctest --test-dir build -C Release --output-on-failure
```

The executable is `build/sampextract` for single-configuration generators or
`build/Release/sampextract.exe` with the Visual Studio generator. To use a local
libxmp source checkout offline, configure with
`-DFETCHCONTENT_SOURCE_DIR_LIBXMP=/absolute/path/to/libxmp` (use the pinned version).
Alternatively, use `-DSAMPEXTRACT_LIBXMP_ARCHIVE=/path/to/archive.tar.gz` with
the archive from the pinned URL in `CMakeLists.txt`. This path still verifies
the archive hash. The Windows build script accepts `-LibxmpArchive` for the same
purpose, including environments where Windows TLS credentials prevent CMake
from downloading directly.

Generated test fixtures cover the five input formats, PCM fidelity, compressed
IT, stereo 16-bit data, XM delta decoding, WAV loops/padding, tuning, Unicode
paths, empty slots, batch failures, and overwrite protection. No commercial
music files are bundled. CI is configured for Windows, Linux, and macOS.

See [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md) for decoder licensing.
