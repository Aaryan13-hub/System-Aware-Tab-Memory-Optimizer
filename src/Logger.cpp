#include "Logger.hpp"
#include <chrono>
#include <iomanip>
#include <sstream>

Logger::Logger() = default;

Logger::Logger(const std::string& filePath) {
    _file.open(filePath, std::ios::app);
}

void Logger::Log(LogLevel level, const std::string& action,
                 const std::string& target, const std::string& detail) {
    LogEntry entry{_FormatTimestamp(), level, action, target, detail};
    _entries.push_back(entry);

    if (_file.is_open()) {
        static const char* levelNames[] = {"INFO", "WARNING", "ACTION", "ERROR"};
        _file << entry.timestamp << " ["
               << levelNames[static_cast<int>(level)] << "] "
               << action << " | " << target << " | " << detail << "\n";
        _file.flush();
    }
}

std::vector<LogEntry> Logger::GetRecentLogs(size_t count) const {
    if (count >= _entries.size()) return _entries;
    return std::vector<LogEntry>(_entries.end() - static_cast<std::ptrdiff_t>(count),
                                 _entries.end());
}

void Logger::Clear() {
    _entries.clear();
}

std::string Logger::_FormatTimestamp() const {
    auto now = std::chrono::system_clock::now();
    auto t   = std::chrono::system_clock::to_time_t(now);
    std::tm* tm_ptr = std::gmtime(&t);
    std::tm tm = *tm_ptr;
    std::ostringstream oss;
    oss << std::put_time(&tm, "%Y-%m-%dT%H:%M:%SZ");
    return oss.str();
}
