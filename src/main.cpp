#include <iostream>
#include <string>
#include <vector>
#include "Optional.hpp"
#include "MemoryMonitor.hpp"
#include "ProcessMonitor.hpp"
#include "DecisionEngine.hpp"
#include "ProcessController.hpp"
#include "NativeMessenger.hpp"
#include "Logger.hpp"
#include "RestoreStack.hpp"

constexpr double RAM_HIGH_THRESHOLD = 75.0;

// Extract a string value from a simple JSON payload: "key":"value"
static std::string ExtractStringValue(const std::string& json, const std::string& key) {
    std::string search = "\"" + key + "\":\"";
    size_t pos = json.find(search);
    if (pos == std::string::npos) return "";
    pos += search.size();
    size_t end = json.find('"', pos);
    if (end == std::string::npos) return "";
    return json.substr(pos, end - pos);
}

// Extract a numeric (integer) value from JSON: "key":123
static int ExtractIntValue(const std::string& json, const std::string& key) {
    std::string search = "\"" + key + "\":";
    size_t pos = json.find(search);
    if (pos == std::string::npos) return -1;
    pos += search.size();
    while (pos < json.size() && (json[pos] == ' ' || json[pos] == '\t')) ++pos;
    size_t end = pos;
    while (end < json.size() && (std::isdigit(static_cast<unsigned char>(json[end])) || json[end] == '-')) ++end;
    if (end == pos) return -1;
    return std::stoi(json.substr(pos, end - pos));
}

// Extract a boolean value from JSON: "key":true
static bool ExtractBoolValue(const std::string& json, const std::string& key) {
    std::string search = "\"" + key + "\":";
    size_t pos = json.find(search);
    if (pos == std::string::npos) return false;
    pos += search.size();
    while (pos < json.size() && (json[pos] == ' ' || json[pos] == '\t')) ++pos;
    if (pos < json.size() && json.compare(pos, 4, "true") == 0) return true;
    return false;
}

// Parse tabs array from JSON payload into a vector of TabInfo
static std::vector<TabInfo> ParseTabs(const std::string& json) {
    std::vector<TabInfo> tabs;
    size_t arrStart = json.find("\"tabs\":");
    if (arrStart == std::string::npos) return tabs;
    arrStart = json.find('[', arrStart);
    if (arrStart == std::string::npos) return tabs;
    size_t arrEnd = json.find(']', arrStart);
    if (arrEnd == std::string::npos) return tabs;

    size_t pos = arrStart + 1;
    while (pos < arrEnd) {
        size_t objStart = json.find('{', pos);
        if (objStart == std::string::npos || objStart >= arrEnd) break;
        size_t objEnd = json.find('}', objStart);
        if (objEnd == std::string::npos || objEnd > arrEnd) break;

        std::string obj = json.substr(objStart, objEnd - objStart + 1);

        TabInfo tab;
        tab.id    = ExtractIntValue(obj, "id");
        tab.title = ExtractStringValue(obj, "title");
        tab.url   = ExtractStringValue(obj, "url");
        tab.active = ExtractBoolValue(obj, "active");
        tab.pinned = ExtractBoolValue(obj, "pinned");

        std::string lamsKey = "\"lastActiveMs\":";
        size_t lamsPos = obj.find(lamsKey);
        if (lamsPos != std::string::npos) {
            lamsPos += lamsKey.size();
            size_t lamsEnd = lamsPos;
            while (lamsEnd < obj.size() && std::isdigit(static_cast<unsigned char>(obj[lamsEnd]))) ++lamsEnd;
            if (lamsEnd > lamsPos)
                tab.lastActiveMs = std::stoll(obj.substr(lamsPos, lamsEnd - lamsPos));
        }

        if (tab.id >= 0) tabs.push_back(tab);
        pos = objEnd + 1;
    }
    return tabs;
}

static void HandleUserAction(const std::string& payload,
                             RestoreStack<ProcessRestoreRecord>& procStack,
                             Logger& logger,
                             bool& optimizerEnabled) {
    std::string action = ExtractStringValue(payload, "action");

    if (action == "RESTORE_PROCESS") {
        auto record = procStack.pop();
        if (record.has_value()) {
            ProcessController procCtrl;
            procCtrl.RestoreProcess(record.value(), logger);
        }
    } else if (action == "TOGGLE_OPTIMIZER") {
        optimizerEnabled = !optimizerEnabled;
        logger.Log(LogLevel::INFO, "TOGGLE_OPTIMIZER", "optimizer",
                   optimizerEnabled ? "enabled" : "disabled");
    }
    // RESTORE_TAB is handled by the extension (JavaScript side)
}

int main() {
    MemoryMonitor     memMonitor;
    ProcessMonitor    procMonitor;
    DecisionEngine    engine;
    ProcessController procCtrl;
    NativeMessenger   messenger;
    Logger            logger("optimizer.log");
    RestoreStack<ProcessRestoreRecord> procStack;

    bool optimizerEnabled = true;

    procMonitor.SetWatchlist({
        L"chrome.exe", L"Code.exe", L"explorer.exe", L"idea64.exe"
    });

    // Blocking main message loop
    while (true) {
        std::string payload = messenger.ReadMessage();
        if (payload.empty()) break;  // EOF / error

        bool isUserAction = (payload.find("\"type\":\"USER_ACTION\"") != std::string::npos);

        if (isUserAction) {
            HandleUserAction(payload, procStack, logger, optimizerEnabled);
            continue;
        }

        // TAB_SNAPSHOT: sample system state
        double ramPercent = memMonitor.GetUsagePercent();
        auto   processes  = procMonitor.SampleProcesses();

        std::string action = "IDLE";
        int         tabId  = -1;

        if (optimizerEnabled && ramPercent > RAM_HIGH_THRESHOLD) {
            // Terminate worst background process
            auto scoredProcs = engine.ScoreProcesses(processes);
            auto worstProc   = engine.SelectWorstProcess(scoredProcs);
            if (worstProc.has_value()) {
                procCtrl.TerminateProcess(worstProc->snapshot, logger);
            }

            // Request extension to close worst tab
            auto tabs       = ParseTabs(payload);
            auto scoredTabs = engine.ScoreTabs(tabs);
            auto worstTab   = engine.SelectWorstTab(scoredTabs);
            if (worstTab.has_value()) {
                action = "CLOSE_TAB";
                tabId  = worstTab->tab.id;
            }
        }

        // Build response JSON
        std::string response;
        if (action == "CLOSE_TAB") {
            response = "{\"type\":\"DECISION\","
                       "\"action\":\"CLOSE_TAB\","
                       "\"tabId\":" + std::to_string(tabId) + ","
                       "\"ramPercent\":" + std::to_string(ramPercent) + ","
                       "\"closedProcessesCount\":" + std::to_string(procStack.size()) + "}";
        } else {
            response = "{\"type\":\"DECISION\","
                       "\"action\":\"IDLE\","
                       "\"ramPercent\":" + std::to_string(ramPercent) + ","
                       "\"closedProcessesCount\":" + std::to_string(procStack.size()) + "}";
        }

        messenger.WriteMessage(response);
    }

    return 0;
}
