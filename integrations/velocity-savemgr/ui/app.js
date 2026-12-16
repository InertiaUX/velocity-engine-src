const UPLOADED_GROUP = "__uploaded";

const state = {
  users: [],
  saves: [],
  uploads: [],
  selectedIds: [],
  selectionAnchor: "",
  selectedId: "",
  selectedSave: null,
  selectedGroup: "",
  busy: false,
  extra: "",
  capabilities: {},
  driveToken: "",
};

const els = {
  statusLine: document.getElementById("status-line"),
  tvOpen: document.getElementById("tv-open"),
  workspace: document.getElementById("workspace"),
  accountList: document.getElementById("account-list"),
  accountNote: document.getElementById("account-note"),
  userFilter: document.getElementById("user-filter"),
  platformFilter: document.getElementById("platform-filter"),
  gameList: document.getElementById("game-list"),
  saveHeading: document.getElementById("save-heading"),
  selectAll: document.getElementById("select-all"),
  selectAllLabel: document.getElementById("select-all-label"),
  saveList: document.getElementById("save-list"),
  selectionHeading: document.getElementById("selection-heading"),
  saveDetail: document.getElementById("save-detail"),
  fileList: document.getElementById("file-list"),
  filePath: document.getElementById("file-path"),
  fileReplace: document.getElementById("file-replace"),
  fileEditForm: document.getElementById("file-edit-form"),
  fileEditBtn: document.getElementById("file-edit-btn"),
  dropZone: document.getElementById("drop-zone"),
  dropFiles: document.getElementById("drop-files"),
  dropStatus: document.getElementById("drop-status"),
  mountBtn: document.getElementById("mount-btn"),
  unmountBtn: document.getElementById("unmount-btn"),
  usbExportBtn: document.getElementById("usb-export-btn"),
  backupBtn: document.getElementById("backup-btn"),
  actionNote: document.getElementById("action-note"),
  actionResult: document.getElementById("action-result"),
  resignToggle: document.getElementById("resign-toggle"),
  reregionToggle: document.getElementById("reregion-toggle"),
  importToggle: document.getElementById("import-toggle"),
  reregionForm: document.getElementById("reregion-form"),
  reregionRun: document.getElementById("reregion-run"),
  settingEnvironment: document.getElementById("setting-environment"),
  settingHardware: document.getElementById("setting-hardware"),
  settingMode: document.getElementById("setting-mode"),
  settingUsb: document.getElementById("setting-usb"),
  jobTitle: document.getElementById("job-title"),
  jobError: document.getElementById("job-error"),
  jobResult: document.getElementById("job-result"),
  decryptRun: document.getElementById("decrypt-run"),
  encryptRun: document.getElementById("encrypt-run"),
  resignForm: document.getElementById("resign-form"),
  resignUser: document.getElementById("resign-user"),
  resignUsername: document.getElementById("resign-username"),
  resignAccountResolved: document.getElementById("resign-account-resolved"),
  resignRun: document.getElementById("resign-run"),
  importForm: document.getElementById("import-form"),
  importUser: document.getElementById("import-user"),
  importOverwrite: document.getElementById("import-overwrite"),
  importRun: document.getElementById("import-run"),
  downloadRun: document.getElementById("download-run"),
  backupForm: document.getElementById("backup-form"),
  backupKeep: document.getElementById("backup-keep"),
  backupFtpHost: document.getElementById("backup-ftp-host"),
  backupFtpPort: document.getElementById("backup-ftp-port"),
  backupFtpUser: document.getElementById("backup-ftp-user"),
  backupFtpPass: document.getElementById("backup-ftp-pass"),
  backupFtpPath: document.getElementById("backup-ftp-path"),
  backupDriveFolder: document.getElementById("backup-drive-folder"),
  backupDriveToken: document.getElementById("backup-drive-token"),
  backupLocal: document.getElementById("backup-local"),
  backupUsb: document.getElementById("backup-usb"),
  backupFtp: document.getElementById("backup-ftp"),
  backupDrive: document.getElementById("backup-drive"),
  backupTitle: document.getElementById("backup-title"),
  backupStatus: document.getElementById("backup-status"),
  apiHelpForm: document.getElementById("api-help-form"),
  brokerUrl: document.getElementById("broker-url"),
  enrollToken: document.getElementById("enroll-token"),
  apiHelpEnabled: document.getElementById("api-help-enabled"),
  apiHelpStatus: document.getElementById("api-help-status"),
};

async function api(path, options = {}) {
  const headers = Object.assign({ "Content-Type": "application/json" }, options.headers || {});
  const response = await fetch(path, Object.assign({}, options, { headers }));
  const data = await response.json();
  if (!response.ok) {
    const message = data && data.error && data.error.message ? data.error.message : "Request failed.";
    throw new Error(message);
  }
  return data;
}

function escapeHtml(value) {
  return String(value || "").replace(/[&<>"']/g, (ch) => ({
    "&": "&amp;",
    "<": "&lt;",
    ">": "&gt;",
    '"': "&quot;",
    "'": "&#39;",
  }[ch]));
}

function applyStatus(status) {
  els.statusLine.textContent = `${status.product} ${status.version} · ${status.environment} · hardware verified: no`;
}

function setTab(name) {
  document.querySelectorAll(".tab").forEach((tab) => {
    tab.classList.toggle("active", tab.dataset.tab === name);
  });
  document.querySelectorAll(".tab-panel").forEach((panel) => {
    panel.hidden = panel.id !== `tab-${name}`;
  });
}

