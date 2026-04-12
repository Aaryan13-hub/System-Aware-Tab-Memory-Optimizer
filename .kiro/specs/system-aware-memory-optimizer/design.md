# Design Document: System-Aware Browser and Application Memory Optimizer

## Overview

A two-part system combining a Chrome Extension (JavaScript) and a C++ backend engine communicating via Native Messaging. The system monitors real-time RAM pressure, scores browser tabs and system processes by priority, closes the lowest-priority candidates when memory is high, and provides full restore capability — all surfaced through an extension popup UI.

---

## Main System Workflow

```mermaid
sequenceDiagram
    participant EXT as Chrome Extension
    participant CPP as C++ Engine
    participant OS  as Windows API

    EXT->>CPP: Native Message (tab activity snapshot)
    CPP->>OS:  GlobalMemoryStatusEx()
    OS-->>CPP: RAM usage %
    CPP->>OS:  EnumProcesses() + GetProcessMemoryInfo()
    OS-->>CPP: Process list + memory
    CPP->>CPP: DecisionEngine::ScoreTabs() / ScoreProcesses()
    CPP-->>EXT: Native Message { action, target, ramPercent }
    EXT->>EXT: Execute action (close tab / restore tab)
    EXT->>EXT: Update popup UI
```

---

## Folder & File Structure

```
project-root/
├── include/
│   ├── MemoryMonitor.hpp       # RAM usage queries
│   ├── ProcessMonitor.hpp      # Process enumeration + CPU/memory sampling
│   ├── DecisionEngine.hpp      # Scoring + candidate selection
│   ├── ProcessController.hpp   # Terminate / reopen processes
│   ├── NativeMessenger.hpp     # stdin/stdout JSON framing
│   ├── Logger.hpp              # Structured action logging
│   └── RestoreStack.hpp        # Generic LIFO restore store
├── src/
│   ├── MemoryMonitor.cpp
│   ├── ProcessMonitor.cpp
│   ├── DecisionEngine.cpp
│   ├── ProcessController.cpp
│   ├── NativeMessenger.cpp
│   ├── Logger.cpp
│   ├── RestoreStack.cpp
│   └── main.cpp
└── tab-optimizer-extension/
    ├── background.js           # Service worker: tab tracking, scoring, restore stack
    ├── popup.html              # UI: RAM bar, counters, action buttons
    ├── popup.js                # Popup logic
    └── Manifest.json
```

---

## Phase 1 — Intelligent Tab Scoring

### Algorithm: Tab Score Calculation

```pascal
ALGORITHM CalculateTabScore(tab)
INPUT:  tab { id, title, url, lastActiveMs }
OUTPUT: score : integer  (lower = lower priority = close first)

BEGIN
  now        ← CurrentTimeMs()
  inactiveSec ← (now - tab.lastActiveMs) / 1000

  // Recency component: decays linearly, floor at 0
  recencyScore ← MAX(0, 100 - inactiveSec)

  // Activity component: binary penalty after threshold
  IF inactiveSec > INACTIVE_THRESHOLD_SEC THEN
    activityScore ← 0
  ELSE
    activityScore ← 50
  END IF

  score ← recencyScore + activityScore

  RETURN score
END
```

**Preconditions:**
- `tab.lastActiveMs` is a valid Unix timestamp in milliseconds
- `INACTIVE_THRESHOLD_SEC` is a positive integer (default 30)

**Postconditions:**
- `score` ∈ [0, 150]
- A tab active within the last second scores 150
- A tab inactive for ≥ 100 seconds scores 0

**Loop Invariants:** N/A (no loops)

---

### Algorithm: Select Worst Tab

```pascal
ALGORITHM SelectWorstTab(tabList)
INPUT:  tabList : array of ScoredTab
OUTPUT: worstTab : ScoredTab | NULL

BEGIN
  IF tabList IS EMPTY THEN
    RETURN NULL
  END IF

  worstTab ← tabList[0]

  FOR each tab IN tabList DO
    IF tab.score < worstTab.score THEN
      worstTab ← tab
    END IF
  END FOR

  RETURN worstTab
END
```

