# System-Aware Tab & Memory Optimizer

A robust, system-level memory optimization tool that intelligently manages both heavy background Windows applications and idle Google Chrome tabs to constantly keep your system responsive. 

Unlike basic tab limiters that blindly suspend tabs, this optimizer operates as a background C++ daemon working in tandem with a Chrome Extension. It evaluates real-time system memory and prompts you to close only the most memory-intensive, idle applications and tabs when your PC is under stress.

## 🚀 Key Features

*   **Two-Pronged Optimization:** Manages both OS-level desktop applications and Google Chrome browser tabs.
*   **System-Aware:** Only activates when overall System RAM exceeds **75%**. It doesn't nag you if you have plenty of memory available.
*   **Idle-First Logic:** 
    *   **Desktop Apps:** Identifies apps that are visible on the taskbar but haven't had focus in over **20 seconds**.
    *   **Chrome Tabs:** Identifies tabs that haven't been viewed in over **20 seconds**. Completely ignores active and pinned tabs.
*   **Memory Tiebreaking:** When memory is full, it identifies the *single absolute worst* tab (highest JS heap memory footprint) and prompts you to close it. Desktop apps are presented in a sorted list from heaviest to lightest.
*   **Non-Aggressive Prompts:** Built-in **40-second cooldown** between prompts to ensure the tool helps you instead of interrupting your workflow.
*   **Safe-List:** Respects a `whitelist.txt` file to prevent critical system processes and preferred apps from ever being prompted for closure.

## 🧠 Architecture Setup

The project is split into two communicating components:

1.  **C++ Daemon (`optimizer.exe`):** The brain of the operation. Uses Win32 APIs (`psapi.h`, `User32`) to monitor system RAM and track which window has the user's foreground focus. It hosts a lightweight HTTP server (`MiniHttpServer`) on port `9001` to communicate with Chrome.
2.  **Chrome Extension (MV3):** An extension that continuously tracks tab activity. It injects a secure, lightweight script to measure the `performance.memory.usedJSHeapSize` of your tabs as a proxy for their RAM footprint. It syncs this data to the daemon every 5 seconds.

## ⚙️ Prerequisites

*   **OS:** Windows 10/11
*   **Compiler:** GCC (MinGW) supporting C++17
*   **Browser:** Google Chrome
*   **Libraries:** Standard Windows libraries (psapi, User32, Shell32, ole32, oleaut32, uuid, ws2_32)

## 🛠️ Building the Project

Ensure you have MinGW installed and added to your system's PATH.

Clone the repository and build the C++ daemon:

```bash
git clone https://github.com/Aaryan13-hub/System-Aware-Tab-Memory-Optimizer.git
cd System-Aware-Tab-Memory-Optimizer
g++ -std=c++17 -I include -o optimizer.exe src/main.cpp src/MemoryMonitor.cpp src/Logger.cpp src/ProcessMonitor.cpp src/DecisionEngine.cpp src/ProcessController.cpp src/NativeMessenger.cpp -lpsapi -lUser32 -lShell32 -lole32 -loleaut32 -luuid -lws2_32
```

## 🧩 Installing the Browser Extension

1.  Open Google Chrome and navigate to `chrome://extensions/`
2.  Enable **Developer mode** using the toggle in the top right corner.
3.  Click **Load unpacked**.
4.  Select the `tab-optimizer-extension` folder located inside this repository.
5.  Wait for the extension to load. (Ensure you accept the `<all_urls>` permission, which is required to measure tab memory).

## 🏃‍♂️ Running the Optimizer

1.  Run the created executable:
    ```bash
    ./optimizer.exe
    ```
2.  The daemon runs invisibly in your terminal, outputting logs to `optimizer.log`.
3.  **To test it:** Open heavy applications (like IDEs) and several YouTube/React tabs. Let your memory exceed 75%. Click over to a new tab/app, wait 20 seconds, and watch the optimizer prompt you!

## 📝 Configuration

You can protect specific processes from ever being closed by listing their executable names in the `whitelist.txt` file in the root directory.

*Example `whitelist.txt`:*
```
explorer.exe
chrome.exe
Taskmgr.exe
```

## 🛡️ Privacy

This tool runs entirely **locally** on your machine. The C++ daemon and Chrome extension communicate via `127.0.0.1:9001`. No tab URLs, titles, or active process data ever leaves your computer.