function formatSize(bytes) {
  const n = Number(bytes) || 0;
  if (n < 1024) return `${n} B`;
  if (n < 1024 * 1024) return `${(n / 1024).toFixed(1)} KB`;
  return `${(n / (1024 * 1024)).toFixed(1)} MB`;
}

function userLabel(user) {
  const name = user.username || user.uid;
  return user.account_id ? `${name} · ${user.account_id}` : name;
}

function renderUsers() {
  const current = els.userFilter.value;
  els.userFilter.innerHTML = `<option value="">All users</option>` +
    state.users.map((user) => `<option value="${user.uid}">${escapeHtml(user.username)}</option>`).join("");
  els.userFilter.value = current;
  els.importUser.innerHTML = state.users.map((user) =>
    `<option value="${user.uid}">${escapeHtml(userLabel(user))}</option>`
  ).join("");
  els.resignUser.innerHTML = `<option value="">Choose a console user</option>` +
    state.users.map((user) => `<option value="${user.uid}">${escapeHtml(userLabel(user))}</option>`).join("");
  renderAccounts();
}

function renderAccounts() {
  if (!state.users.length) {
    els.accountList.innerHTML = `<li class="muted">No console users found.</li>`;
    return;
  }
  els.accountList.innerHTML = state.users.map((user) => {
    const account = user.account_id || "not found";
    const source = user.account_source ? ` · ${user.account_source}` : "";
    return `<li class="account-row">
      <div>
        <strong>${escapeHtml(user.username || user.uid)}</strong><br>
        Account ID: ${escapeHtml(account)}${escapeHtml(source)}<br>
        ${user.save_count || 0} saves · ${user.title_count || 0} games
      </div>
      <div class="actions">
        <button type="button" data-browse="${escapeHtml(user.uid)}">Show saves</button>
        <button type="button" data-resign="${escapeHtml(user.uid)}">Use for resign</button>
      </div>
    </li>`;
  }).join("");
}

function listedSaves() {
  return state.saves.concat(state.uploads.filter((item) => !item.companion_key));
}

function findListed(id) {
  return listedSaves().find((save) => save.id === id) || null;
}

function saveName(save, fallback) {
  if (!save) return fallback || "";
  return save.save_name || save.filename || save.id;
}

function currentGroupItems() {
  if (!state.selectedGroup) return [];
  return listedSaves().filter((save) => groupKey(save) === state.selectedGroup);
}

function pruneSelection() {
  const known = new Set(listedSaves().map((save) => save.id));
  state.selectedIds = state.selectedIds.filter((id) => known.has(id));
  if (state.selectionAnchor && !known.has(state.selectionAnchor)) {
    state.selectionAnchor = "";
  }
  if (!state.selectedId || !known.has(state.selectedId)) {
    state.selectedId = state.selectedIds[state.selectedIds.length - 1] || "";
    state.selectedSave = findListed(state.selectedId);
  }
}

function groupKey(save) {
  const id = (save.title_id || "").trim();
  return id || UPLOADED_GROUP;
}

function gameGroups(saves) {
  const map = new Map();
  saves.forEach((save) => {
    const key = groupKey(save);
    if (!map.has(key)) map.set(key, []);
    map.get(key).push(save);
  });
  const groups = Array.from(map.entries()).map(([key, items]) => {
    const named = items.find((item) => item.title_name && item.title_name !== item.title_id);
    const title = key === UPLOADED_GROUP
      ? "Uploaded"
      : (named && named.title_name) || items[0].title_name || key;
    return { key, title, titleId: key === UPLOADED_GROUP ? "" : key, items };
  });
  groups.sort((a, b) => {
    if (a.key === UPLOADED_GROUP) return 1;
    if (b.key === UPLOADED_GROUP) return -1;
    return a.title.localeCompare(b.title);
  });
  return groups;
}

function showExtra(name) {
  state.extra = state.extra === name ? "" : name;
  els.resignForm.hidden = state.extra !== "resign";
  els.reregionForm.hidden = state.extra !== "reregion";
  els.importForm.hidden = state.extra !== "import";
}

function openExtra(name) {
  state.extra = name;
  els.resignForm.hidden = name !== "resign";
  els.reregionForm.hidden = name !== "reregion";
  els.importForm.hidden = name !== "import";
}

function renderSaves() {
  const listed = listedSaves();
  const groups = gameGroups(listed);
  if (state.selectedGroup && !groups.some((group) => group.key === state.selectedGroup)) {
    state.selectedGroup = "";
  }
  if (!groups.length) {
    els.gameList.innerHTML = `<li class="muted">No games found.</li>`;
  } else {
    els.gameList.innerHTML = groups.map((group) => {
      const selected = group.key === state.selectedGroup ? " active" : "";
      const count = group.items.length === 1 ? "1 save" : `${group.items.length} saves`;
      const pickedCount = group.items.filter((item) => state.selectedIds.includes(item.id)).length;
      const pickedNote = pickedCount ? ` · ${pickedCount} selected` : "";
      const titleLine = group.titleId
        ? `${escapeHtml(group.titleId)} · ${count}${pickedNote}`
        : `${count}${pickedNote}`;
      return `<li><button type="button" class="${selected}" data-group="${escapeHtml(group.key)}">
        <strong>${escapeHtml(group.title)}</strong><br>
        <span class="muted">${titleLine}</span>
      </button></li>`;
    }).join("");
  }
  const current = groups.find((group) => group.key === state.selectedGroup);
  if (!current) {
    els.saveHeading.textContent = "Saves";
    els.saveList.innerHTML = `<li class="muted">Choose a game.</li>`;
    syncSelectAll();
    syncActions();
    return;
  }
  els.saveHeading.textContent = current.title;
  els.saveList.innerHTML = current.items.map((save) => {
    const opened = save.id === state.selectedId ? " active" : "";
    const picked = state.selectedIds.includes(save.id) && save.id !== state.selectedId ? " picked" : "";
    const checked = state.selectedIds.includes(save.id) ? " checked" : "";
    const name = save.save_name || save.filename || "save";
    return `<li class="save-row">
      <label class="check"><input type="checkbox" data-check="${save.id}"${checked} aria-label="Include ${escapeHtml(name)}"></label>
      <button type="button" class="${opened}${picked}" data-id="${save.id}">
        <strong>${escapeHtml(name)}</strong><br>
        ${(save.platform || "unknown").toUpperCase()}${save.size_bytes ? ` · ${formatSize(save.size_bytes)}` : ""} · ${escapeHtml(save.account_id || save.uid || "upload")}
      </button>
    </li>`;
  }).join("");
  syncSelectAll();
  syncActions();
}

