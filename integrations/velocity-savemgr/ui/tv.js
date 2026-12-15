const state = {
  users: [],
  saves: [],
  usb: [],
  capabilities: {},
  user: null,
  titleId: "",
  save: null,
  action: "",
  dest: null,
  overwrite: false,
};

const heading = document.getElementById("heading");
const status = document.getElementById("status");
const screen = document.getElementById("screen");
const note = document.getElementById("note");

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

function formatSize(bytes) {
  const n = Number(bytes) || 0;
  if (n < 1024 * 1024) return `${Math.round(n / 1024)} KB`;
  return `${(n / (1024 * 1024)).toFixed(1)} MB`;
}

function button(label, meta, onClick) {
  const el = document.createElement("button");
  el.type = "button";
  el.append(label);
  if (meta) {
    const small = document.createElement("span");
    small.className = "meta";
    small.textContent = meta;
    el.append(small);
  }
  el.addEventListener("click", onClick);
  return el;
}

function show(title, nodes) {
  heading.textContent = title;
  note.textContent = "";
  screen.replaceChildren();
  const stack = document.createElement("div");
  stack.className = "stack";
  nodes.forEach((node) => stack.append(node));
  screen.append(stack);
  const first = stack.querySelector("button");
  if (first) first.focus();
}

function usersScreen() {
  state.user = null;
  state.titleId = "";
  state.save = null;
  const nodes = state.users.map((user) => button(
    user.username || user.uid,
    `${user.account_id || "account ID not found"} · ${user.save_count || 0} saves`,
    () => {
      state.user = user;
      gamesScreen();
    }
  ));
  if (!nodes.length) nodes.push(button("No console users found", "", () => {}));
  show("Users", nodes);
}

function gamesForUser() {
  const seen = new Map();
  state.saves.forEach((save) => {
    if (!state.user || save.uid !== state.user.uid) return;
    if (!seen.has(save.title_id)) {
      seen.set(save.title_id, { title_id: save.title_id, title_name: save.title_name || save.title_id, count: 0 });
    }
    seen.get(save.title_id).count += 1;
  });
  return Array.from(seen.values());
}

function gamesScreen() {
  const games = gamesForUser();
  const nodes = games.map((game) => button(
    game.title_name,
    `${game.title_id} · ${game.count} saves`,
    () => {
      state.titleId = game.title_id;
      savesScreen();
    }
  ));
  nodes.push(button("Back", "Users", usersScreen));
  if (!games.length) nodes.unshift(button("No saves for this user", "", () => {}));
  show(state.user.username || state.user.uid, nodes);
}

function savesScreen() {
  const saves = state.saves.filter((save) => save.uid === state.user.uid && save.title_id === state.titleId);
  const nodes = saves.map((save) => button(
    save.save_name || save.id,
    `${formatSize(save.size_bytes)} · ${save.modified_at || "unknown"}`,
    () => {
      state.save = save;
      actionsScreen();
    }
  ));
  nodes.push(button("Back", "Games", gamesScreen));
  show(saves[0] ? (saves[0].title_name || state.titleId) : state.titleId, nodes);
}

function actionsScreen() {
  const caps = state.capabilities;
  const nodes = [];
  if (caps.backup) {
    nodes.push(button("Back up", "Write a local ZIP of this save", () => runBackup()));
  }
  if (caps.usb_export) {
    nodes.push(button("Export to USB", "Copy this save to USB", () => runUsb()));
  }
  if (caps.resign && caps.import) {
    nodes.push(button("Copy to another user", "Resign a copy, then import it", pickDest));
  }
  nodes.push(button("Back", "Saves", savesScreen));
  show(state.save.save_name || state.save.id, nodes);
}

function pickDest() {
  const nodes = state.users
    .filter((user) => user.uid !== state.user.uid)
    .map((user) => button(
      user.username || user.uid,
      user.account_id || "account ID not found",
      () => {
        state.dest = user;
        state.overwrite = false;
        confirmScreen();
      }
    ));
  nodes.push(button("Back", "Actions", actionsScreen));
  if (nodes.length === 1) nodes.unshift(button("No other console user", "", () => {}));
  show("Copy to", nodes);
}

