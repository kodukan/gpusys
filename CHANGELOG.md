# Changelog

All notable changes to this project are documented in this file. Versions follow an internal `0.1.0.N` scheme; the entire history was developed on 2026-12-10.

## 0.1.0.10

- Project renamed from `system_stats` to `gpusys`: folder `system_stats` -> `gpusys`, `main.c` -> `gpusys.c`.
- Internal `notes.md` converted to a public-facing `README.md`; the development log moved here.
- Added `.gitignore` (excludes build output and test artifacts) and MIT `LICENSE`.

## 0.1.0.9

- Over-length top-process names now truncate to 37 chars + `...` (40 total) instead of silently cutting at 39 chars. `TopProcess.Name` grew to 41 bytes (40 chars + NUL); when the source name is longer than the buffer, the last three copied chars are overwritten with `...` so the ellipsis is visible.
- Rationale: explicit boundaries over open-ended input. NTFS exe names can reach 255 chars and malware favors long random names, so the cap bounds line width and the visible ellipsis avoids silent truncation.
- Verified: clean build plus a standalone unit test covering short/empty/exactly-40/41/100-char names.

## 0.1.0.8

- Binary renamed to `gpusys.exe` (was `main.exe`).
- NVML init failure message now says `Failed to initialize NVML (NVIDIA GPUs only)` so AMD/Intel users get an immediate explanation.

## 0.1.0.7

- Top-process name capped at 39 chars (`TopProcess.Name[40]`, copy loop bounded by `sizeof`) to keep lines short even for oddly long exe names; silent truncation (replaced by the ellipsis in 0.1.0.9).
- Documented the NVIDIA-only limitation in the README predecessor.

## 0.1.0.6

- `AppendUnsigned64` renamed to `AppendUInt64` (clarity). Pure rename, no behavior change.

## 0.1.0.5

- Top-process segment shows its share of total physical RAM (`llama-server.exe 28142 MiB (87%)`; parentheses around MiB dropped).
- `Ram.TotalBytes` initialized to 0 so the percentage division is safe if the RAM read fails.

## 0.1.0.4

- GPU usage, power, and temperature combined into one space-separated segment: `GPU 35% 62 W 59 C | VRAM ... | RAM ... | <top process>`. Line length excluding process name dropped to 76-77 chars.

## 0.1.0.3

- Output tightened (target ~90-100 chars excluding process name): spaces before `%` removed; power rounded to whole watts; `Top:` label dropped (process name follows the last ` | ` directly); top-process working set switched from GiB to MiB. `AppendFixedPoint1` removed as a result.

## 0.1.0.2

- NVML vendored into `deps\nvml.h` + `lib\nvml.lib` (copied from CUDA v13.5); the build no longer needs a CUDA Toolkit installation.
- Output format: timestamp removed; VRAM shown as `VRAM <used> MiB (<pct>%)`; system RAM as `RAM <used> MiB (<pct> %)`.
- Temperature unit tried with `°` (UTF-8 + `SetConsoleOutputCP(CP_UTF8)`), then reverted to plain `C` to keep output strictly ASCII.

## 0.1.0.1

- Initial version, created by duplicating `win_no_std_template` (no-CRT, `_start` entry, clang).
- GPU stats via NVML (utilization, VRAM, power, temperature via `nvmlDeviceGetTemperatureV`); system RAM via `GlobalMemoryStatusEx`; top-RAM process via toolhelp snapshot + `GetProcessMemoryInfo` (skip unopenable processes); hardcoded 2-second loop until Ctrl+C; hand-rolled number formatting (no CRT).
- ASCII-only output via plain `WriteFile` (no wide/UTF-8 branching, `A`-flavored process enumeration; non-ASCII process names mangled - accepted).
- All-or-nothing GPU query per cycle; init failure prints an error and exits. No Ctrl+C handler (default termination accepted).
- Verified: clean build with `-Wall -Wextra`; `dumpbin /dependents` shows only KERNEL32.dll + nvml.dll.