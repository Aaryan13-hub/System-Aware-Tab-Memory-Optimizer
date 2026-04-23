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
    long long   memoryBytes;   // Per-tab memory from chrome.processes API (0 if unavailable)
    bool        active;
    bool        pinned;
};

struct ScoredTab {
    TabInfo tab;
    double  score;  // higher = more severe = close first
};

struct ScoredProcess {
    ProcessSnapshot snapshot;
    double          score;    // higher = more severe = terminate first
};

class DecisionEngine {
public:
    DecisionEngine(); // Loads whitelist.txt on startup

    // Score all sampled processes; higher score = terminate first
    std::vector<ScoredProcess> ScoreProcesses(
        const std::vector<ProcessSnapshot>& snapshots);

    // Score all tabs received from extension
    std::vector<ScoredTab> ScoreTabs(
        const std::vector<TabInfo>& tabs);

    // Return the single highest-scored process that is safe to terminate
    Optional<ScoredProcess> SelectWorstProcess(
        const std::vector<ScoredProcess>& scored);

    // Return the single highest-scored tab
    Optional<ScoredTab> SelectWorstTab(
        const std::vector<ScoredTab>& scored);

    // ── New two-stage selection (idle-first, memory-tiebreak) ──────────────────
    // Returns ALL processes idle > INACTIVE_THRESHOLD_SEC, sorted by memory desc
    std::vector<ScoredProcess> SelectIdleProcesses(
        const std::vector<ProcessSnapshot>& processes);

    // Returns ALL tabs idle > INACTIVE_THRESHOLD_SEC, sorted by idle time desc then memory desc
    std::vector<ScoredTab> SelectIdleTabs(
        const std::vector<TabInfo>& tabs);

private:
    // Processes that must never be terminated
    static const std::vector<std::wstring> PROTECTED_PROCESSES;
    std::vector<std::wstring> _userWhitelist;

    bool   _IsSafeToKill(const ProcessSnapshot& p) const;
    double ScoreProcess(const ProcessSnapshot& snapshot) const;
    double CalculateTabScore(const TabInfo& tab) const;

    static constexpr long long INACTIVE_THRESHOLD_SEC = 20;
};

#endif // DECISION_ENGINE_HPP
