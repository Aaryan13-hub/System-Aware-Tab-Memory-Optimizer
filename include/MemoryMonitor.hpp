#ifndef MEMORY_MONITOR_HPP
#define MEMORY_MONITOR_HPP

#include <windows.h>

class MemoryMonitor {
public:
    // Returns RAM usage as a percentage (0.0 – 100.0)
    double GetUsagePercent() const;

    // Returns available physical memory in bytes
    SIZE_T GetAvailableBytes() const;

    // Returns total physical memory in bytes
    SIZE_T GetTotalBytes() const;

private:
    MEMORYSTATUSEX _QueryStatus() const;
};

#endif // MEMORY_MONITOR_HPP
