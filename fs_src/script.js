// Options.
const maxAuthAge = 24 * 60 * 60;
const updateCheckInterval = 24 * 60 * 60;
const updateCheckRetryInterval = 60 * 60;
// Branch "updates" of the repository, created by the release workflow.
const updateInfoURL =
    "https://raw.githubusercontent.com/vistalba/shelly-homekit/updates/update.json";
const releasesURL = "https://github.com/vistalba/shelly-homekit/releases";
const releasesAPI =
    "https://api.github.com/repos/vistalba/shelly-homekit/releases";
// Checked by tests/docs/test_docs.py.
const docURL = (page) =>
    "https://github.com/vistalba/shelly-homekit/blob/master/docs/" +
    page.replace(/#|$/, ".md$&");
// Every second while something is going on, see isRefreshNeeded().
const uiRefreshInterval = 1;
const uiIdleRefreshInterval = 5;
const uiActiveTimeMs = 10000;
const rpcRequestTimeoutMs = 10000;
const maxLogSize = 500000;
const defaultAPPass = "shelly-homekit";

// Globals. What is shown depends only on these, see draw().
let lastInfo = null;
let infoLevel = 0;
let host = null;
let socket = null;
let isConnected = false;

let route = "control";
let edits = {};   // Changed settings that are not saved yet, by key.
let errors = {};  // Messages about them.
let fields = {};  // Settings that are visible, collected while drawing.
let opened = {};  // "Advanced" parts that are open.
let held = {};  // Values that the user has just set, until the device has them.
let seen = {};  // Pictures that have been drawn before.
let setupCode = null;
let setupDone = null;
let loginNeeded = false;
let loginFailed = false;
let loginBusy = false;
let lockedUntil = 0;
let loginPass = "";  // Only until it has been used.
let disconnected = false;
let saving = false;
let update = {text: "", busy: false};  // State of firmware update.
let revertText = "";

let pauseAutoRefresh = false;
let pendingGetInfo = false;
let updateInProgress = false;
let logText = "";
let logStatus = "Connecting";
let logFollow = true;  // Scroll to the end.
let logRunning = false;
let logCtl = null;
let crashReport = "";
let crashOf = "";     // Restarts the report belongs to.
let previous = null;  // Version to go back to, see findPrevious().
let lastFwBuild = "";
let lastComponents = [];
let lastComponentsTime = 0;
let lastRefresh = 0;
let lastUserAction = 0;
let otaURL = null;  // From /ota?url=, waits for confirmation.

let pendingRequests = {};

let nextRequestID = Math.ceil(Math.random() * 10000);

const authInfoKey = "auth_info";
const authUser = "admin";
let authRealm = null;
let rpcAuth = null;

// Keep in sync with shelly::Component::Type.
const kSwitch = 0, kOutlet = 1, kLock = 2, kStatelessSwitch = 3,
      kWindowCovering = 4, kGarageDoorOpener = 5, kDisabledInput = 6,
      kMotionSensor = 7, kOccupancySensor = 8, kContactSensor = 9,
      kDoorbell = 10, kLightBulb = 11, kTemperatureSensor = 12,
      kLeakSensor = 13, kSmokeSensor = 14, kCarbonMonoxideSensor = 15,
      kCarbonDioxideSensor = 16;

// Keep in sync with shelly::LightBulbController::BulbType.
const kBulbCCT = 1, kBulbRGBW = 2;

function el(id) {
  return document.getElementById(id);
}

// Everything that comes from the device has to be escaped.
function esc(s) {
  return String(s).replace(/[&<>"']/g, (c) => `&#${c.charCodeAt(0)};`);
}

function errText(err) {
  return `${(err && err.message) || err}`;
}

function sleep(ms) {
  return new Promise((resolve) => setTimeout(resolve, ms));
}

let toastTimer = null;
function toast(text) {
  el("toast").textContent = text;
  clearTimeout(toastTimer);
  toastTimer = setTimeout(() => el("toast").textContent = "", 5000);
}

// Resolves to false if cancelled.
function ask(title, text, yes) {
  let d = el("dlg");
  el("dlg_title").textContent = title;
  el("dlg_text").textContent = text;
  el("dlg_yes").textContent = yes;
  return new Promise((resolve) => {
    let ok = false;
    el("dlg_yes").onclick = () => {
      ok = true;
      d.close();
    };
    el("dlg_no").onclick = () => d.close();
    d.onclose = () => resolve(ok);
    d.showModal();
    el("dlg_no").focus();
  });
}

// Changes only what is different, so that focus, selection and movement of
// pictures are kept although everything is drawn again with every poll.
function morph(a, b) {
  let bc = [...b.childNodes];
  bc.forEach((y, i) => {
    let x = a.childNodes[i];
    if (!x) {
      a.appendChild(y);
    } else if (
        x.nodeName != y.nodeName || x.id != y.id ||
        (x.dataset && x.dataset.d !== y.dataset.d)) {
      a.replaceChild(y, x);
    } else if (x.nodeType != 1) {
      if (x.data !== y.data) x.data = y.data;
    } else if (!x.dataset || x.dataset.keep === undefined) {
      for (let at of [...x.attributes]) {
        // Parts are opened by the user before we are told about it.
        if (!y.hasAttribute(at.name) && at.name != "open") {
          x.removeAttribute(at.name);
        }
      }
      for (let at of [...y.attributes]) {
        if (x.getAttribute(at.name) !== at.value && at.name != "open") {
          x.setAttribute(at.name, at.value);
        }
      }
      morph(x, y);
      if (x.type == "checkbox") {
        x.checked = y.checked;
      } else if (
          (x.nodeName == "INPUT" || x.nodeName == "SELECT") &&
          x.type != "file" && x.value !== y.value &&
          !(x === document.activeElement && !x.dataset.p &&
            x.nodeName == "INPUT")) {
        x.value = y.value;
      }
    }
  });
  while (a.childNodes.length > bc.length) a.removeChild(a.lastChild);
}

function setHTML(e, html) {
  if (e.lastHTML === html && !e.stale) return;
  e.lastHTML = html;
  e.stale = false;
  let t = document.createElement("template");
  t.innerHTML = html;
  morph(e, t.content);
}

/* Settings. Keys are "g.<name>" for the device, "<type>-<id>.<name>" for
 * components, names are those of Shelly.GetInfoExt where possible. */

function compKey(cd) {
  return `${cd.type}-${cd.id}`;
}

function findComp(ck) {
  return (lastInfo.components || []).find((cd) => compKey(cd) == ck);
}

// Value that the device has.
function deviceValue(key, scale) {
  let i = key.indexOf("."), ck = key.slice(0, i), name = key.slice(i + 1);
  let v;
  if (ck != "g") {
    let cd = findComp(ck);
    v = cd ? cd[name] : undefined;
    if (name == "state_led_en") v = (v == 1);
    if (name == "valve_type" && v < 0) v = 0;
  } else if (/^(wifi_pass|wifi1_pass|wifi_ap_pass|pass\w*)$/.test(name)) {
    v = "";  // Never known here.
  } else if (/^wifi1?_ip_en$/.test(name)) {
    v = !!lastInfo[name.replace("_en", "")];
  } else if (name == "hap_max_sessions") {
    v = lastInfo.hap_ip_conns_max;
  } else {
    v = lastInfo[name];
  }
  if (v === undefined || v === null) v = "";
  return scale && v !== "" ? v / scale : v;
}

function val(key, scale) {
  return key in edits ? edits[key] : deviceValue(key, scale);
}

function setEdit(key, value) {
  let f = fields[key] || {};
  if (String(deviceValue(key, f.scale)) === String(value)) {
    delete edits[key];
  } else {
    edits[key] = value;
  }
  delete errors[key];
  let m = key.match(/^g\.(wifi1?)_ssid$/);
  if (m) {
    // A network that has been entered is meant to be used.
    let en = `g.${m[1]}_en`;
    if (value === deviceValue(key)) {
      delete edits[en];
    } else if (deviceValue(en) === !!value) {
      delete edits[en];
    } else {
      edits[en] = !!value;
    }
  }
}

const toggle = (key, label, hint) => ({key, label, hint, kind: "toggle"});
const select = (key, label, options, hint) =>
    ({key, label, options, hint, kind: "select"});
const number = (key, label, unit, min, max, more) =>
    ({key, label, unit, min, max, kind: "number", ...more});
const text = (key, label, more) => ({key, label, kind: "text", ...more});
const password = (key, label, more) =>
    ({key, label, kind: "password", ...more});
const info = (label, value, id, hint) =>
    ({label, value, id, hint, kind: "info"});
const button = (label, name, action, more) =>
    ({label, name, action, kind: "button", ...more});
const name = (ck) =>
    text(`${ck}.name`, "Name", {required: "Please enter a name.", max: 64});

function fieldHTML(f) {
  if (!f) return "";
  let id = f.id || `f-${(f.key || f.action).replace(/[^a-z0-9_-]/gi, "-")}`;
  let hint = f.hint ? `<small id="${id}-h">${esc(f.hint)}</small>` : "";
  let label = `<label for="${id}">${esc(f.label)}</label>`;
  if (f.kind == "info") {
    return `<div class="f info"><span>${esc(f.label)}</span>
      <span class="val ${f.cls || ""}" id="${id}">${
        f.html || esc(f.value)}</span>${hint}</div>`;
  }
  if (f.kind == "button") {
    return `<div class="f tog"><span>${esc(f.label)}</span>
      <button id="${id}" data-a="${f.action}" class="${f.cls || ""}" ${
        f.disabled ? "disabled" : ""}>${esc(f.name)}</button>${hint}</div>`;
  }
  fields[f.key] = f;
  let v = val(f.key, f.scale);
  let err = errors[f.key];
  let attrs = `id="${id}" data-k="${f.key}" ${
      hint ? `aria-describedby="${id}-h"` :
             ""} ${err ? `aria-invalid="true"` : ""}`;
  if (err) {
    hint += `<span class="err" role="alert">${esc(err)}</span>`;
  }
  if (f.kind == "toggle") {
    return `<div class="f tog">${label}<span class="sw">
      <input type="checkbox" ${attrs} ${v ? "checked" : ""}><i></i></span>
      ${hint}</div>`;
  }
  if (f.kind == "select") {
    let options = f.options.filter((o) => o);
    if (!options.some((o) => String(o[0]) == String(v))) {
      options.unshift([v, `${v}`]);
    }
    return `<div class="f">${label}<select ${attrs}>${
        options
            .map(
                (o) => `<option value="${esc(o[0])}" ${
                    String(o[0]) == String(v) ? "selected" :
                                                ""}>${esc(o[1])}</option>`)
            .join("")}</select>${hint}</div>`;
  }
  if (f.kind == "number") {
    return `<div class="f">${label}<span class="num"><input type="number"
      inputmode="decimal" step="any" ${attrs} value="${esc(v)}">${
        esc(f.unit)}</span>${hint}</div>`;
  }
  let pw = (f.kind == "password");
  return `<div class="f">${label}<input type="${pw ? "password" : "text"}"
    autocomplete="${pw ? f.auto || "new-password" : "off"}"
    autocapitalize="off" spellcheck="false" ${attrs} value="${esc(v)}"
    placeholder="${esc(f.placeholder || "")}">${hint}</div>`;
}

function groupHTML(key, title, main, advanced, help) {
  // Those that are not visible are collected too.
  let adv = (advanced || []).filter((f) => f).map(fieldHTML).join("");
  return `<section><div class="head"><h3>${esc(title)}</h3>${
      help ? `<a href="${docURL(help)}" target="_blank">Help</a>` :
             ""}</div>${main.map(fieldHTML).join("")}${
      adv ? `<details data-d="${key}" ${opened[key] ? "open" : ""}>
        <summary>Advanced</summary>${adv}</details>` :
            ""}</section>`;
}

const inModes = [
  [0, "Momentary: every press toggles"],
  [1, "Toggle: follows the position"],
  [2, "Edge: every change toggles"],
  [3, "Detached: does not switch"],
  [4, "Activation: turns on, restarts auto off"],
  [5, "Edge (both inputs)"],
  [6, "Activation (both inputs)"],
  [7, "Activation once: does not restart auto off"],
];

const inputTypes = [
  [kDisabledInput, "Not used"],
  [kStatelessSwitch, "Button"],
  [kMotionSensor, "Motion sensor"],
  [kOccupancySensor, "Occupancy sensor"],
  [kContactSensor, "Contact sensor"],
  [kDoorbell, "Doorbell"],
  [kLeakSensor, "Leak sensor"],
  [kSmokeSensor, "Smoke sensor"],
  [kCarbonMonoxideSensor, "Carbon monoxide sensor"],
  [kCarbonDioxideSensor, "Carbon dioxide sensor"],
];

function autoOffFields(k) {
  let secs = parseFloat(val(`${k}.auto_off_delay`)) || 0;
  return [
    toggle(`${k}.auto_off`, "Turn off automatically"),
    val(`${k}.auto_off`) ?
        number(
            `${k}.auto_off_delay`, "Turn off after", "seconds", 0.01,
            2147483.647, {hint: secs >= 120 ? `= ${durationStr(secs)}` : ""}) :
        null,
  ];
}

function inputField(k, cd, extra) {
  if (!(cd.in_mode >= 0)) return null;
  return select(
      `${k}.in_mode`, "Wall switch",
      inModes.filter((m) => extra || (m[0] != 5 && m[0] != 6)));
}

const initialField = (k, cd) => select(`${k}.initial`, "After a power cut", [
  [0, "Off"],
  [1, "On"],
  [2, "Last state"],
  cd.in_mode >= 0 ? [3, "Position of the switch"] : null,
]);

// Returns title, settings, advanced settings and page of the documentation.
function compSettings(cd) {
  let k = compKey(cd), v = (n) => val(`${k}.${n}`);
  let title = cd.name || compTitle(cd);
  switch (cd.type) {
    case kSwitch:
    case kOutlet:
    case kLock: {
      let type = Number(v("svc_type")), mode = Number(v("in_mode"));
      let hasInput = (cd.in_mode >= 0);
      // If the input is an accessory of its own, it is inverted there.
      let separate =
          (hasInput && (mode == 3 || (mode == 0 && v("homekit_button"))));
      return [
        title,
        [
          name(k),
          select(
              `${k}.svc_type`, "Shown in Home as",
              [
                [0, "Switch"],
                [1, "Outlet"],
                [2, "Lock"],
                [3, "Valve"],
                [-1, "Not at all"],
              ]),
          type == 3 ? select(
                          `${k}.valve_type`, "Kind of valve",
                          [[0, "Generic valve"], [1, "Irrigation"]]) :
                      null,
          inputField(k, cd, cd.hdim),
          hasInput && mode == 0 ?
              toggle(
                  `${k}.homekit_button`, "Also a button in HomeKit",
                  "A short press toggles the output, double and long presses are for scenes.") :
              null,
          separate && type == 2 ?
              toggle(
                  `${k}.lock_doorbell`, "Doorbell with lock",
                  "If the input is a doorbell, the lock is shown in its notifications. The doorbell has to be set up again in Home.") :
              null,
          ...autoOffFields(k),
        ],
        [
          initialField(k, cd),
          hasInput && !separate ?
              toggle(
                  `${k}.in_inverted`, "Invert input",
                  "For a contact that is normally closed.") :
              null,
          toggle(
              `${k}.out_inverted`, "Invert output",
              "Relay is off when the switch is on."),
          cd.type != kLock && type != 2 ?
              toggle(
                  `${k}.hk_state_inverted`, "Invert state in HomeKit",
                  "Home shows the opposite, buttons and relay stay the same.") :
              null,
          cd.state_led_en >= 0 ?
              toggle(`${k}.state_led_en`, "LED shows state") :
              null,
        ],
        "switches",
      ];
    }
    case kLightBulb:
      return [
        title,
        [
          name(k),
          inputField(k, cd, false),
          number(
              `${k}.transition_time`, "Fade time", "seconds", 0, 10,
              {scale: 1000}),
          ...autoOffFields(k),
        ],
        [
          initialField(k, cd),
          cd.in_mode >= 0 && v("in_mode") != 3 ?
              toggle(
                  `${k}.in_inverted`, "Invert input",
                  "For a contact that is normally closed.") :
              null,
          cd.hap_optional !== 0 ?
              toggle(`${k}.svc_hidden`, "Hide in the Home app") :
              null,
        ],
        "lights",
      ];
    case kWindowCovering: {
      let slats = v("slat_en");
      return [
        title,
        [
          name(k),
          select(
              `${k}.display_type`, "Shown in Home as",
              [
                [0, "Roller shutter"],
                [1, "Window"],
                lastInfo.gdo_avail || cd.display_type == 2 ?
                    [2, "Garage door"] :
                    null,
              ]),
          v("man_cal") ?
              number(`${k}.move_time_ms`, "Movement time", "seconds", 1, 300, {
                scale: 1000,
                hint:
                    "Time to close it completely, from the moment the relay turns on.",
              }) :
              button(
                  cd.cal_done ? `Calibrated: ${cd.move_time_ms / 1000} s, ${
                                    cd.move_power} W` :
                                "Not calibrated",
                  isCalibrating(cd) ? "In progress" : "Calibrate", "calibrate",
                  {
                    id: `cal-${k}`,
                    hint: "It moves up and down completely.",
                    disabled: isCalibrating(cd) || cd.man_cal,
                    cls: cd.cal_done ? "" : "pri",
                  }),
          toggle(
              `${k}.man_cal`, "Manual calibration",
              "If the automatic one does not work, e.g. because the motor needs very little power."),
          // Only this type of accessory has slats in HomeKit.
          v("display_type") == 0 ?
              toggle(`${k}.slat_en`, "Slat control", "For venetian blinds.") :
              null,
          ...(v("display_type") == 0 && slats ?
                  [
                    number(
                        `${k}.slat_open_time_ms`, "Open time of slats",
                        "seconds", 0.5, 30, {scale: 1000}),
                    number(
                        `${k}.slat_close_time_ms`, "Close time of slats",
                        "seconds", 0.5, 30, {scale: 1000}),
                    toggle(
                        `${k}.slat_retain`, "Retain slat position",
                        "After moving to another position, slats turn to where they were before."),
                  ] :
                  []),
        ],
        [
          select(
              `${k}.in_mode`, "Wall switch",
              [
                [0, "Separate, momentary"],
                [1, "Separate, toggle"],
                [2, "Single"],
                [3, "Detached: does not move it"],
              ]),
          toggle(`${k}.swap_inputs`, "Swap inputs"),
          toggle(
              `${k}.swap_outputs`, "Swap outputs",
              "If it moves in the wrong direction."),
          ...(v("display_type") == 0 && slats ?
                  [
                    number(`${k}.slat_step`, "Slat step", "%", 1, 100, {
                      int: true,
                      hint:
                          "Separate, momentary: a short press turns slats by one step, a long press moves the cover.",
                    }),
                    toggle(
                        `${k}.slat_precise`, "Precise slat position",
                        "If almost closed, close completely before turning slats. More accurate but slower."),
                  ] :
                  []),
        ],
        "roller-shutter",
      ];
    }
    case kGarageDoorOpener:
      return [
        title,
        [
          name(k),
          number(`${k}.move_time`, "Movement time", "seconds", 10, 300, {
            int: true,
            hint:
                "How long the door needs to open or close completely. A little too long is better than too short.",
          }),
          toggle(
              `${k}.open_stop`, "Stop while opening",
              "What your opener does if it is triggered while the door opens. On: it stops, the next pulse closes. Off: it closes immediately."),
          v("out_mode") != 1 ?
              toggle(
                  `${k}.close_stop`, "Stop while closing",
                  "The same while the door closes. On: it stops, the next pulse opens. Off: it opens immediately.") :
              null,
        ],
        [
          select(
              `${k}.close_sensor_mode`, "Sensor for “door closed”",
              contactTypes),
          sensorCheck(cd, "closed"),
          cd.open_sensor_mode >= 0 ?
              select(
                  `${k}.open_sensor_mode`, "Sensor for “door open”",
                  [[2, "None"], ...contactTypes],
                  "None: the door counts as open after the movement time.") :
              null,
          sensorCheck(cd, "open"),
          toggle(
              `${k}.sensor_swap`, "Swap inputs",
              "If the sensors for open and closed are mixed up."),
          number(`${k}.sensor_delay_ms`, "Sensor delay", "seconds", 0, 5, {
            scale: 1000,
            hint:
                "A change of a sensor only counts after this time. Contacts often bounce for a moment. Default: 0.3.",
          }),
          number(`${k}.settle_time_ms`, "Settling time", "seconds", 0, 10, {
            scale: 1000,
            hint:
                "A door can spring back a bit when it arrives. This is not shown as movement if it takes no longer than this. Default: 1.",
          }),
          cd.out_mode >= 0 ? select(
                                 `${k}.out_mode`, "Outputs",
                                 [
                                   [0, "One (output 1)"],
                                   [2, "One (output 2)"],
                                   [1, "Two, one for each direction"],
                                 ]) :
                             null,
          number(`${k}.pulse_time_ms`, "Pulse length", "ms", 20, 10000, {
            int: true,
            hint:
                "How long the output stays on for each command, like pressing the button of the opener. Usually 300 to 1000 ms.",
          }),
        ],
        "garage-door",
      ];
    case kTemperatureSensor:
      return [
        title,
        [
          name(k),
          cd.unit == 2 ? null :
                         select(`${k}.unit`, "Unit", [[0, "°C"], [1, "°F"]]),
          number(
              `${k}.offset`, "Correction", cd.unit == 2 ? "%" : "°C", -100, 100,
              {scale: 100, hint: "Is added to the measured value."}),
        ],
        [
          cd.unit == 2 ? null :
                         number(
                             `${k}.update_interval`, "Measure every", "seconds",
                             1, 1000, {int: true}),
        ],
        "sensors",
      ];
    case kDisabledInput:
      return [
        title,
        [select(`${k}.type`, "Used as", inputTypes)],
        [],
        "inputs",
      ];
    case kStatelessSwitch:
    case kDoorbell:
      return [
        title,
        [
          name(k),
          select(`${k}.type`, "Used as", inputTypes),
          select(
              `${k}.in_mode`, "Kind of switch",
              [
                [0, "Momentary"],
                [1, "Toggle, on = off = single press"],
                [2, "Toggle, on = single, off = double"],
              ]),
        ],
        [toggle(
            `${k}.inverted`, "Invert input",
            "For a contact that is normally closed.")],
        "inputs",
      ];
    default:
      if (!sensorNames[cd.type]) return null;
      return [
        title,
        [
          name(k),
          select(`${k}.type`, "Used as", inputTypes),
          select(
              `${k}.in_mode`, "Signal",
              [
                [0, "Level: as long as the input is on"],
                [1, "Pulse: for some time after it was on"],
              ]),
          v("in_mode") == 1 ? number(
                                  `${k}.idle_time`, "Idle time", "seconds", 1,
                                  10000, {int: true}) :
                              null,
        ],
        [toggle(
            `${k}.inverted`, "Invert input",
            "For a contact that is normally closed.")],
        "inputs",
      ];
  }
}

// Keep in sync with GarageDoorOpener::GetInputsState().
const contactTypes = [[0, "Normally closed (NC)"], [1, "Normally open (NO)"]];

// What a sensor of a garage door says at the moment, with the chosen settings.
function sensorCheck(cd, pos) {
  let k = compKey(cd), open = (pos == "open");
  let mode = Number(val(`${k}.${open ? "open" : "close"}_sensor_mode`));
  let swapped = (cd.in_open >= 0 && val(`${k}.sensor_swap`) != cd.sensor_swap);
  let input = (open != swapped ? cd.in_open : cd.in_close);
  if (!(input >= 0) || (mode != 0 && mode != 1)) return null;
  let there = ((input == 1) == (mode == 0));
  let f = info(
      `Door is ${pos} now`, there ? "Yes" : "No", `${k}-is-${pos}`,
      `To check it, move the door until it is completely ${
          pos}. If this does not say “Yes” then, choose “${
          contactTypes
              [1 - mode]
              [1]}”. It has to change to “No” when the door leaves this position, otherwise check the sensor and its wiring.`);
  return {...f, cls: there ? "yes" : "no"};
}

const sensorNames = {
  [kMotionSensor]: "Motion",
  [kOccupancySensor]: "Occupancy",
  [kContactSensor]: "Contact",
  [kLeakSensor]: "Leak",
  [kSmokeSensor]: "Smoke",
  [kCarbonMonoxideSensor]: "Carbon monoxide",
  [kCarbonDioxideSensor]: "Carbon dioxide",
};

function compTitle(cd) {
  switch (cd.type) {
    case kWindowCovering:
      return "Cover";
    case kGarageDoorOpener:
      return "Garage door";
    case kLightBulb:
      return `Light ${cd.id}`;
    case kTemperatureSensor:
      return `Sensor ${cd.id}`;
    case kSwitch:
    case kOutlet:
    case kLock:
      return `Switch ${cd.id}`;
  }
  return `Input ${cd.id}`;
}

function modeField() {
  let m = lastInfo.model, options;
  if (m.endsWith("RGBW2") || m.endsWith("RGBWPM")) {
    options = [
      m.endsWith("RGBW2") ? null : [0, "Switch"],
      [3, "RGB"],
      [4, "RGBW"],
      [5, "RGB + white"],
      [6, "White with colour temperature"],
      [7, "White"],
    ];
  } else {
    options = [[0, "Switch"]];
  }
  if (lastInfo.wc_avail) options.push([1, "Roller shutter"]);
  if (lastInfo.gdo_avail) options.push([2, "Garage door"]);
  if (options.length < 2) return null;
  return select(
      "g.sys_mode", "Used as", options,
      "The device restarts its accessories. They may have to be sorted into rooms again in the Home app.");
}

const deviceNameField = () => text("g.name", "Name", {
  check: (v) => /^[a-z0-9\-]{1,63}$/i.test(v) ?
      "" :
      "1 to 63 letters, numbers or dashes.",
  hint: `Also its address: http://${val("g.name")}.local`,
});

const ssidField = (n, label, more) => text(`g.${n}_ssid`, label, {
  check: (v) => new Blob([v]).size > 32 ? "At most 32 characters." : "",
  ...more,
});

function wifiPassField(n, label) {
  let changed = `g.${n}_ssid` in edits;
  return password(`g.${n}_pass`, label, {
    placeholder: !changed && lastInfo[`${n}_pass`] ? "Unchanged" : "None",
    hint: changed ? "Of the new network. Empty if it has none." : "",
    check: (v) =>
        v && (v.length < 8 || v.length > 63) ? "8 to 63 characters." : "",
  });
}

const isIP = (v) =>
    /^(\d{1,3}\.){3}\d{1,3}$/.test(v) && v.split(".").every((n) => n < 256);
const ipField = (key, label, placeholder) => text(`g.${key}`, label, {
  // Those that can be empty tell what is used then.
  check: (v) => isIP(v) || (placeholder && !v) ?
      "" :
      "Please enter an address such as 192.168.1.1.",
  placeholder: placeholder || "",
});

// If neither the user nor the router says something else.
const defaultDNS = "9.9.9.9", defaultNTP = "pool.ntp.org";

// Settings of one of the two networks.
function networkHTML(n, title, hint, help) {
  let fixed = val(`g.${n}_ip_en`), used = !!val(`g.${n}_ssid`);
  let ssid = ssidField(n, "Network name (SSID)", {placeholder: "None", hint});
  if (!used) return groupHTML(n, title, [ssid], [], help);
  return groupHTML(
      n, title,
      [
        ssid,
        wifiPassField(n, "Password"),
        toggle(`g.${n}_en`, "Use this network"),
      ],
      [
        toggle(
            `g.${n}_ip_en`, "Fixed IP address",
            "Off: the router assigns it (DHCP)."),
        ...(fixed ?
                [
                  ipField(`${n}_ip`, "IP address"),
                  ipField(`${n}_netmask`, "Netmask"),
                  ipField(`${n}_gw`, "Gateway", "None"),
                ] :
                []),
        ipField(
            `${n}_nameserver`, "DNS server",
            fixed ? defaultDNS : `From the router or ${defaultDNS}`),
        text(`g.${n}_ntp`, "Time server", {
          placeholder: fixed ? defaultNTP : `From the router or ${defaultNTP}`,
          check: (v) => /^[A-Za-z0-9.-]{0,64}$/.test(v) ?
              "" :
              "Please enter a name or an IP address.",
        }),
      ],
      help);
}

function roamingHTML() {
  let level = (n) => [n, `${n} dBm${n == -80 ? " (default)" : ""}`];
  let std = lastInfo.wifi_11k !== undefined;
  return groupHTML(
      "roam", "Roaming",
      [
        select(
            "g.wifi_roam_thr", "Look for a better access point below",
            [-60, -65, -70, -75, -80, -85].map(level),
            "Every 10 minutes while the signal is weaker than that. Only matters with more than one access point.")
      ],
      std ?
          [
            toggle(
                "g.wifi_11k", "802.11k",
                "Tells the access point which others the device can receive."),
            toggle(
                "g.wifi_11v", "802.11v",
                "The access point can ask the device to change to another one."),
            toggle(
                "g.wifi_11r", "802.11r",
                "Faster change, only used together with 802.11v. Turn it off if the device does not connect."),
          ] :
          [],
      "network#roaming");
}

// Numbers of enum mgos_wifi_auth_mode.
const authModes = [
  "None", "WEP", "WPA", "WPA2", "WPA/WPA2", "WPA2 Enterprise", "WPA3",
  "WPA2/WPA3", "WAPI", "Enhanced Open"
];

const newPassCheck = (v) => v && v.length < 8 ?
    "At least 8 characters." :
    /[^\x20-\x7e]/.test(v) ?
    "Only letters without accents, numbers and symbols." :
    "";

function apPassCheck(v) {
  if (!v) return "";
  if (v.length < 8 || v.length > 63) return "8 to 63 characters.";
  if (v == defaultAPPass) {
    return "Please choose another one, everyone knows this password.";
  }
  return "";
}

const pages = {
  devices: () => groupHTML(
                     "g", "This device", [deviceNameField(), modeField()], [],
                     "web-interface#this-device") +
      lastInfo.components
          .map((cd) => {
            let s = compSettings(cd);
            return s ? groupHTML(compKey(cd), s[0], s[1], s[2], s[3]) : "";
          })
          .join(""),

  homekit: () => {
    let conns = lastInfo.hap_running ?
        `${lastInfo.hap_ip_conns_active} of ${lastInfo.hap_ip_conns_max}${
            lastInfo.hap_ip_conns_pending ?
                `, ${lastInfo.hap_ip_conns_pending} pending` :
                ""}` :
        "Server is not running";
    let max = [];
    for (let n = 2; n <= (lastInfo.hap_ip_conns_limit || 0); n++) {
      max.push([n, n]);
    }
    let paired = lastInfo.hap_paired;
    let code = "";
    if (!paired && setupCode) {
      code = `<div class="code"><div class="qr" id="qrcode" data-keep></div>
        <div><small>Setup code</small><br><b id="setup_code">${
          esc(setupCode.code)}</b></div></div>
        <p class="dim pad">Open the Home app, choose “Add Accessory” and scan
        the code.</p>`;
    }
    let action = null;
    if (paired) {
      action = button("Remove pairing", "Remove", "unpair", {
        cls: "bad",
        hint:
            "Removes the device from the Home app. Rooms and automations of it are lost.",
      });
    } else if (!setupCode) {
      action = button("Add to the Home app", "Show setup code", "code", {
        cls: "pri",
      });
    }
    return groupHTML(
               "hk", "Home app",
               [
                 info("Paired", paired ? "Yes" : "No", "hap_paired"),
                 info("Connections", conns, "hap_conns"),
                 action,
               ],
               [max.length ?
                    select(
                        "g.hap_max_sessions", "Maximum number of connections",
                        max,
                        "Each hub and each phone or computer at home uses one. Fewer need less memory. The device restarts.") :
                    null],
               "homekit") +
        (code ? `<section>${code}</section>` : "");
  },

  network: () => {
    let i = lastInfo, def = i.wifi_ap_def_pass;
    // Only what is known, most of it only if it is connected.
    let detail = (label, name, v = i[name]) =>
        i.wifi_conn_ip && v ? info(label, v, name) : null;
    return groupHTML(
               "wifi_info", "WiFi status",
               [
                 info("Status", i.wifi_status || "-", "wifi_status"),
                 detail("Connected to", "wifi_conn_ssid"),
                 detail(
                     "Encryption", "wifi_conn_auth",
                     i.wifi_conn_auth >= 0 ?
                         authModes[i.wifi_conn_auth] || "Other" :
                         ""),
                 i.wifi_conn_rssi ? info(
                                        "Signal",
                                        `${signalText(i.wifi_conn_rssi)} (${
                                            i.wifi_conn_rssi} dBm)`,
                                        "wifi_conn_rssi") :
                                    null,
                 detail("IP address", "wifi_conn_ip"),
                 detail("Gateway", "wifi_conn_gw", i.wifi_conn_gw || "None"),
                 detail("DNS server", "wifi_conn_dns"),
                 detail("Time server", "wifi_conn_ntp"),
               ],
               [
                 detail("Netmask", "wifi_conn_netmask"),
                 detail("Access point (BSSID)", "wifi_conn_bssid"),
                 detail("Channel", "wifi_conn_channel"),
                 info("MAC address", i.mac_address || "-", "mac_address"),
                 select(
                     "g.wifi_sta_ps_mode", "Power saving",
                     [[0, "Off"], [1, "A little"], [2, "Maximum"]],
                     "Can delay the reaction of the device."),
               ],
               "network#wifi-status") +
        networkHTML("wifi", "Network 1", "", "network#network-1-and-2") +
        networkHTML(
               "wifi1", "Network 2", "Used if network 1 is not available.") +
        (i.wifi_roam_thr === undefined ? "" : roamingHTML()) +
        groupHTML(
               "ap", "Hotspot",
               [
                 i.wifi_ap_ssid ?
                     info(
                         "Network name (SSID)", i.wifi_ap_ssid, "wifi_ap_ssid",
                         "Is always the name of the device.") :
                     null,
                 password("g.wifi_ap_pass", "Password", {
                   check: apPassCheck,
                   placeholder: def ? `Default: ${defaultAPPass}` :
                       i.wifi_ap_pass ? "Unchanged" :
                                        "None",
                   hint: def ?
                       "Everyone knows the default password. Please set your own one with 8 to 63 characters and write it down." :
                       "8 to 63 characters.",
                 }),
                 toggle(
                     "g.wifi_ap_en", "Enable permanently",
                     "Off: only while WiFi is not configured, for 15 minutes after power on or the last use."),
               ],
               []);
  },

  security: () =>
      groupHTML(
          "sec", "Password",
          [
            info(
                "Status",
                lastInfo.auth_en ? "Password is set" : "Not protected",
                "auth_status",
                lastInfo.auth_en ?
                    "" :
                    "Everyone in your network can operate and change this device."),
            lastInfo.auth_en ? password(
                                   "g.pass_old", "Current password",
                                   {auto: "current-password"}) :
                               null,
            password("g.pass_new", "New password", {check: newPassCheck}),
            password("g.pass_new2", "Repeat", {
              check: (v) => v == val("g.pass_new") ?
                  "" :
                  "The passwords are not the same.",
            }),
            lastInfo.auth_en ? button("On this browser", "Log out", "logout") :
                               null,
          ],
          [
            lastInfo.auth_en ? button("Remove password", "Remove", "nopass", {
              cls: "bad",
              hint: "Enter the current password above first.",
            }) :
                               null,
          ],
          "security") +
      (lastInfo.allowed_hosts === undefined ?
           "" :
           groupHTML(
               "hosts", "Access by other web sites",
               [text("g.allowed_hosts", "Allowed hosts", {
                 placeholder: "None",
                 check: (v) => {
                   let h = parseAllowedHosts(v);
                   return h === null || h.length > 256 ?
                       "Enter names or IP addresses separated by commas, e.g. dashboard.example.com or *.example.com." :
                       "";
                 },
                 hint: "Other web sites that get full access to this device, separated by commas. Only for dashboards or a reverse proxy.",
               })])),

  system: () => {
    let i = lastInfo, online = (i.wifi_conn_rssi && !i.failsafe_mode);
    let device = [
      info("Model", i.model, "model"),
      info("Device ID", i.device_id, "device_id"),
      i.host ? info("Host", i.host, "host") : null,
      i.sys_temp !== undefined ?
          info("Temperature", `${i.sys_temp} °C`, "sys_temp") :
          null,
      i.uptime !== undefined ?
          info("Running for", durationStr(i.uptime), "uptime") :
          null,
      i.time !== undefined ?
          info(
              "Time of the device",
              i.time ? new Date(i.time * 1000).toLocaleString() :
                       "Not known yet",
              "time") :
          null,
      ...restartInfo(),
      button("Restart", "Restart", "reboot"),
      button("Factory settings", "Reset", "reset", {
        cls: "bad",
        hint: "Deletes all settings, also WiFi. The device opens its hotspot.",
      }),
    ];
    return firmwareHTML(online) +
        (updateInProgress || i.failsafe_mode ? "" : backupHTML()) +
        (updateInProgress ? "" :
                            groupHTML("sys", "Device", device, [], "device"));
  },

  log: () => `<section><div class="head"><h3>Log</h3>
      <span class="dim" id="log_status" role="status">${esc(logStatus)}</span>
      </div><div class="logbar"><label for="log_follow">Follow</label>
      <span class="sw"><input type="checkbox" id="log_follow" data-a="follow" ${
      logFollow ? "checked" : ""}><i></i></span>
      <button id="log_copy_btn" data-a="copyLog" ${
      logText ? "" : "disabled"}>Copy all</button></div>
      <pre id="log" data-keep tabindex="0" aria-label="Log"></pre>
      <p class="pad"><small>Continues while you use the other pages. Can contain names of networks and addresses. Status requests of web interfaces are not shown.</small></p></section>${
      crashHTML()}`,
};

/* Backup: a file with the settings, without passwords and HomeKit pairing. */

const backupFormat = "shelly-homekit-backup";
let restore =
    null;  // What has been read from the file, and the choice of the user.
let restoreResult = [];

function makeBackup() {
  let i = lastInfo, network = wifiConfig(false);
  for (let [n, sec] of [["wifi", "sta"], ["wifi1", "sta1"]]) {
    delete network[sec].pass;
    network[sec].has_pass = !!i[`${n}_pass`];
  }
  return {
    format: backupFormat,
    format_version: 1,
    model: i.model,
    version: i.version,
    devices: {
      name: i.name,
      sys_mode: i.sys_mode,
      components: i.components.map(
          (cd) => ({id: cd.id, type: cd.type, config: compConfig(cd)})),
    },
    network: {wifi: network},
    allowed_hosts: i.allowed_hosts,
  };
}

// Throws an error if that is not a backup. The device checks the values.
function parseBackup(s) {
  let b = null;
  try {
    b = JSON.parse(s);
  } catch (err) {
  }
  let isObj = (o) => o !== null && typeof o == "object" && !Array.isArray(o);
  if (!isObj(b) || b.format !== backupFormat) {
    throw new Error("This is not a backup of a device");
  }
  if (b.format_version !== 1) {
    throw new Error("The backup is from a newer version, update the device");
  }
  let d = b.devices, w = isObj(b.network) && b.network.wifi;
  if (!isObj(d) || typeof d.name != "string" || !Number.isInteger(d.sys_mode) ||
      !Array.isArray(d.components) ||
      !d.components.every(
          (c) => isObj(c) && Number.isInteger(c.id) &&
              Number.isInteger(c.type) && isObj(c.config)) ||
      !isObj(w) || !isObj(w.ap) ||
      ![w.sta, w.sta1].every((n) => isObj(n) && typeof n.ssid == "string")) {
    throw new Error("The backup is damaged");
  }
  return b;
}

// Those that can be changed into each other.
function compFamily(type) {
  switch (type) {
    case kSwitch:
    case kOutlet:
    case kLock:
      return "Switch";
    case kWindowCovering:
      return "Cover";
    case kGarageDoorOpener:
      return "Garage door";
    case kLightBulb:
      return "Light";
    case kTemperatureSensor:
      return "Sensor";
  }
  return "Input";
}

const compName = (c) => `${c.config.name || compFamily(c.type)} (${
    compFamily(c.type).toLowerCase()} ${c.id})`;

// Empty if the device can be used like the one of the backup.
function modeProblem(d) {
  let f = modeField(), m = d.sys_mode;
  if (m == lastInfo.sys_mode || (f && f.options.some((o) => o && o[0] == m))) {
    return "";
  }
  return `Not possible: ${
      lastInfo.model} cannot be used the same way as the device of the backup.`;
}

// Settings that are different, null if there are none.
function compChanges(cd, c) {
  // This makes another component of it, with other settings.
  if (compFamily(c.type) == "Input" && cd.type != c.type) {
    return {type: c.type, in_mode: 0};
  }
  let now = compConfig(cd), cfg = {}, changed = false;
  for (let n in now) {
    if (c.config[n] === undefined) continue;
    cfg[n] = c.config[n];
    changed |= (cfg[n] !== now[n]);
  }
  return changed ? cfg : null;
}

async function freshInfo() {
  for (let i = 0;; i++) {
    if (!i) await sleep(1300);
    try {
      let info = await getInfo();
      if (info.components && info.components.length) return;
    } catch (err) {
      if (i >= 10) throw err;
    }
    if (i >= 10) throw new Error("The device does not react");
    await sleep(500);
  }
}

// Returns what could not be restored.
async function restoreDevices(d) {
  if (!lastInfo.components.length) await freshInfo();
  if (d.sys_mode != lastInfo.sys_mode) {
    await setConfig({config: {sys_mode: d.sys_mode}});
    await freshInfo();
  }
  let todo = [], refused = {};
  // A change can add components or settings of others.
  for (let pass = 0; pass < 5; pass++) {
    todo = [];
    let sent = false;
    for (let c of d.components) {
      let cd = lastInfo.components.find(
          (cd) => cd.id == c.id && compFamily(cd.type) == compFamily(c.type));
      let cfg = (cd ? compChanges(cd, c) : null);
      if (cd && !cfg) continue;
      todo.push(c);
      if (!cd) continue;
      try {
        await setConfig({id: cd.id, type: cd.type, config: cfg});
        delete refused[compName(c)];
        sent = true;
      } catch (err) {
        refused[compName(c)] = errText(err);
      }
    }
    if (!todo.length || (!sent && pass)) break;
    await freshInfo();
  }
  return todo.map(
      (c) => `${compName(c)}: ${
          refused[compName(c)] || "not available on this device"}`);
}

function restoreWifi(w) {
  let data = {ap: {enable: !!w.ap.enable}, sta_ps_mode: w.sta_ps_mode};
  for (let n of ["roam_rssi_thr", "11k", "11v", "11r"]) {
    if (w[`sta_${n}`] !== undefined) data[`sta_${n}`] = w[`sta_${n}`];
  }
  for (let [n, sec] of [["wifi", "sta"], ["wifi1", "sta1"]]) {
    let {has_pass, ...net} = w[sec], pass = restore[`${n}_pass`];
    delete net.pass;
    // Older versions had one for both networks.
    if (net.ntp_server === undefined) {
      net.ntp_server = restore.data.network.ntp_server || "";
    }
    // The device keeps the password if it is not there.
    if (pass || !has_pass || net.ssid != lastInfo[`${n}_ssid`]) net.pass = pass;
    data[sec] = net;
  }
  return data;
}

// Password that has to be entered: a network that the device does not know.
const restorePass = (n, net) => net.ssid && net.has_pass &&
    (net.ssid != lastInfo[`${n}_ssid`] || !lastInfo[`${n}_pass`]);

function restoreProblem() {
  let r = restore, w = r.data.network.wifi;
  if (!r.devices && !r.network && !r.hosts) return "Nothing is selected.";
  if (!r.network) return "";
  for (let [n, net] of [["wifi", w.sta], ["wifi1", w.sta1]]) {
    let p = r[`${n}_pass`];
    if (restorePass(n, net) && (p.length < 8 || p.length > 63)) {
      return `Please enter the password of “${net.ssid}”, 8 to 63 characters.`;
    }
  }
  return "";
}

async function runRestore() {
  let r = restore, b = r.data;
  if (r.busy) return;
  r.error = restoreProblem();
  draw();
  if (r.error) return;
  if (!await ask(
          "Replace the settings?",
          "The device restarts its accessories, relays may switch.",
          "Restore")) {
    return;
  }
  r.busy = saving = pauseAutoRefresh = true;
  draw();
  let res = [], done = "Settings have been restored.";
  try {
    if (r.devices) res = await restoreDevices(b.devices);
    let cfg = {};
    if (r.hosts) cfg.allowed_hosts = b.allowed_hosts;
    if (r.devices && b.devices.name != lastInfo.name) {
      cfg.name = b.devices.name;
    }
    if (Object.keys(cfg).length) await setConfig({config: cfg});
    // This is the last one, connection may be lost.
    if (r.network) {
      await callDevice("Shelly.SetWifiConfig", restoreWifi(b.network.wifi));
      done += " The device connects again.";
    }
    restore = null;
    restoreResult =
        [res.length ? `${done} Except for:` : done, ...res.slice(0, 20)];
  } catch (err) {
    r.error = `Not everything has been restored: ${errText(err)}`;
    r.busy = false;
  }
  saving = pauseAutoRefresh = false;
  draw();
  refreshUI();
}

function backupHTML() {
  let r = restore;
  if (!r) {
    return groupHTML(
               "backup", "Backup",
               [
                 button("Save the settings to a file", "Export", "export", {
                   hint: "Without passwords and HomeKit pairing.",
                 }),
                 button("Restore the settings from a file", "Import", "import"),
               ],
               [], "backup") +
        (restoreResult.length ?
             `<section class="padtop" id="restore_result">${
                 restoreResult.map((s) => `<p class="pad">${esc(s)}</p>`)
                     .join("")}</section>` :
             "");
  }
  let b = r.data, w = b.network.wifi, dis = (r.busy ? "disabled" : "");
  let row = (n, label, hint, off) => `<div class="f tog"><label for="rs_${n}">${
      label}</label><span class="sw"><input type="checkbox" id="rs_${
      n}" data-r="${n}" ${r[n] ? "checked" : ""} ${
      off || r.busy ? "disabled" :
                      ""}><i></i></span><small>${esc(hint)}</small></div>`;
  let bad = modeProblem(b.devices), html = "";
  html += row(
      "devices", "Devices",
      bad ||
          `Name “${b.devices.name}”, what it is used as and all settings of ${
              b.devices.components.map(compName).join(", ")}.`,
      bad);
  let ip = [w.sta, w.sta1].filter((n) => n.ip).map((n) => n.ip);
  html += row(
      "network", "Network",
      `WiFi “${w.sta.ssid}”${
          w.sta1.ssid ? ` and “${w.sta1.ssid}”` :
                        ""}, hotspot, DNS and time servers, roaming.${
          ip.length ? ` Fixed IP address ${
                          ip.join(", ")}: only if no other device uses it.` :
                      ""}`);
  if (r.network) {
    for (let [n, net] of [["wifi", w.sta], ["wifi1", w.sta1]]) {
      if (!restorePass(n, net)) continue;
      html += `<div class="f"><label for="rs_${n}_pass">Password of “${
          esc(net.ssid)}”</label><input type="password" id="rs_${
          n}_pass" data-r="${n}_pass" autocomplete="new-password" ${
          dis} value="${esc(r[`${n}_pass`])}"></div>`;
    }
  }
  let hosts = b.allowed_hosts;
  html +=
      row("hosts", "Allowed hosts",
          hosts ? `Get full access to this device: ${hosts}` :
                  "None, those of this device are removed.",
          typeof hosts != "string" || lastInfo.allowed_hosts === undefined);
  return `<section id="restore"><div class="head"><h3>Restore settings</h3>
    <a href="${docURL("backup")}" target="_blank">Help</a></div>
    <p class="dim pad">Backup of “${esc(b.devices.name)}” (${esc(b.model)}).
    What is not selected stays as it is. HomeKit pairing and passwords of this
    device are kept.</p>${html}${
      r.error ? `<p class="err pad" role="alert">${esc(r.error)}</p>` : ""}
    <div class="btns pad"><button class="pri" id="restore_btn"
      data-a="restore" ${dis}>${r.busy ? "Restoring" : "Restore"}</button>
    <button id="restore_cancel_btn" data-a="restoreCancel" ${
      dis}>Cancel</button></div></section>`;
}

function openBackup(file) {
  restoreResult = [];
  return file.text().then((s) => {
    let data = parseBackup(s);
    restore = {
      data,
      devices: !modeProblem(data.devices),
      network: false,
      hosts: false,
      wifi_pass: "",
      wifi1_pass: "",
    };
    draw();
  });
}

function checkNoEdits() {
  if (Object.keys(edits).length) {
    throw new Error("Please save or discard your changes first");
  }
}

function restartInfo() {
  let r = lastInfo.resets;
  if (!r) return [];
  let num = r.crash + r.watchdog + r.brownout, res = [];
  let why = {
    power: "Power on",
    external: "Reset signal",
    restart: "Restart",
    crash: "Crash",
    watchdog: "Did not react any more",
    brownout: "Supply voltage too low",
  };
  res.push(info(
      "Reason of the last start", why[r.reason] || "Unknown", "reset_reason"));
  if (num) {
    res.push(info(
        "Unexpected restarts", num, "reset_num",
        `Crash: ${r.crash}, did not react: ${r.watchdog}, voltage too low: ${
            r.brownout}.${r.report ? " Report: see “Log”." : ""}`));
  }
  return res;
}

function crashHTML() {
  if (!lastInfo.resets || !lastInfo.resets.report) return "";
  let of = JSON.stringify(lastInfo.resets);
  if (crashOf != of) {
    crashOf = of;
    crashReport = "Loading";
    fetchDevice("/debug/crash")
        .then((resp) => resp.text())
        .then((text) => crashReport = text)
        .catch((err) => crashReport = `Not available: ${errText(err)}`)
        .then(() => draw());
  }
  return `<section id="crash"><div class="head"><h3>Last crash</h3>
      <a href="${docURL("log#crash-report")}" target="_blank">Help</a></div>
      <pre>${esc(crashReport)}</pre>
      <p class="pad"><button data-a="copyCrash">Copy report</button></p>
      </section>`;
}

function firmwareHTML(online) {
  let i = lastInfo, found = getVar("update_info");
  let available =
      (online && getVar("update_available") && found &&
       isNewer(found.version, i.version));
  let status = `<p id="update_status" class="dim pad" role="status">${
      update.html || esc(update.text)}</p>`;
  if (updateInProgress) {
    return `<section><div class="head"><h3>Installing firmware</h3></div>
      <div class="bar"><i style="width:${
        update.busy ? update.percent || 3 : 100}%"></i></div>${status}
      <p class="pad">${
        update.busy ? "Do not disconnect the device from power." :
                      "<button data-a=\"reload\">Back</button>"}</p></section>`;
  }
  let main = [
    info("Installed", i.version, "version"),
    available ?
        button(`Version ${found.version} is available`, "Install", "update", {
          cls: "pri",
          hint: "Settings and pairing are kept.",
          id: "update_btn"
        }) :
        online ? button(
                     "Update", update.busy ? "Checking" : "Check", "check",
                     {id: "update_btn", disabled: update.busy}) :
                 null,
  ];
  if (online && !previous) findPrevious();
  if (online && previous && previous.url) {
    main.push(button(
        "Previous version", `Go back to ${previous.version}`, "previous", {
          id: "previous_btn",
          hint: previous.known ? "Was installed before this one." :
                                 "Last release before this one.",
        }));
  }
  let adv = [
    info("Build", i.fw_build, "fw_build"),
    button("Install firmware from a file", "Choose file", "file", {
      hint: `ZIP of this firmware for ${
          i.model}, do not unpack it. Settings and pairing are kept.`,
      id: "fw_file_btn",
    }),
    online ? button("Revert to stock firmware", "From Shelly", "stock", {
      cls: "bad",
      hint: `HomeKit does not work any more after that. ${revertText}`,
    }) :
             null,
    online ? button("Older copy of stock firmware", "From mirror", "mirror", {
      cls: "bad",
      hint: "If Shelly cannot be reached.",
    }) :
             null,
  ];
  // In failsafe mode this is all there is.
  if (i.failsafe_mode) opened.fw = true;
  let notes =
      (available ? `<p class="pad"><a href="${
                       esc(found.notes)}" target="_blank">What is new in ${
                       esc(found.version)}</a></p>` :
                   "");
  return groupHTML("fw", "Firmware", main, adv, "firmware") +
      (notes || update.text || update.html ?
           `<section class="padtop">${notes}${status}</section>` :
           "");
}

function signalText(rssi) {
  return rssi > -60 ? "Very good" :
      rssi > -70    ? "Good" :
      rssi > -80    ? "Weak" :
                      "Very weak";
}

function durationStr(d) {
  let days = Math.floor(d / 86400), h = Math.floor(d / 3600) % 24;
  let m = Math.floor(d / 60) % 60, s = Math.floor(d % 60);
  let u = (n, w) => n ? `${n} ${w}${n == 1 ? "" : "s"}` : "";
  let parts = [u(days, "day"), u(h, "hour"), u(m, "minute"), u(s, "second")];
  return parts.filter((p) => p).slice(0, 2).join(", ") || "0 seconds";
}

/* Control */

const powerIcon =
    `<svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2.4" stroke-linecap="round" aria-hidden="true"><path d="M12 3v8M6.3 6.8a8 8 0 1 0 11.4 0"/></svg>`;

// Current state, or what the user has just set.
function live(cd, name) {
  let h = held[`${compKey(cd)}.${name}`];
  return h && (h.pressed || Date.now() < h.until) ? h.value : cd[name];
}

function hold(key, value, pressed) {
  held[key] = {value, pressed, until: Date.now() + 3000};
}

function isCalibrating(cd) {
  return cd.state >= 10 && cd.state < 20;
}

function agoText(cd) {
  return cd.last_ev_age > 0 ? `${durationStr(cd.last_ev_age)} ago` : "";
}

function powerText(cd) {
  if (cd.apower === undefined || cd.apower === null) return "";
  let e = cd.aenergy || 0;
  e = (e < 1000 ? `${e.toFixed(1)} Wh` : `${(e / 1000).toFixed(2)} kWh`);
  return `<span class="dim power_stats">${cd.apower.toFixed(1)} W, ${
      e} in total</span>`;
}

// Door is moved to position "pos" (0 - closed) within "secs".
function doorPicture(key, label, pos, secs) {
  let lines =
      [0, 1, 2, 3]
          .map(
              (y) => `<path d="M62 ${
                  84 + y * 24}h196v3H62z" fill="#aab3c2"/><path d="M62 ${
                  87 + y * 24}h196v2H62z" fill="#fff"/>`)
          .join("");
  return `<svg class="pic" viewBox="0 0 320 210" role="img" aria-label="${
      esc(label)}"><rect width="320" height="210" fill="#b9dcf7"/><path d="M0 178h320v32H0z" fill="#8d949e"/><path d="M20 62 160 14l140 48z" fill="#8c3b2e"/><path d="M36 62h248v118H36z" fill="#f4efe6"/><path d="M36 62h248v9H36z" fill="#d8cfbf"/><path d="M62 84h196v96H62z" fill="#22262f"/><path d="M96 180v-28q2-6 10-7l14-19q4-5 12-5h56q8 0 12 5l14 19q8 1 10 7v28z" fill="#007c89"/><path d="M124 144l9-14q2-3 6-3h42q4 0 6 3l9 14z" fill="#cfe8ff"/><path d="M102 173h22v7h-22zM196 173h22v7h-22z" fill="#0b0d12"/><circle cx="110" cy="156" r="5" fill="#fff3c4"/><circle cx="210" cy="156" r="5" fill="#fff3c4"/><path d="M96 168h128v5H96z" fill="#005761"/><clipPath id="clip-${
      key}"><path d="M62 84h196v96H62z"/></clipPath><g clip-path="url(#clip-${
      key})"><g class="mv" style="transform:translateY(${
      - pos * 0.9}px);transition-duration:${
      secs}s"><path d="M62 84h196v96H62z" fill="#dfe4ec"/>${
      lines}<path d="M150 166h20v4h-20z" fill="#5a6373"/></g><path d="M62 84h196v5H62z" fill="#0003"/></g></svg>`;
}

function coverPicture(key, label, pos, slat) {
  let n = 12, p = 136 / n, s = "", t = (slat === null ? 0 : slat / 100);
  for (let i = 0; i < n; i++) {
    s += `<rect x="70" y="${
        (32 + i * p + p * t * 0.42).toFixed(1)}" width="180" height="${
        (p * (1 - t * 0.84) + 0.3).toFixed(1)}" fill="${
        i % 2 ? "#c9cfda" : "#dde1e9"}"/>`;
  }
  return `<svg class="pic" viewBox="0 0 320 210" role="img" aria-label="${
      esc(label)}"><rect width="320" height="210" fill="#e9e2d6"/><path d="M60 22h200v156H60z" fill="#fff"/><path d="M70 32h180v136H70z" fill="#a9d6f8"/><path d="M70 136q45-34 92-12t88-14v58H70z" fill="#4f9a5c"/><circle cx="214" cy="62" r="14" fill="#ffe08a"/><path d="M157 32h6v136h-6z" fill="#fff"/><clipPath id="clip-${
      key}"><path d="M70 32h180v136H70z"/></clipPath><g clip-path="url(#clip-${
      key})"><g class="mv" style="transform:translateY(${
      (-pos * 1.36).toFixed(1)}px);transition-duration:1s">${
      s}</g></g><path d="M60 14h200v18H60z" fill="#7b8494"/><path d="M52 178h216v10H52z" fill="#cfc5b4"/></svg>`;
}

function shelfPicture(label, color, light) {
  return `<svg class="pic" viewBox="0 0 320 210" role="img" aria-label="${
      esc(label)}"><rect width="320" height="210" fill="#23262f"/><g fill="${
      color}" opacity="${
      light}"><path d="M40 66h240v44H40zM40 138h240v42H40z" opacity=".55"/><path d="M40 66h240v8H40zM40 138h240v8H40z"/></g><path d="M30 56h260v10H30zM30 128h260v10H30zM30 180h260v10H30z" fill="#a8764b"/><path d="M58 84h12v44H58zM74 78h10v50H74zM88 90h14v38H88z" fill="#e6e8ee"/><path d="M106 86h10v42h-10z" fill="#007c89"/><path d="M214 104h34l-5 24h-24z" fill="#d9d3c7"/><path d="M231 104q-20-6-18-24 16 2 18 24 0-24 18-28 4 20-18 28z" fill="#4f9a5c"/><circle cx="76" cy="164" r="16" fill="#d9d3c7"/><path d="M180 150h58v30h-58z" fill="#e6e8ee"/></svg>`;
}

function slider(cd, name, label, min, max, step, suffix) {
  let k = compKey(cd), v = live(cd, name);
  return `<label for="r-${k}-${name}">${label}: ${v}${
      suffix}<input type="range" id="r-${k}-${name}" data-c="${k}" data-p="${
      name}" min="${min}" max="${max}" step="${step}" value="${v}"></label>`;
}

function tileHTML(cd) {
  let k = compKey(cd), title = `<h3>${esc(cd.name || compTitle(cd))}</h3>`;
  let act = (label, action, cls, disabled) =>
      `<button id="${action}-${k}" data-a="${action}" data-c="${k}" class="${
          cls || ""}" ${disabled ? "disabled" : ""}>${label}</button>`;
  switch (cd.type) {
    case kSwitch:
    case kOutlet:
    case kLock: {
      let on = live(cd, "state");
      return `<div class="tile" id="t-${k}">${title}<div class="row">
        <div><div class="state">${on ? "On" : "Off"}</div>${powerText(cd)}</div>
        <button class="power" id="switch-${k}" data-a="switch" data-c="${
          k}" aria-pressed="${!!on}" aria-label="${
          esc(cd.name || compTitle(cd))}">${powerIcon}</button></div></div>`;
    }
    case kLightBulb:
      return lightHTML(cd, k, title);
    case kGarageDoorOpener: {
      let st = cd.cur_state;
      let label = ["Open", "Closed", "Opening", "Closing", "Stopped"][st] ||
          cd.cur_state_str;
      // Pulse that the opener gets always is the same.
      let next = "Move";
      if (st == 0) next = "Close";
      if (st == 1) next = "Open";
      if (st == 2) next = cd.open_stop ? "Stop" : "Close";
      if (st == 3) next = cd.close_stop && cd.out_mode != 1 ? "Stop" : "Open";
      let moving = (st == 2 || st == 3);
      let pos = [100, 0, 100, 0, 50][st], secs = moving ? cd.move_time : 0.5;
      // Movement can only be shown from where the door has been.
      if (!seen[k] && moving) pos = 50;
      seen[k] = true;
      return `<div class="tile big" id="t-${k}">${
          doorPicture(k, `Garage door, ${label}`, pos, secs)}<div class="col">${
          title}<div class="state">${esc(label)}</div><div class="btns">${
          act(next, "door", "pri")}</div></div></div>`;
    }
    case kWindowCovering: {
      let ready = (cd.cal_done || cd.man_cal), cur = cd.cur_pos, label;
      let moving = (cd.state >= 20 && cd.state <= 25);
      let slats = (cd.slat_en && cd.display_type == 0 && ready);
      if (isCalibrating(cd)) {
        label = "Calibrating";
      } else if (cd.state == 100) {
        label = "Error";
      } else if (!ready) {
        label = "Not calibrated";
      } else if (moving && cd.tgt_pos != cur) {
        label = (cd.tgt_pos > cur ? "Opening" : "Closing");
      } else {
        label = (cur == 0 ? "Closed" : cur == 100 ? "Open" : `${cur}% open`);
      }
      let pic =
          (cd.display_type == 2 ?
               doorPicture(k, label, cur, 1) :
               coverPicture(
                   k, label, cur, slats ? live(cd, "tgt_slat") : null));
      return `<div class="tile big" id="t-${k}">${pic}<div class="col">${
          title}<div><div class="state">${label}</div>${powerText(cd)}</div>${
          ready ?
              `<div class="btns">${act("Open", "open")}${
                  act("Stop", "stop", "",
                      !moving && !isCalibrating(cd))}${act("Close", "close")}
              </div>${slider(cd, "tgt_pos", "Position", 0, 100, 1, "%")}${
                  slats ? slider(cd, "tgt_slat", "Slats", 0, 100, 5, "%") :
                          ""}` :
              isCalibrating(cd) ?
              act("Stop", "stop") :
              `<button data-go="devices">Settings</button>`}</div></div>`;
    }
    case kTemperatureSensor: {
      let v = cd.value, unit = ["°C", "°F", "%"][cd.unit] || "";
      if (v !== undefined && cd.unit == 1) v = cel2far(v);
      return `<div class="tile" id="t-${k}">${title}<div class="state">${
          v === undefined ? "No value" : `${esc(v)} ${unit}`}</div></div>`;
    }
    case kStatelessSwitch:
    case kDoorbell: {
      let ev = ["Pressed once", "Pressed twice", "Long press"][cd.last_ev];
      let ago = agoText(cd);
      return `<div class="tile" id="t-${k}">${title}<div>
        <div class="state">${ago ? esc(ev || cd.last_ev) : "Not used yet"}</div>
        <span class="dim">${ago}</span></div></div>`;
    }
  }
  if (!sensorNames[cd.type]) return "";
  return `<div class="tile" id="t-${k}">${title}<div><div class="state">${
      cd.state ?
          "Detected" :
          "Nothing detected"}</div><span class="dim">${sensorNames[cd.type]}${
      agoText(cd) ? `, last ${agoText(cd)}` : ""}</span></div></div>`;
}

function lightHTML(cd, k, title) {
  let on = live(cd, "state"), b = live(cd, "brightness");
  let rgb = [255, 214, 140];
  if (cd.bulb_type == kBulbCCT) {
    rgb = colortemp2rgb(live(cd, "color_temperature"));
  } else if (cd.bulb_type == kBulbRGBW) {
    rgb = hsv2rgb(live(cd, "hue") / 360, live(cd, "saturation") / 100);
  }
  let color = `rgb(${rgb.map(Math.round).join(",")})`;
  let label = (on ? `${b}%` : "Off"), controls = "";
  controls += slider(cd, "brightness", "Brightness", 0, 100, 1, "%");
  if (cd.bulb_type == kBulbCCT) {
    controls += slider(
        cd, "color_temperature", "Colour temperature", 50, 400, 1, " mired");
  } else if (cd.bulb_type == kBulbRGBW) {
    let chips = [
      [28, "Warm"], [52, "Yellow"], [130, "Green"], [205, "Blue"], [330, "Pink"]
    ];
    controls +=
        slider(cd, "hue", "Hue", 0, 360, 1, "°") +
        slider(cd, "saturation", "Saturation", 0, 100, 1, "%") +
        `<div class="chips">${
            chips
                .map(
                    (c) => `<button data-a="hue" data-c="${k}" data-v="${
                        c[0]}" aria-label="${c[1]}" aria-pressed="${
                        live(cd, "hue") == c[0]}" style="background:hsl(${
                        c[0]} 90% 58%)"></button>`)
                .join("")}</div>`;
  }
  let sw = `<div class="row"><div><div class="state">${
      cd.bulb_type ? `<i class="swatch" style="background:${color}"></i>` :
                     ""}${label}</div>${powerText(cd)}</div><span class="sw">
    <input type="checkbox" id="switch-${k}" data-a="switch" data-c="${
      k}" aria-label="${esc(cd.name || compTitle(cd))}" ${
      on ? "checked" : ""}><i></i></span></div>`;
  // Several white channels do not need a picture each.
  if (!cd.bulb_type) {
    return `<div class="tile" id="t-${k}">${title}${sw}${controls}</div>`;
  }
  return `<div class="tile big" id="t-${k}">${
      shelfPicture(
          `Light, ${label}`, color,
          on ? (0.12 + b / 125).toFixed(2) :
               0)}<div class="col">${title}${sw}${controls}</div></div>`;
}

/* Page */

const pageNames = {
  devices: "Devices",
  homekit: "HomeKit",
  network: "Network",
  security: "Security",
  system: "System",
  log: "Log",
};

// What needs attention: text, name of button, page, "bad" if urgent.
function getNotes() {
  let i = lastInfo, n = [];
  if (i.failsafe_mode) {
    n.push(
        ["Failsafe mode: the device does not work.", "Firmware", "system", 1]);
    return n;
  }
  if (i.overheat_on) {
    n.push(["The device is too hot, outputs are off.", "Details", "system", 1]);
  }
  let found = getVar("update_info");
  if (i.wifi_conn_rssi && getVar("update_available") && found &&
      isNewer(found.version, i.version)) {
    n.push([`Version ${found.version} is available.`, "Update", "system"]);
  }
  if (!i.auth_en) {
    n.push([
      "No password: everyone in your network can operate this device.",
      "Set password", "security"
    ]);
  }
  if (i.wifi_ap_def_pass) {
    n.push(
        ["The hotspot still uses the default password.", "Change", "network"]);
  }
  if (!i.hap_paired) n.push(["Not in the Home app yet.", "Add", "homekit"]);
  return n;
}

// A device without any network has just been unpacked or reset.
function isNew() {
  let i = lastInfo;
  return !i.failsafe_mode && i.wifi_ssid === "" && !i.wifi1_ssid &&
      !i.wifi_conn_rssi && !getVar("setup_skipped") && !updateInProgress;
}

function setupHTML() {
  if (setupDone) {
    return `<section class="login" id="setup_done"><h3>Done</h3>
      <p class="pad">The device now connects to “${esc(setupDone.ssid)}”.
      Connect to this network too, then open
      <a href="http://${esc(setupDone.name)}.local/">http://${
        esc(setupDone.name)}.local</a> to add it to the Home app.</p>
      <p class="pad dim">Not there after a minute? The hotspot is still
      available if the password of the WiFi was wrong. It turns off 15 minutes
      after its last use.</p></section>`;
  }
  let sec = (title, html) => `<section><h3>${title}</h3>${html}</section>`;
  return `<div class="page setup"><p>You are connected to the hotspot of a new
    device. Three things, then it is ready.</p>${
      sec("1. Connect to your WiFi",
          fieldHTML(ssidField(
              "wifi", "Network name (SSID)",
              {required: "Please enter the name of your network."})) +
              fieldHTML(password("g.wifi_pass", "Password", {
                check: (v) => v && (v.length < 8 || v.length > 63) ?
                    "8 to 63 characters." :
                    "",
              })))}${
      sec("2. Protect it", fieldHTML(password("g.pass_new", "Password", {
            check: (v) => newPassCheck(v) || apPassCheck(v),
            hint:
                "For this web interface (user: admin), and for the hotspot from now on. Write it down. Without it everyone in your network can operate the device.",
          })))}${
      sec("3. Name it", fieldHTML(deviceNameField()) + fieldHTML(modeField()))}
    <div class="btns"><button class="pri" id="setup_btn" data-a="setup" ${
      saving ? "disabled" : ""}>${
      saving ? "Saving" : "Finish"}</button><button id="setup_skip_btn"
      data-a="skip">Set up later</button></div></div>`;
}

function loginHTML() {
  let left = Math.ceil((lockedUntil - Date.now()) / 1000);
  return `<section class="login" id="auth_container"><h3>Log in</h3>
    <div class="f wide"><label for="auth_pass">Password</label>
    <input type="password" id="auth_pass" autocomplete="current-password" value="">
    ${
      loginFailed ?
          `<span class="err" role="alert">Wrong password.</span>
        <a id="forgot_password" target="_blank" href="${
              docURL("security#forgotten-password")}">Forgot password?</a>` :
          ""}${
      left > 0 ?
          `<span class="err" id="locked">Too many attempts from this address.
        Try again in ${Math.floor(left / 60)}:${
              String(left % 60).padStart(2, "0")}.</span>` :
          ""}</div>
    <p class="pad"><button class="pri" id="auth_log_in_btn" data-a="login" ${
      loginBusy || left > 0 ? "disabled" : ""}>Log in</button></p></section>`;
}

function draw() {
  let i = lastInfo, main = el("main"), html, isSetup = false;
  let page = (updateInProgress || (i && i.failsafe_mode) ? "system" : route);
  fields = {};
  if (loginNeeded) {
    html = loginHTML();
  } else if (!i) {
    html =
        (disconnected ? noteHTML(["No connection to the device.", "", "", 1]) :
                        "");
  } else if (isNew()) {
    isSetup = true;
    html = setupHTML();
  } else {
    let notes = (updateInProgress ? [] : getNotes());
    if (page == "control") {
      let tiles = i.components.map(tileHTML).join("");
      html = `<div class="notes">${notes.map(noteHTML).join("")}</div>
        <div class="tiles">${tiles}</div>`;
    } else {
      let nav =
          Object.keys(pageNames)
              .filter((p) => !i.failsafe_mode || p == "system")
              .map((p) => {
                let n = notes.filter((n) => n[2] == p).length;
                return `<a href="#${p}" id="nav_${p}" ${
                    p == page ? `aria-current="page"` : ""}>${pageNames[p]}${
                    n ? `<b aria-label="needs attention">${n}</b>` : ""}</a>`;
              })
              .join("");
      if (page == "log") runLog();
      html =
          `<div class="set ${page}"><nav class="side" aria-label="Settings">${
              nav}</nav><div class="page" id="p-${page}">${
              pages[page]()}</div></div>`;
    }
    if (disconnected && !updateInProgress) {
      html = `<div class="notes">${
          noteHTML(["No connection to the device.", "", "", 1])}</div>${html}`;
    }
  }
  main.className = `wrap ${page == "control" && !isSetup ? "control" : ""}`;
  setHTML(main, html);
  if (el("log") && !el("log").hasChildNodes()) showLog();
  if (updateInProgress && logCtl) logCtl.abort();
  let pwd = !loginNeeded && i;
  el("device_name").textContent =
      (isSetup ? `Set up ${i.model}` :
           i           ? i.name :
           loginNeeded ? location.host :
                         "Loading...");
  if (i) document.title = i.name;
  el("device_sub").textContent =
      (!i || isSetup       ? (i ? i.device_id : "") :
           i.failsafe_mode ? i.model :
                             `${i.model}, ${
                                 i.hap_paired ? "in the Home app" :
                                                "not in the Home app"}`);
  let tabs = "";
  if (pwd && !isSetup && !updateInProgress && !i.failsafe_mode) {
    tabs = [["control", "Control"], ["devices", "Settings"]]
               .map(
                   ([p, t], n) => `<a href="#${p}" id="tab_${p}" ${
                       (page == "control") == !n ? `aria-current="page"` :
                                                   ""}>${t}${
                       n && getNotes().length ? `<i aria-hidden="true"></i>` :
                                                ""}</a>`)
               .join("");
  }
  el("tabs").hidden = !tabs;
  setHTML(el("tabs"), tabs);
  if (setupCode && el("qrcode") && !el("qrcode").hasChildNodes()) {
    new QRCode(el("qrcode"), {
      text: setupCode.url,
      width: 160,
      height: 160,
      colorDark: "black",
      colorLight: "white",
      correctLevel: QRCode.CorrectLevel.Q,
    });
  }
  let n = Object.keys(edits).length;
  let dirty = !!(n && pwd && !isSetup && !updateInProgress);
  el("save_bar").hidden = !dirty;
  document.body.classList.toggle("dirty", dirty);
  el("save_count").textContent = (n == 1 ? "1 change" : `${n} changes`);
  el("save_btn").disabled = el("discard_btn").disabled = saving;
  el("save_btn").textContent = (saving ? "Saving" : "Save");
}

function noteHTML([text, name, page, bad]) {
  return `<div class="note ${bad ? "bad" : ""}"><span>${esc(text)}</span>${
      name ? `<button data-go="${page}">${name}</button>` : ""}</div>`;
}

function setRoute() {
  let h = location.hash.slice(1);
  route = (pageNames[h] ? h : "control");
  if (setupCode && route != "homekit") setupCode = null;
  window.scrollTo(0, 0);
  draw();
  let a = document.querySelector(".side [aria-current]");
  if (a) {
    a.parentNode.scrollLeft = a.offsetLeft - a.parentNode.offsetLeft - 60;
  }
}

/* Saving */

// Returns true if all changes are valid, otherwise shows the first problem.
function validate() {
  let i = lastInfo, bad = null;
  errors = {};
  let checkPage = (p) => {
    for (let key in fields) {
      let f = fields[key], v = val(key, f.scale), e = "";
      // Current values have been accepted by the device before.
      let isNeeded = (key in edits || (isNew() && f.required));
      if (f.kind == "number") {
        // Values of an option that has just been turned on.
        let ck = key.replace(/\..*/, "");
        isNeeded = isNeeded || [
          "auto_off", "man_cal", "slat_en"
        ].some((n) => `${ck}.${n}` in edits);
      }
      if (/^g\.wifi1?_(ip|netmask|gw)$/.test(key)) {
        isNeeded = isNeeded || key.replace(/_\w+$/, "_ip_en") in edits;
      }
      if (key == "g.pass_new2") isNeeded = isNeeded || "g.pass_new" in edits;
      if (!isNeeded) continue;
      if (f.kind == "number") {
        let n = (v === "" ? NaN : Number(v));
        if (!(n >= f.min && n <= f.max)) {
          e = `Please enter a number from ${f.min} to ${f.max}.`;
        }
      } else if (f.kind == "text" || f.kind == "password") {
        if (f.required && !v.trim()) e = f.required;
        if (!e && f.max && new Blob([v]).size > f.max) e = "This is too long.";
        if (!e && f.check) e = f.check(v);
      }
      if (e) {
        errors[key] = e;
        bad = bad || [p, key];
      }
    }
  };
  if (isNew()) {
    checkPage(null);
  } else {
    let known = {};
    for (let p in pages) {
      fields = {};
      pages[p]();
      checkPage(p);
      Object.assign(known, fields);
    }
    // Those of an option that has been turned off again.
    for (let key in edits) {
      if (!known[key]) delete edits[key];
    }
    if ("g.pass_new" in edits && i.auth_en) {
      let e = checkOldPass();
      if (e) {
        errors["g.pass_old"] = e;
        bad = bad || ["security", "g.pass_old"];
      }
    }
  }
  if (!bad) return true;
  let show = () => {
    draw();
    let e = document.querySelector("[aria-invalid]");
    if (!e) return;
    let d = e.closest("details");
    if (d) {
      opened[d.dataset.d] = true;
      d.open = true;
    }
    e.focus();
    e.scrollIntoView({block: "center"});
  };
  if (bad[0] && bad[0] != route) {
    location.hash = bad[0];
    route = bad[0];
  }
  show();
  return false;
}

function checkOldPass() {
  let ai = getVar(authInfoKey);
  let ha1 = calcHA1(authUser, ai ? ai.realm : authRealm, val("g.pass_old"));
  return ai && ha1 === ai.ha1 ? "" : "This is not the current password.";
}

// While components are created again they cannot be found for a moment.
async function setConfig(params) {
  for (let i = 0;; i++) {
    try {
      return await callDevice("Shelly.SetConfig", params);
    } catch (err) {
      if (i >= 10 || !errText(err).includes("component not found")) throw err;
      await sleep(500);
    }
  }
}

// Settings of a component the way SetConfig expects them.
function compConfig(cd) {
  let k = compKey(cd), cfg = {};
  let names = [];
  switch (cd.type) {
    case kSwitch:
    case kOutlet:
    case kLock:
      names = [
        "name", "svc_type", "valve_type", "hk_state_inverted", "initial",
        "auto_off", "auto_off_delay", "in_inverted", "out_inverted",
        "homekit_button", "lock_doorbell", "state_led_en", "in_mode"
      ];
      break;
    case kLightBulb:
      names = [
        "name", "svc_hidden", "initial", "auto_off", "auto_off_delay",
        "in_inverted", "transition_time", "in_mode"
      ];
      break;
    case kWindowCovering:
      names = [
        "name", "display_type", "in_mode", "swap_inputs", "swap_outputs",
        "man_cal", "move_time_ms", "slat_en", "slat_open_time_ms",
        "slat_close_time_ms", "slat_step", "slat_retain", "slat_precise"
      ];
      break;
    case kGarageDoorOpener:
      names = [
        "name", "move_time", "pulse_time_ms", "close_sensor_mode",
        "open_sensor_mode", "sensor_swap", "sensor_delay_ms", "settle_time_ms",
        "out_mode", "open_stop", "close_stop"
      ];
      break;
    case kTemperatureSensor:
      names = ["name", "unit", "update_interval", "offset"];
      break;
    case kDisabledInput:
      names = ["type"];
      break;
    case kStatelessSwitch:
    case kDoorbell:
      names = ["name", "type", "inverted", "in_mode"];
      break;
    default:
      names = ["name", "type", "inverted", "in_mode", "idle_time"];
  }
  for (let n of names) {
    let key = `${k}.${n}`, f = fields[key];
    let v = (f ? val(key, f.scale) : val(key));
    if (f && (f.kind == "number" || f.kind == "select")) {
      v = Number(v);
      if (f.scale) v = Math.round(v * f.scale);
      if (f.int) v = Math.round(v);
    }
    if (v === "" && n != "name") continue;
    cfg[n] = v;
  }
  if ("initial" in cfg) {
    cfg.initial_state = cfg.initial;
    delete cfg.initial;
  }
  if (!cfg.auto_off) delete cfg.auto_off_delay;
  for (let n of ["in_mode", "open_sensor_mode", "out_mode"]) {
    if (cfg[n] < 0) delete cfg[n];
  }
  if ("svc_type" in cfg) {
    if (cd.state_led_en >= 0) {
      cfg.state_led_en = (cfg.state_led_en ? 1 : 0);
    } else {
      delete cfg.state_led_en;
    }
    if (cfg.svc_type != 3) cfg.valve_type = -1;
  }
  if (cd.type == kWindowCovering && !cfg.man_cal) delete cfg.move_time_ms;
  return cfg;
}

function wifiConfig(isSetup) {
  let v = (n) => val(`g.${n}`);
  let data = {
    ap: {enable: !!v("wifi_ap_en")},
    sta_ps_mode: Number(v("wifi_sta_ps_mode")),
  };
  if (lastInfo.wifi_roam_thr !== undefined) {
    data.sta_roam_rssi_thr = Number(v("wifi_roam_thr"));
  }
  if (lastInfo.wifi_11k !== undefined) {
    for (let n of ["11k", "11v", "11r"]) data[`sta_${n}`] = !!v(`wifi_${n}`);
  }
  for (let [n, sec] of [["wifi", "sta"], ["wifi1", "sta1"]]) {
    let fixed = v(`${n}_ip_en`), d = {
      enable: !!v(`${n}_en`),
      ssid: v(`${n}_ssid`),
      ip: fixed ? v(`${n}_ip`) : "",
      netmask: fixed ? v(`${n}_netmask`) : "",
      gw: fixed ? v(`${n}_gw`) : "",
      nameserver: v(`${n}_nameserver`),
      ntp_server: v(`${n}_ntp`).trim(),
    };
    // It belongs to the network.
    if (v(`${n}_pass`) || `g.${n}_ssid` in edits) d.pass = v(`${n}_pass`);
    data[sec] = d;
  }
  let apPass = v(isSetup ? "pass_new" : "wifi_ap_pass");
  if (apPass) data.ap.pass = apPass;
  return data;
}

async function setAuth(pass) {
  let realm = lastInfo.device_id, ha1 = "";
  if (pass) {
    ha1 = calcHA1(authUser, realm, pass);
    if (!ha1) throw new Error("Password contains characters that do not work");
  }
  await callDevice("Shelly.SetAuth", {user: authUser, realm, ha1});
  // Stay logged in.
  rpcAuth = null;
  authRealm = (pass ? realm : null);
  setVar(authInfoKey, pass ? {realm, ha1} : undefined, maxAuthAge);
}

function dropEdits(match) {
  for (let key in edits) {
    if (match(key)) delete edits[key];
  }
}

async function save() {
  if (saving || !validate()) return;
  let isSetup = isNew(), i = lastInfo;
  let reboot = ("g.hap_max_sessions" in edits);
  if (reboot &&
      !await ask(
          "Save and restart?",
          `Another number of connections needs a restart. It takes about 20 seconds, relays may switch.`,
          "Save")) {
    return;
  }
  saving = pauseAutoRefresh = true;
  if (document.activeElement) document.activeElement.blur();
  // Collects definitions of all settings for compConfig().
  let all = {};
  if (!isSetup) {
    for (let p in pages) {
      fields = {};
      pages[p]();
      Object.assign(all, fields);
    }
  }
  fields = all;
  let comps = (isSetup ? [] : i.components)
                  .filter(
                      (cd) => Object.keys(edits).some(
                          (key) => key.startsWith(`${compKey(cd)}.`)))
                  .map((cd) => ({
                         k: compKey(cd),
                         params: {
                           id: cd.id,
                           type: cd.type,
                           config: compConfig(cd),
                         },
                       }));
  let has = (re) => Object.keys(edits).some((key) => re.test(key));
  let isWifi = isSetup || has(/^g\.wifi/), wifi = wifiConfig(isSetup);
  let moves = has(/^g\.wifi1?_(?!ap_|roam)/), cfg = {}, done = "Saved";
  if ("g.name" in edits) cfg.name = val("g.name");
  if ("g.sys_mode" in edits) cfg.sys_mode = Number(val("g.sys_mode"));
  if (reboot) cfg.hap_max_sessions = Number(val("g.hap_max_sessions"));
  if ("g.allowed_hosts" in edits) {
    cfg.allowed_hosts = parseAllowedHosts(val("g.allowed_hosts"));
  }
  draw();
  try {
    for (let c of comps) {
      await setConfig(c.params);
      dropEdits((key) => key.startsWith(`${c.k}.`));
    }
    if (Object.keys(cfg).length) {
      await setConfig({config: cfg});
      dropEdits(
          (key) =>
              /^g\.(name|sys_mode|hap_max_sessions|allowed_hosts)$/.test(key));
    }
    let pass = val("g.pass_new");
    if (pass) await setAuth(pass);
    // This is the last one, connection may be lost.
    if (isWifi) {
      await callDevice("Shelly.SetWifiConfig", wifi);
      if (moves) done = "Saved. The device connects again.";
    }
    if (isSetup) {
      setupDone = {ssid: wifi.sta.ssid, name: cfg.name || i.name};
    }
    dropEdits(() => true);
    if (reboot) {
      await callDevice("Sys.Reboot", {delay_ms: 500});
      done = "Saved. The device restarts.";
    }
    if (comps.length || Object.keys(cfg).length) await sleep(1300);
    if (!isSetup) toast(done);
  } catch (err) {
    toast(`Not saved: ${errText(err)}`);
  }
  saving = false;
  pauseAutoRefresh = !!setupDone;
  draw();
  refreshUI();
}

/* Actions */

function setState(cd, state) {
  for (let n in state) hold(`${compKey(cd)}.${n}`, state[n]);
  draw();
  return callDevice("Shelly.SetState", {id: cd.id, type: cd.type, state})
      .then(() => refreshUI())
      .catch((err) => {
        for (let n in state) delete held[`${compKey(cd)}.${n}`];
        toast(errText(err));
        draw();
      });
}

const actions = {
  switch: (cd) => setState(cd, {state: !live(cd, "state")}),
  door: (cd) => setState(cd, {toggle: true}),
  open: (cd) => setState(cd, {tgt_pos: 100}),
  close: (cd) => setState(cd, {tgt_pos: 0}),
  stop: (cd) => {
    delete held[`${compKey(cd)}.tgt_pos`];
    return callDevice(
               "Shelly.SetState",
               {id: cd.id, type: cd.type, state: {tgt_pos: -1}})
        .then(() => refreshUI())
        .catch((err) => toast(errText(err)));
  },
  hue: (cd, v) => setState(cd, {state: true, hue: Number(v), saturation: 100}),
  login: () => doLogin(),
  logout: () => {
    setVar(authInfoKey, undefined);
    reloadPage();
  },
  reload: () => reloadPage(),
  setup: () => save(),
  skip: () => {
    // All new devices have the same address.
    setVar("setup_skipped", true, 60 * 60);
    edits = {};
    errors = {};
    draw();
  },
  follow: () => {
    logFollow = el("log_follow").checked;
    showLog();
  },
  copyCrash: () => toast(
      copyText(crashReport) ? "Report copied" :
                              "Not possible, please mark the text"),
  copyLog: () => toast(
      copyText(logText) ? "Log copied" : "Not possible, please mark the text"),
  check: () => {
    previous = null;
    return checkUpdate();
  },
  previous: async () => {
    let {version, url} = previous;
    if (await ask(
            `Go back to version ${version}?`,
            "Settings and pairing are kept, but corrections and security fixes of newer versions are lost.",
            "Go back")) {
      return downloadUpdate(url);
    }
  },
  update: () => downloadUpdate(getVar("update_info").url),
  file: () => {
    let e = document.createElement("input");
    e.type = "file";
    e.accept = ".zip";
    e.id = "fw_select_file";
    e.onchange = async () => {
      let file = e.files[0];
      e.remove();
      if (file &&
          await ask(
              `Install ${file.name}?`,
              `It has to be made for ${lastInfo.model}.`, "Install")) {
        uploadFW(file);
      }
    };
    document.body.appendChild(e);
    e.click();
  },
  export: async () => {
    checkNoEdits();
    // Empty for a moment after some changes.
    if (!lastInfo.components.length) await freshInfo();
    let e = document.createElement("a");
    e.href = URL.createObjectURL(new Blob(
        [JSON.stringify(makeBackup(), null, 2)], {type: "application/json"}));
    e.download =
        `${lastInfo.name}-${new Date().toISOString().slice(0, 10)}.json`;
    e.click();
    setTimeout(() => URL.revokeObjectURL(e.href), 60000);
  },
  import: () => {
    checkNoEdits();
    let e = document.createElement("input");
    e.type = "file";
    e.accept = ".json,application/json";
    e.onchange = () => {
      let file = e.files[0];
      e.remove();
      if (file) openBackup(file).catch((err) => toast(errText(err)));
    };
    document.body.appendChild(e);
    e.click();
  },
  restore: () => runRestore(),
  restoreCancel: () => {
    restore = null;
    draw();
  },
  stock: () => revertToStock(),
  mirror: () => revertFromMirror(),
  calibrate: async (cd) => {
    if (await ask(
            "Calibrate?",
            "It moves up and down completely. Make sure that nothing is in the way.",
            "Calibrate")) {
      return setState(cd, {state: 10});
    }
  },
  code: () => createSetupCode(),
  unpair: async () => {
    if (!await ask(
            "Remove pairing?",
            "The device disappears from the Home app. Its rooms and automations are lost.",
            "Remove")) {
      return;
    }
    setupCode = null;
    await callDevice("HAP.Reset", {"reset_server": true, "reset_code": true});
    refreshUI();
  },
  nopass: async () => {
    let e = checkOldPass();
    if (e) {
      errors["g.pass_old"] = e;
      draw();
      el("f-g-pass_old").focus();
      return;
    }
    if (!await ask(
            "Remove password?",
            "Everyone in your network can operate and change this device then.",
            "Remove")) {
      return;
    }
    await setAuth("");
    dropEdits((key) => key.startsWith("g.pass"));
    refreshUI();
  },
  reboot: async () => {
    if (await ask(
            "Restart the device?",
            "It does not react for about 20 seconds. Relays may switch.",
            "Restart")) {
      await callDevice("Sys.Reboot", {delay_ms: 500});
      toast("Restarting, this page connects again when it is ready.");
    }
  },
  reset: async () => {
    if (await ask(
            "Delete all settings?",
            "The device has to be set up again with its hotspot.", "Reset")) {
      await callDevice("Shelly.WipeDevice", {});
      toast("Settings have been deleted, the device opens its hotspot.");
    }
  },
};

async function createSetupCode() {
  // Generate a code from device ID, wifi network name and password.
  // This way it remains stable but cannot be easily guessed from device ID
  // alone.
  let input = lastInfo.device_id + (lastInfo.wifi_ssid || "") +
      (lastInfo.wifi_pass_h || "");
  // Remove non-alphanumeric chars,
  // https://github.com/mongoose-os-apps/shelly-homekit/issues/1216
  input = input.replace(/[^a-z0-9]/gi, "");
  let seed = sha256(input).toLowerCase();
  let code = "", id = "";
  for (let i = 0; i < 8; i++) {
    code += (seed.charCodeAt(i) % 10);
    if (i == 2 || i == 4) code += "-";
  }
  for (let i = 0; i < 4; i++) {
    let si = (seed.charCodeAt(10 + i) + seed.charCodeAt(20 + i)) % 36;
    id += "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ".charAt(si);
  }
  setupCode = await callDevice("HAP.Setup", {"code": code, "id": id});
  draw();
  refreshUI();
}

// Accepts what is likely to be copied from the address bar too.
// Returns null if the list is not valid.
function parseAllowedHosts(s) {
  let hosts = s.split(/[\s,]+/)
                  .map(
                      (h) => h.replace(/^[a-z-]+:\/\//i, "")
                                 .replace(/[\/?#].*$/, "")
                                 .replace(/:\d+$/, "")
                                 .toLowerCase())
                  .filter((h) => h);
  if (hosts.some((h) => !h.match(/^(\*\.)?[a-z0-9_-]+(\.[a-z0-9_-]+)*$/))) {
    return null;
  }
  return hosts.join(",");
}

async function onClick(ev) {
  let e = ev.target.closest("[data-a],[data-go]");
  if (!e || e.disabled) return;
  if (e.dataset.go) {
    location.hash = e.dataset.go;
    return;
  }
  let cd = null, ck = e.dataset.c || (e.id.match(/^cal-(.*)/) || [])[1];
  if (ck && !(cd = findComp(ck))) return;
  try {
    await actions[e.dataset.a](cd, e.dataset.v);
  } catch (err) {
    toast(errText(err));
  }
}

function onInput(ev) {
  let e = ev.target, d = e.dataset;
  if (d.r) {
    if (!restore || restore.busy) return;
    restore[d.r] = (e.type == "checkbox" ? e.checked : e.value);
    restore.error = "";
    draw();
  } else if (d.k) {
    setEdit(d.k, e.type == "checkbox" ? e.checked : e.value);
    draw();
  } else if (d.p) {
    // Shown at once, sent when released.
    hold(`${d.c}.${d.p}`, Number(e.value), true);
    draw();
  }
}

function onChange(ev) {
  let e = ev.target, d = e.dataset, cd;
  if (!d.p || !(cd = findComp(d.c))) return;
  let v = Number(e.value);
  hold(`${d.c}.${d.p}`, v);
  if (cd.type == kLightBulb) {
    let on = (d.p == "brightness" ? v > 0 : live(cd, "state"));
    setState(cd, {state: on, [d.p]: v});
  } else {
    setState(cd, {[d.p]: v});
  }
}

/* Connection */

function getInfo() {
  return new Promise((resolve, reject) => {
    if (pendingGetInfo) {
      reject(new Error("already connecting"));
      return;
    }
    pendingGetInfo = true;
    // Extended info has more, but is not available in failsafe mode.
    callDevice(infoLevel == 1 ? "Shelly.GetInfoExt" : "Shelly.GetInfo")
        .then((info) => {
          pendingGetInfo = false;
          if (!info.failsafe_mode && infoLevel == 0) {
            infoLevel = 1;
            return getInfo().then(resolve, reject);
          }
          if (info.failsafe_mode) infoLevel = 0;
          lastInfo = info;
          resolve(info);
        })
        .catch((err) => {
          console.log(err);
          pendingGetInfo = false;
          infoLevel = 0;
          reject(err);
        });
  });
}

function getVar(key) {
  let vs = window.localStorage.getItem(key);
  if (!vs) return undefined;
  let v = JSON.parse(vs);
  if (v.exp !== undefined && Date.now() > v.exp) {
    localStorage.removeItem(key);
    return undefined;
  }
  return v.value;
}

function setVar(key, value, maxAge) {
  if (value === undefined) {
    localStorage.removeItem(key);
    return;
  }
  let v = {value: value};
  if (maxAge > 0) v.exp = Date.now() + maxAge * 1000;
  window.localStorage.setItem(key, JSON.stringify(v));
}

function setupHost() {
  host = (new URLSearchParams(location.search)).get("host") || location.host;
  if (!host) {
    host = prompt("Please enter the host of your shelly.");
    if (host !== null) {
      location.href = `${location.host}?host=${host}`;
    }
  }
}

function reloadPage() {
  // If path or query string were set (e.g. '/ota'), reset them.
  let newHREF = `http://${location.host}/`;
  if (location.href.replace(/#.*/, "") != newHREF &&
      !location.href.startsWith("file://")) {
    location.replace(newHREF);
  } else {
    location.reload();
  }
}

