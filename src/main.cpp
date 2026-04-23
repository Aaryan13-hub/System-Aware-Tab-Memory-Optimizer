#define WIN32_LEAN_AND_MEAN
#define _WIN32_WINNT 0x0601
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <iostream>
#include <string>
#include <vector>
#include <chrono>
#include <sstream>
#include "MiniHttpServer.hpp"
#include "Optional.hpp"
#include "MemoryMonitor.hpp"
#include "ProcessMonitor.hpp"
#include "DecisionEngine.hpp"
#include "ProcessController.hpp"
#include "Logger.hpp"

constexpr double RAM_HIGH_THRESHOLD = 75.0;
constexpr int PROMPT_COOLDOWN_SEC = 40;
constexpr int EVAL_CYCLE_SEC = 10;
constexpr double CHROME_FOCUS_THRESHOLD_SEC = 10.0;

// ─── Global shared state (protected by CRITICAL_SECTION) ─────────────────────
static CRITICAL_SECTION g_cs;
static std::vector<TabInfo> g_latestTabs;
static bool g_optimizerEnabled = true;
static Optional<ScoredTab> g_pendingTabDecision;  // single worst tab
static RestoreStack<ProcessRestoreRecord> g_procStack;

// ─── JSON helpers ─────────────────────────────────────────────────────────────

static std::string ExtractStringValue(const std::string& json, const std::string& key) {
    std::string search = "\"" + key + "\":\"";
    size_t pos = json.find(search);
    if (pos == std::string::npos) return "";
    pos += search.size();
    size_t end = json.find('"', pos);
    if (end == std::string::npos) return "";
    return json.substr(pos, end - pos);
}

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

static long long ExtractLongLongValue(const std::string& json, const std::string& key) {
    std::string search = "\"" + key + "\":";
    size_t pos = json.find(search);
    if (pos == std::string::npos) return 0;
    pos += search.size();
    while (pos < json.size() && (json[pos] == ' ' || json[pos] == '\t')) ++pos;
    size_t end = pos;
    while (end < json.size() && (std::isdigit(static_cast<unsigned char>(json[end])) || json[end] == '-')) ++end;
    if (end == pos) return 0;
    return std::stoll(json.substr(pos, end - pos));
}

static bool ExtractBoolValue(const std::string& json, const std::string& key) {
    std::string search = "\"" + key + "\":";
    size_t pos = json.find(search);
    if (pos == std::string::npos) return false;
    pos += search.size();
    while (pos < json.size() && (json[pos] == ' ' || json[pos] == '\t')) ++pos;
    if (pos < json.size() && json.compare(pos, 4, "true") == 0) return true;
    return false;
}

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
        tab.memoryBytes = ExtractLongLongValue(obj, "memoryBytes");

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

// ─── User action handler ──────────────────────────────────────────────────────
static Logger* g_pLogger = nullptr;

static void HandleUserAction(const std::string& action) {
    EnterCriticalSection(&g_cs);
    if (action == "RESTORE_PROCESS") {
        auto record = g_procStack.pop();
        if (record.has_value()) {
            ProcessController procCtrl;
            procCtrl.RestoreProcess(record.value(), *g_pLogger);
        }
    } else if (action == "TOGGLE_OPTIMIZER") {
        g_optimizerEnabled = !g_optimizerEnabled;
        g_pLogger->Log(LogLevel::INFO, "TOGGLE_OPTIMIZER", "optimizer",
                   g_optimizerEnabled ? "enabled" : "disabled");
    }
    LeaveCriticalSection(&g_cs);
}

// ─── Custom Win32 Multi-Kill Dialog ───────────────────────────────────────────

struct MultiKillDialogData {
    std::vector<ScoredProcess> processes;
    double ramPercent;
    std::vector<bool> killed;  // Track which processes were killed
};

// Button IDs for the custom dialog
#define ID_BTN_CLOSE_ALL  2001
#define ID_BTN_OK         2002
#define ID_BTN_CLOSE_BASE 3000  // Individual close buttons: 3000, 3001, 3002...

