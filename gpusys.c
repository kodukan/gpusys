#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <tlhelp32.h>
#include <psapi.h>
#include <nvml.h>

// Write bytes to stdout. All content is ASCII, so a plain WriteFile works for
// real consoles, pipes, and files alike: every console output code page maps
// ASCII bytes identically, and the console driver translates \n to CRLF.
// (No WriteConsoleW branching needed - this project is ASCII-only.)
static void WriteStdout(const char* Text, DWORD CharCount)
{
    HANDLE hStdout = GetStdHandle(STD_OUTPUT_HANDLE);

    if (hStdout == NULL || hStdout == INVALID_HANDLE_VALUE)
    {
        return;
    }

    DWORD BytesWritten = 0;
    WriteFile(hStdout, Text, CharCount, &BytesWritten, NULL);
}

// WriteStdout for NUL-terminated literals; lstrlenA (kernel32) spares us
// from counting characters by hand.
static void WriteStdoutLiteral(const char* Text)
{
    WriteStdout(Text, (DWORD)lstrlenA(Text));
}

// ---- Number formatting (no CRT, so no printf family) ----

// Append Value as decimal digits at Buffer[*Length], then advance *Length.
static void AppendUInt64(char* Buffer, int* Length, unsigned long long Value)
{
    char Digits[20];
    int DigitCount = 0;

    if (Value == 0)
    {
        Buffer[(*Length)++] = '0';
        return;
    }

    while (Value != 0)
    {
        Digits[DigitCount++] = (char)('0' + (Value % 10));
        Value /= 10;
    }

    while (DigitCount != 0)
    {
        Buffer[(*Length)++] = Digits[--DigitCount];
    }
}

// Append a NUL-terminated string at Buffer[*Length].
static void AppendString(char* Buffer, int* Length, const char* Text)
{
    while (*Text != '\0')
    {
        Buffer[(*Length)++] = *Text++;
    }
}

// ---- Stats collection ----

typedef struct
{
    unsigned int UsagePercent;
    unsigned long long MemoryUsedBytes;
    unsigned long long MemoryTotalBytes;
    unsigned int PowerMilliWatts;
    int TemperatureCelsius;
} GpuStats;

typedef struct
{
    unsigned long long TotalBytes;
    unsigned long long UsedBytes;
    unsigned long long Percent;
} SystemRamStats;

typedef struct
{
    // 40 characters + NUL. Names longer than 40 chars are truncated to 37
    // chars plus "..." (still 40 total). The cap bounds the line width no
    // matter what runs on the system (exe names can be up to 255 chars on
    // NTFS, and malware favors long random names), and the visible ellipsis
    // keeps truncation honest rather than silent.
    char Name[41];
    unsigned long long WorkingSetBytes;
} TopProcess;

static BOOL ReadGpuStats(nvmlDevice_t Device, GpuStats* Stats)
{
    nvmlUtilization_t Utilization;
    nvmlMemory_v2_t Memory;
    nvmlTemperature_t Temperature;
    unsigned int PowerMilliWatts;

    if (nvmlDeviceGetUtilizationRates(Device, &Utilization) != NVML_SUCCESS)
    {
        return FALSE;
    }
    Stats->UsagePercent = Utilization.gpu;

    Memory.version = nvmlMemory_v2;
    if (nvmlDeviceGetMemoryInfo_v2(Device, &Memory) != NVML_SUCCESS)
    {
        return FALSE;
    }
    Stats->MemoryUsedBytes = Memory.used;
    Stats->MemoryTotalBytes = Memory.total;

    if (nvmlDeviceGetPowerUsage(Device, &PowerMilliWatts) != NVML_SUCCESS)
    {
        return FALSE;
    }
    Stats->PowerMilliWatts = PowerMilliWatts;

    Temperature.version = nvmlTemperature_v1;
    Temperature.sensorType = NVML_TEMPERATURE_GPU;
    if (nvmlDeviceGetTemperatureV(Device, &Temperature) != NVML_SUCCESS)
    {
        return FALSE;
    }
    Stats->TemperatureCelsius = Temperature.temperature;

    return TRUE;
}

static BOOL ReadSystemRamStats(SystemRamStats* Stats)
{
    MEMORYSTATUSEX MemoryStatus;

    MemoryStatus.dwLength = sizeof(MemoryStatus);

    if (!GlobalMemoryStatusEx(&MemoryStatus))
    {
        return FALSE;
    }

    Stats->TotalBytes = MemoryStatus.ullTotalPhys;
    Stats->UsedBytes = MemoryStatus.ullTotalPhys - MemoryStatus.ullAvailPhys;
    Stats->Percent = (Stats->TotalBytes != 0) ? Stats->UsedBytes * 100 / Stats->TotalBytes : 0;

    return TRUE;
}