function setDisconnected(value) {
  if (disconnected === value) return;
  disconnected = value;
  draw();
}

function connectWebSocket() {
  setupHost();

  return new Promise((resolve, reject) => {
    let url = `ws://${host}/rpc`;
    console.log(`Connecting to ${url}...`);
    let s = socket = new WebSocket(url);

    s.onclose = (event) => {
      // Has been replaced already.
      if (socket !== s) return;
      let error = `Connection lost (code ${event.code})`;
      if (isConnected) console.log(error);
      socket = null;
      setDisconnected(true);
      let pr = pendingRequests;
      pendingRequests = {};
      for (let id in pr) {
        pr[id].reject(new Error(error));
      }
      reject(error);
    };

    s.onerror = () => s.close();

    s.onopen = () => {
      isConnected = true;
      setDisconnected(false);
      resolve(s);
    };

    s.onmessage = (event) => {
      let resp = JSON.parse(event.data);
      let ri = pendingRequests[resp.id];
      if (!ri) return;
      delete pendingRequests[resp.id];
      if (resp.error && resp.error.code == 401) {
        rpcAuth = null;
        let authReq = JSON.parse(resp.error.message);
        let ar = null;
        if (!ri.ar) {
          authRealm = authReq.realm;
          ar = getAuthResp(authReq);
        } else {
          console.log(`Auth failed for ${ri.method}`);
          loginFailed = ri.ar.typed;
          setVar(authInfoKey, undefined);
        }
        if (ar) {
          callDeviceAuth(ri.method, ri.params, ar)
              .then((resp) => ri.resolve(resp))
              .catch((err) => ri.reject(err));
        } else if (lastInfo !== null) {
          // Locked out, reload UI.
          reloadPage();
        } else {
          pauseAutoRefresh = loginNeeded = true;
          loginBusy = false;
          draw();
          el("auth_pass").value = "";
          el("auth_pass").focus();
          ri.reject(new Error("Please log in"));
        }
      } else if (resp.error && resp.error.code == 429) {
        // The device does not check any password now.
        let wait = JSON.parse(resp.error.message).wait;
        if (wait <= 5) {
          sleep(wait * 1000)
              .then(() => callDeviceAuth(ri.method, ri.params, ri.ar))
              .then((resp) => ri.resolve(resp))
              .catch((err) => ri.reject(err));
          return;
        }
        if (lastInfo === null) locked(wait);
        ri.reject(new Error("Too many wrong passwords, try again later"));
      } else {
        if (ri.ar) {
          if (loginNeeded) pauseAutoRefresh = loginNeeded = false;
          loginBusy = loginFailed = false;
          setVar(authInfoKey, ri.ar.ai, maxAuthAge);
          rpcAuth = ri.ar.rpcAuth;
        }
        if (resp.error) {
          ri.reject(resp.error);
        } else {
          ri.resolve(resp.result);
        }
      }
    };
  });
}