static LRESULT CALLBACK MultiKillDlgProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    MultiKillDialogData* data = (MultiKillDialogData*)GetWindowLongPtr(hwnd, GWLP_USERDATA);

    switch (msg) {
    case WM_CREATE: {
        CREATESTRUCT* cs = (CREATESTRUCT*)lParam;
        data = (MultiKillDialogData*)cs->lpCreateParams;
        SetWindowLongPtr(hwnd, GWLP_USERDATA, (LONG_PTR)data);

        int y = 10;
        // Header text
        std::string header = "Memory usage is high (" + std::to_string((int)data->ramPercent) + "%).\n"
                             "These apps have been idle >20 seconds:";
        CreateWindowA("STATIC", header.c_str(),
                      WS_CHILD | WS_VISIBLE | SS_LEFT,
                      15, y, 420, 40, hwnd, NULL,
                      GetModuleHandle(NULL), NULL);
        y += 50;

        // List each process with an individual [Close] button
        for (size_t i = 0; i < data->processes.size(); ++i) {
            const auto& sp = data->processes[i];
            std::string pName(sp.snapshot.name.begin(), sp.snapshot.name.end());

            long long nowMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::system_clock::now().time_since_epoch()).count();
            double idleSec = static_cast<double>(nowMs - sp.snapshot.lastActiveMs) / 1000.0;
            double memMB = static_cast<double>(sp.snapshot.memoryBytes) / (1024.0 * 1024.0);

            std::ostringstream oss;
            oss << pName << "  (" << (int)memMB << " MB, idle " << (int)idleSec << "s)";

            CreateWindowA("STATIC", oss.str().c_str(),
                          WS_CHILD | WS_VISIBLE | SS_LEFT,
                          15, y + 4, 310, 22, hwnd, NULL,
                          GetModuleHandle(NULL), NULL);

            CreateWindowA("BUTTON", "Close",
                          WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
                          340, y, 70, 25, hwnd,
                          (HMENU)(UINT_PTR)(ID_BTN_CLOSE_BASE + i),
                          GetModuleHandle(NULL), NULL);
            y += 32;
        }

        y += 10;

        // Bottom buttons: [Yes, close all] and [OK]
        CreateWindowA("BUTTON", "Yes, close all",
                      WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
                      80, y, 130, 30, hwnd,
                      (HMENU)(UINT_PTR)ID_BTN_CLOSE_ALL,
                      GetModuleHandle(NULL), NULL);

        CreateWindowA("BUTTON", "OK",
                      WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
                      240, y, 100, 30, hwnd,
                      (HMENU)(UINT_PTR)ID_BTN_OK,
                      GetModuleHandle(NULL), NULL);

        return 0;
    }

    case WM_COMMAND: {
        int id = LOWORD(wParam);

        if (id == ID_BTN_OK) {
            DestroyWindow(hwnd);
            return 0;
        }

        ProcessController procCtrl;

        if (id == ID_BTN_CLOSE_ALL) {
            // Kill all listed processes
            for (size_t i = 0; i < data->processes.size(); ++i) {
                if (!data->killed[i]) {
                    const auto& sp = data->processes[i];
                    if (g_pLogger) {
                        std::string pName(sp.snapshot.name.begin(), sp.snapshot.name.end());
                        g_pLogger->Log(LogLevel::INFO, "KILL_PROCESS_DIALOG", pName,
                                       "User clicked 'Close All'");
                    }
                    procCtrl.TerminateProcess(sp.snapshot, *g_pLogger);
                    data->killed[i] = true;
                }
            }
            DestroyWindow(hwnd);
            return 0;
        }

        // Individual close buttons
        if (id >= ID_BTN_CLOSE_BASE && id < ID_BTN_CLOSE_BASE + (int)data->processes.size()) {
            size_t idx = id - ID_BTN_CLOSE_BASE;
            if (!data->killed[idx]) {
                const auto& sp = data->processes[idx];
                if (g_pLogger) {
                    std::string pName(sp.snapshot.name.begin(), sp.snapshot.name.end());
                    g_pLogger->Log(LogLevel::INFO, "KILL_PROCESS_DIALOG", pName,
                                   "User clicked individual 'Close'");
                }
                procCtrl.TerminateProcess(sp.snapshot, *g_pLogger);
                data->killed[idx] = true;

                // Disable the button to show it's been closed
                HWND btn = GetDlgItem(hwnd, id);
                if (btn) EnableWindow(btn, FALSE);
            }
            return 0;
        }

        return 0;
    }

    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }

    return DefWindowProc(hwnd, msg, wParam, lParam);
}