function syncSelectAll() {
  const items = currentGroupItems();
  const selectedHere = items.filter((save) => state.selectedIds.includes(save.id)).length;
  els.selectAllLabel.hidden = items.length === 0;
  els.selectAll.checked = items.length > 0 && selectedHere === items.length;
  els.selectAll.indeterminate = selectedHere > 0 && selectedHere < items.length;
}

function renderDetail(save) {
  const count = state.selectedIds.length;
  els.selectionHeading.textContent = count > 1 ? "Selected saves" : "Selected save";
  if (!count) {
    els.saveDetail.textContent = "Choose a game, then a save.";
    return;
  }
  const names = state.selectedIds.map((id) => escapeHtml(saveName(findListed(id), id)));
  const summary = count === 1
    ? ""
    : `<p><strong>${count} saves selected.</strong> The buttons run on each of them. Files stay on the one opened last.</p>
       <p>${names.join("<br>")}</p>`;
  if (!save) {
    els.saveDetail.innerHTML = summary;
    return;
  }
  els.saveDetail.innerHTML = `
    ${summary}
    <p><strong>${escapeHtml(save.title_name || save.filename || save.id)}</strong></p>
    <p>Title ID: ${escapeHtml(save.title_id || "not found")}</p>
    <p>Account ID: ${escapeHtml(save.account_id || "not found")}</p>
    <p>Headers: ${escapeHtml(save.container_kind || "unknown")} · ${escapeHtml(save.header_hex || "none")}</p>
    <p>Save: ${escapeHtml(save.save_name || save.filename || "")}</p>
    <p>User: ${escapeHtml(save.uid || "upload")}</p>
    <p>Platform: ${escapeHtml(save.platform || "unknown")}</p>
    <p>Size: ${formatSize(save.size_bytes)} (${save.size_bytes || 0} bytes)</p>
    <p>Modified: ${escapeHtml(save.modified_at || "unknown")}</p>
    <p>ID: ${escapeHtml(save.id)}</p>
  `;
}

function selectionScope(single, many) {
  const count = state.selectedIds.length;
  return count > 1 ? many.replace("%n", String(count)) : single;
}

function syncActions() {
  const caps = state.capabilities;
  const count = state.selectedIds.length;
  const has = count > 0 && !state.busy;
  els.decryptRun.textContent = count > 1 ? `Decrypt ${count} saves` : "Decrypt";
  els.encryptRun.textContent = count > 1 ? `Encrypt ${count} saves` : "Encrypt";
  els.resignToggle.textContent = count > 1 ? `Resign ${count} saves` : "Resign";
  els.reregionToggle.textContent = count > 1 ? `Reregion ${count} saves` : "Reregion";
  els.importToggle.textContent = count > 1 ? `Put ${count} on console` : "Put on console";
  els.downloadRun.textContent = count > 1 ? `Download ${count} saves` : "Download";
  els.resignRun.textContent = count > 1 ? `Resign ${count} saves` : "Resign this save";
  els.reregionRun.textContent = count > 1 ? `Reregion ${count} saves` : "Reregion this save";
  els.importRun.textContent = count > 1 ? `Put ${count} saves on the console` : "Put this save on the console";
  els.decryptRun.disabled = !has || !caps.decrypt;
  els.encryptRun.disabled = !has || !caps.encrypt;
  els.resignToggle.disabled = !has || !caps.resign;
  els.resignRun.disabled = !has || !caps.resign;
  els.reregionToggle.disabled = !has || !caps.reregion;
  els.reregionRun.disabled = !has || !caps.reregion;
  els.importToggle.disabled = !has || !caps.import;
  els.importRun.disabled = !has || !caps.import;
  els.downloadRun.disabled = !has || caps.backup === false;
  els.decryptRun.title = caps.decrypt
    ? selectionScope(
      "Decrypt this save. Encrypted images decrypt on the console.",
      "Decrypt these %n saves, one after another.",
    )
    : "Decrypt is not available on this process.";
  els.encryptRun.title = caps.encrypt
    ? selectionScope(
      "Rebuild a console image from the staged tree.",
      "Rebuild console images for these %n saves, one after another.",
    )
    : "Encrypt is not available on this process.";
  els.resignToggle.title = caps.resign
    ? selectionScope(
      "Rewrite ACCOUNT_ID on a staged copy.",
      "Rewrite ACCOUNT_ID on these %n staged copies.",
    )
    : "Resign is not available on this process.";
  els.downloadRun.title = caps.backup === false
    ? "Download is not available on this process."
    : selectionScope(
      "Download this save as a ZIP.",
      "Download these %n saves as ZIP files.",
    );
  els.importToggle.title = caps.import
    ? selectionScope(
      "Write this save onto a console user.",
      "Write these %n saves onto a console user.",
    )
    : "Putting a save on a user stays off in this host preview.";
}