**Preconditions:** `tabList` contains at least one element with a valid `score` field
**Postconditions:** Returned tab has the minimum score in `tabList`
**Loop Invariant:** `worstTab.score` ≤ score of all tabs examined so far

---

## Phase 2 — Tab Restore System

### Data Structure: RestoreStack (JavaScript)

```javascript
// Stored in extension service worker memory
// Each entry pushed BEFORE a tab is closed
class RestoreStack {
  constructor() {
    this._stack = [];          // Array used as LIFO stack
  }

  // Push a closed tab record
  push(entry) {
    // entry: { title: string, url: string, closedAt: number }
    this._stack.push(entry);
  }

  // Pop and return the most recently closed tab
  pop() {
    return this._stack.pop() ?? null;
  }

  // Non-destructive peek
  peek() {
    return this._stack[this._stack.length - 1] ?? null;
  }

  size() { return this._stack.length; }
}
```

### Algorithm: Close Tab with Restore Record

```pascal
ALGORITHM CloseTabSafely(tabId, tabActivity, restoreStack, logger)
INPUT:  tabId       : integer
        tabActivity : map<tabId, TabRecord>
        restoreStack: RestoreStack
        logger      : Logger

BEGIN
  tab ← tabActivity[tabId]

  IF tab IS NULL THEN RETURN END IF

  // 1. Record before closing
  entry ← { title: tab.title, url: tab.url, closedAt: CurrentTimeMs() }
  restoreStack.push(entry)

  // 2. Log the action
  logger.log("TAB_CLOSED", tab.title, tab.url, CurrentTimeMs())

  // 3. Remove from tracking map
  DELETE tabActivity[tabId]

  // 4. Issue Chrome API close
  chrome.tabs.remove(tabId)
END
```

**Preconditions:** `tabId` exists in `tabActivity`
**Postconditions:**
- `restoreStack` has one more entry than before
- `tabActivity` no longer contains `tabId`
- Logger has a new TAB_CLOSED record

---

### Algorithm: Restore Last Tab

```pascal
ALGORITHM RestoreLastTab(restoreStack, logger)
INPUT:  restoreStack : RestoreStack
OUTPUT: success      : boolean

BEGIN
  entry ← restoreStack.pop()

  IF entry IS NULL THEN
    RETURN false
  END IF

  chrome.tabs.create({ url: entry.url })
  logger.log("TAB_RESTORED", entry.title, entry.url, CurrentTimeMs())

  RETURN true
END
```

**Preconditions:** `restoreStack` may be empty (handled gracefully)
**Postconditions:** If stack was non-empty, a new tab is opened at `entry.url`

---

## Phase 3 — Logging System

### C++ Logger Class

```cpp
// include/Logger.hpp

enum class LogLevel { INFO, WARNING, ACTION, ERROR };

struct LogEntry {
    std::string timestamp;   // ISO-8601
    LogLevel    level;
    std::string action;      // e.g. "TAB_CLOSED", "PROCESS_KILLED"
    std::string target;      // tab title or process name
    std::string detail;      // URL, PID, reason, etc.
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
    std::vector<LogEntry>  _entries;   // in-memory ring buffer
    std::optional<std::ofstream> _file;
    std::string            _FormatTimestamp() const;
};
```

**Key Function Specifications:**

`Log(level, action, target, detail)`
- Preconditions: `action` and `target` are non-empty strings
- Postconditions: A new `LogEntry` is appended to `_entries`; if file sink is open, entry is written to file

`GetRecentLogs(count)`
- Preconditions: `count` > 0
- Postconditions: Returns up to `count` most recent entries; does not mutate state

---

## Phase 4 — C++ Process Monitoring

### ProcessMonitor Class

