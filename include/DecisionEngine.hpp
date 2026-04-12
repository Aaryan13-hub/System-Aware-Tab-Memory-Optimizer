#ifndef DECISION_ENGINE_HPP
#define DECISION_ENGINE_HPP

#include <string>
#include <vector>
#include "Optional.hpp"
#include "ProcessMonitor.hpp"

struct TabInfo {
    int         id;
    std::string title;
    std::string url;
    long long   lastActiveMs;  // Unix timestamp in milliseconds
    bool        active;
    bool        pinned;
};

struct ScoredTab {
    TabInfo tab;
    double  score;  // lower = lower priority = close first
};

struct ScoredProcess {
    ProcessSnapshot snapshot;
    double          score;    // lower = lower priority = terminate first
};

class DecisionEngine {
public:
    // Score all sampled processes; lower score = terminate first
    std::vector<ScoredProcess> ScoreProcesses(
        const std::vector<ProcessSnapshot>& snapshots);

    // Score all tabs received from extension
    std::vector<ScoredTab> ScoreTabs(
        const std::vector<TabInfo>& tabs);

    // Return the single lowest-scored process that is safe to terminate
    Optional<ScoredProcess> SelectWorstProcess(
        const std::vector<ScoredProcess>& scored);

    // Return the single lowest-scored tab
    Optional<ScoredTab> SelectWorstTab(
        const std::vector<ScoredTab>& scored);

private:
    // Processes that must never be terminated
    static const std::vector<std::wstring> PROTECTED_PROCESSES;

    bool   _IsSafeToKill(const ProcessSnapshot& p) const;
    double ScoreProcess(const ProcessSnapshot& snapshot) const;
    double CalculateTabScore(const TabInfo& tab) const;

    static constexpr long long INACTIVE_THRESHOLD_SEC = 90;
};

#endif // DECISION_ENGINE_HPP
