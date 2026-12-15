const state = {
  users: [],
  saves: [],
  uploads: [],
  selectedId: "",
  selectedSave: null,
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
  saveList: document.getElementById("save-list"),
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
  settingEnvironment: document.getElementById("setting-environment"),
  settingHardware: document.getElementById("setting-hardware"),
  settingMode: document.getElementById("setting-mode"),
  settingUsb: document.getElementById("setting-usb"),
  jobForm: document.getElementById("job-form"),
  jobUpload: document.getElementById("job-upload"),
  jobDetect: document.getElementById("job-detect"),
  jobSave: document.getElementById("job-save"),
  jobOperation: document.getElementById("job-operation"),
  jobUsername: document.getElementById("job-username"),
  jobAccountResolved: document.getElementById("job-account-resolved"),
  jobTitle: document.getElementById("job-title"),
  jobSubmit: document.getElementById("job-submit"),
  jobError: document.getElementById("job-error"),
  jobResult: document.getElementById("job-result"),
  jobList: document.getElementById("job-list"),
  decryptRun: document.getElementById("decrypt-run"),
  encryptRun: document.getElementById("encrypt-run"),
  decryptNote: document.getElementById("decrypt-note"),
  encryptNote: document.getElementById("encrypt-note"),
  resignForm: document.getElementById("resign-form"),
  resignUser: document.getElementById("resign-user"),
  resignUsername: document.getElementById("resign-username"),
  resignAccountResolved: document.getElementById("resign-account-resolved"),
  resignRun: document.getElementById("resign-run"),
  resignNote: document.getElementById("resign-note"),
  importForm: document.getElementById("import-form"),
  importUser: document.getElementById("import-user"),
  importOverwrite: document.getElementById("import-overwrite"),
  importRun: document.getElementById("import-run"),
  importNote: document.getElementById("import-note"),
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

function renderDetect(save) {
  if (!save) {
    els.jobDetect.textContent = "Select a save or upload a file to detect headers, PPSA, and account.";
    return;
  }
  els.jobDetect.innerHTML = `
    <p><strong>${escapeHtml(save.title_name || save.filename || "Uploaded save")}</strong></p>
    <p>Headers: ${escapeHtml(save.container_kind || "unknown")} · ${escapeHtml(save.header_hex || "none")}</p>
    <p>PPSA / title ID: ${escapeHtml(save.title_id || "not found")}</p>
    <p>Account ID: ${escapeHtml(save.account_id || "not found")}</p>
    <p>Save: ${escapeHtml(save.save_name || save.filename || save.id)}</p>
    <p>ID: ${escapeHtml(save.id)}</p>
    ${save.detail ? `<p>${escapeHtml(save.detail)}</p>` : ""}
  `;
}

function jobSaves() {
  return state.saves.concat(state.uploads);
}

function renderSaves() {
  const jobs = jobSaves();
  const listed = state.saves.concat(state.uploads.filter((item) => !item.companion_key));
  if (!listed.length) {
    els.saveList.innerHTML = `<li class="muted">No saves found.</li>`;
  } else {
    els.saveList.innerHTML = listed.map((save) => {
      const selected = save.id === state.selectedId ? " active" : "";
      return `<li><button type="button" class="${selected}" data-id="${save.id}">
        <strong>${escapeHtml(save.title_name || save.filename || save.id)}</strong><br>
        ${escapeHtml(save.save_name || "upload")} · ${(save.platform || "unknown").toUpperCase()} · ${escapeHtml(save.title_id || "no title")} · ${formatSize(save.size_bytes)} · ${escapeHtml(save.account_id || save.uid || "")}
      </button></li>`;
    }).join("");
  }
  if (!jobs.length) {
    els.jobSave.innerHTML = "";
    renderDetect(null);
    return;
  }
  els.jobSave.innerHTML = jobs.map((save) =>
    `<option value="${save.id}">${escapeHtml(save.title_name || save.filename || save.id)} / ${escapeHtml(save.save_name || "upload")}</option>`
  ).join("");
  if (state.selectedId) {
    els.jobSave.value = state.selectedId;
  }
  const current = jobs.find((save) => save.id === (els.jobSave.value || state.selectedId));
  if (current) {
    renderDetect(current);
  }
}

function renderDetail(save) {
  if (!save) {
    els.saveDetail.textContent = "Select a save to inspect metadata.";
    return;
  }
  els.saveDetail.innerHTML = `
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

function applyCapabilities() {
  const caps = state.capabilities;
  els.jobSubmit.disabled = !caps.jobs;
  els.decryptRun.disabled = !caps.decrypt;
  els.encryptRun.disabled = !caps.encrypt;
  els.resignRun.disabled = !caps.resign;
  els.mountBtn.disabled = !caps.mount;
  els.unmountBtn.disabled = !caps.mount;
  els.usbExportBtn.disabled = !caps.usb_export;
  els.importRun.disabled = !caps.import;
  els.tvOpen.disabled = !caps.tv_open;
  els.tvOpen.title = caps.tv_open
    ? "Open the TV page in the console browser."
    : "Show on TV is available on the console manager.";
  els.fileEditBtn.disabled = !caps.edit_files;
  els.decryptNote.textContent = caps.decrypt
    ? "Decrypt uses the worker core in this manager. Encrypted images decrypt on the console."
    : "Decrypt is not available on this process.";
  els.encryptNote.textContent = caps.encrypt
    ? "Encrypt rebuilds a console image from the staged tree."
    : "Host encrypt stays unavailable. Use the console manager for image encrypt.";
  els.resignNote.textContent = caps.resign
    ? "Resign looks up the account ID from a PlayStation username, then rewrites ACCOUNT_ID on a staged copy."
    : "Resign is not available on this process.";
  els.importNote.textContent = caps.import
    ? "Import writes into the chosen user after the overwrite check."
    : "Import stays off in this host preview.";
  els.actionNote.textContent = [
    caps.mount ? "Mount is available on this process." : "Mount stays off in this host preview.",
    caps.usb_export ? "USB export is available." : "USB export stays off until a console USB mount is present.",
    caps.backup ? "Backup can package a ZIP from this process." : "Backup is unavailable.",
  ].join(" ");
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
  if (state.selectedId &&
      !state.saves.some((save) => save.id === state.selectedId) &&
      !state.uploads.some((save) => save.id === state.selectedId)) {
    state.selectedId = "";
    renderDetail(null);
  }
  renderSaves();
}

async function loadJobs() {
  const data = await api("/v1/jobs");
  const jobs = data.jobs || [];
  if (!jobs.length) {
    els.jobList.innerHTML = `<li class="muted">No jobs yet.</li>`;
    return;
  }
  els.jobList.innerHTML = jobs.map((job) =>
    `<li><button type="button" data-job="${job.job_id}">${job.operation} · ${job.state} · ${job.save_id || "api"}</button></li>`
  ).join("");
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

function jobNote(result, fallback) {
  const diagnostics = result && result.diagnostics;
  if (Array.isArray(diagnostics) && diagnostics[0]) {
    return diagnostics[0];
  }
  if (result && result.error && result.error.message) {
    return result.error.message;
  }
  return fallback;
}

async function runJob(operation, extra = {}) {
  els.jobError.hidden = true;
  const saveId = extra.save_id || els.jobSave.value || state.selectedId;
  if (!saveId) {
    throw new Error("Select a save first.");
  }
  els.jobResult.textContent = "Running...";
  const body = {
    operation,
    save_id: saveId,
    username: extra.username || els.jobUsername.value.trim(),
    account_id: extra.account_id || "",
    title_id: extra.title_id || els.jobTitle.value.trim(),
  };
  const result = await api("/v1/jobs", { method: "POST", body: JSON.stringify(body) });
  els.jobResult.textContent = JSON.stringify(result, null, 2);
  await loadJobs();
  await refreshManager();
  await loadFiles(saveId);
  return result;
}

async function uploadFile(file) {
  const headers = { "Content-Type": "application/octet-stream", "X-Filename": file.name };
  const response = await fetch("/v1/uploads", { method: "POST", headers, body: file });
  const data = await response.json();
  if (!response.ok) {
    throw new Error(data && data.error && data.error.message ? data.error.message : "Upload failed.");
  }
  state.uploads = [data].concat(state.uploads.filter((item) => item.id !== data.id));
  if (!data.companion_key) {
    state.selectedId = data.id;
    state.selectedSave = data;
  }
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
  try {
    for (const file of others) {
      const data = await uploadFile(file);
      els.dropStatus.textContent = data.detail || `Detected ${data.container_kind}.`;
    }
    for (const file of bins) {
      const data = await uploadFile(file);
      els.dropStatus.textContent = data.detail || "Companion key stored.";
    }
    renderSaves();
    if (state.selectedSave) {
      renderDetail(state.selectedSave);
      renderDetect(state.selectedSave);
      await loadFiles(state.selectedId);
    }
  } catch (error) {
    els.dropStatus.textContent = error.message;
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
  await loadJobs();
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

els.saveList.addEventListener("click", async (event) => {
  const button = event.target.closest("button[data-id]");
  if (!button) return;
  state.selectedId = button.dataset.id;
  renderSaves();
  try {
    const upload = state.uploads.find((item) => item.id === state.selectedId);
    const save = upload || await api(`/v1/saves/${state.selectedId}`);
    state.selectedSave = save;
    renderDetail(save);
    renderDetect(save);
    await loadFiles(state.selectedId);
  } catch (error) {
    els.saveDetail.textContent = error.message;
  }
});

els.jobSave.addEventListener("change", async () => {
  const id = els.jobSave.value;
  state.selectedId = id;
  const upload = state.uploads.find((item) => item.id === id);
  if (upload) {
    state.selectedSave = upload;
    renderDetect(upload);
    return;
  }
  try {
    const save = await api(`/v1/saves/${id}`);
    state.selectedSave = save;
    renderDetect(save);
  } catch (error) {
    els.jobDetect.textContent = error.message;
  }
});

els.jobUpload.addEventListener("change", async () => {
  const file = els.jobUpload.files && els.jobUpload.files[0];
  if (!file) return;
  els.jobError.hidden = true;
  try {
    const data = await uploadFile(file);
    renderSaves();
    renderDetect(data);
  } catch (error) {
    els.jobError.hidden = false;
    els.jobError.textContent = error.message;
  }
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

els.jobUsername.addEventListener("change", () => {
  showResolvedAccount(els.jobUsername.value, els.jobAccountResolved).catch((error) => {
    els.jobAccountResolved.textContent = error.message;
  });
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
    setTab("browse");
    loadSaves().catch((error) => {
      els.saveList.innerHTML = `<li class="error">${error.message}</li>`;
    });
    return;
  }
  if (resign) {
    els.resignUser.value = resign.dataset.resign;
    els.resignUser.dispatchEvent(new Event("change"));
    setTab("resign");
  }
});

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

els.jobForm.addEventListener("submit", async (event) => {
  event.preventDefault();
  els.jobSubmit.disabled = true;
  els.jobResult.textContent = "Running...";
  try {
    if (els.jobOperation.value === "resign") {
      const resolved = await showResolvedAccount(els.jobUsername.value, els.jobAccountResolved);
      await runJob("resign", { username: els.jobUsername.value.trim(), account_id: resolved.account_id });
      return;
    }
    await runJob(els.jobOperation.value);
  } catch (error) {
    els.jobError.hidden = false;
    els.jobError.textContent = error.message;
    els.jobResult.textContent = error.message;
  } finally {
    els.jobSubmit.disabled = !state.capabilities.jobs;
  }
});

els.jobList.addEventListener("click", async (event) => {
  const button = event.target.closest("button[data-job]");
  if (!button) return;
  try {
    const result = await api(`/v1/jobs/${button.dataset.job}/result`);
    els.jobResult.textContent = JSON.stringify(result, null, 2);
  } catch (error) {
    els.jobError.hidden = false;
    els.jobError.textContent = error.message;
  }
});

els.decryptRun.addEventListener("click", async () => {
  els.decryptRun.disabled = true;
  els.decryptNote.textContent = "Running...";
  try {
    if (state.selectedId) {
      const data = await api(`/v1/saves/${state.selectedId}/decrypt`, { method: "POST", body: "{}" });
      els.decryptNote.textContent = data.detail || "Decrypt finished.";
      await loadFiles(state.selectedId);
      return;
    }
    const result = await runJob("decrypt");
    els.decryptNote.textContent = jobNote(result, "Decrypt finished.");
    setTab("jobs");
  } catch (error) {
    els.decryptNote.textContent = error.message;
  } finally {
    els.decryptRun.disabled = !state.capabilities.decrypt;
  }
});

els.encryptRun.addEventListener("click", async () => {
  els.encryptRun.disabled = true;
  els.encryptNote.textContent = "Running...";
  try {
    const result = await runJob("encrypt");
    els.encryptNote.textContent = jobNote(result, "Encrypt finished. Playability is not claimed.");
    setTab("jobs");
  } catch (error) {
    els.encryptNote.textContent = error.message;
  } finally {
    els.encryptRun.disabled = !state.capabilities.encrypt;
  }
});

els.resignForm.addEventListener("submit", async (event) => {
  event.preventDefault();
  els.resignRun.disabled = true;
  els.resignNote.textContent = "Running...";
  try {
    const target = resignTarget();
    const resolved = await showResolvedAccount(target, els.resignAccountResolved);
    const result = await runJob("resign", { username: target, account_id: resolved.account_id });
    els.resignNote.textContent = jobNote(result, "Resign finished. Playability is not claimed.");
    setTab("jobs");
  } catch (error) {
    els.resignNote.textContent = error.message;
  } finally {
    els.resignRun.disabled = !state.capabilities.resign;
  }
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

els.importForm.addEventListener("submit", async (event) => {
  event.preventDefault();
  try {
    const data = await api("/v1/import", {
      method: "POST",
      body: JSON.stringify({
        save_id: state.selectedId,
        uid: els.importUser.value,
        overwrite: els.importOverwrite.checked,
      }),
    });
    els.importNote.textContent = data.detail;
  } catch (error) {
    els.importNote.textContent = error.message;
  }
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
