// -----------------------------------------------------------------------------
//
// gpusys - 1.0.0
// Copyright (C) 2026
//
// A tiny, single-file Windows CLI tool that prints GPU and system statistics in
// an endless loop.
//
// -----------------------------------------------------------------------------
//
// MIT License
//
// Permission is hereby granted, free of charge, to any person obtaining a copy
// of this software and associated documentation files (the "Software"), to deal
// in the Software without restriction, including without limitation the rights
// to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
// copies of the Software, and to permit persons to whom the Software is
// furnished to do so, subject to the following conditions:
//
// The above copyright notice and this permission notice shall be included in
// all copies or substantial portions of the Software.
//
// THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
// IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
// FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
// AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
// LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
// OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
// SOFTWARE.
//
// -----------------------------------------------------------------------------

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <tlhelp32.h>
#include <psapi.h>
#include <nvml.h>

#define INITIAL_SLEEP_TIME 2000

typedef struct GpuStats {
    unsigned int UsagePercent;
    unsigned long long MemoryUsedBytes;
    unsigned long long MemoryTotalBytes;
    unsigned int PowerMilliWatts;
    int TemperatureCelsius;
} GpuStats;

typedef struct SystemRamStats {
    unsigned long long TotalBytes;
    unsigned long long UsedBytes;
    unsigned long long Percent;
} SystemRamStats;

typedef struct TopProcess {
    char Name[40];
    unsigned long long WorkingSetBytes;
} TopProcess;

static void WriteStdout(const char* Text, DWORD CharCount)
{
    HANDLE hStdout = GetStdHandle(STD_OUTPUT_HANDLE);
    if (hStdout == NULL || hStdout == INVALID_HANDLE_VALUE) return;

    DWORD BytesWritten = 0;
    WriteFile(hStdout, Text, CharCount, &BytesWritten, NULL);
}

static void WriteStdoutLiteral(const char* Text)
{
    WriteStdout(Text, (DWORD)lstrlenA(Text));
}

static void AppendUInt64(char* Buffer, int* Length, unsigned long long Value)
{
    char Digits[24];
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

    while (DigitCount != 0) Buffer[(*Length)++] = Digits[--DigitCount];
}

static void AppendString(char* Buffer, int* Length, const char* Text)
{
    while (*Text != '\0') Buffer[(*Length)++] = *Text++;
}

static BOOL ReadGpuStats(nvmlDevice_t Device, GpuStats* Stats)
{
    nvmlUtilization_t Utilization;
    nvmlMemory_v2_t Memory;
    nvmlTemperature_t Temperature;
    unsigned int PowerMilliWatts;

    if (nvmlDeviceGetUtilizationRates(Device, &Utilization) != NVML_SUCCESS)
        return FALSE;

    Stats->UsagePercent = Utilization.gpu;

    Memory.version = nvmlMemory_v2;
    if (nvmlDeviceGetMemoryInfo_v2(Device, &Memory) != NVML_SUCCESS)
        return FALSE;

    Stats->MemoryUsedBytes = Memory.used;
    Stats->MemoryTotalBytes = Memory.total;

    if (nvmlDeviceGetPowerUsage(Device, &PowerMilliWatts) != NVML_SUCCESS)
        return FALSE;

    Stats->PowerMilliWatts = PowerMilliWatts;

    Temperature.version = nvmlTemperature_v1;
    Temperature.sensorType = NVML_TEMPERATURE_GPU;
    if (nvmlDeviceGetTemperatureV(Device, &Temperature) != NVML_SUCCESS)
        return FALSE;

    Stats->TemperatureCelsius = Temperature.temperature;

    return TRUE;
}

static BOOL ReadSystemRamStats(SystemRamStats* Stats)
{
    MEMORYSTATUSEX MemoryStatus;

    MemoryStatus.dwLength = sizeof(MemoryStatus);
    if (!GlobalMemoryStatusEx(&MemoryStatus)) return FALSE;

    Stats->TotalBytes = MemoryStatus.ullTotalPhys;
    Stats->UsedBytes = MemoryStatus.ullTotalPhys - MemoryStatus.ullAvailPhys;
    Stats->Percent = (Stats->TotalBytes == 0) ? 0
                     : Stats->UsedBytes * 100 / Stats->TotalBytes;

    return TRUE;
}

