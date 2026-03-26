let tabActivity = {};

const INACTIVE_THRESHOLD = 30; // seconds

// Runs when extension installs
chrome.runtime.onInstalled.addListener(() => {
    console.log("Extension Installed");
});

// 🔥 1. Detect new tab created
chrome.tabs.onCreated.addListener((tab) => {
    console.log("New Tab Opened:", {
        id: tab.id,
        title: tab.title,
        url: tab.url
    });
});

// 🔥 2. Detect tab closed
chrome.tabs.onRemoved.addListener((tabId) => {
    console.log("Tab Closed:", tabId);
});

// 🔥 3. Detect active tab change (IMPORTANT)
chrome.tabs.onActivated.addListener((activeInfo) => {
    chrome.tabs.get(activeInfo.tabId, (tab) => {

        if (!tab.url || tab.url.startsWith("chrome://")) {
            return;
        }

        let now = Date.now();

        tabActivity[tab.id] = {
            title: tab.title,
            url: tab.url,
            lastActive: now
        };

        console.log("Updated Active Tab:", tabActivity[tab.id]);
    });
});

chrome.tabs.onUpdated.addListener((tabId, changeInfo, tab) => {

    if (changeInfo.status === "complete") {

        if (!tab.url || tab.url.startsWith("chrome://")) {
            return;
        }

        let now = Date.now();

        tabActivity[tab.id] = {
            title: tab.title,
            url: tab.url,
            lastActive: now
        };

        console.log("Tab Loaded & Tracked:", tabActivity[tab.id]);
    }
});

setInterval(() => {

    let now = Date.now();

    console.log("---- Optimizing Tabs ----");

    for (let tabId in tabActivity) {

        let tab = tabActivity[tabId];
        let inactiveTime = (now - tab.lastActive) / 1000;
        let isLowPriority = inactiveTime > INACTIVE_THRESHOLD;

        let priority = inactiveTime > INACTIVE_THRESHOLD ? "LOW" : "HIGH";

        console.log({
            id: tabId,
            title: tab.title,
            inactiveTime: inactiveTime.toFixed(2) + " sec",
            priority: priority
        });


        if (isLowPriority) {

            console.log(`Closing Tab: ${tab.title}`);

            chrome.tabs.remove(parseInt(tabId));

            delete tabActivity[tabId];
        }
    }

}, 5000);