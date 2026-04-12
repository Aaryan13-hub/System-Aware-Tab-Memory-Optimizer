#ifndef PROCESS_MONITOR_HPP
#define PROCESS_MONITOR_HPP

#include <string>
#include <vector>
#include <map>
#include <windows.h>
#include <psapi.h>

struct ProcessSnapshot {
    DWORD        pid;
    std::wstring name;          // e.g. L"chrome.exe"
    SIZE_T       memoryBytes;   // Working set size
    double       cpuPercent;    // Sampled over 500 ms interval
    bool         isForeground;  // Is this the active window?
};

class ProcessMonitor {
public:
    ProcessMonitor();

    // Enumerate all running processes matching the watchlist
    std::vector<ProcessSnapshot> SampleProcesses();

    // Set which process names to track
    void SetWatchlist(const std::vector<std::wstring>& names);

private:
    std::vector<std::wstring>       _watchlist;
    std::map<DWORD, ULARGE_INTEGER> _prevCpuTimes;
    std::map<DWORD, ULARGE_INTEGER> _prevSysTimes;

    SIZE_T _GetMemory(HANDLE hProc) const;
    double _GetCpuPercent(DWORD pid, HANDLE hProc);
    bool   _IsForeground(DWORD pid) const;
};

#endif // PROCESS_MONITOR_HPP
