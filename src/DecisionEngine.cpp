#include "DecisionEngine.hpp"
#include <algorithm>
#include <chrono>
#include <cctype>
#include <cwctype>
#include <fstream>
#include <string>

// ── Protected process list ────────────────────────────────────────────────────
const std::vector<std::wstring> DecisionEngine::PROTECTED_PROCESSES = {
    L"explorer.exe", L"lsass.exe", L"csrss.exe", L"winlogon.exe", L"svchost.exe",
    L"dwm.exe", L"taskmgr.exe", L"sihost.exe", L"fontdrvhost.exe", L"optimizer.exe"
};

// ── Constructor: load user whitelist ──────────────────────────────────────────
DecisionEngine::DecisionEngine() {
    std::ifstream file("whitelist.txt");
    if (file.is_open()) {
        std::string line;
        while (std::getline(file, line)) {
            // Skip comments and empty lines
            if (line.empty() || line[0] == '#') continue;
            _userWhitelist.push_back(std::wstring(line.begin(), line.end()));
        }
    }
}

// ── Private helpers ───────────────────────────────────────────────────────────

// Case-insensitive wstring comparison helper
static bool _WstrIEqual(const std::wstring& a, const std::wstring& b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i) {
        if (std::towlower(a[i]) != std::towlower(b[i])) return false;
    }
    return true;
}

bool DecisionEngine::_IsSafeToKill(const ProcessSnapshot& p) const {
    if (p.isForeground) return false;
    for (const auto& name : PROTECTED_PROCESSES) {
        if (_WstrIEqual(p.name, name)) return false;
    }
    for (const auto& name : _userWhitelist) {
        if (_WstrIEqual(p.name, name)) return false;
    }
    return true;
}

double DecisionEngine::ScoreProcess(const ProcessSnapshot& snapshot) const {
    using namespace std::chrono;
    long long nowMs = duration_cast<milliseconds>(
        system_clock::now().time_since_epoch()).count();

    double inactiveMin = static_cast<double>(nowMs - snapshot.lastActiveMs) / 60000.0;
    
    // Score_proc = (IdleMinutes * 8) + (MemoryMB * 0.3) + (CPU_Percent * 5)
    // Higher = more severe = terminate first
    double memMB    = static_cast<double>(snapshot.memoryBytes) / (1024.0 * 1024.0);
    double cpuScore = snapshot.cpuPercent;
    
    return (inactiveMin * 8.0) + (memMB * 0.3) + (cpuScore * 5.0);
}

double DecisionEngine::CalculateTabScore(const TabInfo& tab) const {
    using namespace std::chrono;
    long long nowMs = duration_cast<milliseconds>(
        system_clock::now().time_since_epoch()).count();

    double inactiveMin = static_cast<double>(nowMs - tab.lastActiveMs) / 60000.0;
    
    // Score_tab = (IdleMinutes * 8) + (MemoryMB * 0.3)
    // Higher = more severe = close first
    // Note: Chrome doesn't expose per-tab memory; MemoryMB defaults to 0
    double tabMemMB = 0.0; // Placeholder until chrome.processes API is used
    return (inactiveMin * 8.0) + (tabMemMB * 0.3);
}

// ── Public API ────────────────────────────────────────────────────────────────

std::vector<ScoredProcess> DecisionEngine::ScoreProcesses(
    const std::vector<ProcessSnapshot>& snapshots)
{
    std::vector<ScoredProcess> results;
    results.reserve(snapshots.size());
    for (const auto& snap : snapshots) {
        results.push_back({snap, ScoreProcess(snap)});
    }
    return results;
}

std::vector<ScoredTab> DecisionEngine::ScoreTabs(const std::vector<TabInfo>& tabs) {
    std::vector<ScoredTab> results;
    results.reserve(tabs.size());
    for (const auto& tab : tabs) {
        results.push_back({tab, CalculateTabScore(tab)});
    }
    return results;
}