function confirmScreen() {
  const game = state.save.title_name || state.save.title_id;
  const nodes = [
    button(
      state.overwrite ? "Overwrite is on" : "Overwrite is off",
      "Turn this on only if the destination save should be replaced",
      () => {
        state.overwrite = !state.overwrite;
        confirmScreen();
      }
    ),
    button("Confirm copy", `${state.user.username || state.user.uid} to ${state.dest.username || state.dest.uid}`, () => runCopy()),
    button("Cancel", "Actions", actionsScreen),
  ];
  show("Confirm", nodes);
  note.textContent = `Source: ${state.save.save_name || state.save.id}. Game: ${game}. Destination: ${state.dest.username || state.dest.uid}. Account: ${state.dest.account_id || "not found"}.`;
}

async function runBackup() {
  note.textContent = "Backing up...";
  try {
    const data = await api("/v1/backup", {
      method: "POST",
      body: JSON.stringify({ save_id: state.save.id, destination: "local" }),
    });
    note.textContent = data.detail || "Backup finished.";
  } catch (error) {
    note.textContent = error.message;
  }
}

async function runUsb() {
  const usb = state.usb.find((device) => device.present);
  if (!usb) {
    note.textContent = "No USB drive is present.";
    return;
  }
  note.textContent = "Exporting to USB...";
  try {
    const data = await api("/v1/usb/export", {
      method: "POST",
      body: JSON.stringify({ save_id: state.save.id, usb_id: usb.id, mode: "encrypted" }),
    });
    note.textContent = data.detail || "USB export finished.";
  } catch (error) {
    note.textContent = error.message;
  }
}

async function runCopy() {
  if (!state.dest.account_id && !state.dest.username) {
    note.textContent = "That user has no account ID to resign to.";
    return;
  }
  note.textContent = "Copying...";
  try {
    const target = state.dest.account_id || state.dest.username || state.dest.uid;
    await api("/v1/jobs", {
      method: "POST",
      body: JSON.stringify({
        operation: "resign",
        save_id: state.save.id,
        username: state.dest.username || state.dest.uid,
        account_id: state.dest.account_id || target,
      }),
    });
    const data = await api("/v1/import", {
      method: "POST",
      body: JSON.stringify({
        save_id: state.save.id,
        uid: state.dest.uid,
        overwrite: state.overwrite,
      }),
    });
    note.textContent = data.detail || "Copy finished.";
  } catch (error) {
    note.textContent = error.message;
  }
}

function moveFocus(delta) {
  const buttons = Array.from(screen.querySelectorAll("button"));
  if (!buttons.length) return;
  const index = Math.max(0, buttons.indexOf(document.activeElement));
  const next = buttons[(index + delta + buttons.length) % buttons.length];
  next.focus();
}

document.addEventListener("keydown", (event) => {
  if (event.key === "ArrowDown" || event.key === "ArrowRight") {
    event.preventDefault();
    moveFocus(1);
  } else if (event.key === "ArrowUp" || event.key === "ArrowLeft") {
    event.preventDefault();
    moveFocus(-1);
  } else if (event.key === "Escape" || event.key === "Backspace") {
    const back = Array.from(screen.querySelectorAll("button")).find((el) => el.textContent.startsWith("Back") || el.textContent.startsWith("Cancel"));
    if (back) {
      event.preventDefault();
      back.click();
    }
  }
});

async function boot() {
  try {
    const [statusData, capabilities, users, saves, usb] = await Promise.all([
      api("/v1/status"),
      api("/v1/capabilities"),
      api("/v1/users"),
      api("/v1/saves"),
      api("/v1/usb"),
    ]);
    state.capabilities = capabilities.capabilities || {};
    state.users = users.users || [];
    state.saves = saves.saves || [];
    state.usb = usb.devices || [];
    status.textContent = `${statusData.product} · hardware verified: no`;
    usersScreen();
  } catch (error) {
    status.textContent = error.message;
  }
}

boot();