// Implementation of the digest auth algorithm with SHA-256 (RFC 7616).
// We have to do it manually because browsers still don't support it
// natively.
function calcHA1(user, realm, pass) {
  return sha256(`${user}:${realm}:${pass}`);
}

function getAuthResp(req) {
  const method = req.method || "dummy_method";
  const uri = req.uri || "dummy_uri";
  const cnonce = "" + Math.ceil(Math.random() * 100000000);
  const qop = "auth";
  let ha1 = "", typed = (loginPass !== "");
  if (typed) {
    ha1 = calcHA1(authUser, req.realm, loginPass);
    loginPass = "";
  } else {
    let ai = getVar(authInfoKey);
    if (ai && ai.realm == req.realm) {
      ha1 = ai.ha1;
    }
  }
  if (!ha1) return null;
  if (req.algorithm != "SHA-256") return null;
  const ha2 = sha256(`${method}:${uri}`);
  const resp = sha256(`${ha1}:${req.nonce}:${req.nc}:${cnonce}:${qop}:${ha2}`);
  let authResp = {
    typed: typed,
    rpcAuth: {
      realm: req.realm,
      nonce: req.nonce,
      username: authUser,
      cnonce: cnonce,
      algorithm: req.algorithm,
      response: resp,
    },
    httpAuth: (
        `Digest realm="${req.realm}", uri="${uri}", username="${authUser}", ` +
        `cnonce="${cnonce}", qop=${qop}, nc=${req.nc}, nonce="${req.nonce}", ` +
        `response="${resp}", algorithm=${req.algorithm}`),
    ai: {
      realm: req.realm,
      ha1: ha1,
    },
  };
  if (req.opaque) {
    authResp.rpcAuth.opaque = req.opaque;
    authResp.httpAuth += `, opaque="${req.opaque}"`;
  }
  return authResp;
}

