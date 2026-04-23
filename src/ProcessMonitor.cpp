#include "ProcessMonitor.hpp"
#include <algorithm>
#include <cctype>
#include <cwctype>
#include <psapi.h>
#include <chrono>

static CRITICAL_SECTION g_pmLock;
static std::map<DWORD, long long> g_fastPidActiveMs;
static long long g_chromeForegroundSince = 0;  // 0 = Chrome is not foreground
static bool g_chromeIsForeground = false;

static DWORD WINAPI FastForegroundThread(LPVOID) {
    while (true) {
        Sleep(200); // 200ms fast polling
        HWND fg = GetForegroundWindow();
        if (fg) {
            DWORD pid = 0;
            GetWindowThreadProcessId(fg, &pid);
            if (pid != 0) {
                long long nowMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                    std::chrono::system_clock::now().time_since_epoch()).count();

                // Determine if this PID is chrome.exe
                bool isChrome = false;
                HANDLE hProc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
                if (hProc) {
                    wchar_t nameBuf[MAX_PATH] = {};
                    DWORD nameLen = MAX_PATH;
                    typedef BOOL(WINAPI * PQFPIN)(HANDLE, DWORD, LPWSTR, PDWORD);
                    PQFPIN pQFPIN = (PQFPIN)GetProcAddress(GetModuleHandleA("kernel32.dll"), "QueryFullProcessImageNameW");
                    if (pQFPIN && pQFPIN(hProc, 0, nameBuf, &nameLen)) {
                        std::wstring fullPath(nameBuf, nameLen);
                        size_t lastSlash = fullPath.find_last_of(L"\\/");
                        std::wstring name = (lastSlash != std::wstring::npos) ? fullPath.substr(lastSlash + 1) : fullPath;
                        // Case-insensitive comparison
                        for (auto& c : name) c = std::towlower(c);
                        isChrome = (name == L"chrome.exe");
                    }
                    CloseHandle(hProc);
                }

                EnterCriticalSection(&g_pmLock);
                g_fastPidActiveMs[pid] = nowMs;

                // Track Chrome continuous foreground duration
                if (isChrome) {
                    if (!g_chromeIsForeground) {
                        g_chromeForegroundSince = nowMs;
                        g_chromeIsForeground = true;
                    }
                } else {
                    g_chromeIsForeground = false;
                    g_chromeForegroundSince = 0;
                }
                LeaveCriticalSection(&g_pmLock);
            }
        }
    }
    return 0;
}

ProcessMonitor::ProcessMonitor() {
    static bool initialized = false;
    if (!initialized) {
        initialized = true;
        InitializeCriticalSection(&g_pmLock);
        CreateThread(NULL, 0, FastForegroundThread, NULL, 0, NULL);
    }
}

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

// ─── Taskbar window detection ────────────────────────────────────────────────
// A process has a "taskbar window" if it owns at least one visible, top-level
// window that is NOT a tool window and NOT a child window. These are the icons
// you see on the Windows taskbar.
struct TaskbarEnumData {
    DWORD targetPid;
    bool  found;
};

static BOOL CALLBACK TaskbarEnumProc(HWND hwnd, LPARAM lParam) {
    TaskbarEnumData* data = reinterpret_cast<TaskbarEnumData*>(lParam);
    DWORD windowPid = 0;
    GetWindowThreadProcessId(hwnd, &windowPid);
    if (windowPid != data->targetPid) return TRUE; // keep searching

    // Must be visible
    if (!IsWindowVisible(hwnd)) return TRUE;

    // Must be a top-level window (no parent/owner)
    if (GetParent(hwnd) != NULL) return TRUE;

    // Must NOT be a tool window (WS_EX_TOOLWINDOW hides from taskbar)
    LONG_PTR exStyle = GetWindowLongPtr(hwnd, GWL_EXSTYLE);
    if (exStyle & WS_EX_TOOLWINDOW) return TRUE;

    // Must have a non-empty title (real apps have window titles)
    wchar_t title[2] = {};
    if (GetWindowTextW(hwnd, title, 2) == 0) return TRUE;

    data->found = true;
    return FALSE; // stop enumerating, we found one
}