// Finds the process with the largest working set. Processes that cannot be
// opened (protected system processes) are skipped.
static BOOL ReadTopProcess(TopProcess* Top)
{
    HANDLE hSnapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    PROCESSENTRY32 Entry;

    if (hSnapshot == INVALID_HANDLE_VALUE)
    {
        return FALSE;
    }

    Entry.dwSize = sizeof(Entry);

    if (!Process32First(hSnapshot, &Entry))
    {
        CloseHandle(hSnapshot);
        return FALSE;
    }

    for (;;)
    {
        HANDLE hProcess = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, Entry.th32ProcessID);

        if (hProcess != NULL)
        {
            PROCESS_MEMORY_COUNTERS MemoryCounters;

            if (GetProcessMemoryInfo(hProcess, &MemoryCounters, sizeof(MemoryCounters)) &&
                MemoryCounters.WorkingSetSize > Top->WorkingSetBytes)
            {
                Top->WorkingSetBytes = MemoryCounters.WorkingSetSize;

                int i = 0;
                while (Entry.szExeFile[i] != '\0' && i < (int)sizeof(Top->Name) - 1)
                {
                    Top->Name[i] = Entry.szExeFile[i];
                    ++i;
                }
                Top->Name[i] = '\0';

                if (Entry.szExeFile[i] != '\0')
                {
                    // Name was longer than the buffer: replace the last three
                    // copied chars with "..." so the ellipsis is visible.
                    Top->Name[i - 3] = '.';
                    Top->Name[i - 2] = '.';
                    Top->Name[i - 1] = '.';
                }
            }

            CloseHandle(hProcess);
        }

        if (!Process32Next(hSnapshot, &Entry))
        {
            break;
        }
    }

    CloseHandle(hSnapshot);
    return TRUE;
}

// ---- Output ----

// Builds one cycle's line into a stack buffer (worst case ~150 chars with the
// capped process name, well under the 1024 capacity) and writes it with a
// single WriteStdout call.
static void PrintStatsLine(nvmlDevice_t Device)
{
    GpuStats Gpu;
    SystemRamStats Ram;
    TopProcess Top;
    char Line[1024];
    int Length = 0;

    Top.Name[0] = '\0';
    Top.WorkingSetBytes = 0;
    Ram.TotalBytes = 0; // Defined even if the RAM read fails; the top-process percentage divides by it.

    if (ReadGpuStats(Device, &Gpu))
    {
        AppendString(Line, &Length, "GPU ");
        AppendUInt64(Line, &Length, Gpu.UsagePercent);
        AppendString(Line, &Length, "% ");
        // Round milliwatts to whole watts.
        AppendUInt64(Line, &Length, ((unsigned long long)Gpu.PowerMilliWatts + 500) / 1000);
        AppendString(Line, &Length, " W ");
        AppendUInt64(Line, &Length, (unsigned long long)Gpu.TemperatureCelsius);
        AppendString(Line, &Length, " C | VRAM ");
        AppendUInt64(Line, &Length, Gpu.MemoryUsedBytes >> 20);
        AppendString(Line, &Length, " MiB (");
        AppendUInt64(Line, &Length, Gpu.MemoryUsedBytes * 100 / Gpu.MemoryTotalBytes);
        AppendString(Line, &Length, "%) | ");
    }
    else
    {
        AppendString(Line, &Length, "GPU N/A | ");
    }

    if (ReadSystemRamStats(&Ram))
    {
        AppendString(Line, &Length, "RAM ");
        AppendUInt64(Line, &Length, Ram.UsedBytes >> 20);
        AppendString(Line, &Length, " MiB (");
        AppendUInt64(Line, &Length, Ram.Percent);
        AppendString(Line, &Length, "%) | ");
    }
    else
    {
        AppendString(Line, &Length, "RAM N/A | ");
    }

    if (ReadTopProcess(&Top) && Top.Name[0] != '\0')
    {
        AppendString(Line, &Length, Top.Name);
        AppendString(Line, &Length, " ");
        AppendUInt64(Line, &Length, Top.WorkingSetBytes >> 20);
        AppendString(Line, &Length, " MiB (");
        AppendUInt64(Line, &Length, (Ram.TotalBytes != 0) ? Top.WorkingSetBytes * 100 / Ram.TotalBytes : 0);
        AppendString(Line, &Length, "%)");
    }
    else
    {
        AppendString(Line, &Length, "N/A");
    }

    AppendString(Line, &Length, "\n");
    WriteStdout(Line, (DWORD)Length);
}

void _start(void)
{
    nvmlDevice_t Device;

    if (nvmlInit() != NVML_SUCCESS)
    {
        WriteStdoutLiteral("Failed to initialize NVML (NVIDIA GPUs only)\n");
        ExitProcess(1);
    }

    if (nvmlDeviceGetHandleByIndex(0, &Device) != NVML_SUCCESS)
    {
        WriteStdoutLiteral("No NVIDIA GPU at index 0\n");
        nvmlShutdown();
        ExitProcess(1);
    }

    for (;;)
    {
        PrintStatsLine(Device);
        Sleep(2000);
    }
}