function authHeaderToReq(method, uri, hdr, nc) {
  let authReq = {
    method: method,
    uri: uri,
    nc: nc,
    realm: /realm="([^"]+)"/.exec(hdr)[1],
    nonce: /nonce="([^"]+)"/.exec(hdr)[1],
    algorithm: /algorithm=([A-Za-z0-9-]+)/.exec(hdr)[1],
  };
  let opq = /opaque="([^"]+)"/.exec(hdr);
  if (opq !== null) {
    authReq.opaque = opq[1];
  }
  return authReq;
}

function callDeviceAuth(method, params, ar) {
  let id = nextRequestID++;
  return new Promise((resolve, reject) => {
    if (!socket || socket.readyState !== 1) {
      reject(new Error("No connection to the device"));
      return;
    }
    let frame = {id, method};
    if (params) frame.params = params;
    if (ar) {
      frame.auth = ar.rpcAuth;
    } else if (rpcAuth) {
      frame.auth = rpcAuth;
    }
    socket.send(JSON.stringify(frame));
    pendingRequests[id] = {id, method, params, ar, resolve, reject};
    setTimeout(() => {
      if (!pendingRequests[id]) return;
      delete pendingRequests[id];
      reject(new Error("Device does not answer"));
      if (socket) socket.close();
    }, rpcRequestTimeoutMs);
  });
}

