// ─── RestoreStack ─────────────────────────────────────────────────────────────
class RestoreStack {
  constructor() { this._stack = []; }
  push(entry) { this._stack.push(entry); }
  pop() { return this._stack.pop() ?? null; }
  peek() { return this._stack[this._stack.length - 1] ?? null; }
  size() { return this._stack.length; }
}

// ─── Logger ───────────────────────────────────────────────────────────────────
const logs = [];
function logAction(action, target, detail) {
  logs.push({ timestamp: new Date().toISOString(), action, target, detail });
}

// ─── State ────────────────────────────────────────────────────────────────────
let state = {
  ramPercent: 0,
  closedTabsCount: 0,
  closedProcessesCount: 0,
  optimizerEnabled: true
};

// ─── Globals ──────────────────────────────────────────────────────────────────
const tabRestoreStack = new RestoreStack();
let optimizerEnabled = true;
const tabActivity = new Map(); // tabId → { title, url, lastActiveMs }

// ─── Tab Tracking ─────────────────────────────────────────────────────────────
function startTabTracking() {
  // Update lastActiveMs when a tab is activated
  chrome.tabs.onActivated.addListener((activeInfo) => {
    const existing = tabActivity.get(activeInfo.tabId) ?? {};
    tabActivity.set(activeInfo.tabId, { ...existing, lastActiveMs: Date.now() });

    chrome.tabs.get(activeInfo.tabId, (tab) => {
      if (chrome.runtime.lastError || !tab) return;
      tabActivity.set(tab.id, {
        title: tab.title,
        url: tab.url,
        lastActiveMs: Date.now()
      });
    });
  });

  // Update title/url when a tab finishes loading
  chrome.tabs.onUpdated.addListener((tabId, changeInfo, tab) => {
    if (changeInfo.status === 'complete') {
      tabActivity.set(tabId, {
        title: tab.title,
        url: tab.url,
        lastActiveMs: tabActivity.get(tabId)?.lastActiveMs ?? Date.now()
      });
    }
  });

  // Remove from tracking when a tab is closed externally
  chrome.tabs.onRemoved.addListener((tabId) => {
    tabActivity.delete(tabId);
  });
}

// ─── JS Appx: Per-Tab Memory ──────────────────────────────────────────────────
// Since chrome.processes is restricted to Dev/Canary, we use a clever workaround:
// Inject a tiny script into each tab to read `performance.memory.usedJSHeapSize`.
// While this is just the JS heap (not full OS RAM), it scales extremely well 
// with how "heavy" a tab is, making it a perfect tie-breaker for Stable Chrome.
async function getTabMemoryMap(currentTabs) {
  const memoryMap = new Map(); // tabId → bytes

  if (!chrome.scripting) return memoryMap;

  // Query JS heap size in parallel for all normal tabs
  const promises = currentTabs.map(tab => {
    if (!tab.url || tab.url.startsWith('chrome://') || tab.url.startsWith('edge://') || 
        tab.url.startsWith('about:') || tab.url.includes('chrome.google.com/webstore')) {
      return Promise.resolve();
    }
    
    return chrome.scripting.executeScript({
      target: { tabId: tab.id },
      func: () => {
        if (performance && performance.memory) {
          return performance.memory.usedJSHeapSize;
        }
        return 0;
      }
    })
    .then(results => {
      if (results && results[0] && results[0].result) {
        memoryMap.set(tab.id, results[0].result);
      }
    })
    .catch(e => {
        // Silently ignore errors for restricted pages (PDFs, WebStore, etc)
    });
  });

  await Promise.all(promises);
  return memoryMap;
}

// ─── Close Tab Safely ─────────────────────────────────────────────────────────
function CloseTabSafely(tabId) {
  const tab = tabActivity.get(tabId);
  if (!tab) return;

  // Record before closing (for restore)
  tabRestoreStack.push({ title: tab.title, url: tab.url, closedAt: Date.now() });
  state.closedTabsCount = tabRestoreStack.size();

  logAction('TAB_CLOSED', tab.title, tab.url);
  tabActivity.delete(tabId);
  chrome.tabs.remove(tabId);
}

// ─── Restore Last Tab ─────────────────────────────────────────────────────────
function RestoreLastTab() {
  const entry = tabRestoreStack.pop();
  if (!entry) return false;

  chrome.tabs.create({ url: entry.url });
  logAction('TAB_RESTORED', entry.title, entry.url);
  state.closedTabsCount = tabRestoreStack.size();
  return true;
}

// ─── HTTP Server Communication ──────────────────────────────────────────────────
async function sendToServer(endpoint, data) {
  try {
    const res = await fetch(`http://localhost:9001${endpoint}`, {
      method: 'POST',
      headers: { 'Content-Type': 'application/json' },
      body: JSON.stringify(data)
    });
    return await res.json();
  } catch (e) {
    // Silent fail — daemon may be offline
    return null;
  }
}