static bool HasTaskbarWindow(DWORD pid) {
    TaskbarEnumData data;
    data.targetPid = pid;
    data.found = false;
    EnumWindows(TaskbarEnumProc, reinterpret_cast<LPARAM>(&data));
    return data.found;
}

std::vector<ProcessSnapshot> ProcessMonitor::SampleProcesses() {
    std::vector<ProcessSnapshot> results;
    long long nowMs = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();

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

        // Dynamically load QueryFullProcessImageNameW to bypass MinGW 6.3.0 header limitations
        typedef BOOL(WINAPI * PQUERYFULLPROCESSIMAGENAMEW)(HANDLE, DWORD, LPWSTR, PDWORD);
        HMODULE hKernel32 = GetModuleHandleA("kernel32.dll");
        PQUERYFULLPROCESSIMAGENAMEW pQueryFullProcessImageNameW = (PQUERYFULLPROCESSIMAGENAMEW)GetProcAddress(hKernel32, "QueryFullProcessImageNameW");

        std::wstring name;
        if (pQueryFullProcessImageNameW) {
            wchar_t nameBuf[MAX_PATH] = {};
            DWORD nameLen = MAX_PATH;
            if (!pQueryFullProcessImageNameW(hProc, 0, nameBuf, &nameLen)) {
                CloseHandle(hProc);
                continue;
            }
            std::wstring fullPath(nameBuf, nameLen);
            size_t lastSlash = fullPath.find_last_of(L"\\/");
            name = (lastSlash != std::wstring::npos) ? fullPath.substr(lastSlash + 1) : fullPath;
        } else {
            // Fallback for extremely old systems (won't work across WOW64)
            wchar_t nameBuf[MAX_PATH] = {};
            DWORD nameLen = GetModuleBaseNameW(hProc, nullptr, nameBuf, MAX_PATH);
            if (nameLen == 0) {
                CloseHandle(hProc);
                continue;
            }
            name = std::wstring(nameBuf, nameLen);
        }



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

        // Fast polling check
        long long recentMs = 0;
        EnterCriticalSection(&g_pmLock);
        if (g_fastPidActiveMs.find(pid) != g_fastPidActiveMs.end()) {
            recentMs = g_fastPidActiveMs[pid];
        }
        LeaveCriticalSection(&g_pmLock);

        bool isFg = _IsForeground(pid);
        
        // Use either the real-time isFg, the recent fast-polling time, or default to now
        if (isFg) {
            _lastForegroundMs[name] = nowMs;
        } else if (recentMs > 0 && (_lastForegroundMs.find(name) == _lastForegroundMs.end() || recentMs > _lastForegroundMs[name])) {
            _lastForegroundMs[name] = recentMs;
        } else if (_lastForegroundMs.find(name) == _lastForegroundMs.end()) {
            _lastForegroundMs[name] = nowMs;
        }

        ProcessSnapshot snap{};
        snap.pid              = pid;
        snap.name             = name;
        snap.memoryBytes      = _GetMemory(hProc);
        snap.cpuPercent       = _GetCpuPercent(pid, hProc);
        snap.isForeground     = isFg;
        snap.hasTaskbarWindow = HasTaskbarWindow(pid);

        CloseHandle(hProc);
        results.push_back(snap);
    }

    // Apply the finalized _lastForegroundMs to all snapshots
    // Ensure all background helper PIDs share the same updated active time as the main UI PID
    for (auto& snap : results) {
        snap.lastActiveMs = _lastForegroundMs[snap.name];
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

double ProcessMonitor::GetChromeForegroundDuration() const {
    long long since = 0;
    bool isFg = false;
    EnterCriticalSection(&g_pmLock);
    since = g_chromeForegroundSince;
    isFg = g_chromeIsForeground;
    LeaveCriticalSection(&g_pmLock);

    if (!isFg || since == 0) return 0.0;

    long long nowMs = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
    return static_cast<double>(nowMs - since) / 1000.0;
}

double ProcessMonitor::GetIdleSeconds(const std::wstring& name) const {
    auto it = _lastForegroundMs.find(name);
    if (it == _lastForegroundMs.end()) return 0.0;

    long long nowMs = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
    return static_cast<double>(nowMs - it->second) / 1000.0;
}