function applyCapabilities() {
  const caps = state.capabilities;
  els.mountBtn.disabled = !caps.mount;
  els.unmountBtn.disabled = !caps.mount;
  els.usbExportBtn.disabled = !caps.usb_export;
  els.tvOpen.disabled = !caps.tv_open;
  els.tvOpen.title = caps.tv_open
    ? "Open the TV page in the console browser."
    : "Show on TV is available on the console manager.";
  els.fileEditBtn.disabled = !caps.edit_files;
  els.actionNote.textContent = [
    caps.mount ? "Mount is available on this process." : "Mount stays off in this host preview.",
    caps.usb_export ? "USB export is available." : "USB export stays off until a console USB mount is present.",
    caps.backup ? "Backup can package a ZIP from this process." : "Backup is unavailable.",
  ].join(" ");
  syncActions();
}

async function lookupAccount(username) {
  const value = (username || "").trim();
  if (!value) {
    throw new Error("Enter a PlayStation username.");
  }
  return api("/v1/accounts/lookup", {
    method: "POST",
    body: JSON.stringify({ username: value }),
  });
}

async function showResolvedAccount(username, target) {
  target.textContent = "";
  if (!username.trim()) {
    return null;
  }
  const data = await lookupAccount(username);
  target.textContent = `Account ID: ${data.account_id}${data.uid ? ` · user ${data.uid}` : ""}`;
  return data;
}

async function loadFiles(saveId) {
  if (!saveId) {
    els.fileList.innerHTML = "";
    return;
  }
  try {
    const data = await api(`/v1/saves/${saveId}/files`);
    const files = data.files || [];
    if (data.needs_decrypt) {
      els.fileList.innerHTML = `<li class="muted">Decrypt or mount this save to browse files.</li>`;
      return;
    }
    if (!files.length) {
      els.fileList.innerHTML = `<li class="muted">No files listed yet.</li>`;
      return;
    }
    els.fileList.innerHTML = files.map((file) =>
      `<li><a href="/v1/saves/${saveId}/files/${file.path}">${escapeHtml(file.path)}</a> · ${file.size_bytes} bytes</li>`
    ).join("");
  } catch (error) {
    els.fileList.innerHTML = `<li class="error">${escapeHtml(error.message)}</li>`;
  }
}

async function loadSaves() {
  const params = new URLSearchParams();
  if (els.userFilter.value) params.set("uid", els.userFilter.value);
  if (els.platformFilter.value) params.set("platform", els.platformFilter.value);
  const query = params.toString();
  const data = await api(`/v1/saves${query ? `?${query}` : ""}`);
  state.saves = data.saves || [];
  pruneSelection();
  if (!state.selectedId) {
    state.selectedSave = null;
    renderDetail(null);
    els.fileList.innerHTML = "";
  } else if (state.selectedSave && state.selectedSave.id === state.selectedId) {
    renderDetail(state.selectedSave);
  }
  renderSaves();
}

async function refreshManager() {
  const manager = await api("/v1/manager");
  els.settingMode.textContent = manager.mode || "idle";
  els.apiHelpEnabled.checked = Boolean(manager.api_help_enabled);
  if (manager.broker_url) {
    els.brokerUrl.value = manager.broker_url;
  }
  els.apiHelpStatus.textContent = manager.api_help_enabled
    ? `API help is on. Last error: ${manager.last_error || "none"}`
    : manager.enroll_token_set
      ? "Local-only mode. An enroll token is stored."
      : "Local-only mode.";
}

async function loadBackupSettings() {
  const settings = await api("/v1/backup/settings");
  els.backupKeep.value = settings.keep_last || 8;
  els.backupFtpHost.value = settings.ftp_host || "";
  els.backupFtpPort.value = settings.ftp_port || 21;
  els.backupFtpUser.value = settings.ftp_user || "";
  els.backupFtpPath.value = settings.ftp_path || "";
  els.backupDriveFolder.value = settings.drive_folder_id || "";
}

async function submitJob(operation, saveId, extra = {}) {
  const body = {
    operation,
    save_id: saveId,
    username: extra.username || "",
    account_id: extra.account_id || "",
    title_id: extra.title_id || "",
  };
  return api("/v1/jobs", { method: "POST", body: JSON.stringify(body) });
}

function resultText(result, fallback) {
  if (result && Array.isArray(result.diagnostics) && result.diagnostics[0]) {
    return result.diagnostics[0];
  }
  if (result && result.detail) {
    return result.detail;
  }
  if (result && result.error && result.error.message) {
    return result.error.message;
  }
  return fallback;
}

async function runOnSelection(runOne) {
  const ids = state.selectedIds.slice();
  if (!ids.length) {
    throw new Error("Select a save first.");
  }
  const lines = [];
  for (let i = 0; i < ids.length; i++) {
    const id = ids[i];
    const name = saveName(findListed(id), id);
    els.actionResult.textContent = ids.length === 1 ? "Running..." : `Running ${i + 1} of ${ids.length}: ${name}`;
    try {
      lines.push({ name, ok: true, result: await runOne(id) });
    } catch (error) {
      lines.push({ name, ok: false, error: error.message });
    }
  }
  return lines;
}