static DWORD WINAPI ShowMultiKillDialogThread(LPVOID lpParam) {
    MultiKillDialogData* data = (MultiKillDialogData*)lpParam;

    // Register window class
    WNDCLASSA wc = {};
    wc.lpfnWndProc = MultiKillDlgProc;
    wc.hInstance = GetModuleHandle(NULL);
    wc.lpszClassName = "OptimizerKillDialog";
    wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    RegisterClassA(&wc);

    // Calculate dynamic height based on number of processes
    int height = 130 + (int)data->processes.size() * 32 + 50;
    if (height < 200) height = 200;

    HWND hwnd = CreateWindowExA(
        WS_EX_TOPMOST | WS_EX_DLGMODALFRAME,
        "OptimizerKillDialog",
        "System Optimizer - Idle Apps Detected",
        WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_VISIBLE,
        CW_USEDEFAULT, CW_USEDEFAULT,
        460, height,
        NULL, NULL,
        GetModuleHandle(NULL),
        data);

    if (!hwnd) {
        delete data;
        return 1;
    }

    ShowWindow(hwnd, SW_SHOW);
    UpdateWindow(hwnd);

    // Message loop for this dialog
    MSG msg;
    while (GetMessage(&msg, NULL, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessage(&msg);
    }

    delete data;
    return 0;
}

// ─── Evaluation loop thread ───────────────────────────────────────────────────
static DWORD WINAPI EvalLoopThread(LPVOID lpParam) {
    MemoryMonitor     memMonitor;
    ProcessMonitor    procMonitor;
    DecisionEngine    engine;

    auto lastPromptTime = std::chrono::steady_clock::now() - std::chrono::seconds(PROMPT_COOLDOWN_SEC);

    while (true) {
        Sleep(EVAL_CYCLE_SEC * 1000);  // 10 second cycle

        double ramPercent = memMonitor.GetUsagePercent();

        bool isEnabled;
        EnterCriticalSection(&g_cs);
        isEnabled = g_optimizerEnabled;
        LeaveCriticalSection(&g_cs);

        if (g_pLogger) {
            g_pLogger->Log(LogLevel::INFO, "EVAL", "optimizer",
                "Cycle check... RAM=" + std::to_string(ramPercent) +
                "% Threshold=" + std::to_string(RAM_HIGH_THRESHOLD) +
                "% ChromeFG=" + std::to_string(procMonitor.GetChromeForegroundDuration()) + "s");
        }

        if (!isEnabled || ramPercent <= RAM_HIGH_THRESHOLD) continue;

        // Check cooldown
        auto now = std::chrono::steady_clock::now();
        auto elapsedSec = std::chrono::duration_cast<std::chrono::seconds>(now - lastPromptTime).count();
        if (elapsedSec < PROMPT_COOLDOWN_SEC) continue;

        // ─── DESKTOP APP MONITORING (always active when RAM > threshold) ──────
        auto processes = procMonitor.SampleProcesses();
        auto idleProcs = engine.SelectIdleProcesses(processes);

        if (!idleProcs.empty()) {
            // Log detected idle processes
            std::string logMsg = "Idle processes detected (" + std::to_string(idleProcs.size()) + "): ";
            for (const auto& sp : idleProcs) {
                std::string pName(sp.snapshot.name.begin(), sp.snapshot.name.end());
                double memMB = static_cast<double>(sp.snapshot.memoryBytes) / (1024.0 * 1024.0);
                logMsg += pName + "(" + std::to_string((int)memMB) + "MB) ";
            }
            g_pLogger->Log(LogLevel::INFO, "IDLE_DETECT", "desktop", logMsg);

            // Launch custom multi-kill dialog on a separate thread
            MultiKillDialogData* dialogData = new MultiKillDialogData();
            dialogData->processes = idleProcs;
            dialogData->ramPercent = ramPercent;
            dialogData->killed.resize(idleProcs.size(), false);

            CreateThread(NULL, 0, ShowMultiKillDialogThread, dialogData, 0, NULL);
            lastPromptTime = now;
        }

        // ─── CHROME TAB MONITORING (only when Chrome is focused >10s) ─────────
        double chromeFocusDuration = procMonitor.GetChromeForegroundDuration();

        if (chromeFocusDuration > CHROME_FOCUS_THRESHOLD_SEC) {
            std::vector<TabInfo> localTabs;
            EnterCriticalSection(&g_cs);
            localTabs = g_latestTabs;
            LeaveCriticalSection(&g_cs);

            auto idleTabs = engine.SelectIdleTabs(localTabs);

            if (!idleTabs.empty()) {
                // Pick ONLY the single worst tab (index 0 = highest memory among idle)
                const auto& worst = idleTabs[0];
                double memMB = static_cast<double>(worst.tab.memoryBytes) / (1024.0 * 1024.0);
                g_pLogger->Log(LogLevel::INFO, "IDLE_DETECT", "chrome_tabs",
                    "Worst idle tab: \"" + worst.tab.title + "\" (idle " +
                    std::to_string((int)worst.score) + "s, " +
                    std::to_string((int)memMB) + "MB) out of " +
                    std::to_string(idleTabs.size()) + " idle tabs");

                // Send single worst tab to the extension for prompting
                EnterCriticalSection(&g_cs);
                g_pendingTabDecision = worst;
                LeaveCriticalSection(&g_cs);

                lastPromptTime = now;
            }
        } else if (g_pLogger && chromeFocusDuration > 0) {
            g_pLogger->Log(LogLevel::INFO, "EVAL", "chrome_tabs",
                "Chrome focused for " + std::to_string((int)chromeFocusDuration) +
                "s (need " + std::to_string((int)CHROME_FOCUS_THRESHOLD_SEC) + "s)");
        }
    }

    return 0;
}

// ─── Main ─────────────────────────────────────────────────────────────────────
int main() {
    InitializeCriticalSection(&g_cs);

    Logger logger("optimizer.log");
    g_pLogger = &logger;
    logger.Log(LogLevel::INFO, "STARTUP", "optimizer", "System Optimizer Daemon starting...");
    logger.Log(LogLevel::INFO, "CONFIG", "optimizer",
        "RAM_THRESHOLD=" + std::to_string(RAM_HIGH_THRESHOLD) +
        "% IDLE_THRESHOLD=20s COOLDOWN=" + std::to_string(PROMPT_COOLDOWN_SEC) +
        "s EVAL_CYCLE=" + std::to_string(EVAL_CYCLE_SEC) +
        "s CHROME_FOCUS=" + std::to_string((int)CHROME_FOCUS_THRESHOLD_SEC) + "s");

    // Start evaluation loop on a background thread
    CreateThread(NULL, 0, EvalLoopThread, NULL, 0, NULL);

    // Main thread runs the HTTP server
    MiniHttpServer svr;

    svr.Post("/sync", [](const std::string& body) -> std::string {
        auto tabs = ParseTabs(body);

        std::vector<ScoredTab> pendingTabs;
        int procsCount = 0;

        EnterCriticalSection(&g_cs);
        g_latestTabs = tabs;

        Optional<ScoredTab> pendingTab;
        if (g_pendingTabDecision.has_value()) {
            pendingTab = g_pendingTabDecision;
            g_pendingTabDecision = Optional<ScoredTab>(); // clear
        }
        procsCount = g_procStack.size();
        LeaveCriticalSection(&g_cs);

        // Build JSON response
        std::string jsonResponse = "{\"type\":\"DECISION\",";

        if (pendingTab.has_value()) {
            jsonResponse += "\"proposeCloseTab\":{\"tabId\":" + std::to_string(pendingTab->tab.id) +
                            ",\"title\":\"" + pendingTab->tab.title + "\"" +
                            ",\"idleSec\":" + std::to_string((int)pendingTab->score) +
                            ",\"memoryBytes\":" + std::to_string(pendingTab->tab.memoryBytes) + "},";
        }

        jsonResponse += "\"closedProcessesCount\":" + std::to_string(procsCount) + "}";

        return jsonResponse;
    });

    svr.Post("/action", [](const std::string& body) -> std::string {
        std::string action = ExtractStringValue(body, "action");
        if (!action.empty()) {
            HandleUserAction(action);
        }
        return "{\"status\":\"ok\"}";
    });

    // Port fallback: try 9001-9010
    int port = 9001;
    bool bound = false;
    while (port <= 9010) {
        logger.Log(LogLevel::INFO, "HTTP_SERVER", "optimizer",
                   "Attempting to bind to port " + std::to_string(port));
        if (svr.listen("127.0.0.1", port)) {
            bound = true;
            break;
        }
        logger.Log(LogLevel::WARNING, "HTTP_SERVER", "optimizer",
                   "Port " + std::to_string(port) + " unavailable, trying next...");
        port++;
    }

    if (!bound) {
        logger.Log(LogLevel::INFO, "HTTP_SERVER", "optimizer",
                   "Failed to bind to any port in range 9001-9010.");
    }

    DeleteCriticalSection(&g_cs);
    return 0;
}
