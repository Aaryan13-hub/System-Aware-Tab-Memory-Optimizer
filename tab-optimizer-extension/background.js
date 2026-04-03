// 🔷 Global Variables
let port = null;
let isMemoryHigh = false;
let tabActivity = {};

const INACTIVE_THRESHOLD = 30;


// 🔷 Safe Native Messaging Connection
function connectNative() {
    try {
        if (!chrome.runtime.connectNative) {
            console.error("Native messaging not supported");
            return;
        }

        port = chrome.runtime.connectNative("com.tab.optimizer");

        port.onMessage.addListener((msg) => {
            console.log("RAM from C++:", msg);
            isMemoryHigh = msg.usagePercent > 70;
        });

        port.onDisconnect.addListener(() => {
            console.log("Disconnected from native host");
            port = null;
        });

    } catch (e) {
        console.error("Connection failed:", e);
    }
}


// 🔥 Call after startup
connectNative();


// 🔷 Tab Tracking
chrome.tabs.onActivated.addListener((activeInfo) => {
    chrome.tabs.get(activeInfo.tabId, (tab) => {

        if (!tab || !tab.url || tab.url.startsWith("chrome://")) return;

        tabActivity[tab.id] = {
            title: tab.title,
            url: tab.url,
            lastActive: Date.now()
        };
    });
});


chrome.tabs.onUpdated.addListener((tabId, changeInfo, tab) => {
    if (changeInfo.status === "complete") {

        if (!tab || !tab.url || tab.url.startsWith("chrome://")) return;

        tabActivity[tab.id] = {
            title: tab.title,
            url: tab.url,
            lastActive: Date.now()
        };
    }
});


chrome.tabs.onRemoved.addListener((tabId) => {
    delete tabActivity[tabId];
});

function calculateScore(tab, inactiveTime) {

    // Recently used = high score
    let recencyScore = Math.max(0, 50 - inactiveTime);

    // Active vs inactive
    let activityScore = inactiveTime > 30 ? 0 : 50;

    // Final score
    return recencyScore + activityScore;
}


// 🔷 Optimization Loop
setInterval(() => {

    let now = Date.now();

    console.log("Memory:", isMemoryHigh ? "HIGH" : "NORMAL");

    if (!isMemoryHigh) return;

    for (let tabId in tabActivity) {

        let tab = tabActivity[tabId];
        let inactiveTime = (now - tab.lastActive) / 1000;

        let isLow = inactiveTime > INACTIVE_THRESHOLD;

        console.log(tab.title, "->", inactiveTime.toFixed(2), "sec");

        if (isLow) {
            console.log("Closing:", tab.title);

            chrome.tabs.remove(parseInt(tabId));
            delete tabActivity[tabId];
        }
    }

}, 5000);