function reportBatch(lines, singleFallback, manyFallback) {
  const failed = lines.filter((line) => !line.ok);
  if (lines.length === 1) {
    if (!lines[0].ok) {
      els.jobResult.textContent = lines[0].error;
      els.actionResult.textContent = lines[0].error;
      throw new Error(lines[0].error);
    }
    els.jobResult.textContent = JSON.stringify(lines[0].result, null, 2);
    els.actionResult.textContent = resultText(lines[0].result, singleFallback);
    return;
  }
  els.jobResult.textContent = lines.map((line) =>
    `${line.name}: ${line.ok ? resultText(line.result, "ok") : line.error}`
  ).join("\n");
  if (failed.length) {
    const message = `${lines.length - failed.length} finished, ${failed.length} failed. ${failed[0].name}: ${failed[0].error}`;
    els.actionResult.textContent = message;
    throw new Error(message);
  }
  els.actionResult.textContent = manyFallback;
}

async function uploadFile(file) {
  const headers = { "Content-Type": "application/octet-stream", "X-Filename": file.name };
  const response = await fetch("/v1/uploads", { method: "POST", headers, body: file });
  const data = await response.json();
  if (!response.ok) {
    throw new Error(data && data.error && data.error.message ? data.error.message : "Upload failed.");
  }
  state.uploads = [data].concat(state.uploads.filter((item) => item.id !== data.id));
  return data;
}

async function handleDroppedFiles(fileList) {
  const files = Array.from(fileList || []);
  if (!files.length) {
    return;
  }
  els.dropStatus.textContent = "Uploading dropped files...";
  const bins = files.filter((file) => file.name.toLowerCase().endsWith(".bin"));
  const others = files.filter((file) => !file.name.toLowerCase().endsWith(".bin"));
  const picked = [];
  try {
    for (const file of others) {
      const data = await uploadFile(file);
      els.dropStatus.textContent = data.detail || `Detected ${data.container_kind}.`;
      if (!data.companion_key) picked.push(data);
    }
    for (const file of bins) {
      const data = await uploadFile(file);
      els.dropStatus.textContent = data.detail || "Companion key stored.";
      if (!data.companion_key) picked.push(data);
    }
    if (picked.length) {
      state.selectedIds = picked.map((item) => item.id);
      const last = picked[picked.length - 1];
      state.selectedId = last.id;
      state.selectedSave = last;
      state.selectedGroup = groupKey(last);
      state.selectionAnchor = last.id;
      renderDetail(last);
      await loadFiles(last.id);
    }
    renderSaves();
  } catch (error) {
    els.dropStatus.textContent = error.message;
    renderSaves();
  }
}

async function runBackup(destination, extra = {}) {
  const saveId = extra.save_id || state.selectedId;
  const body = {
    destination,
    save_id: extra.title_id ? "" : saveId,
    title_id: extra.title_id || "",
  };
  if (!body.save_id && !body.title_id) {
    throw new Error("Select a save first.");
  }
  const result = await api("/v1/backup", { method: "POST", body: JSON.stringify(body) });
  els.backupStatus.textContent = `Backup wrote ${result.id}.`;
  if (destination === "drive") {
    await uploadDriveQueue();
  }
  return result;
}

async function uploadDriveQueue() {
  const queue = await api("/v1/backup/drive");
  const items = queue.items || [];
  const token = els.backupDriveToken.value.trim() || state.driveToken;
  for (const item of items) {
    const archive = await fetch(`/v1/backup/${item.id}/archive`);
    if (!archive.ok) {
      throw new Error("Drive archive could not be downloaded.");
    }
    const blob = await archive.blob();
    if (!token) {
      const url = URL.createObjectURL(blob);
      const link = document.createElement("a");
      link.href = url;
      link.download = `${item.id}.zip`;
      link.click();
      URL.revokeObjectURL(url);
      els.backupStatus.textContent = "Drive token is missing. The ZIP was downloaded so you can upload it yourself.";
      continue;
    }
    const meta = { name: `${item.id}.zip` };
    if (els.backupDriveFolder.value.trim()) {
      meta.parents = [els.backupDriveFolder.value.trim()];
    }
    const form = new FormData();
    form.append("metadata", new Blob([JSON.stringify(meta)], { type: "application/json" }));
    form.append("file", blob);
    const uploaded = await fetch("https://www.googleapis.com/upload/drive/v3/files?uploadType=multipart", {
      method: "POST",
      headers: { Authorization: `Bearer ${token}` },
      body: form,
    });
    if (!uploaded.ok) {
      throw new Error("Google Drive upload failed.");
    }
    await api(`/v1/backup/${item.id}/drive-done`, { method: "POST", body: "{}" });
    els.backupStatus.textContent = `Uploaded ${item.id} to Google Drive.`;
  }
}

async function openWorkspace() {
  const [status, capabilities, users, usb] = await Promise.all([
    api("/v1/status"),
    api("/v1/capabilities"),
    api("/v1/users"),
    api("/v1/usb"),
  ]);
  applyStatus(status);
  state.capabilities = capabilities.capabilities || {};
  applyCapabilities();
  els.settingEnvironment.textContent = capabilities.environment;
  els.settingHardware.textContent = capabilities.hardware_verified ? "yes" : "no";
  els.settingUsb.textContent = (usb.devices || []).length
    ? (usb.devices || [])
        .map((device) => `${device.label} (${device.present ? "present" : "absent"})`)
        .join(", ")
    : "None";
  state.users = users.users || [];
  renderUsers();
  await loadSaves();
  await refreshManager();
  await loadBackupSettings();
  els.workspace.hidden = false;
}

document.querySelectorAll(".tab").forEach((tab) => {
  tab.addEventListener("click", () => setTab(tab.dataset.tab));
});