```cpp
// include/ProcessMonitor.hpp

struct ProcessSnapshot {
    DWORD        pid;
    std::wstring name;           // e.g. L"chrome.exe"
    SIZE_T       memoryBytes;    // Working set size
    double       cpuPercent;     // Sampled over 500 ms interval
    bool         isForeground;   // Is this the active window?
};

class ProcessMonitor {
public:
    ProcessMonitor();

    // Enumerate all running processes matching the watchlist
    std::vector<ProcessSnapshot> SampleProcesses();

    // Set which process names to track
    void SetWatchlist(const std::vector<std::wstring>& names);

private:
    std::vector<std::wstring>              _watchlist;
    std::map<DWORD, ULARGE_INTEGER>        _prevCpuTimes;  // for delta CPU calc
    std::map<DWORD, ULARGE_INTEGER>        _prevSysTimes;

    SIZE_T   _GetMemory(HANDLE hProc) const;
    double   _GetCpuPercent(DWORD pid, HANDLE hProc);
    bool     _IsForeground(DWORD pid) const;
};
```

### Algorithm: CPU Percent Sampling

```pascal
ALGORITHM GetCpuPercent(pid, hProcess, prevCpuTimes, prevSysTimes)
INPUT:  pid          : DWORD
        hProcess     : HANDLE
        prevCpuTimes : map<DWORD, ULARGE_INTEGER>
        prevSysTimes : map<DWORD, ULARGE_INTEGER>
OUTPUT: cpuPercent   : double

BEGIN
  GetSystemTimeAsFileTime(→ sysNow)
  GetProcessTimes(hProcess, → kernelTime, userTime)

  procNow ← kernelTime + userTime   // total CPU time used by process

  IF pid NOT IN prevCpuTimes THEN
    prevCpuTimes[pid] ← procNow
    prevSysTimes[pid] ← sysNow
    RETURN 0.0
  END IF

  deltaCpu ← procNow  - prevCpuTimes[pid]
  deltaSys ← sysNow   - prevSysTimes[pid]

  prevCpuTimes[pid] ← procNow
  prevSysTimes[pid] ← sysNow

  IF deltaSys = 0 THEN RETURN 0.0 END IF

  numCores ← GetSystemInfo().dwNumberOfProcessors
  cpuPercent ← (deltaCpu / deltaSys) * 100.0 / numCores

  RETURN MIN(cpuPercent, 100.0)
END
```

**Preconditions:** `hProcess` is a valid open handle with `PROCESS_QUERY_INFORMATION`
**Postconditions:** Returns value in [0.0, 100.0]; updates `prevCpuTimes` and `prevSysTimes`
**Loop Invariants:** N/A

---

## Phase 5 — System Process Optimization

### DecisionEngine Class

```cpp
// include/DecisionEngine.hpp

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
    std::optional<ScoredProcess> SelectWorstProcess(
        const std::vector<ScoredProcess>& scored);

    // Return the single lowest-scored tab
    std::optional<ScoredTab> SelectWorstTab(
        const std::vector<ScoredTab>& scored);

private:
    // Processes that must never be terminated
    static const std::vector<std::wstring> PROTECTED_PROCESSES;
    bool _IsSafeToKill(const ProcessSnapshot& p) const;
};
```

### Algorithm: Process Score Calculation

```pascal
ALGORITHM ScoreProcess(snapshot)
INPUT:  snapshot : ProcessSnapshot
OUTPUT: score    : double  (lower = lower priority)

BEGIN
  // Memory component: more memory = lower score
  memMB        ← snapshot.memoryBytes / (1024 * 1024)
  memScore     ← MAX(0, 100 - memMB)   // penalise heavy consumers

  // CPU component: more CPU = higher priority (keep alive)
  cpuScore     ← snapshot.cpuPercent   // 0..100

  // Foreground bonus: never kill what the user is looking at
  IF snapshot.isForeground THEN
    foregroundBonus ← 1000             // effectively protected
  ELSE
    foregroundBonus ← 0
  END IF

  score ← memScore + cpuScore + foregroundBonus

  RETURN score
END
```

**Preconditions:** `snapshot.memoryBytes` ≥ 0; `snapshot.cpuPercent` ∈ [0, 100]
**Postconditions:** `score` ≥ 0; foreground processes score ≥ 1000

### Algorithm: Select Worst Process (Safety-Checked)

