#include "ProcessMonitor.hpp"
#include <algorithm>
#include <cctype>
#include <cwctype>

ProcessMonitor::ProcessMonitor() = default;

void ProcessMonitor::SetWatchlist(const std::vector<std::wstring>& names) {
    _watchlist = names;
}

// Case-insensitive wide-string comparison helper
static bool WStrIEqual(const std::wstring& a, const std::wstring& b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i) {
        if (std::towlower(a[i]) != std::towlower(b[i])) return false;
    }
    return true;
}

std::vector<ProcessSnapshot> ProcessMonitor::SampleProcesses() {
    std::vector<ProcessSnapshot> results;

    // Enumerate all running PIDs via EnumProcesses
    DWORD pids[1024];
    DWORD bytesReturned = 0;
    if (!EnumProcesses(pids, sizeof(pids), &bytesReturned))
        return results;

    DWORD count = bytesReturned / sizeof(DWORD);

    for (DWORD i = 0; i < count; ++i) {
        DWORD pid = pids[i];
        if (pid == 0) continue;

        HANDLE hProc = OpenProcess(
            PROCESS_QUERY_INFORMATION | PROCESS_VM_READ, FALSE, pid);
        if (!hProc) continue;

        // Get process name via GetModuleBaseNameW
        wchar_t nameBuf[MAX_PATH] = {};
        DWORD nameLen = GetModuleBaseNameW(hProc, nullptr, nameBuf, MAX_PATH);
        if (nameLen == 0) {
            CloseHandle(hProc);
            continue;
        }
        std::wstring name(nameBuf, nameLen);

        // Filter: skip if not in watchlist (case-insensitive)
        if (!_watchlist.empty()) {
            bool found = false;
            for (const auto& w : _watchlist) {
                if (WStrIEqual(name, w)) {
                    found = true;
                    break;
                }
            }
            if (!found) {
                CloseHandle(hProc);
                continue;
            }
        }

        ProcessSnapshot snap{};
        snap.pid          = pid;
        snap.name         = name;
        snap.memoryBytes  = _GetMemory(hProc);
        snap.cpuPercent   = _GetCpuPercent(pid, hProc);
        snap.isForeground = _IsForeground(pid);

        CloseHandle(hProc);
        results.push_back(snap);
    }

    return results;
}

SIZE_T ProcessMonitor::_GetMemory(HANDLE hProc) const {
    PROCESS_MEMORY_COUNTERS pmc{};
    if (GetProcessMemoryInfo(hProc, &pmc, sizeof(pmc)))
        return pmc.WorkingSetSize;
    return 0;
}

double ProcessMonitor::_GetCpuPercent(DWORD pid, HANDLE hProc) {
    FILETIME ftSys{}, ftKernel{}, ftUser{}, ftCreate{}, ftExit{};

    GetSystemTimeAsFileTime(&ftSys);
    if (!GetProcessTimes(hProc, &ftCreate, &ftExit, &ftKernel, &ftUser))
        return 0.0;

    ULARGE_INTEGER sysNow{};
    sysNow.LowPart  = ftSys.dwLowDateTime;
    sysNow.HighPart = ftSys.dwHighDateTime;

    ULARGE_INTEGER k{}, u{}, procNow{};
    k.LowPart  = ftKernel.dwLowDateTime; k.HighPart = ftKernel.dwHighDateTime;
    u.LowPart  = ftUser.dwLowDateTime;   u.HighPart = ftUser.dwHighDateTime;
    procNow.QuadPart = k.QuadPart + u.QuadPart;

    // First call for this pid: store baseline, return 0
    if (_prevCpuTimes.find(pid) == _prevCpuTimes.end()) {
        _prevCpuTimes[pid] = procNow;
        _prevSysTimes[pid] = sysNow;
        return 0.0;
    }

    ULONGLONG deltaCpu = procNow.QuadPart - _prevCpuTimes[pid].QuadPart;
    ULONGLONG deltaSys = sysNow.QuadPart  - _prevSysTimes[pid].QuadPart;

    // Update stored times
    _prevCpuTimes[pid] = procNow;
    _prevSysTimes[pid] = sysNow;

    if (deltaSys == 0) return 0.0;

    SYSTEM_INFO si{};
    GetSystemInfo(&si);
    DWORD numCores = si.dwNumberOfProcessors;
    if (numCores == 0) numCores = 1;

    double pct = (static_cast<double>(deltaCpu) / static_cast<double>(deltaSys))
                 * 100.0 / static_cast<double>(numCores);

    // Clamp to [0.0, 100.0]
    if (pct < 0.0)   pct = 0.0;
    if (pct > 100.0) pct = 100.0;
    return pct;
}

bool ProcessMonitor::_IsForeground(DWORD pid) const {
    HWND fg = GetForegroundWindow();
    if (!fg) return false;
    DWORD fgPid = 0;
    GetWindowThreadProcessId(fg, &fgPid);
    return fgPid == pid;
}
