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
let nativePort = null;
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

// ─── Native Messaging ─────────────────────────────────────────────────────────
function connectNative() {
  try {
    nativePort = chrome.runtime.connectNative('com.optimizer.native');

    nativePort.onMessage.addListener((message) => {
      // Update shared state from every response
      if (message.ramPercent !== undefined)          state.ramPercent = message.ramPercent;
      if (message.closedProcessesCount !== undefined) state.closedProcessesCount = message.closedProcessesCount;

      if (message.type === 'DECISION') {
        if (message.action === 'CLOSE_TAB' && message.tabId != null) {
          CloseTabSafely(message.tabId);
        } else if (message.action === 'RESTORE_TAB') {
          RestoreLastTab();
        }
      }
    });

    nativePort.onDisconnect.addListener(() => {
      console.warn('Native host disconnected:', chrome.runtime.lastError?.message ?? 'unknown');
      nativePort = null;
      setTimeout(connectNative, 5000); // auto-reconnect
    });
  } catch (e) {
    console.error('connectNative failed:', e);
    nativePort = null;
    setTimeout(connectNative, 5000);
  }
}

function sendToNative(msg) {
  if (nativePort) nativePort.postMessage(msg);
}

// ─── Optimization Loop ────────────────────────────────────────────────────────
function startOptimizationLoop(intervalMs = 5000) {
  setInterval(() => {
    if (!optimizerEnabled) return;

    // Build tab snapshot from live tabs + activity map
    chrome.tabs.query({}, (currentTabs) => {
      const tabs = currentTabs.map(tab => ({
        id: tab.id,
        title: tab.title ?? '',
        url: tab.url ?? '',
        lastActiveMs: tabActivity.get(tab.id)?.lastActiveMs ?? Date.now(),
        active: tab.active,
        pinned: tab.pinned
      }));

      sendToNative({ type: 'TAB_SNAPSHOT', tabs });
    });
  }, intervalMs);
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
        sendToNative({ type: 'USER_ACTION', action: 'RESTORE_PROCESS' });
        break;
      case 'TOGGLE_OPTIMIZER':
        optimizerEnabled = !optimizerEnabled;
        state.optimizerEnabled = optimizerEnabled;
        sendToNative({ type: 'USER_ACTION', action: 'TOGGLE_OPTIMIZER' });
        break;
    }
    return true;
  }
});

// ─── Initialisation ───────────────────────────────────────────────────────────
connectNative();
startTabTracking();
startOptimizationLoop(5000);