```pascal
ALGORITHM SelectWorstProcess(scoredList, protectedList)
INPUT:  scoredList    : array of ScoredProcess
        protectedList : set of process name strings
OUTPUT: candidate     : ScoredProcess | NULL

BEGIN
  candidate ← NULL

  FOR each sp IN scoredList DO
    // Safety rule 1: never kill protected system processes
    IF sp.snapshot.name IN protectedList THEN CONTINUE END IF

    // Safety rule 2: never kill the foreground application
    IF sp.snapshot.isForeground THEN CONTINUE END IF

    IF candidate IS NULL OR sp.score < candidate.score THEN
      candidate ← sp
    END IF
  END FOR

  RETURN candidate
END
```

**Preconditions:** `scoredList` is non-empty; `protectedList` contains at minimum `{ "explorer.exe", "lsass.exe", "csrss.exe", "winlogon.exe", "svchost.exe" }`
**Postconditions:** Returned process (if any) is not in `protectedList` and is not the foreground app
**Loop Invariant:** `candidate` always holds the lowest-scored safe process seen so far

---

## Phase 6 — Restore System

### ProcessController Class

```cpp
// include/ProcessController.hpp

struct ProcessRestoreRecord {
    std::wstring name;          // e.g. L"Code.exe"
    std::wstring executablePath;// Full path retrieved before termination
    std::wstring workingDir;    // Working directory if available
    long long    closedAt;      // Unix timestamp ms
};

class ProcessController {
public:
    // Terminate a process; returns false if protected or fails
    bool TerminateProcess(const ProcessSnapshot& target, Logger& logger);

    // Reopen a previously closed process
    bool RestoreProcess(const ProcessRestoreRecord& record, Logger& logger);

    // Retrieve full executable path for a PID before killing it
    std::wstring GetExecutablePath(DWORD pid) const;

private:
    static const std::vector<std::wstring> PROTECTED_PROCESSES;
};
```

### Algorithm: Safe Terminate

```pascal
ALGORITHM SafeTerminate(snapshot, restoreStack, logger)
INPUT:  snapshot     : ProcessSnapshot
        restoreStack : RestoreStack<ProcessRestoreRecord>
        logger       : Logger

BEGIN
  // Guard: never kill protected processes
  IF snapshot.name IN PROTECTED_PROCESSES THEN
    logger.Log(WARNING, "TERMINATE_BLOCKED", snapshot.name, "Protected process")
    RETURN false
  END IF

  // Guard: never kill foreground app
  IF snapshot.isForeground THEN
    logger.Log(WARNING, "TERMINATE_BLOCKED", snapshot.name, "Foreground app")
    RETURN false
  END IF

  // Record restore info before killing
  record ← {
    name:           snapshot.name,
    executablePath: GetExecutablePath(snapshot.pid),
    closedAt:       CurrentTimeMs()
  }
  restoreStack.push(record)

  // Terminate
  hProcess ← OpenProcess(PROCESS_TERMINATE, snapshot.pid)
  IF hProcess IS NULL THEN RETURN false END IF

  result ← TerminateProcess(hProcess, 0)
  CloseHandle(hProcess)

  IF result THEN
    logger.Log(ACTION, "PROCESS_KILLED", snapshot.name,
               "PID=" + snapshot.pid + " mem=" + snapshot.memoryBytes)
  END IF

  RETURN result
END
```

**Preconditions:** `snapshot.pid` is a valid running process ID
**Postconditions:** If successful, process is terminated and a restore record is on the stack

### Algorithm: Restore Process

```pascal
ALGORITHM RestoreProcess(restoreStack, logger)
INPUT:  restoreStack : RestoreStack<ProcessRestoreRecord>
OUTPUT: success      : boolean

BEGIN
  record ← restoreStack.pop()

  IF record IS NULL THEN RETURN false END IF

  IF record.executablePath IS EMPTY THEN
    logger.Log(WARNING, "RESTORE_FAILED", record.name, "No path available")
    RETURN false
  END IF

  // Use Windows ShellExecute to reopen
  result ← ShellExecuteW(NULL, L"open", record.executablePath, NULL,
                          record.workingDir, SW_SHOWNORMAL)

  IF result > 32 THEN   // ShellExecute returns > 32 on success
    logger.Log(ACTION, "PROCESS_RESTORED", record.name, record.executablePath)
    RETURN true
  ELSE
    logger.Log(ERROR, "RESTORE_FAILED", record.name, "ShellExecute error")
    RETURN false
  END IF
END
```