static BOOL ReadTopProcess(TopProcess* Top)
{
    HANDLE hSnapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    PROCESSENTRY32 Entry;

    if (hSnapshot == INVALID_HANDLE_VALUE) return FALSE;

    Entry.dwSize = sizeof(Entry);
    if (!Process32First(hSnapshot, &Entry))
    {
        CloseHandle(hSnapshot);
        return FALSE;
    }

    while (TRUE)
    {
        HANDLE hProcess = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE,
                                      Entry.th32ProcessID);

        if (hProcess != NULL)
        {
            PROCESS_MEMORY_COUNTERS MemoryCounters;

            if (GetProcessMemoryInfo(hProcess, &MemoryCounters,
                                     sizeof(MemoryCounters)) &&
                MemoryCounters.WorkingSetSize > Top->WorkingSetBytes)
            {
                Top->WorkingSetBytes = MemoryCounters.WorkingSetSize;

                int i = 0;
                while (Entry.szExeFile[i] != '\0' &&
                       i < (int)sizeof(Top->Name) - 1)
                {
                    Top->Name[i] = Entry.szExeFile[i];
                    ++i;
                }
                Top->Name[i] = '\0';

                if (Entry.szExeFile[i] != '\0')
                {
                    Top->Name[i - 3] = '.';
                    Top->Name[i - 2] = '.';
                    Top->Name[i - 1] = '.';
                }
            }

            CloseHandle(hProcess);
        }

        if (!Process32Next(hSnapshot, &Entry)) break;
    }
    CloseHandle(hSnapshot);

    return TRUE;
}

static void PrintStats(nvmlDevice_t Device)
{
    GpuStats Gpu;
    SystemRamStats Ram;
    TopProcess Top;
    char Line[1024];
    int Length = 0;
    Top.Name[0] = '\0';
    Top.WorkingSetBytes = 0;
    Ram.TotalBytes = 0;

    if (ReadGpuStats(Device, &Gpu))
    {
        AppendString(Line, &Length, "GPU ");
        AppendUInt64(Line, &Length, Gpu.UsagePercent);
        AppendString(Line, &Length, "% ");
        AppendUInt64(Line, &Length,
                     ((unsigned long long)Gpu.PowerMilliWatts + 500) / 1000);
        AppendString(Line, &Length, " W ");
        AppendUInt64(Line, &Length, (unsigned long long)Gpu.TemperatureCelsius);
        AppendString(Line, &Length, " C | VRAM ");
        AppendUInt64(Line, &Length, Gpu.MemoryUsedBytes >> 20);
        AppendString(Line, &Length, " MiB (");
        AppendUInt64(Line, &Length,
                     Gpu.MemoryUsedBytes * 100 / Gpu.MemoryTotalBytes);
        AppendString(Line, &Length, "%) | ");
    }
    else AppendString(Line, &Length, "GPU N/A | ");

    if (ReadSystemRamStats(&Ram))
    {
        AppendString(Line, &Length, "RAM ");
        AppendUInt64(Line, &Length, Ram.UsedBytes >> 20);
        AppendString(Line, &Length, " MiB (");
        AppendUInt64(Line, &Length, Ram.Percent);
        AppendString(Line, &Length, "%) | ");
    }
    else AppendString(Line, &Length, "RAM N/A | ");

    if (ReadTopProcess(&Top) && Top.Name[0] != '\0')
    {
        AppendString(Line, &Length, Top.Name);
        AppendString(Line, &Length, " ");
        AppendUInt64(Line, &Length, Top.WorkingSetBytes >> 20);
        AppendString(Line, &Length, " MiB (");
        AppendUInt64(Line, &Length, (Ram.TotalBytes == 0) ? 0
                           : Top.WorkingSetBytes * 100 / Ram.TotalBytes);
        AppendString(Line, &Length, "%)");
    }
    else AppendString(Line, &Length, "N/A");

    AppendString(Line, &Length, "\n");
    WriteStdout(Line, (DWORD)Length);
}

void _start(void)
{
    DWORD SleepTime = INITIAL_SLEEP_TIME;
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

    while (TRUE)
    {
        PrintStats(Device);
        Sleep(SleepTime);
    }
}