els.userFilter.addEventListener("change", () => {
  loadSaves().catch((error) => {
    els.saveList.innerHTML = `<li class="error">${error.message}</li>`;
  });
});

els.platformFilter.addEventListener("change", () => {
  loadSaves().catch((error) => {
    els.saveList.innerHTML = `<li class="error">${error.message}</li>`;
  });
});

function selectOnly(id) {
  state.selectedIds = [id];
  state.selectionAnchor = id;
  state.selectedId = id;
}

function toggleInSelection(id) {
  if (state.selectedIds.includes(id)) {
    state.selectedIds = state.selectedIds.filter((item) => item !== id);
  } else {
    state.selectedIds.push(id);
  }
  state.selectionAnchor = id;
  state.selectedId = state.selectedIds.includes(id)
    ? id
    : (state.selectedIds[state.selectedIds.length - 1] || "");
  if (state.selectedId !== id) {
    state.selectedSave = findListed(state.selectedId);
  }
}

function selectRange(id) {
  const items = currentGroupItems();
  const ids = items.map((save) => save.id);
  const anchor = ids.includes(state.selectionAnchor) ? state.selectionAnchor : state.selectedId;
  const start = ids.indexOf(anchor);
  const end = ids.indexOf(id);
  if (start < 0 || end < 0) {
    selectOnly(id);
    return;
  }
  const from = Math.min(start, end);
  const to = Math.max(start, end);
  const range = ids.slice(from, to + 1);
  const outside = state.selectedIds.filter((existing) => !ids.includes(existing));
  state.selectedIds = outside.concat(range);
  state.selectedId = id;
}

function applyCheck(id, on) {
  if (on) {
    if (!state.selectedIds.includes(id)) state.selectedIds.push(id);
    state.selectionAnchor = id;
    if (!state.selectedId) state.selectedId = id;
  } else {
    state.selectedIds = state.selectedIds.filter((item) => item !== id);
    if (state.selectionAnchor === id) {
      state.selectionAnchor = state.selectedIds[state.selectedIds.length - 1] || "";
    }
    if (state.selectedId === id) {
      state.selectedId = state.selectedIds[state.selectedIds.length - 1] || "";
      state.selectedSave = findListed(state.selectedId);
    }
  }
  renderSaves();
  if (!state.selectedId) {
    state.selectedSave = null;
    renderDetail(null);
    els.fileList.innerHTML = "";
    return;
  }
  if (!state.selectedSave || state.selectedSave.id !== state.selectedId) {
    openPrimary().catch((error) => {
      els.saveDetail.textContent = error.message;
    });
    return;
  }
  renderDetail(state.selectedSave);
}

async function openPrimary() {
  renderSaves();
  if (!state.selectedId) {
    state.selectedSave = null;
    renderDetail(null);
    els.fileList.innerHTML = "";
    return;
  }
  const upload = state.uploads.find((item) => item.id === state.selectedId);
  const save = upload || await api(`/v1/saves/${state.selectedId}`);
  state.selectedSave = save;
  renderDetail(save);
  renderSaves();
  await loadFiles(state.selectedId);
}

els.gameList.addEventListener("click", (event) => {
  const button = event.target.closest("button[data-group]");
  if (!button) return;
  state.selectedGroup = button.dataset.group;
  renderSaves();
});

els.saveList.addEventListener("change", (event) => {
  const box = event.target.closest("input[data-check]");
  if (!box) return;
  applyCheck(box.dataset.check, box.checked);
});

els.saveList.addEventListener("click", (event) => {
  const button = event.target.closest("button[data-id]");
  if (!button || event.target.closest("input[data-check]")) return;
  const id = button.dataset.id;
  if (event.shiftKey) selectRange(id);
  else if (event.metaKey || event.ctrlKey) toggleInSelection(id);
  else selectOnly(id);
  openPrimary().catch((error) => {
    els.saveDetail.textContent = error.message;
  });
});

els.selectAll.addEventListener("change", () => {
  const ids = currentGroupItems().map((save) => save.id);
  if (els.selectAll.checked) {
    ids.forEach((id) => {
      if (!state.selectedIds.includes(id)) state.selectedIds.push(id);
    });
    if (!state.selectionAnchor && ids[0]) state.selectionAnchor = ids[0];
    if (!state.selectedId && ids[0]) state.selectedId = ids[0];
  } else {
    state.selectedIds = state.selectedIds.filter((id) => !ids.includes(id));
    if (ids.includes(state.selectionAnchor)) {
      state.selectionAnchor = state.selectedIds[state.selectedIds.length - 1] || "";
    }
    if (ids.includes(state.selectedId)) {
      state.selectedId = state.selectedIds[state.selectedIds.length - 1] || "";
      state.selectedSave = findListed(state.selectedId);
    }
  }
  if (!state.selectedId) {
    state.selectedSave = null;
    renderDetail(null);
    els.fileList.innerHTML = "";
    renderSaves();
    return;
  }
  if (!state.selectedSave || state.selectedSave.id !== state.selectedId) {
    openPrimary().catch((error) => {
      els.saveDetail.textContent = error.message;
    });
    return;
  }
  renderSaves();
  renderDetail(state.selectedSave);
});

els.dropFiles.addEventListener("change", () => {
  handleDroppedFiles(els.dropFiles.files);
});

