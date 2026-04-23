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
    long long    lastActiveMs;  // Epoch time when it was last active
    bool         hasTaskbarWindow; // Does this process have a visible taskbar window?
};

class ProcessMonitor {
public:
    ProcessMonitor();

    // Enumerate all running processes matching the watchlist
    std::vector<ProcessSnapshot> SampleProcesses();

    // Set which process names to track
    void SetWatchlist(const std::vector<std::wstring>& names);

    // Returns how many seconds Chrome has been continuously in the foreground.
    // Returns 0 if Chrome is not currently the foreground app.
    double GetChromeForegroundDuration() const;

    // Returns how many seconds since a given process name was last in the foreground.
    double GetIdleSeconds(const std::wstring& name) const;

private:
    std::vector<std::wstring>       _watchlist;
    std::map<DWORD, ULARGE_INTEGER> _prevCpuTimes;
    std::map<DWORD, ULARGE_INTEGER> _prevSysTimes;
    std::map<std::wstring, long long> _lastForegroundMs;

    SIZE_T _GetMemory(HANDLE hProc) const;
    double _GetCpuPercent(DWORD pid, HANDLE hProc);
    bool   _IsForeground(DWORD pid) const;
};

#endif // PROCESS_MONITOR_HPP
