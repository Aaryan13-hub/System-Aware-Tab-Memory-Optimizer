#ifndef PROCESS_CONTROLLER_HPP
#define PROCESS_CONTROLLER_HPP

#include <string>
#include <vector>
#include "ProcessMonitor.hpp"
#include "Logger.hpp"
#include "RestoreStack.hpp"

struct ProcessRestoreRecord {
    std::wstring name;            // e.g. L"Code.exe"
    std::wstring executablePath;  // Full path retrieved before termination
    std::wstring workingDir;      // Working directory if available
    long long    closedAt;        // Unix timestamp ms
};

class ProcessController {
public:
    // Terminate a process; returns false if protected or fails
    bool TerminateProcess(const ProcessSnapshot& target, Logger& logger);

    // Reopen a previously closed process
    bool RestoreProcess(const ProcessRestoreRecord& record, Logger& logger);

    // Retrieve full executable path for a PID before killing it
    std::wstring GetExecutablePath(DWORD pid) const;

private:
    static const std::vector<std::wstring> PROTECTED_PROCESSES;
};

#endif // PROCESS_CONTROLLER_HPP
