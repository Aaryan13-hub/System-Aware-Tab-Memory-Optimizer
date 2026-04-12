#include "DecisionEngine.hpp"
#include <algorithm>
#include <chrono>
#include <cctype>
#include <cwctype>

// ── Protected process list ────────────────────────────────────────────────────
const std::vector<std::wstring> DecisionEngine::PROTECTED_PROCESSES = {
    L"explorer.exe", L"lsass.exe", L"csrss.exe", L"winlogon.exe", L"svchost.exe"
};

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
    return true;
}

double DecisionEngine::ScoreProcess(const ProcessSnapshot& snapshot) const {
    double memMB          = static_cast<double>(snapshot.memoryBytes) / (1024.0 * 1024.0);
    double memScore       = std::max(0.0, 100.0 - memMB);
    double cpuScore       = snapshot.cpuPercent;
    double foregroundBonus = snapshot.isForeground ? 1000.0 : 0.0;
    return memScore + cpuScore + foregroundBonus;
}

double DecisionEngine::CalculateTabScore(const TabInfo& tab) const {
    using namespace std::chrono;
    long long nowMs = duration_cast<milliseconds>(
        system_clock::now().time_since_epoch()).count();

    double inactiveSec = static_cast<double>(nowMs - tab.lastActiveMs) / 1000.0;
    
    // Older items receive a lower score so they're ranked as lower priority (terminated first)
    return std::max(0.0, 10000.0 - inactiveSec);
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
        if (!candidate || sp.score < candidate->score)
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

        long long nowMs = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::system_clock::now().time_since_epoch()).count();
        double inactiveSec = static_cast<double>(nowMs - st.tab.lastActiveMs) / 1000.0;

        if (inactiveSec < static_cast<double>(INACTIVE_THRESHOLD_SEC)) continue;

        if (!candidate || st.score < candidate->score)
            candidate = st;
    }
    return candidate;
}
