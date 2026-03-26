#include <windows.h>
#include <iostream>
#include <thread>
#include <chrono>

using namespace std;


class MemoryMonitor {
private:
    MEMORYSTATUSEX memInfo;

public:
    MemoryMonitor() {
        memInfo.dwLength = sizeof(MEMORYSTATUSEX);
    }

    double getUsagePercent() {
        GlobalMemoryStatusEx(&memInfo);

        DWORDLONG totalRAM = memInfo.ullTotalPhys;
        DWORDLONG usedRAM = memInfo.ullTotalPhys - memInfo.ullAvailPhys;

        return (double)usedRAM / totalRAM * 100;
    }
};

// 🔷 2. Native Messaging Class
class NativeMessenger {
public:
    void sendMessage(string message) {
        int len = message.length();

        // Send length (4 bytes)
        cout.write(reinterpret_cast<char*>(&len), 4);

        // Send JSON message
        cout << message;
        cout.flush();
    }
};


// 🔷 3. Optimizer Engine (Controller)
class OptimizerEngine {
private:
    MemoryMonitor memoryMonitor;
    NativeMessenger messenger;

public:
    void run() {
        while (true) {
            double usage = memoryMonitor.getUsagePercent();

            string json =
                "{\"usagePercent\": " + to_string(usage) + "}";

            messenger.sendMessage(json);

            Sleep(2000); // 2 sec delay
        }
    }
};

// 🔷 Main Function
int main() {
    OptimizerEngine engine;
    engine.run();
    return 0;
}
