async function refreshUI() {
  const state = await chrome.runtime.sendMessage({ type: "GET_STATE" });
  if (!state) return;

  document.getElementById("ram-bar").value = state.ramPercent;
  document.getElementById("ram-label").textContent = state.ramPercent.toFixed(1) + "%";
  document.getElementById("closed-tabs").textContent = state.closedTabsCount;
  document.getElementById("closed-procs").textContent = state.closedProcessesCount;

  const btnToggle = document.getElementById("btn-toggle");
  if (state.enabled) {
    btnToggle.textContent = "Disable Optimizer";
    btnToggle.classList.remove("enabled");
  } else {
    btnToggle.textContent = "Enable Optimizer";
    btnToggle.classList.add("enabled");
  }
}

document.addEventListener("DOMContentLoaded", () => {
  refreshUI();
  setInterval(refreshUI, 2000);

  document.getElementById("btn-restore-tab").addEventListener("click", () => {
    chrome.runtime.sendMessage({ type: "USER_ACTION", action: "RESTORE_TAB" });
  });

  document.getElementById("btn-restore-proc").addEventListener("click", () => {
    chrome.runtime.sendMessage({ type: "USER_ACTION", action: "RESTORE_PROCESS" });
  });

  document.getElementById("btn-toggle").addEventListener("click", async () => {
    await chrome.runtime.sendMessage({ type: "USER_ACTION", action: "TOGGLE_OPTIMIZER" });
    refreshUI();
  });
});
