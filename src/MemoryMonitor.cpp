#include "MemoryMonitor.hpp"

MEMORYSTATUSEX MemoryMonitor::_QueryStatus() const {
    MEMORYSTATUSEX status{};
    status.dwLength = sizeof(status);
    GlobalMemoryStatusEx(&status);
    return status;
}

double MemoryMonitor::GetUsagePercent() const {
    auto s = _QueryStatus();
    return static_cast<double>(s.dwMemoryLoad);
}

SIZE_T MemoryMonitor::GetAvailableBytes() const {
    auto s = _QueryStatus();
    return static_cast<SIZE_T>(s.ullAvailPhys);
}

SIZE_T MemoryMonitor::GetTotalBytes() const {
    auto s = _QueryStatus();
    return static_cast<SIZE_T>(s.ullTotalPhys);
}