---

## Phase 7 — Native Messaging Protocol

### NativeMessenger Class

```cpp
// include/NativeMessenger.hpp

// All messages are length-prefixed JSON (Chrome Native Messaging protocol)
// 4-byte little-endian uint32 length header + UTF-8 JSON body

class NativeMessenger {
public:
    // Read one message from stdin; blocks until available
    // Returns empty string on EOF/error
    std::string ReadMessage();

    // Write one message to stdout
    void WriteMessage(const std::string& jsonPayload);

private:
    std::string _ReadExact(size_t bytes);
};
```

### Message Schema

```javascript
// Extension → C++ (tab activity snapshot)
{
  "type": "TAB_SNAPSHOT",
  "tabs": [
    { "id": 42, "title": "GitHub", "url": "https://github.com", "lastActiveMs": 1700000000000 }
  ]
}

// C++ → Extension (decision)
{
  "type": "DECISION",
  "action": "CLOSE_TAB" | "RESTORE_TAB" | "IDLE",
  "tabId": 42,              // present when action = CLOSE_TAB
  "ramPercent": 78.5,
  "closedTabsCount": 3,
  "closedProcessesCount": 1
}

// Extension → C++ (user action from popup)
{
  "type": "USER_ACTION",
  "action": "RESTORE_TAB" | "RESTORE_PROCESS" | "TOGGLE_OPTIMIZER"
}
```

### Algorithm: Main C++ Message Loop

```pascal
ALGORITHM MainLoop(messenger, memMonitor, procMonitor, decisionEngine,
                   procController, logger, tabRestoreStack, procRestoreStack)

BEGIN
  LOOP
    // 1. Read tab snapshot from extension
    raw     ← messenger.ReadMessage()
    payload ← JSON.parse(raw)

    IF payload.type = "USER_ACTION" THEN
      HandleUserAction(payload, tabRestoreStack, procRestoreStack, logger)
      CONTINUE
    END IF

    // 2. Sample system state
    ramPercent ← memMonitor.GetUsagePercent()
    processes  ← procMonitor.SampleProcesses()

    // 3. Build response
    response ← { type: "DECISION", action: "IDLE", ramPercent: ramPercent,
                  closedTabsCount: tabRestoreStack.size(),
                  closedProcessesCount: procRestoreStack.size() }

    IF ramPercent > RAM_HIGH_THRESHOLD THEN
      // 4a. Try to close worst tab first
      tabs        ← payload.tabs
      scoredTabs  ← decisionEngine.ScoreTabs(tabs)
      worstTab    ← decisionEngine.SelectWorstTab(scoredTabs)

      IF worstTab IS NOT NULL THEN
        response.action ← "CLOSE_TAB"
        response.tabId  ← worstTab.id
        // Extension will push to its own restoreStack and log
      ELSE
        // 4b. Fall back to process termination
        scoredProcs ← decisionEngine.ScoreProcesses(processes)
        worstProc   ← decisionEngine.SelectWorstProcess(scoredProcs)

        IF worstProc IS NOT NULL THEN
          procController.SafeTerminate(worstProc.snapshot, procRestoreStack, logger)
        END IF
      END IF
    END IF

    messenger.WriteMessage(JSON.stringify(response))
  END LOOP
END
```

**Preconditions:** `RAM_HIGH_THRESHOLD` ∈ (0, 100]; all subsystems initialised
**Postconditions:** One response message written per input message
**Loop Invariant:** `tabRestoreStack.size()` and `procRestoreStack.size()` are monotonically non-decreasing (only user restore actions decrease them)

---

## Phase 7 — Extension Popup UI

### popup.html Structure