["dragenter", "dragover"].forEach((name) => {
  els.dropZone.addEventListener(name, (event) => {
    event.preventDefault();
    els.dropZone.classList.add("active");
  });
});
["dragleave", "drop"].forEach((name) => {
  els.dropZone.addEventListener(name, (event) => {
    event.preventDefault();
    els.dropZone.classList.remove("active");
  });
});
els.dropZone.addEventListener("drop", (event) => {
  handleDroppedFiles(event.dataTransfer.files);
});

function resignTarget() {
  const typed = els.resignUsername.value.trim();
  if (typed) return typed;
  const user = state.users.find((item) => item.uid === els.resignUser.value);
  if (!user) return "";
  return user.username || user.uid;
}

els.resignUser.addEventListener("change", () => {
  const user = state.users.find((item) => item.uid === els.resignUser.value);
  if (!user) return;
  els.resignUsername.value = user.username || user.uid;
  showResolvedAccount(resignTarget(), els.resignAccountResolved).catch((error) => {
    els.resignAccountResolved.textContent = error.message;
  });
});

els.resignUsername.addEventListener("change", () => {
  showResolvedAccount(els.resignUsername.value, els.resignAccountResolved).catch((error) => {
    els.resignAccountResolved.textContent = error.message;
  });
});

els.accountList.addEventListener("click", (event) => {
  const browse = event.target.closest("button[data-browse]");
  const resign = event.target.closest("button[data-resign]");
  if (browse) {
    els.userFilter.value = browse.dataset.browse;
    setTab("saves");
    loadSaves().catch((error) => {
      els.saveList.innerHTML = `<li class="error">${error.message}</li>`;
    });
    return;
  }
  if (resign) {
    els.resignUser.value = resign.dataset.resign;
    els.resignUser.dispatchEvent(new Event("change"));
    setTab("saves");
    if (state.selectedIds.length) {
      openExtra("resign");
    } else {
      els.actionResult.textContent = "Choose a save, then Resign.";
    }
  }
});

els.resignToggle.addEventListener("click", () => showExtra("resign"));
els.reregionToggle.addEventListener("click", () => showExtra("reregion"));
els.importToggle.addEventListener("click", () => showExtra("import"));

els.tvOpen.addEventListener("click", async () => {
  els.accountNote.textContent = "";
  try {
    const data = await api("/v1/tv/open", {
      method: "POST",
      headers: { "X-Velocity-Confirm": "tv" },
      body: "{}",
    });
    els.statusLine.textContent = data.opened ? "TV page open requested." : "TV page was not opened.";
  } catch (error) {
    els.statusLine.textContent = error.message;
  }
});

async function withBatch(work) {
  state.busy = true;
  syncActions();
  els.jobError.hidden = true;
  try {
    await work();
  } catch (error) {
    els.jobError.hidden = false;
    els.jobError.textContent = error.message;
    if (!els.actionResult.textContent || els.actionResult.textContent === "Running...") {
      els.actionResult.textContent = error.message;
    }
  } finally {
    state.busy = false;
    syncActions();
  }
}

function archiveName(id) {
  const raw = saveName(findListed(id), id);
  const safe = raw.replace(/[^A-Za-z0-9._-]+/g, "-").replace(/^-+|-+$/g, "");
  const base = safe || "save";
  return base.toLowerCase().endsWith(".zip") ? base : `${base}.zip`;
}

async function downloadSave(id) {
  const response = await fetch(`/v1/saves/${encodeURIComponent(id)}/archive`);
  if (!response.ok) {
    let message = "Download failed.";
    try {
      const data = await response.json();
      if (data && data.error && data.error.message) message = data.error.message;
    } catch (ignored) {
      message = "Download failed.";
    }
    throw new Error(message);
  }
  const blob = await response.blob();
  if (!blob.size) {
    throw new Error("Download was empty.");
  }
  const name = archiveName(id);
  const url = URL.createObjectURL(blob);
  const link = document.createElement("a");
  link.href = url;
  link.download = name;
  document.body.appendChild(link);
  link.click();
  link.remove();
  setTimeout(() => URL.revokeObjectURL(url), 1500);
  return { detail: `Downloaded ${name}.` };
}

els.downloadRun.addEventListener("click", () => {
  withBatch(async () => {
    const lines = await runOnSelection((id) => downloadSave(id));
    reportBatch(lines, "Download finished.", `Downloaded ${lines.length} saves.`);
  });
});

els.decryptRun.addEventListener("click", () => {
  withBatch(async () => {
    const lines = await runOnSelection((id) => api(`/v1/saves/${id}/decrypt`, { method: "POST", body: "{}" }));
    reportBatch(lines, "Decrypt finished.", `Decrypt finished for ${lines.length} saves.`);
    await loadFiles(state.selectedId);
  });
});

els.encryptRun.addEventListener("click", () => {
  withBatch(async () => {
    const lines = await runOnSelection((id) => submitJob("encrypt", id));
    reportBatch(
      lines,
      "Encrypt finished. Playability is not claimed.",
      `Encrypt finished for ${lines.length} saves. Playability is not claimed.`,
    );
    await refreshManager();
    await loadFiles(state.selectedId);
  });
});

els.resignForm.addEventListener("submit", (event) => {
  event.preventDefault();
  withBatch(async () => {
    const target = resignTarget();
    const resolved = await showResolvedAccount(target, els.resignAccountResolved);
    const lines = await runOnSelection((id) => submitJob("resign", id, {
      username: target,
      account_id: resolved.account_id,
    }));
    reportBatch(
      lines,
      "Resign finished. Playability is not claimed.",
      `Resign finished for ${lines.length} saves. Playability is not claimed.`,
    );
    await refreshManager();
    await loadFiles(state.selectedId);
  });
});

