# Implementation Plan: System-Aware Browser and Application Memory Optimizer

## Overview

Incremental build of the C++ backend engine and Chrome Extension frontend, wired together via Native Messaging. Tasks follow the 7-phase design, building each subsystem independently before integrating them in the main loop and popup UI.

## Tasks

- [x] 1. Set up C++ project structure and core headers
  - Rename/replace existing headers to match design: `MemoryMonitor.hpp`, `ProcessMonitor.hpp`, `DecisionEngine.hpp`, `ProcessController.hpp`, `NativeMessenger.hpp`, `Logger.hpp`, `RestoreStack.hpp`
  - Define all structs: `LogEntry`, `ProcessSnapshot`, `ScoredProcess`, `ProcessRestoreRecord`
  - Define `RestoreStack<T>` as a generic LIFO template class with `push`, `pop`, `peek`, `size`
  - Update `CMakeLists.txt` to include all new source files
  - _Requirements: All phases_

- [x] 2. Implement MemoryMonitor (Phase 4 / Main Loop)
  - [x] 2.1 Implement `MemoryMonitor` class in `src/MemoryMonitor.cpp`
    - `GetUsagePercent()` using `GlobalMemoryStatusEx` — returns value in [0.0, 100.0]
    - `GetAvailableBytes()` and `GetTotalBytes()` helpers
    - _Requirements: Phase 4, Main Loop precondition_

  - [ ]* 2.2 Write property test for MemoryMonitor
    - **Property P7 (partial): GetUsagePercent() result is always in [0.0, 100.0]**
    - **Validates: MemoryMonitor postcondition**

- [x] 3. Implement Logger (Phase 3)
  - [x] 3.1 Implement `Logger` class in `src/Logger.cpp`
    - `Log(level, action, target, detail)` — appends `LogEntry` with ISO-8601 timestamp
    - `GetRecentLogs(count)` — returns last N entries without mutation
    - Optional file sink via `std::ofstream`
    - `Clear()` empties `_entries`
    - _Requirements: Phase 3_

  - [ ]* 3.2 Write property test for Logger monotonicity
    - **Property P6: After calling Log(entry), GetRecentLogs(N) contains that entry**
    - **Validates: Logger postcondition**

- [x] 4. Implement RestoreStack (Phase 2 / Phase 6)
  - [x] 4.1 Implement `RestoreStack<T>` template in `include/RestoreStack.hpp`
    - LIFO semantics: `push`, `pop` (returns `std::optional<T>`), `peek`, `size`
    - _Requirements: Phase 2, Phase 6_

  - [ ]* 4.2 Write property test for RestoreStack LIFO ordering
    - **Property P3: Entries popped in reverse push order — push [e1,e2,e3] → pop returns e3, e2, e1**
    - **Validates: Phase 2 RestoreStack postcondition**

- [x] 5. Implement ProcessMonitor (Phase 4)
  - [x] 5.1 Implement `ProcessMonitor` class in `src/ProcessMonitor.cpp`
    - `SetWatchlist(names)` stores process name filter
    - `SampleProcesses()` using `EnumProcesses` + `GetProcessMemoryInfo`
    - `_GetMemory(hProc)` returns working set size
    - `_GetCpuPercent(pid, hProc)` using delta CPU/system time algorithm from design
    - `_IsForeground(pid)` using `GetForegroundWindow` + `GetWindowThreadProcessId`
    - _Requirements: Phase 4_

  - [ ]* 5.2 Write property test for CPU percent bounds
    - **Property P7: cpuPercent in [0.0, 100.0] for all ProcessSnapshot entries**
    - **Validates: Phase 4 GetCpuPercent postcondition**

- [x] 6. Implement DecisionEngine (Phase 1 / Phase 5)
  - [x] 6.1 Implement `ScoreProcesses` and `SelectWorstProcess` in `src/DecisionEngine.cpp`
    - `ScoreProcess(snapshot)` — memScore + cpuScore + foregroundBonus (1000 if foreground)
    - `SelectWorstProcess` — skips protected list and foreground processes
    - Define `PROTECTED_PROCESSES`: `explorer.exe`, `lsass.exe`, `csrss.exe`, `winlogon.exe`, `svchost.exe`
    - _Requirements: Phase 5_

  - [ ]* 6.2 Write property test for protected process safety
    - **Property P4: SelectWorstProcess never returns a process in PROTECTED_PROCESSES**
    - **Validates: Phase 5 SelectWorstProcess postcondition**

  - [ ]* 6.3 Write property test for foreground process safety
    - **Property P5: SelectWorstProcess never returns the foreground process**
    - **Validates: Phase 5 SelectWorstProcess postcondition**

  - [x] 6.4 Implement `ScoreTabs` and `SelectWorstTab` in `src/DecisionEngine.cpp`
    - `CalculateTabScore(tab)` — recencyScore + activityScore, result in [0, 150]
    - `SelectWorstTab` — returns tab with minimum score
    - _Requirements: Phase 1_

  - [ ]* 6.5 Write property test for tab score bounds
    - **Property P1: CalculateTabScore(tab) is always in [0, 150]**
    - **Validates: Phase 1 CalculateTabScore postcondition**

  - [ ]* 6.6 Write property test for worst tab selection
    - **Property P2: SelectWorstTab(tabList).score <= every other tab's score**
    - **Validates: Phase 1 SelectWorstTab postcondition**

- [x] 7. Checkpoint — Ensure all C++ unit and property tests pass
  - Ensure all tests pass, ask the user if questions arise.

