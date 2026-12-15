# Changelog

Notable changes to SampExtract are documented here, starting with version 0.1.0.

## [0.1.0] - 2026-12-15

Initial release.

### Added

- `extract` command to export embedded PCM samples from MOD, S3M, XM, IT, and tracker music in Unreal UMX files as WAV.
- Extraction of every nonempty PCM sample, including samples unused by the song.
- Preservation of decoded 8-bit and 16-bit audio, mono/stereo channels, and normal forward, reverse, and ping-pong loops.
- Decoding of compressed IT samples and delta-encoded XM samples.
- `list` command to inspect sample names, lengths, bit depths, channels, and loop positions.
- Recursive batch extraction with separate output folders, preserved directory structure, and per-file error reporting.
- Safe, numbered sample filenames and protection against overwriting existing output folders.
- JSON manifests containing source information, sample metadata, loop flags, and instrument tuning references.
- Tuning-derived WAV playback rates and a `--rate` override without resampling.
- Unicode file-path support on Windows.
- CMake build configuration with a pinned, hash-verified libxmp dependency and offline archive support.
- Windows PowerShell build script, generated integration-test fixtures, and CI configuration for Windows, Linux, and macOS.

### Fixed

- Resolved relative `-LibxmpArchive` paths against the caller's working directory before the Windows build script changes directories.
- Kept JSON manifests valid UTF-8 when POSIX source filenames contain non-UTF-8 bytes, using a Latin-1 display fallback and preserving original path bytes in `source_bytes_hex`.
- Fixed the filename regression test on filesystems that reject non-UTF-8 names, including macOS, by skipping only when fixture creation reports an illegal byte sequence.

### Security

- Restricted the CI workflow token to read-only repository contents and disable persisted checkout credentials.

### Known limitations

- Reconstructed playback rates may differ slightly from original tracker tuning.
- IT sustain-loop positions are unavailable through libxmp's public API and are not exported to WAV.
- UMX extraction reads the first music export; multiple distinct music objects and WAV/MP2 payloads are unsupported.
- S3M FM/synth instruments cannot be exported as PCM samples.
- Input files are limited to 256 MiB. Archive depacking, ProWizard packed-format conversion, and playable sampler-preset export are unsupported.