function callDevice(method, params) {
  return callDeviceAuth(method, params, null);
}

// Shows for how long it is not possible to log in.
function locked(wait) {
  pauseAutoRefresh = loginNeeded = true;
  loginBusy = false;
  let running = (lockedUntil > Date.now());
  lockedUntil = Date.now() + wait * 1000;
  let tick = () => {
    draw();
    if (Date.now() < lockedUntil) {
      setTimeout(tick, 1000);
    } else if (getVar(authInfoKey)) {
      // This is what it wanted to use before.
      getInfo().then(onInfo).catch(() => draw());
    }
  };
  running ? draw() : tick();
}

function doLogin() {
  loginPass = el("auth_pass").value;
  if (!loginPass || loginBusy || Date.now() < lockedUntil) return;
  loginBusy = true;
  draw();
  getInfo().then(onInfo).catch(() => {
    loginBusy = false;
    draw();
  });
}

/* Log */

// It is collected from the first visit of the page on, also while other pages
// are shown, so that it is possible to see what an action causes.
async function runLog() {
  if (logRunning) return;
  logRunning = true;
  while (true) {
    try {
      await readLog();
      setLogStatus("Connection lost, trying again");
    } catch (err) {
      console.log("Error reading the log", err);
      setLogStatus(
          updateInProgress ? "Paused during the update" :
                             "No connection, trying again");
    }
    // Memory of the device is needed for the update.
    do await sleep(3000);
    while (updateInProgress);
  }
}