```html
<!-- Minimal popup layout -->
<div id="ram-bar-container">
  <label>RAM Usage</label>
  <progress id="ram-bar" max="100" value="0"></progress>
  <span id="ram-label">0%</span>
</div>

<div id="stats">
  <span>Closed Tabs: <b id="closed-tabs">0</b></span>
  <span>Closed Processes: <b id="closed-procs">0</b></span>
</div>

<div id="actions">
  <button id="btn-restore-tab">Restore Last Tab</button>
  <button id="btn-restore-proc">Restore Last Process</button>
  <button id="btn-toggle">Disable Optimizer</button>
</div>
```

### popup.js Key Functions

```javascript
// Fetch latest state from background service worker
async function refreshUI() {
  const state = await chrome.runtime.sendMessage({ type: "GET_STATE" });
  document.getElementById("ram-bar").value   = state.ramPercent;
  document.getElementById("ram-label").textContent = state.ramPercent.toFixed(1) + "%";
  document.getElementById("closed-tabs").textContent  = state.closedTabsCount;
  document.getElementById("closed-procs").textContent = state.closedProcessesCount;
}

// Button handlers send USER_ACTION messages through the native port
document.getElementById("btn-restore-tab").addEventListener("click", () => {
  chrome.runtime.sendMessage({ type: "USER_ACTION", action: "RESTORE_TAB" });
});

document.getElementById("btn-restore-proc").addEventListener("click", () => {
  chrome.runtime.sendMessage({ type: "USER_ACTION", action: "RESTORE_PROCESS" });
});

document.getElementById("btn-toggle").addEventListener("click", () => {
  chrome.runtime.sendMessage({ type: "USER_ACTION", action: "TOGGLE_OPTIMIZER" });
});
```

---

## MemoryMonitor Class

```cpp
// include/MemoryMonitor.hpp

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
```

`GetUsagePercent()`
- Preconditions: Windows API available
- Postconditions: Returns value in [0.0, 100.0]; no side effects

---

## Correctness Properties

```pascal
// P1: Score bounds
ASSERT FOR ALL tab IN tabList:
  0 <= CalculateTabScore(tab) <= 150

// P2: Worst tab selection
ASSERT FOR ALL tab IN tabList:
  SelectWorstTab(tabList).score <= tab.score

// P3: Restore stack LIFO ordering
ASSERT FOR ALL entries pushed [e1, e2, e3]:
  pop() = e3 AND pop() = e2 AND pop() = e1

// P4: Protected processes are never terminated
ASSERT FOR ALL proc IN PROTECTED_PROCESSES:
  SelectWorstProcess(scoredList).name != proc

// P5: Foreground process is never terminated
ASSERT FOR ALL sp IN scoredList WHERE sp.snapshot.isForeground = true:
  SelectWorstProcess(scoredList).snapshot.pid != sp.snapshot.pid

// P6: Log monotonicity — entries are never removed except by Clear()
ASSERT AFTER Log(entry):
  GetRecentLogs(N).contains(entry) FOR reasonable N

// P7: CPU percent is bounded
ASSERT FOR ALL snapshot IN SampleProcesses():
  0.0 <= snapshot.cpuPercent <= 100.0

// P8: Restore after close returns to same URL
ASSERT FOR ALL tab closed via CloseTabSafely():
  RestoreLastTab() opens tab at tab.url
```

---

## Example Usage

```cpp
// main.cpp — initialisation sketch
MemoryMonitor    memMonitor;
ProcessMonitor   procMonitor;
DecisionEngine   engine;
ProcessController procCtrl;
NativeMessenger  messenger;
Logger           logger("optimizer.log");
RestoreStack<TabRestoreRecord>     tabStack;
RestoreStack<ProcessRestoreRecord> procStack;

procMonitor.SetWatchlist({
    L"chrome.exe", L"Code.exe", L"explorer.exe", L"idea64.exe"
});

// Blocking main loop
MainLoop(messenger, memMonitor, procMonitor, engine,
         procCtrl, logger, tabStack, procStack);
```

```javascript
// background.js — initialisation sketch
const restoreStack = new RestoreStack();
const logger       = new Logger();
let   optimizerEnabled = true;
let   state = { ramPercent: 0, closedTabsCount: 0, closedProcessesCount: 0 };

connectNative();   // opens port to C++ engine
startTabTracking();
startOptimizationLoop(5000);  // every 5 seconds
```
