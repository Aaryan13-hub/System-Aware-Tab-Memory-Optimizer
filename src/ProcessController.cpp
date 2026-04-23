#include "ProcessController.hpp"
#include <windows.h>
#include <shellapi.h>
#include <algorithm>
#include <cwctype>
#include <psapi.h>

static std::string wstringToString(const std::wstring& ws) {
    return std::string(ws.begin(), ws.end());
}

const std::vector<std::wstring> ProcessController::PROTECTED_PROCESSES = {
    L"explorer.exe", L"lsass.exe", L"csrss.exe", L"winlogon.exe", L"svchost.exe",
    L"dwm.exe", L"taskmgr.exe", L"sihost.exe", L"fontdrvhost.exe", L"optimizer.exe"
};

std::wstring ProcessController::GetExecutablePath(DWORD pid) const {
    HANDLE hProc = OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_VM_READ, FALSE, pid);
    if (!hProc) return L"";

    wchar_t path[MAX_PATH]{};
    GetModuleFileNameExW(hProc, NULL, path, MAX_PATH);
    CloseHandle(hProc);
    return std::wstring(path);
}

bool ProcessController::TerminateProcess(const ProcessSnapshot& target, Logger& logger) {
    for (const auto& name : PROTECTED_PROCESSES) {
        std::wstring a = target.name, b = name;
        std::transform(a.begin(), a.end(), a.begin(), ::towlower);
        std::transform(b.begin(), b.end(), b.begin(), ::towlower);
        if (a == b) {
            logger.Log(LogLevel::ERR, "KILL_PROCESS", wstringToString(target.name),
                       "Protected process");
            return false;
        }
    }

    if (target.isForeground) {
        logger.Log(LogLevel::ERR, "KILL_PROCESS", wstringToString(target.name),
                   "Foreground app");
        return false;
    }

    HANDLE hProc = OpenProcess(PROCESS_TERMINATE, FALSE, target.pid);
    if (!hProc) {
        logger.Log(LogLevel::ERR, "KILL_PROCESS", wstringToString(target.name),
                   "Failed to open process. Error code: " + std::to_string(GetLastError()));
        return false;
    }

    BOOL result = ::TerminateProcess(hProc, 0);
    CloseHandle(hProc);

    if (result) {
        logger.Log(LogLevel::ACTION, "PROCESS_KILLED",
                   std::string(target.name.begin(), target.name.end()),
                   "PID=" + std::to_string(target.pid) +
                   " mem=" + std::to_string(target.memoryBytes));
    }
    return result != 0;
}

bool ProcessController::RestoreProcess(const ProcessRestoreRecord& record, Logger& logger) {
    if (record.executablePath.empty()) {
        logger.Log(LogLevel::WARNING, "RESTORE_FAILED",
                   std::string(record.name.begin(), record.name.end()),
                   "No path available");
        return false;
    }

    const wchar_t* workDir = record.workingDir.empty() ? nullptr : record.workingDir.c_str();
    HINSTANCE res = ShellExecuteW(nullptr, L"open",
                                  record.executablePath.c_str(),
                                  nullptr, workDir, SW_SHOWNORMAL);

    if (reinterpret_cast<INT_PTR>(res) > 32) {
        logger.Log(LogLevel::ACTION, "PROCESS_RESTORED",
                   std::string(record.name.begin(), record.name.end()),
                   std::string(record.executablePath.begin(), record.executablePath.end()));
        return true;
    }

    logger.Log(LogLevel::ERR, "RESTORE_FAILED",
               std::string(record.name.begin(), record.name.end()),
               "ShellExecute error");
    return false;
}