function handleServerResponse(message) {
  if (!message) return;
  if (message.ramPercent !== undefined) state.ramPercent = message.ramPercent;
  if (message.closedProcessesCount !== undefined) state.closedProcessesCount = message.closedProcessesCount;

  if (message.type === 'DECISION') {
    // Handle multi-tab close proposals (new format)
    if (message.proposeCloseTabs && Array.isArray(message.proposeCloseTabs) && message.proposeCloseTabs.length > 0) {
      const tabs = message.proposeCloseTabs;
      console.log(`[TabOptimizer] Daemon proposed closing ${tabs.length} tab(s)`);

      // Build a summary of tabs to close
      const tabSummary = tabs.map(t => {
        const memMB = t.memoryBytes ? `${Math.round(t.memoryBytes / (1024 * 1024))} MB` : 'N/A';
        return `"${t.title}" (idle ${t.idleSec}s, ${memMB})`;
      }).join('\n');

      // Store pending tab IDs for the notification handler
      const tabIds = tabs.map(t => t.tabId);
      const notifId = `prompt_tabs_${Date.now()}`;

      // Store in a global map so the notification click handler can access them
      pendingTabCloseRequests.set(notifId, tabIds);

      chrome.notifications.create(notifId, {
        type: 'basic',
        iconUrl: 'icon.png',
        title: `⚠️ High Memory: ${tabs.length} idle tab(s)`,
        message: `Close idle tabs?\n${tabSummary}`,
        buttons: [{ title: 'Yes, close all' }, { title: 'No, keep them' }],
        requireInteraction: true
      });
    }

    // Backward compat: single tab proposal
    if (message.proposeCloseTab) {
      const tId = message.proposeCloseTab.tabId;
      const title = message.proposeCloseTab.title;
      console.log(`[TabOptimizer] Daemon proposed closing tab: "${title}" (id=${tId})`);
      chrome.notifications.create(`prompt_tab_${tId}`, {
        type: 'basic',
        iconUrl: 'icon.png',
        title: '⚠️ High Memory Usage',
        message: `Close idle tab "${title}" to free RAM?`,
        buttons: [{ title: 'Yes, close it' }, { title: 'No, keep it' }],
        requireInteraction: true
      });
    }
    // Note: System process prompts are handled natively by C++ Win32 dialog
  }
}

// ─── Pending Tab Close Requests (for notification handler) ────────────────────
const pendingTabCloseRequests = new Map(); // notifId → [tabId, ...]

// ─── Optimization Loop ────────────────────────────────────────────────────────
// Uses setTimeout instead of chrome.alarms to avoid Chrome's 30s minimum throttle.
// This ensures the extension polls the daemon every 5 seconds, matching the
// daemon's own evaluation cycle so tab kill decisions are picked up immediately.
const SYNC_INTERVAL_MS = 5000;

async function performOptimizationCheck() {
  if (!optimizerEnabled) {
    setTimeout(performOptimizationCheck, SYNC_INTERVAL_MS);
    return;
  }

  chrome.tabs.query({}, async (currentTabs) => {
    // Get per-tab memory via JS heap proxy
    const tabMemMap = await getTabMemoryMap(currentTabs);

    const tabs = currentTabs.map(tab => {
      let activity = tabActivity.get(tab.id);
      if (!activity) {
        activity = { title: tab.title, url: tab.url, lastActiveMs: Date.now() };
        tabActivity.set(tab.id, activity);
      }
      return {
        id: tab.id,
        title: tab.title ?? '',
        url: tab.url ?? '',
        lastActiveMs: activity.lastActiveMs,
        memoryBytes: tabMemMap.get(tab.id) || 0,  // Per-tab memory from chrome.processes
        active: tab.active,
        pinned: tab.pinned
      };
    });

    try {
      const response = await sendToServer('/sync', { type: 'TAB_SNAPSHOT', tabs });
      handleServerResponse(response);
    } catch (e) {
      // Daemon offline, silently retry
    }

    // Schedule next check
    setTimeout(performOptimizationCheck, SYNC_INTERVAL_MS);
  });
}

function startOptimizationLoop() {
  // Kick off the first check immediately
  performOptimizationCheck();
}

// ─── Runtime Message Handler (popup ↔ background) ────────────────────────────
chrome.runtime.onMessage.addListener((message, _sender, sendResponse) => {
  if (message.type === 'GET_STATE') {
    sendResponse({ ...state });
    return true;
  }

  if (message.type === 'USER_ACTION') {
    switch (message.action) {
      case 'RESTORE_TAB':
        RestoreLastTab();
        break;
      case 'RESTORE_PROCESS':
        sendToServer('/action', { type: 'USER_ACTION', action: 'RESTORE_PROCESS' });
        break;
      case 'TOGGLE_OPTIMIZER':
        optimizerEnabled = !optimizerEnabled;
        state.optimizerEnabled = optimizerEnabled;
        sendToServer('/action', { type: 'USER_ACTION', action: 'TOGGLE_OPTIMIZER' });
        break;
    }
    return true;
  }
});

// ─── Notifications Handler ────────────────────────────────────────────────────
chrome.notifications.onButtonClicked.addListener((notificationId, buttonIndex) => {
  if (buttonIndex === 0) { // "Yes" clicked
    // Multi-tab close request
    if (pendingTabCloseRequests.has(notificationId)) {
      const tabIds = pendingTabCloseRequests.get(notificationId);
      for (const tabId of tabIds) {
        CloseTabSafely(tabId);
      }
      pendingTabCloseRequests.delete(notificationId);
    }
    // Single tab close request (backward compat)
    else if (notificationId.startsWith('prompt_tab_')) {
      const tabId = parseInt(notificationId.replace('prompt_tab_', ''), 10);
      CloseTabSafely(tabId);
    }
  } else {
    // "No" clicked — clean up pending request
    pendingTabCloseRequests.delete(notificationId);
  }
  chrome.notifications.clear(notificationId);
});

// ─── Initialisation ───────────────────────────────────────────────────────────
startTabTracking();
startOptimizationLoop();