// Authentication is done here, not all browsers support SHA-256. Those that do
// would ask for user and password, "omit" prevents that.
async function fetchDevice(uri, signal, ar) {
  let resp = await fetch(`http://${host}${uri}`, {
    headers: ar ? {"Authorization": ar.httpAuth} : {},
    credentials: "omit",
    signal,
  });
  let authHdr = resp.headers.get("www-authenticate");
  if (resp.status == 401 && !ar && authHdr) {
    ar = getAuthResp(authHeaderToReq("GET", uri, authHdr, "00000001"));
    if (ar) return fetchDevice(uri, signal, ar);
  }
  if (!resp.ok) throw new Error(`${resp.status} ${resp.statusText}`);
  return resp;
}

async function readLog() {
  const uri = "/debug/log?follow=1";
  let ctl = logCtl = new AbortController(), timer;
  // There is a line every 8 seconds, connection is dead if not.
  let alive = () => {
    clearTimeout(timer);
    timer = setTimeout(() => ctl.abort(), 30000);
  };
  alive();
  try {
    let resp = await fetchDevice(uri, ctl.signal);
    setLogStatus("Live");
    let reader = resp.body.getReader(), dec = new TextDecoder(), rest = "";
    if (logText) addLog("\n--- Connected again ---\n");
    for (let r; !(r = await reader.read()).done;) {
      alive();
      let lines = (rest + dec.decode(r.value, {stream: true})).split("\n");
      rest = lines.pop();
      // Requests made by this page every few seconds would hide the rest.
      lines = lines.filter((l) => !/ Shelly\.GetInfo(Ext)? via /.test(l));
      addLog(lines.map((l) => `${l.replace(/\r$/, "")}\n`).join(""));
    }
  } finally {
    clearTimeout(timer);
  }
}

