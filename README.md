# gpusys

A tiny, single-file Windows CLI tool that prints GPU and system statistics in an endless loop, similar to `nvidia-smi`, with a few extras.

Every two seconds, one line is printed until the user interrupts with Ctrl+C:

```text
GPU 9% 11 W 50 C | VRAM 563 MiB (4%) | RAM 4574 MiB (14%) | steamwebhelper.exe 375 MiB (1%)
```

- **GPU:** utilization, power draw in watts, and temperature, from NVIDIA NVML.
- **VRAM:** used video memory in MiB, with the percentage of total.
- **RAM:** used system memory in MiB, with the percentage of total.
- **Process:** the process currently using the most RAM (working set), with its share of total physical RAM.

The tool is built without the C runtime: it uses a custom `_start` entry point, hand-rolled number formatting, and plain `WriteFile` console output. The resulting binary is around 10 KB and depends only on `KERNEL32.dll` and `nvml.dll`.

## Files

- `gpusys.c` : the entire tool.
- `compile_flags.txt` : clang flags, including the no-CRT link options and the NVML include/lib paths.
- `deps\nvml.h`, `lib\nvml.lib` : vendored NVML header and import library (from CUDA v13.5), so the build does not need a CUDA Toolkit installation.

## Build

Requirements:

- 64-bit Windows.
- clang with the lld linker.

```text
clang gpusys.c -o gpusys.exe @compile_flags.txt
```

`nvml.dll` is resolved at runtime from the system path and ships with the NVIDIA driver.

## Limitations

- NVIDIA GPUs only. All GPU data comes from NVML; on AMD or Intel systems `nvmlInit()` fails, the tool prints `Failed to initialize NVML (NVIDIA GPUs only)` and exits with code 1.
- Output is strictly ASCII. Non-ASCII process names are mangled (accepted trade-off for plain `WriteFile` output).
- Process names longer than 40 characters are truncated to 37 characters plus `...` (ellipsis).

## Future plans

- Add AMD and Intel GPU support.
- Accept output interval as an argument.

## License

See [LICENSE](LICENSE).