els.reregionForm.addEventListener("submit", (event) => {
  event.preventDefault();
  const titleId = els.jobTitle.value.trim();
  if (!titleId) {
    els.actionResult.textContent = "Enter a title ID.";
    return;
  }
  withBatch(async () => {
    const lines = await runOnSelection((id) => submitJob("reregion", id, { title_id: titleId }));
    reportBatch(
      lines,
      "Reregion finished. Playability is not claimed.",
      `Reregion finished for ${lines.length} saves. Playability is not claimed.`,
    );
    await refreshManager();
    await loadFiles(state.selectedId);
  });
});

els.mountBtn.addEventListener("click", async () => {
  try {
    const data = await api(`/v1/saves/${state.selectedId}/mount`, { method: "POST", body: "{}" });
    els.actionNote.textContent = data.detail;
    await loadFiles(state.selectedId);
  } catch (error) {
    els.actionNote.textContent = error.message;
  }
});

els.unmountBtn.addEventListener("click", async () => {
  try {
    const data = await api(`/v1/saves/${state.selectedId}/unmount`, { method: "POST", body: "{}" });
    els.actionNote.textContent = data.detail;
  } catch (error) {
    els.actionNote.textContent = error.message;
  }
});

els.usbExportBtn.addEventListener("click", async () => {
  try {
    const data = await api("/v1/usb/export", {
      method: "POST",
      body: JSON.stringify({ save_id: state.selectedId, usb_id: "usb0", mode: "encrypted" }),
    });
    els.actionNote.textContent = data.detail;
  } catch (error) {
    els.actionNote.textContent = error.message;
  }
});

els.backupBtn.addEventListener("click", async () => {
  try {
    await runBackup("local");
    els.actionNote.textContent = els.backupStatus.textContent;
  } catch (error) {
    els.actionNote.textContent = error.message;
  }
});

els.fileEditForm.addEventListener("submit", async (event) => {
  event.preventDefault();
  const file = els.fileReplace.files && els.fileReplace.files[0];
  const rel = els.filePath.value.trim() || (file && file.name) || "";
  if (!state.selectedId || !file || !rel) {
    els.actionNote.textContent = "Select a save, a file path, and a replacement file.";
    return;
  }
  try {
    const response = await fetch(`/v1/saves/${state.selectedId}/files/${rel}`, {
      method: "POST",
      headers: { "Content-Type": "application/octet-stream", "X-Filename": file.name },
      body: file,
    });
    const data = await response.json();
    if (!response.ok) {
      throw new Error(data && data.error && data.error.message ? data.error.message : "File write failed.");
    }
    els.actionNote.textContent = `Wrote ${rel} on the staged copy.`;
    await loadFiles(state.selectedId);
  } catch (error) {
    els.actionNote.textContent = error.message;
  }
});

els.importForm.addEventListener("submit", (event) => {
  event.preventDefault();
  const uid = els.importUser.value;
  const overwrite = els.importOverwrite.checked;
  withBatch(async () => {
    const lines = await runOnSelection((id) => api("/v1/import", {
      method: "POST",
      body: JSON.stringify({ save_id: id, uid, overwrite }),
    }));
    reportBatch(lines, "Save was written to the console user.", `Put ${lines.length} saves on the console.`);
  });
});

els.backupForm.addEventListener("submit", async (event) => {
  event.preventDefault();
  try {
    state.driveToken = els.backupDriveToken.value.trim();
    await api("/v1/backup/settings", {
      method: "POST",
      body: JSON.stringify({
        keep_last: Number(els.backupKeep.value || 8),
        ftp_host: els.backupFtpHost.value.trim(),
        ftp_port: Number(els.backupFtpPort.value || 21),
        ftp_user: els.backupFtpUser.value.trim(),
        ftp_pass: els.backupFtpPass.value,
        ftp_path: els.backupFtpPath.value.trim(),
        drive_folder_id: els.backupDriveFolder.value.trim(),
      }),
    });
    els.backupStatus.textContent = "Backup settings saved.";
  } catch (error) {
    els.backupStatus.textContent = error.message;
  }
});

els.backupLocal.addEventListener("click", () => {
  runBackup("local").catch((error) => {
    els.backupStatus.textContent = error.message;
  });
});
els.backupUsb.addEventListener("click", () => {
  runBackup("usb").catch((error) => {
    els.backupStatus.textContent = error.message;
  });
});
els.backupFtp.addEventListener("click", () => {
  runBackup("ftp").catch((error) => {
    els.backupStatus.textContent = error.message;
  });
});
els.backupDrive.addEventListener("click", () => {
  runBackup("drive").catch((error) => {
    els.backupStatus.textContent = error.message;
  });
});
els.backupTitle.addEventListener("click", () => {
  const titleId = state.selectedSave && state.selectedSave.title_id;
  runBackup("local", { title_id: titleId }).catch((error) => {
    els.backupStatus.textContent = error.message;
  });
});

els.apiHelpForm.addEventListener("submit", async (event) => {
  event.preventDefault();
  try {
    await api("/v1/api-help", {
      method: "POST",
      body: JSON.stringify({
        enabled: els.apiHelpEnabled.checked,
        broker_url: els.brokerUrl.value.trim(),
        enroll_token: els.enrollToken.value.trim(),
      }),
    });
    els.enrollToken.value = "";
    await refreshManager();
  } catch (error) {
    els.apiHelpStatus.textContent = error.message;
  }
});

async function boot() {
  try {
    const status = await api("/v1/status");
    applyStatus(status);
    await openWorkspace();
  } catch (error) {
    els.statusLine.textContent = error.message;
  }
}

boot();