function setLogStatus(text) {
  logStatus = text;
  draw();
}

function addLog(text) {
  if (!text) return;
  logText += text;
  if (logText.length > maxLogSize) {
    logText = logText.slice(-maxLogSize * 0.8);
    logText = logText.slice(logText.indexOf("\n") + 1);
    if (el("log")) el("log").textContent = "";
  }
  showLog();
}

// Only adds what is new, so that marked text remains marked.
function showLog() {
  let e = el("log");
  if (!e) return;
  let n = e.textContent.length;
  if (n < logText.length) e.append(logText.slice(n));
  if (logFollow) e.scrollTop = e.scrollHeight;
  el("log_copy_btn").disabled = !logText;
}

// navigator.clipboard is only available with HTTPS.
function copyText(text) {
  let e = document.createElement("textarea");
  e.value = text;
  e.readOnly = true;
  e.style.cssText = "position:fixed;top:0;opacity:0";
  document.body.appendChild(e);
  e.select();
  e.setSelectionRange(0, text.length);
  let ok = document.execCommand("copy");
  e.remove();
  return ok;
}

function onLoad() {
  if (location.protocol != "file:") {
    if (location.pathname === "/ota") {
      otaURL = getOTAURL();
      if (otaURL === null) return;
    } else if (location.pathname !== "/") {
      reloadPage();
      return;
    }
  }
  setInterval(() => {
    if (isRefreshNeeded()) refreshUI();
  }, uiRefreshInterval * 1000);
  for (let ev of ["click", "change", "keydown"]) {
    document.addEventListener(ev, () => lastUserAction = Date.now(), true);
  }
  document.addEventListener("visibilitychange", refreshUI);
  document.addEventListener("click", onClick);
  document.addEventListener("input", onInput);
  document.addEventListener("change", onChange);
  document.addEventListener("keydown", (ev) => {
    if (ev.key != "Enter" || ev.target.nodeName != "INPUT") return;
    if (ev.target.id == "auth_pass") doLogin();
    if (ev.target.dataset.k) save();
  });
  // There is no change event if a slider ends up where it was.
  for (let ev of ["pointerup", "pointercancel", "blur"]) {
    window.addEventListener(ev, () => {
      for (let key in held) held[key].pressed = false;
    }, true);
  }
  document.addEventListener("toggle", (ev) => {
    if (ev.target.dataset.d) opened[ev.target.dataset.d] = ev.target.open;
  }, true);
  el("save_btn").onclick = save;
  el("discard_btn").onclick = () => {
    edits = {};
    errors = {};
    draw();
  };
  window.addEventListener("hashchange", setRoute);
  setRoute();
  refreshUI();
}