- [x] 8. Implement ProcessController (Phase 6)
  - [x] 8.1 Implement `ProcessController` in `src/ProcessController.cpp`
    - `GetExecutablePath(pid)` using `QueryFullProcessImageNameW`
    - `TerminateProcess(target, logger)` — guards against protected list and foreground, records restore entry, calls `OpenProcess` + `TerminateProcess`
    - `RestoreProcess(record, logger)` — pops restore record, calls `ShellExecuteW`, logs result
    - _Requirements: Phase 6_

- [x] 9. Implement NativeMessenger (Phase 7 protocol)
  - [x] 9.1 Implement `NativeMessenger` in `src/NativeMessenger.cpp`
    - `ReadMessage()` — reads 4-byte little-endian length header then UTF-8 JSON body from `stdin`
    - `WriteMessage(json)` — writes 4-byte length header + JSON body to `stdout`
    - `_ReadExact(bytes)` — blocking exact-byte read helper
    - _Requirements: Phase 7 Native Messaging Protocol_

- [x] 10. Implement main.cpp — C++ main loop (Phase 7)
  - [x] 10.1 Wire all subsystems in `src/main.cpp`
    - Instantiate `MemoryMonitor`, `ProcessMonitor`, `DecisionEngine`, `ProcessController`, `NativeMessenger`, `Logger`, and both `RestoreStack` instances
    - Call `procMonitor.SetWatchlist(...)` with default watchlist
    - Implement `HandleUserAction` for `RESTORE_TAB`, `RESTORE_PROCESS`, `TOGGLE_OPTIMIZER`
    - Implement `MainLoop` per design: read → sample → score → decide → write
    - _Requirements: Phase 7 Main Loop_

- [x] 11. Checkpoint — Build and verify C++ backend compiles and message loop runs
  - Ensure all tests pass, ask the user if questions arise.

- [x] 12. Implement Chrome Extension — background.js (Phases 1, 2, 3)
  - [x] 12.1 Implement `RestoreStack` class in `background.js`
    - JavaScript class with `push`, `pop`, `peek`, `size` matching design spec
    - _Requirements: Phase 2_

  - [x] 12.2 Implement tab activity tracking
    - `startTabTracking()` — listen to `chrome.tabs.onActivated`, `onUpdated`, `onRemoved`
    - Maintain `tabActivity` map keyed by tab ID with `{ title, url, lastActiveMs }`
    - _Requirements: Phase 1_

  - [x] 12.3 Implement `CloseTabSafely(tabId)`
    - Push restore entry to `restoreStack` before closing
    - Log `TAB_CLOSED` action
    - Delete from `tabActivity`, call `chrome.tabs.remove`
    - _Requirements: Phase 2_

  - [ ]* 12.4 Write property test for restore-after-close URL consistency
    - **Property P8: RestoreLastTab() opens the same URL that was closed by CloseTabSafely()**
    - **Validates: Phase 2 CloseTabSafely + RestoreLastTab postconditions**

  - [x] 12.5 Implement `RestoreLastTab()`
    - Pop from `restoreStack`, call `chrome.tabs.create({ url })`, log `TAB_RESTORED`
    - Return `false` gracefully if stack is empty
    - _Requirements: Phase 2_

  - [x] 12.6 Implement Native Messaging connection and message loop
    - `connectNative()` — opens port to C++ host via `chrome.runtime.connectNative`
    - Handle incoming `DECISION` messages: execute `CLOSE_TAB` or `RESTORE_TAB` actions
    - Send `TAB_SNAPSHOT` messages with current `tabActivity` on each optimization tick
    - Handle `USER_ACTION` forwarding from popup messages
    - _Requirements: Phase 7_

  - [x] 12.7 Implement `startOptimizationLoop(intervalMs)`
    - Periodic timer (default 5000 ms) that sends `TAB_SNAPSHOT` to C++ engine
    - Respect `optimizerEnabled` flag
    - Expose `GET_STATE` message handler returning `{ ramPercent, closedTabsCount, closedProcessesCount }`
    - _Requirements: Phase 7_

- [x] 13. Implement Chrome Extension — popup UI (Phase 7)
  - [x] 13.1 Create `popup.html` with RAM progress bar, stats counters, and action buttons
    - Elements: `#ram-bar`, `#ram-label`, `#closed-tabs`, `#closed-procs`, `#btn-restore-tab`, `#btn-restore-proc`, `#btn-toggle`
    - _Requirements: Phase 7 Popup UI_

  - [x] 13.2 Implement `popup.js`
    - `refreshUI()` — sends `GET_STATE` to background, updates all DOM elements
    - Button click handlers send `USER_ACTION` messages to background
    - Toggle button text between "Disable Optimizer" / "Enable Optimizer"
    - Call `refreshUI()` on popup open and on a short polling interval
    - _Requirements: Phase 7 Popup UI_

- [x] 14. Update Manifest.json and native_host.json
  - Ensure `Manifest.json` declares `nativeMessaging`, `tabs`, `storage` permissions and references `popup.html` and `background.js` as service worker
  - Verify `native_host.json` has correct `path` to compiled C++ executable and allowed extension origin
  - _Requirements: Phase 7_

- [x] 15. Final checkpoint — Ensure all tests pass and extension loads without errors
  - Ensure all tests pass, ask the user if questions arise.

## Notes

- Tasks marked with `*` are optional and can be skipped for a faster MVP
- C++ and JavaScript are the implementation languages per the design document
- Property tests (P1–P8) map directly to the Correctness Properties section of the design
- Checkpoints at tasks 7, 11, and 15 validate incremental progress before moving to the next layer