Optional<ScoredProcess> DecisionEngine::SelectWorstProcess(
    const std::vector<ScoredProcess>& scored)
{
    Optional<ScoredProcess> candidate;
    for (const auto& sp : scored) {
        if (!_IsSafeToKill(sp.snapshot)) continue;
        if (!sp.snapshot.hasTaskbarWindow) continue; // Only target apps visible on the taskbar
        if (sp.score < 80.0) continue;

        long long nowMs = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::system_clock::now().time_since_epoch()).count();
        double inactiveSec = static_cast<double>(nowMs - sp.snapshot.lastActiveMs) / 1000.0;

        if (inactiveSec < static_cast<double>(INACTIVE_THRESHOLD_SEC)) continue;

        if (!candidate || sp.score > candidate->score)
            candidate = sp;
    }
    return candidate;
}

Optional<ScoredTab> DecisionEngine::SelectWorstTab(
    const std::vector<ScoredTab>& scored)
{
    Optional<ScoredTab> candidate;
    for (const auto& st : scored) {
        if (st.tab.active || st.tab.pinned) continue;
        if (st.score <= 0.0) continue; // Ensure score is valid

        long long nowMs = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::system_clock::now().time_since_epoch()).count();
        double inactiveSec = static_cast<double>(nowMs - st.tab.lastActiveMs) / 1000.0;

        if (inactiveSec < static_cast<double>(INACTIVE_THRESHOLD_SEC)) continue;

        if (!candidate || st.score > candidate->score)
            candidate = st;
    }
    return candidate;
}

// ── Two-stage selection: idle-first, memory-tiebreak ──────────────────────────

std::vector<ScoredProcess> DecisionEngine::SelectIdleProcesses(
    const std::vector<ProcessSnapshot>& processes)
{
    using namespace std::chrono;
    long long nowMs = duration_cast<milliseconds>(
        system_clock::now().time_since_epoch()).count();

    std::vector<ScoredProcess> idle;

    for (const auto& snap : processes) {
        if (!_IsSafeToKill(snap)) continue;
        if (!snap.hasTaskbarWindow) continue;

        double inactiveSec = static_cast<double>(nowMs - snap.lastActiveMs) / 1000.0;
        if (inactiveSec < static_cast<double>(INACTIVE_THRESHOLD_SEC)) continue;

        // Score = memory in MB (for display/sorting); idle check already passed
        double memMB = static_cast<double>(snap.memoryBytes) / (1024.0 * 1024.0);
        idle.push_back({snap, memMB});
    }

    // Sort by memory descending (highest memory first)
    std::sort(idle.begin(), idle.end(), [](const ScoredProcess& a, const ScoredProcess& b) {
        return a.snapshot.memoryBytes > b.snapshot.memoryBytes;
    });

    return idle;
}

std::vector<ScoredTab> DecisionEngine::SelectIdleTabs(
    const std::vector<TabInfo>& tabs)
{
    using namespace std::chrono;
    long long nowMs = duration_cast<milliseconds>(
        system_clock::now().time_since_epoch()).count();

    std::vector<ScoredTab> idle;

    for (const auto& tab : tabs) {
        if (tab.active || tab.pinned) continue;

        double inactiveSec = static_cast<double>(nowMs - tab.lastActiveMs) / 1000.0;
        if (inactiveSec < static_cast<double>(INACTIVE_THRESHOLD_SEC)) continue;

        // Score = idle seconds (higher = more idle)
        idle.push_back({tab, inactiveSec});
    }

    // Sort by memory descending (heaviest tab first), idle time as tiebreak
    std::sort(idle.begin(), idle.end(), [](const ScoredTab& a, const ScoredTab& b) {
        if (a.tab.memoryBytes != b.tab.memoryBytes) return a.tab.memoryBytes > b.tab.memoryBytes;
        return a.score > b.score;  // More idle first as tiebreak
    });

    return idle;
}