// Any web site can open or link to /ota?url=..., so check where it came from
// as far as possible and ask before anything is installed, see startOTA().
function getOTAURL() {
  if (window.top !== window.self) {
    // Shown inside of another page, which could trick user into confirming.
    document.body.innerText = "Updates cannot be installed from here.";
    return null;
  }
  let url = null;
  try {
    url = new URL(new URLSearchParams(location.search).get("url"));
  } catch (e) {
  }
  if (!url || !["http:", "https:"].includes(url.protocol)) {
    reloadPage();
    return null;
  }
  return url.href;
}

// Called when device info is received, user is logged in at this point.
function startOTA() {
  let url = otaURL;
  if (url === null) return;
  otaURL = null;
  ask(`Install firmware on ${lastInfo.name || host}?`,
      `Source: ${new URL(url).host}\n${url}\n\n` +
          "Cancel if you did not start this update yourself.",
      "Install")
      .then((ok) => ok ? downloadUpdate(url) : reloadPage());
}

// Is something moving?
function isMoving(info) {
  return (info.components || []).some((cd) => {
    switch (cd.type) {
      case kGarageDoorOpener:
        return cd.cur_state == 2 || cd.cur_state == 3;
      case kWindowCovering:
        return cd.state >= 10 && cd.state <= 25;
    }
    return false;
  });
}

function isRefreshNeeded() {
  let now = Date.now();
  return (
      !socket || socket.readyState !== 1 || !lastInfo || updateInProgress ||
      now - lastUserAction < uiActiveTimeMs || isMoving(lastInfo) ||
      // Somebody watches the sensors of a garage door.
      document.querySelector("details[open] [id$='-is-closed']") ||
      // Timers are not exact.
      now - lastRefresh > uiIdleRefreshInterval * 1000 - 500);
}

let connectStarted = 0;

function refreshUI() {
  // Only if the page is visible to the user.
  if (document.hidden) return;
  if (!socket) {
    connectStarted = Date.now();
    connectWebSocket().then(() => refreshUI()).catch(() => {});
    return;
  }
  if (socket.readyState !== 1) {
    if (Date.now() - connectStarted >= 3000) {
      console.log("Connection timed out");
      let s = socket;
      socket = null;
      s.close();
      setDisconnected(true);
    }
    return;
  }
  if (pauseAutoRefresh) return;
  lastRefresh = Date.now();
  getInfo().then(onInfo).catch(() => {});
}

function onInfo(info) {
  if (lastFwBuild && info.fw_build != lastFwBuild) {
    // Firmware changed, reload.
    reloadPage();
    return;
  }
  lastFwBuild = info.fw_build;
  // Components are gone for a moment while the service restarts.
  if ((info.components || []).length) {
    lastComponents = info.components;
    lastComponentsTime = Date.now();
  } else if (info.components && Date.now() - lastComponentsTime < 10000) {
    info.components = lastComponents;
  }
  let p = info.ota_progress;
  if (p >= 0 && p < 100 && (update.busy || !updateInProgress)) {
    // Could have been started somewhere else.
    if (!updateInProgress) update.remote = updateInProgress = true;
    update.busy = true;
    update.percent = p;
    update.html = "";
    update.text = `Installing ${info.ota_version}: ${p}%`;
  } else if (update.remote && p < 0) {
    updateInProgress = false;
    update = {text: "", busy: false};
  }
  draw();
  startOTA();
  if (!info.failsafe_mode) checkUpdateIfNeeded(info);
}

/* Firmware */

function setUpdate(text, busy, html) {
  update = {text, busy, html, percent: update.percent};
  draw();
}

const failedHTML =
    `Failed, check <a href="${releasesURL}" target="_blank">GitHub</a>.`;

function downloadUpdate(fwURL) {
  updateInProgress = true;
  setUpdate("Downloading...", true);
  console.log("Downloading", fwURL);
  return fetch(fwURL, {mode: "cors"})
      .then(async (resp) => {
        let blob = await resp.blob();
        // Content type is not reliable, check the signature instead.
        let sig = new Uint8Array(await blob.slice(0, 4).arrayBuffer());
        if (!resp.ok || String.fromCharCode(...sig) != "PK\x03\x04") {
          setUpdate("Failed, try manually.", false);
          return;
        }
        return uploadFW(blob);
      })
      .catch((error) => setUpdate(`Error downloading: ${error}`, false));
}

function uploadFW(blob, ar) {
  updateInProgress = true;
  setUpdate("Uploading...", true);
  let fd = new FormData();
  fd.append("file", blob);
  let hd = new Headers();
  if (ar) hd.append("Authorization", ar.httpAuth);
  return fetch("/update", {
           method: "POST",
           mode: "cors",
           headers: hd,
           body: fd,
           cache: "no-cache",
           credentials: "omit",
         })
      .then(async (resp) => {
        let respText = await resp.text();
        let authHdr = resp.headers.get("www-authenticate");
        if (resp.status == 401 && !ar && authHdr !== null) {
          let authResp = getAuthResp(
              authHeaderToReq("POST", "/update", authHdr, "00000001"));
          if (authResp === null) {
            setUpdate("Please log in", false);
            return;
          }
          return uploadFW(blob, authResp);
        }
        if (resp.ok) setVar("update_available", false);
        setUpdate((respText || resp.statusText).trim(), false);
      })
      .catch((error) => setUpdate(`Error uploading: ${error}`, false));
}

// major.minor.patch-variantN
function parseVersion(versionString) {
  let m = versionString.match(/^(\d+)\.(\d+)\.(\d+)-?([a-z]*)(\d*)$/);
  if (!m) return null;
  return {
    numbers: [Number(m[1]), Number(m[2]), Number(m[3])],
    variant: m[4],
    varSeq: Number(m[5]),
  };
}

function isNewer(v1, v2) {
  let vi1 = parseVersion(v1), vi2 = parseVersion(v2);
  if (!vi1 || !vi2) return false;
  for (let i = 0; i < 3; i++) {
    if (vi1.numbers[i] != vi2.numbers[i]) {
      return vi1.numbers[i] > vi2.numbers[i];
    }
  }
  if (vi1.variant != vi2.variant) return true;
  return vi1.varSeq > vi2.varSeq;
}

function checkUpdateIfNeeded(info) {
  // If device is in AP mode, we most likely don't have internet connectivity
  // anyway.
  if (!info.wifi_conn_rssi || updateInProgress) return;
  let last = parseInt(getVar("last_update_check"));
  let age = (Date.now() - last) / 1000;
  // After a failure try again later, not every time device info is received.
  let interval =
      (getVar("update_check_failed") ? updateCheckRetryInterval :
                                       updateCheckInterval);
  // Age is negative if clock was set back.
  if (isNaN(last) || age > interval || age < 0) checkUpdate();
}

function checkUpdate() {
  let model = lastInfo.model, curVersion = lastInfo.version;
  setUpdate("", true);
  // Save these before anything else, so that we remember that we tried
  // no matter what happens.
  setVar("last_update_check", Date.now());
  setVar("update_check_failed", true);
  return fetch(updateInfoURL, {cache: "no-cache"})
      .then((resp) => {
        if (!resp.ok) throw new Error(`HTTP status ${resp.status}`);
        return resp.json();
      })
      .then((resp) => {
        setVar("update_check_failed", false);
        let found = Object.values(resp).find((e) => curVersion.match(e[0]));
        let cfg = (found ? found[1] : {}), url = (cfg.urls || {})[model];
        if (!cfg.version || !url) {
          setVar("update_available", undefined);
          throw new Error(`Nothing found for ${model}`);
        }
        let available = isNewer(cfg.version, curVersion);
        setVar("update_available", available);
        setVar(
            "update_info", {version: cfg.version, notes: cfg.rel_notes, url});
        if (!updateInProgress) setUpdate(available ? "" : "Up to date", false);
      })
      .catch((error) => {
        console.log("Error", error);
        if (!updateInProgress) setUpdate("", false, failedHTML);
      });
}

// Looks for the version that was installed before, if it has been released.
// Devices know it since 2.19.0. If this one does not, or has a newer version
// been installed before, it is the last release before the current one.
async function findPrevious() {
  let {model, version, fw_prev: last} = lastInfo, found = {};
  previous = found;  // Only once, or again with "Check".
  try {
    let resp = await fetch(releasesAPI);
    if (!resp.ok) throw new Error(`HTTP status ${resp.status}`);
    let older = (await resp.json())
                    .filter((r) => !r.draft && !r.prerelease)
                    .map((r) => r.tag_name)
                    .filter((v) => isNewer(version, v));
    let known = !!last && isNewer(version, last);
    let v = known ? older.find((v) => v == last) :
                    older.reduce((a, b) => a && isNewer(a, b) ? a : b, "");
    if (!v) return;
    // Files of releases cannot be downloaded by web pages, there is a copy.
    let url = updateInfoURL.replace(
        "update.json", `${v}/shelly-homekit-${model}.zip`);
    if (!(await fetch(url, {method: "HEAD"})).ok) return;
    Object.assign(found, {version: v, url, known});
    draw();
  } catch (error) {
    console.log("Error looking for the previous version", error);
  }
}

// Returns URL of the latest stock firmware for first generation devices.
async function getStockURL(model) {
  let resp = await fetch("https://api.shelly.cloud/files/firmware");
  let data = (await resp.json()).data;
  // Color and white variants of SHRGBW2 are not listed.
  let base = model.replace(/-(color|white)$/, "");
  let url = data[base].url.replace(`/${base}.zip`, `/${model}.zip`);
  if (!url.endsWith(`/${model}.zip`)) throw new Error("Unexpected URL");
  return url;
}

// The device downloads the latest stock firmware from Shelly by itself,
// browsers do not trust the certificate of Shelly's server for these models.
async function installStockFW() {
  let installing = false;
  updateInProgress = true;
  setUpdate("Connecting to Shelly...", true);
  try {
    await callDevice("Shelly.InstallStockFW");
    while (true) {
      await sleep(1000);
      let st = await callDevice("Shelly.GetStockFWStatus");
      if (st.state == "error") throw new Error(st.message);
      if (st.state == "installing") {
        installing = true;
        update.percent = st.progress;
        setUpdate(`Installing ${st.version}: ${st.progress}%`, true);
      } else if (st.state == "done") {
        break;
      }
    }
    setUpdate("Done, rebooting", false);
  } catch (error) {
    console.log("Error installing stock firmware", error);
    if (!installing) {
      revertText = `${errText(error)}. Try the mirror.`;
      updateInProgress = false;
    }
    // Connection is lost when the device reboots.
    setUpdate(installing ? errText(error) : "", false);
  }
}

const revertHint = "HomeKit does not work any more after that.";

async function revertToStock() {
  if (!await ask("Revert to stock firmware?", revertHint, "Revert")) return;
  let model = lastInfo.stock_fw_model, stockURL;
  if (!model.startsWith("SH")) return installStockFW();
  try {
    stockURL = await getStockURL(model);
  } catch (error) {
    console.log("Error getting stock version", error);
    revertText = "Cannot connect to Shelly. Try the mirror.";
    draw();
    return;
  }
  return downloadUpdate(stockURL);
}

// A copy made by the original authors of this firmware, it can be older.
async function revertFromMirror() {
  if (await ask(
          "Revert to stock firmware from the mirror?",
          `It can be older. ${revertHint}`, "Revert")) {
    return downloadUpdate(`https://rojer.me/files/shelly/stock/latest-nnn/${
        lastInfo.stock_fw_model}.zip`);
  }
}

/* Colours, results are 0 - 255 */

function colortemp2rgb(mired) {
  // Formula by Tanner Helland
  let t = 10000 / mired;
  let clamp = (v) => Math.max(0, Math.min(v, 255));
  return [
    t <= 66 ? 255 : clamp(329.698727446 * Math.pow(t - 60, -0.1332047592)),
    t <= 66 ? clamp(99.4708025861 * Math.log(t) - 161.1195681661) :
              clamp(288.1221695283 * Math.pow(t - 60, -0.0755148492)),
    t >= 66     ? 255 :
        t <= 19 ? 0 :
                  clamp(138.5177312231 * Math.log(t - 10) - 305.0447927307),
  ];
}

// Brightness is not part of the colour.
function hsv2rgb(h, s) {
  return [5, 3, 1].map((n) => {
    let k = (n + h * 6) % 6;
    return 255 * (1 - s * Math.max(0, Math.min(k, 4 - k, 1)));
  });
}

function cel2far(v) {
  return Math.round((v * 1.8 + 32.0) * 10) / 10;
}

onLoad();
