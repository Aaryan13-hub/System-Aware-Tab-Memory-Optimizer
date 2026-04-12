#ifndef LOGGER_HPP
#define LOGGER_HPP

#include <string>
#include <vector>
#include <vector>
#include <fstream>

enum class LogLevel { INFO, WARNING, ACTION, ERR };

struct LogEntry {
    std::string timestamp;  // ISO-8601
    LogLevel    level;
    std::string action;     // e.g. "TAB_CLOSED", "PROCESS_KILLED"
    std::string target;     // tab title or process name
    std::string detail;     // URL, PID, reason, etc.
};

class Logger {
public:
    Logger();
    explicit Logger(const std::string& filePath);  // optional file sink

    void Log(LogLevel level, const std::string& action,
             const std::string& target, const std::string& detail);

    std::vector<LogEntry> GetRecentLogs(size_t count) const;
    void Clear();

private:
    std::vector<LogEntry>        _entries;
    std::ofstream                _file;
    std::string _FormatTimestamp() const;
};

#endif // LOGGER_HPP
