// Tests of the web UI in a browser with a simulated device.
// Usage: node test_web.js <index.html.gz> [directory for screenshots]
//        node test_web.js <index.html.gz> --docs docs/images: makes the pictures of the documentation
const fs = require("fs"), http = require("http");
const {chromium} = require("playwright");

const page = fs.readFileSync(process.argv[2]), docs = (process.argv[3] == "--docs" ? process.argv[4] : ""), shots = (docs ? "" : process.argv[3]);
const realm = "shelly1-A1B2C3";
const sha256 = (s) => require("crypto").createHash("sha256").update(s).digest("hex");
const ha1 = sha256(`admin:${realm}:secret`);

let lock = 0, password = false, polls = [], uploads = [], failsafe = false, sent = [];
let components = [], more = {}, calls = [], fail = null, missing = 0, online = true;

function info() {
  if (failsafe) return {name: "test", model: "Shelly1", device_id: realm, version: "2.18.1", fw_build: "x", failsafe_mode: true};
  return {
    name: "test", model: "Shelly1", stock_fw_model: "SHSW-1", device_id: realm, version: "2.18.1", fw_build: "x",
    uptime: 1, failsafe_mode: false, auth_en: password, wifi_conn_rssi: 0, sys_mode: 0, wc_avail: false,
    gdo_avail: false, debug_en: false, components: components, ota_progress: -1, wifi_ssid: "home",
    wifi_conn_ssid: "home", wifi_status: "connected", wifi_ap_ssid: realm, wifi_sta_ps_mode: 1, ...more,
  };
}

function rpc(ws, msg) {
  let req = JSON.parse(msg), a = req.auth;
  if (password && a && lock) return ws.send(JSON.stringify({id: req.id, error: {code: 429, message: JSON.stringify({wait: lock})}}));
  let ok = !password || (a && a.response == sha256(`${ha1}:${a.nonce}:00000001:${a.cnonce}:auth:${sha256("dummy_method:dummy_uri")}`));
  if (!ok) {
    let auth = {auth_type: "digest", nonce: "77", nc: "00000001", realm: realm, algorithm: "SHA-256"};
    ws.send(JSON.stringify({id: req.id, error: {code: 401, message: JSON.stringify(auth)}}));
    return;
  }
  if (req.method.startsWith("Shelly.GetInfo")) polls.push(Date.now());
  if (req.method == "Shelly.SetWifiConfig") sent.push(req.params);
  let result = {}, error = null;
  if (req.method.startsWith("Shelly.GetInfo")) {
    result = info();
  } else {
    calls.push([req.method, req.params]);
    if (fail) error = fail;
    if (req.method == "Shelly.SetConfig") error = error || setConfig(req.params);
    if (req.method == "HAP.Setup") result = {code: req.params.code, id: req.params.id, url: "X-HM://0023ISYWYTEST"};
  }
  ws.send(JSON.stringify(error ? {id: req.id, error: {code: 400, message: error}} : {id: req.id, result: result}));
}

// Does the same as the device: stores what it knows, anything else is a mistake in the UI.
let unknown = [], modes = {};
function setConfig(p) {
  if (p.id === undefined) {
    // Used as something else: other components.
    if (p.config.sys_mode in modes) components = modes[p.config.sys_mode];
    return void Object.assign(more, p.config);
  }
  if (missing > 0 && missing--) return "component not found";
  let c = components.find((c) => c.id == p.id && c.type == p.type);
  if (!c) return "component not found";
  for (let k in p.config) {
    let n = (k == "initial_state" ? "initial" : k);
    if (!(n in c) || typeof c[n] != typeof p.config[k]) unknown.push([c.type, k, p.config[k]]);
    c[n] = p.config[k];
  }
}

// Every type of component with everything the device tells about it.
const sw = {
  svc_type: 0, hk_state_inverted: false, valve_type: -1, in_mode: 0, homekit_button: false, lock_doorbell: false,
  in_inverted: false, initial: 0, state: false, auto_off: false, auto_off_delay: 5, state_led_en: 0,
  out_inverted: false, hdim: true, apower: 12.34, aenergy: 1500,
};
const light = {
  svc_hidden: false, state: true, brightness: 60, hue: 28, saturation: 80, in_inverted: false, initial: 0, in_mode: 0,
  auto_off: false, auto_off_delay: 5, transition_time: 500, color_temperature: 200, hap_optional: 1,
};
const sensor = {inverted: false, in_mode: 0, idle_time: 60, state: true, last_ev_age: 65};
const all = () => JSON.parse(JSON.stringify([
  {id: 1, type: 0, name: "Lamp", ...sw}, {id: 2, type: 1, name: "Outlet", ...sw, svc_type: 1},
  {id: 3, type: 2, name: "Lock", ...sw, svc_type: 2, homekit_button: true},
  {id: 1, type: 3, name: "Button", inverted: false, in_mode: 0, last_ev: 1, last_ev_age: 5},
  {
    id: 1, type: 4, name: "Blind", in_mode: 0, swap_inputs: false, swap_outputs: false, cal_done: true, man_cal: false,
    move_time_ms: 20000, move_power: 80, state: 0, state_str: "idle", cur_pos: 40, tgt_pos: 40, display_type: 0,
    slat_en: true, slat_open_time_ms: 1500, slat_close_time_ms: 1500, slat_step: 20, slat_retain: false,
    slat_precise: false, cur_slat: 50, tgt_slat: 50, apower: 0, aenergy: 10,
  },
  {
    id: 1, type: 5, name: "Garage", cur_state: 1, cur_state_str: "closed", move_time: 15, pulse_time_ms: 500,
    close_sensor_mode: 0, open_sensor_mode: 2, out_mode: 0, sensor_swap: false, sensor_delay_ms: 300, settle_time_ms: 1000, open_stop: true, close_stop: false,
    in_close: 1, in_open: 0,
  },
  {id: 9, type: 6, inverted: false},
  ...[7, 8, 9, 13, 14, 15, 16].map((type) => ({id: type, type, name: `Sensor ${type}`, ...sensor})),
  {id: 2, type: 10, name: "Doorbell", inverted: false, in_mode: 0, last_ev: -1, last_ev_age: 0},
  {id: 1, type: 11, name: "White", bulb_type: 0, ...light}, {id: 2, type: 11, name: "Warm", bulb_type: 1, ...light},
  {id: 3, type: 11, name: "Colour", bulb_type: 2, ...light},
  {id: 1, type: 12, name: "Temperature", unit: 0, update_interval: 10, offset: 50, value: 21.5},
  {id: 2, type: 12, name: "Humidity", unit: 2, update_interval: 10, offset: 0, value: 45.3},
]));

const device = http.createServer((q, r) => {
  let size = 0;
  q.on("data", (d) => size += d.length);
  q.on("end", () => {
    if (q.url == "/update") {
      let auth = q.headers.authorization || "";
      if (password && !auth.includes(`realm="${realm}"`)) {
        r.statusCode = 401;
        r.setHeader("WWW-Authenticate", `Digest qop="auth", realm="${realm}", nonce="78", algorithm=SHA-256`);
        uploads.push(401);
        return r.end();
      }
      uploads.push(size);
      return r.end("Update applied");
    }
    if (q.url == "/debug/log?follow=1") {
      if (password && !(q.headers.authorization || "").includes(`realm="${realm}"`)) {
        r.statusCode = 401;
        r.setHeader("WWW-Authenticate", `Digest qop="auth", realm="${realm}", nonce="79", algorithm=SHA-256`);
        return r.end();
      }
      r.setHeader("Content-Type", "text/plain");
      r.write(logStart);
      logs.push(r);
      r.on("close", () => logs.splice(logs.indexOf(r), 1));
      return;
    }
    if (q.url == "/debug/crash") {
      if (password && !(q.headers.authorization || "").includes(`realm="${realm}"`)) {
        r.statusCode = 401;
        r.setHeader("WWW-Authenticate", `Digest qop="auth", realm="${realm}", nonce="80", algorithm=SHA-256`);
        return r.end();
      }
      return r.end("App: Shelly1\nReason: crash\nUptime: 86400 s\nPC: 0x40212345\nBacktrace: 0x40212345 0x40210a3c\n");
    }
    if (!/^\/(ota)?(\?|$)/.test(q.url)) {
      r.statusCode = 404;
      return r.end();
    }
    r.setHeader("Content-Type", "text/html");
    r.setHeader("Content-Encoding", "gzip");
    r.end(page);
  });
});

// Has a firmware file and tries to install it.
const site = http.createServer((q, r) => {
  r.setHeader("Access-Control-Allow-Origin", "*");
  if (q.url == "/fw.zip") return r.end(Buffer.from("PK\x03\x04 firmware"));
  r.setHeader("Content-Type", "text/html");
  let ota = `${dev}/ota?url=${web}/fw.zip`;
  r.end(q.url == "/frame" ? `<iframe src="${ota}"></iframe>` : `<script>location = "${ota}"</script>`);
});
let dev, web;

let logStart = "App: Shelly1\r\n\r\n";
let logs = [];  // Connections that receive the log.
let updates = [], releases = [];

async function shot(p, name) {
  if (shots) await p.screenshot({path: `${shots}/${name}.png`, fullPage: true});
}

const wait = (ms) => new Promise((resolve) => setTimeout(resolve, ms));
let failed = 0;
function check(what, ok, details) {
  console.log(`${ok ? "PASS" : "FAIL"} ${what}${ok || details === undefined ? "" : ": " + JSON.stringify(details)}`);
  if (!ok) failed++;
}

async function until(f) {
  for (let i = 0; i < 80 && !f(); i++) await wait(100);
  return f();
}

// Pictures of sections as they are after opening "Advanced".
async function makeDocs(open) {
  const system = {
    name: "kitchen", host: "kitchen.local", version: "2.22.0", fw_build: "20270101-120000/2.22.0", uptime: 270000, auth_en: false,
    wc_avail: true, gdo_avail: true, model: "ShellyPlus2PM", stock_fw_model: "SNSW-102P16EU", hap_running: true, hap_paired: true,
    hap_ip_conns_active: 2, hap_ip_conns_max: 5, hap_ip_conns_limit: 12, hap_ip_conns_pending: 0, sys_temp: 47, wifi_en: true,
    wifi_ssid: "Home", wifi_conn_ssid: "Home", wifi_pass: "***", wifi1_ssid: "", wifi_conn_rssi: -58, wifi_conn_ip: "192.168.1.20",
    wifi_conn_gw: "192.168.1.1", wifi_conn_netmask: "255.255.255.0", wifi_conn_dns: "192.168.1.1", wifi_conn_ntp: "pool.ntp.org",
    wifi_conn_auth: 7, wifi_conn_channel: 6, wifi_conn_bssid: "02:11:22:33:44:55", wifi_ntp: "", wifi1_ntp: "", wifi_roam_thr: -80, wifi_11k: false, wifi_11v: false, wifi_11r: false,
    wifi_status: "Connected", wifi_ap_en: false, wifi_ap_ssid: "kitchen", wifi_ap_pass: "***", mac_address: "A1B2C3D4E5F6",
    allowed_hosts: "", time: 1798790400, device_id: "shelly-plus2pm-A1B2C3", fw_prev: "2.21.0",
    resets: {reason: "crash", crash: 1, watchdog: 0, brownout: 0, report: true}, hap_max_sessions: 5,
  };
  const c = Object.fromEntries(all().map((c) => [c.type, c]).reverse());
  const lamp = {...c[0], name: "Lamp", state: true, auto_off: true, auto_off_delay: 300};
  const button = {...c[3], name: "Wall button"};
  const tiles = [lamp, {...c[4], name: "Blind"}, {...c[5], name: "Garage"}, {...c[12], name: "Kitchen"}, button];
  releases = [{tag_name: "2.22.0", draft: false, prerelease: false, assets: []}, {tag_name: "2.21.0", draft: false, prerelease: false,
    assets: [{name: "shelly-homekit-ShellyPlus2PM.zip", browser_download_url: `${web}/fw.zip`}]}];
  // Name, page, components, selector (section number or whole page), changes.
  const list = [
    ["control", "control", tiles, ""],
    ["settings", "devices", [lamp, button], ""],
    ["switch", "devices", [lamp], 1],
    ["light", "devices", [{...c[11], name: "Ceiling"}], 1],
    ["roller-shutter", "devices", [{...c[4], name: "Blind"}], 1, {sys_mode: 1}],
    ["garage-door", "devices", [{...c[5], name: "Garage"}], 1, {sys_mode: 2}],
    ["button", "devices", [button], 1],
    ["motion-sensor", "devices", [{...c[7], name: "Hallway", in_mode: 1}], 1],
    ["temperature-sensor", "devices", [{...c[12], name: "Kitchen"}], 1],
    ["homekit", "homekit", [], 0],
    ["wifi", "network", [], 0],
    ["network", "network", [], 1, {wifi_ip: "192.168.1.20", wifi_netmask: "255.255.255.0", wifi_gw: "192.168.1.1", wifi_nameserver: "192.168.1.1", wifi_ntp: "192.168.1.1"}],
    ["roaming", "network", [], 3],
    ["hotspot", "network", [], 4],
    ["password", "security", [], 0],
    ["allowed-hosts", "security", [], 1],
    ["firmware", "system", [], 0],
    ["backup", "system", [], -2],
    ["device", "system", [], -1],
    ["log", "log", [], 0],
    ["crash-report", "log", [], 1],
  ];
  logStart = `App: ShellyPlus2PM 2.22.0 20270101-120000/2.22.0
Uptime: 270000.12
RAM: 141300 free, 118204 min free
HAP server port: 9000
HAP connection stats: 0/2/5

270001120342 shelly_main.cpp:515     Up 270001.12, HAP 0/2/5 ns 2, RAM: 141300/118204; st 47; 0.1: st:1 in_st:0
270004518811 shelly_output.cpp:86    Output 1: on -> off (HAP)
270009120388 shelly_main.cpp:515     Up 270009.12, HAP 0/2/5 ns 2, RAM: 141180/118204; st 47; 0.1: st:0 in_st:0
`;
  const opts = {viewport: {width: 640, height: 800}, colorScheme: "light", deviceScaleFactor: 2, timezoneId: "UTC", locale: "en-GB"};
  for (let [name, route, comps, what, changes] of list) {
    more = {...system, ...changes};
    components = comps;
    let p = await open(`${dev}/#${route}`, true, opts);
    await p.waitForSelector("#device_name:has-text('kitchen')");
    await wait(900);
    if (what !== "") {
      for (let s of await p.$$("summary")) await s.click();
    }
    if (what === "") {
      await p.screenshot({path: `${docs}/${name}.png`});
    } else {
      let s = await p.$$("main section");
      await s.at(what).screenshot({path: `${docs}/${name}.png`});
    }
    await p.context().close();
  }
  logStart = "App: Shelly1\r\n\r\n";
  // New device: hotspot, setup.
  more = {...system, wifi_ssid: "", wifi_conn_rssi: 0, wifi_conn_ssid: "", wifi_conn_ip: "", hap_paired: false, sys_mode: 0};
  components = [lamp];
  let p = await open(`${dev}/`, true, opts);
  await p.waitForSelector("#setup_btn");
  await p.screenshot({path: `${docs}/setup.png`, fullPage: true});
  await p.context().close();
  // Log in after too many attempts.
  more = {...system, auth_en: true};
  password = true;
  lock = 292;
  p = await open(`${dev}/`, true, opts);
  await p.waitForSelector("#auth_pass");
  await p.fill("#auth_pass", "wrong password");
  await p.click("#auth_log_in_btn");
  await p.waitForSelector("#locked");
  await (await p.$("#auth_container")).screenshot({path: `${docs}/locked.png`});
  await p.context().close();
}

(async () => {
  await new Promise((resolve) => device.listen(0, "127.0.0.1", resolve));
  await new Promise((resolve) => site.listen(0, "127.0.0.1", resolve));
  dev = `http://127.0.0.1:${device.address().port}`;
  web = `http://localhost:${site.address().port}`;
  const browser = await chromium.launch({args: ["--no-proxy-server"]});

  async function open(url, accept, options) {
    uploads = [];
    polls = [];
    calls = [];
    let ctx = await browser.newContext(options), p = await ctx.newPage();
    p.dialogs = [];
    p.errors = [];
    p.on("pageerror", (e) => p.errors.push(`${e}`));
    // Dialogs are part of the page.
    p.accept = accept;
    p.on("dialog", (d) => p.errors.push(d.message()) && d.dismiss());
    await p.exposeFunction("onAsk", (text) => {
      p.dialogs.push(text);
      return p.accept;
    });
    await p.addInitScript(() => {
      let show = HTMLDialogElement.prototype.showModal;
      HTMLDialogElement.prototype.showModal = function() {
        show.call(this);
        onAsk(this.innerText).then((ok) => document.getElementById(ok ? "dlg_yes" : "dlg_no").click());
      };
    });
    await p.route(/githubusercontent/, (r) => online ? r.fulfill({json: updates}) : r.abort());
    await p.route(/api\.github\.com/, (r) => online ? r.fulfill({json: releases}) : r.abort());
    p.sockets = [];
    await p.routeWebSocket(/\/rpc$/, (ws) => {
      p.sockets.push(ws);
      if (!online) return ws.close();
      ws.onMessage((m) => rpc(ws, m));
    });
    await p.goto(url).catch(() => {});
    return p;
  }
  if (docs) {
    await makeDocs(open);
    await browser.close();
    process.exit(0);
  }
  const ota = `${dev}/ota?url=${web}/fw.zip`;

  let p = await open(ota, true);
  await until(() => uploads.length);
  await wait(500);
  check("/ota?url= installs firmware after confirmation", uploads.length == 1 && uploads[0] > 13 && p.dialogs.length == 1, [uploads, p.dialogs]);
  check("source is shown", p.dialogs.length && p.dialogs[0].includes(`${web}/fw.zip`), p.dialogs);
  check("result is shown", (await p.innerText("#update_status")) == "Update applied");
  check("no errors", p.errors.length == 0, p.errors);
  await p.context().close();

  p = await open(ota, false);
  await until(() => p.url() == `${dev}/`);
  await wait(1500);
  check("nothing is installed if cancelled", uploads.length == 0 && p.dialogs.length == 1 && p.url() == `${dev}/`, [uploads, p.url()]);
  await p.context().close();

  p = await open(`${web}/`, false);
  await until(() => p.dialogs.length);
  await wait(1000);
  check("another web site cannot install firmware by itself", uploads.length == 0 && p.dialogs.length == 1, uploads);
  await p.context().close();

  p = await open(`${web}/frame`, true);
  await wait(3000);
  check("not possible inside of another web site", uploads.length == 0 && p.dialogs.length == 0, uploads);
  await p.context().close();

  for (let url of ["", "?url=", "?url=javascript:alert(1)", "?url=file:///x.zip"]) {
    p = await open(`${dev}/ota${url}`, true);
    await until(() => p.url() == `${dev}/`);
    check(`/ota${url} shows the normal page`, uploads.length == 0 && p.dialogs.length == 0 && p.url() == `${dev}/`, p.url());
    await p.context().close();
  }

  failsafe = true;
  p = await open(ota, true);
  await until(() => uploads.length);
  check("works in failsafe mode", uploads.length == 1, uploads);
  await p.context().close();
  failsafe = false;

  password = true;
  p = await open(ota, true);
  await p.waitForSelector("#auth_pass", {state: "visible"});
  await wait(1500);
  check("password is needed first", uploads.length == 0 && p.dialogs.length == 0, [uploads, p.dialogs]);
  await p.fill("#auth_pass", "secret");
  await p.press("#auth_pass", "Enter");
  await until(() => uploads.length > 1);
  await wait(500);
  check("installs after log in", uploads.length == 2 && uploads[0] == 401 && uploads[1] > 13 && p.dialogs.length == 1, [uploads, p.dialogs]);
  await p.context().close();

  // Not logged in any more, used to repeat the upload forever.
  p = await open(`${dev}/`, true);
  await p.waitForSelector("#auth_pass", {state: "visible"});
  await p.evaluate(() => {
    uploadFW(new Blob(["PK"]));
  });
  await wait(1500);
  check("upload without log in is not repeated", uploads.length == 1, uploads.length);
  await p.context().close();
  password = false;

  p = await open(`${dev}/`, true);
  await until(() => polls.length > 2);
  polls = [];
  await wait(11000);
  check("few requests if nothing happens", polls.length >= 2 && polls.length <= 3, polls.length);
  await p.click("header", {position: {x: 2, y: 2}});
  polls = [];
  await wait(5000);
  check("every second after an action", polls.length >= 4, polls.length);
  await wait(6500);
  components = [{
    id: 1, type: 5, name: "Garage", cur_state: 2, cur_state_str: "opening", move_time: 15, pulse_time_ms: 500,
    close_sensor_mode: 0, open_sensor_mode: 2, out_mode: 0,
  }];
  polls = [];
  await until(() => polls.length);
  await wait(500);
  polls = [];
  await wait(5000);
  check("every second while the door is moving", polls.length >= 4, polls.length);
  components[0].cur_state = 0;
  await wait(1500);
  polls = [];
  await wait(5500);
  check("few requests again when it is open", polls.length <= 2, polls.length);
  check("no errors", p.errors.length == 0, p.errors);
  await p.context().close();

  // Every setting has to get to the device and back.
  more = {wc_avail: true, gdo_avail: true, wifi_en: true, wifi_ap_en: false, wifi_pass: "***", auth_en: false, hap_running: true, hap_paired: true,
    hap_ip_conns_active: 1, hap_ip_conns_max: 8, hap_ip_conns_limit: 16, hap_ip_conns_pending: 0, allowed_hosts: "",
    wifi1_en: false, wifi1_ssid: "", wifi_ip: "", wifi_conn_ip: "192.168.1.5", mac_address: "A1B2C3", sys_temp: 45, overheat_on: false};
  components = all();
  p = await open(`${dev}/`, true);
  await p.waitForSelector(".tile");
  check("tile for every component", (await p.$$(".tile")).length == components.length - 1);
  await p.click("#tab_devices");
  await p.waitForSelector("#p-devices");
  check("settings for every component", (await p.$$("#p-devices section")).length == components.length + 1);
  // Those that depend on another one appear only later.
  let done = {}, count = 0;
  for (let round = 0; round < 2; round++) {
    for (let key; (key = await p.evaluate((done) => {
           document.querySelectorAll("details").forEach((d) => d.open = true);
           let e = [...document.querySelectorAll("[data-k]")].find((e) => !done.includes(e.dataset.k));
           return e && e.dataset.k;
         }, Object.keys(done)));) {
      done[key] = true;
      // Type of inputs and mode of the device are tested below, others would be gone.
      if (/\.(type|sys_mode)$/.test(key) || key == "g.name") continue;
      await p.evaluate(([key, round]) => {
        let e = document.querySelector(`[data-k="${key}"]`);
        if (e.type == "checkbox") return e.click();
        if (e.nodeName == "SELECT") {
          // Most depends on the first options.
          let o = [...e.options].map((o) => o.value).filter((v) => v != e.value);
          e.value = (/display_type|in_mode|svc_type/.test(key) && !round ? e.value : o[o.length - 1]);
        } else if (e.type == "number") {
          e.value = Number(e.value) + (/slat_step/.test(key) ? 5 : 1);
        } else {
          e.value = "New \u00fc <b>\"&";
        }
        e.dispatchEvent(new Event("input", {bubbles: true}));
      }, [key, round]);
    }
    let expected = await p.evaluate(() => {
      validate();
      draw();
      return Object.fromEntries(Object.keys(edits).map((k) => [k, edits[k]]));
    });
    check("no error messages", !await p.$(".err"), await p.$$eval(".err", (e) => e.map((e) => e.parentNode.innerText)));
    count += Object.keys(expected).length;
    if (!round) {
      check("changes are counted", (await p.innerText("#save_count")) == `${Object.keys(expected).length} changes`);
      missing = 2;
    }
    calls = [];
    await p.click("#save_btn");
    await p.waitForSelector("#save_bar", {state: "hidden", timeout: 20000});
    await wait(1500);
    let got = await p.evaluate((expected) => Object.keys(expected).filter((k) => {
      let f = fields[k];
      return f && String(deviceValue(k, f.scale)) != String(expected[k]);
    }), expected);
    check(`${Object.keys(expected).length} settings arrive`, got.length == 0 && unknown.length == 0, [got, unknown]);
    done = {};
  }
  check("many settings have been tested", count > 150, count);
  check("each component once", new Set(calls.map((c) => JSON.stringify(c))).size == calls.length);
  check("names are shown as text", await p.evaluate(() => !document.querySelector("h3 b")));
  await p.selectOption("[data-k='6-9.type']", "10");
  await p.selectOption("[data-k='g.sys_mode']", "2");
  await p.fill("[data-k='g.name']", "not allowed!");
  await p.click("#save_btn");
  check("wrong name is not sent", await p.isVisible(".err") && await p.evaluate(() => document.activeElement.dataset.k == "g.name"));
  await p.fill("[data-k='g.name']", "new-name");
  calls = [];
  await p.press("[data-k='g.name']", "Enter");
  await p.waitForSelector("#save_bar", {state: "hidden", timeout: 20000});
  check("type, mode and name", JSON.stringify(calls) == JSON.stringify([
    ["Shelly.SetConfig", {id: 9, type: 6, config: {type: 10}}],
    ["Shelly.SetConfig", {config: {name: "new-name", sys_mode: 2}}],
  ]), calls);
  for (let [key, value] of [["4-1.slat_open_time_ms", "31"], ["0-1.auto_off_delay", ""], ["5-1.move_time", "9"],
    ["5-1.sensor_delay_ms", "5.1"], ["5-1.settle_time_ms", "11"]]) {
    let e = await p.$(`[data-k='${key}']`);
    if (!e) {
      components = all();
      components[0].auto_off = true;
      await p.waitForSelector(`[data-k='${key}']`, {timeout: 10000});
    }
    await p.fill(`[data-k='${key}']`, value);
    calls = [];
    await p.click("#save_btn");
    await wait(100);
    check(`${key} is checked`, calls.length == 0 && await p.isVisible(".err"));
    await p.click("#discard_btn");
  }
  check("discarded", !await p.isVisible("#save_bar") && !await p.$(".err"));
  fail = "invalid something";
  await p.fill("[data-k='0-1.name']", "Other");
  await p.click("#save_btn");
  await until(() => calls.length);
  await wait(500);
  check("error of the device is shown, change is kept", (await p.innerText("#toast")).includes(fail) && await p.isVisible("#save_bar"));
  fail = null;
  await wait(6000);
  check("change is kept while info is updated", (await p.inputValue("[data-k='0-1.name']")) == "Other");
  await p.click("#discard_btn");
  // Values that have been set in another way do not get into the way.
  components = all();
  components[15].transition_time = 20000;
  await wait(1500);
  await p.fill("[data-k='11-1.name']", "Other");
  await p.click("#save_btn");
  await p.waitForSelector("#save_bar", {state: "hidden", timeout: 20000});
  check("value out of range is kept if not changed", components[15].transition_time == 20000 && components[15].name == "Other", components[15]);
  check("no errors", p.errors.length == 0, p.errors);

  // Control.
  components = all();
  await p.click("#tab_control");
  await wait(1500);
  let state = async (what, action, want) => {
    calls = [];
    await action();
    await until(() => calls.length);
    let c = calls[0];
    check(what, calls.length == 1 && c[0] == "Shelly.SetState" && JSON.stringify([c[1].type, c[1].id, c[1].state]) == JSON.stringify(want), calls);
    await wait(200);
  };
  await state("switch", () => p.click("#switch-0-1"), [0, 1, {state: true}]);
  check("shown at once", (await p.getAttribute("#switch-0-1", "aria-pressed")) == "true");
  await state("garage door", () => p.click("#door-5-1"), [5, 1, {toggle: true}]);
  await state("open cover", () => p.click("#open-4-1"), [4, 1, {tgt_pos: 100}]);
  await state("close cover", () => p.click("#close-4-1"), [4, 1, {tgt_pos: 0}]);
  components[4].state = 21;
  components[4].tgt_pos = 0;
  await p.waitForSelector("#stop-4-1:enabled");
  await state("stop cover", () => p.click("#stop-4-1"), [4, 1, {tgt_pos: -1}]);
  components[4].state = 0;
  let slide = (id, v) => p.evaluate(([id, v]) => {
    let e = document.getElementById(id);
    e.value = v;
    for (let ev of ["input", "change"]) e.dispatchEvent(new Event(ev, {bubbles: true}));
  }, [id, v]);
  await state("position", () => slide("r-4-1-tgt_pos", 70), [4, 1, {tgt_pos: 70}]);
  await state("slats", () => slide("r-4-1-tgt_slat", 25), [4, 1, {tgt_slat: 25}]);
  await state("light", () => p.click("#switch-11-3 + i", {force: true}), [11, 3, {state: false}]);
  await state("brightness turns on", () => slide("r-11-3-brightness", 30), [11, 3, {state: true, brightness: 30}]);
  await state("colour", () => p.click("#t-11-3 [aria-label=Blue]"), [11, 3, {state: true, hue: 205, saturation: 100}]);
  await state("colour temperature", () => slide("r-11-2-color_temperature", 300), [11, 2, {state: true, color_temperature: 300}]);
  components[0].state = true;
  await wait(4500);
  check("state of the device is shown", (await p.innerText("#t-0-1 .state")) == "On" && (await p.inputValue("#r-4-1-tgt_pos")) == "0");
  // A slider that ends up where it was.
  let box = await (await p.$("#r-11-1-brightness")).boundingBox();
  await p.mouse.move(box.x + box.width * 0.6, box.y + box.height / 2);
  await p.mouse.down();
  await p.mouse.move(box.x + box.width * 0.8, box.y + box.height / 2);
  await p.mouse.up();
  components[15].brightness = 10;
  await wait(4500);
  check("slider follows the device again", (await p.inputValue("#r-11-1-brightness")) == "10");
  fail = "failed";
  calls = [];
  await p.click("#switch-1-2");
  await wait(500);
  check("failure is shown", (await p.getAttribute("#switch-1-2", "aria-pressed")) == "false" && (await p.innerText("#toast")) == "failed");
  fail = null;
  components[4].cal_done = false;
  await p.waitForSelector("#t-4-1 [data-go]");
  await p.click("#t-4-1 [data-go]");
  await state("calibrate", () => p.click("#cal-4-1"), [4, 1, {state: 10}]);
  check("confirmed", p.dialogs.pop().includes("Calibrate"));

  // HomeKit.
  let call = async (what, action, want) => {
    calls = [];
    await action();
    await until(() => calls.length);
    await wait(300);
    check(what, JSON.stringify(calls) == JSON.stringify(want), calls);
  };
  await p.click("#nav_homekit");
  await call("remove pairing", () => p.click("#f-unpair"), [["HAP.Reset", {reset_server: true, reset_code: true}]]);
  check("asks before", p.dialogs.pop().includes("pairing"));
  more.hap_paired = false;
  await p.waitForSelector("#f-code");
  let seed = sha256(`${realm}home`.replace(/[^a-z0-9]/gi, "")), code = "";
  for (let i = 0; i < 8; i++) code += seed.charCodeAt(i) % 10 + (i == 2 || i == 4 ? "-" : "");
  await p.click("#f-code");
  await p.waitForSelector("#qrcode svg");
  check("setup code is the same as before", (await p.innerText("#setup_code")) == code && calls.pop()[1].code == code);
  await p.waitForSelector("#p-homekit");
  await wait(2500);
  check("QR code stays", !!await p.$("#qrcode svg"));
  await p.click("details summary");
  await p.selectOption("[data-k='g.hap_max_sessions']", "4");
  await call("number of connections", async () => {
    await p.click("#save_btn");
    await until(() => calls.length > 1);
  }, [["Shelly.SetConfig", {config: {hap_max_sessions: 4}}], ["Sys.Reboot", {delay_ms: 500}]]);
  await p.waitForSelector("#save_bar", {state: "hidden"});

  // WiFi.
  const sta = {ip: "", netmask: "", gw: "", nameserver: "", ntp_server: ""};
  await p.click("#nav_network");
  await p.waitForSelector("[data-k='g.wifi1_ssid']");
  check("only the name is asked if there is no network", !await p.$("[data-k='g.wifi1_pass']"));
  await p.fill("[data-k='g.wifi1_ssid']", "second");
  await p.waitForSelector("[data-k='g.wifi1_pass']");
  for (let s of await p.$$("#p-network summary")) await s.click();
  const holder = (k) => p.getAttribute(`[data-k='g.${k}']`, "placeholder");
  check("servers from DHCP", (await holder("wifi_nameserver")).includes("or 9.9.9.9") && (await holder("wifi_ntp")).includes("pool.ntp.org"));
  await p.fill("[data-k='g.wifi1_pass']", "password2");
  await p.evaluate(() => document.querySelector("[data-k='g.wifi_ip_en']").click());
  await p.fill("[data-k='g.wifi_ip']", "192.168.1.5");
  check("servers with a fixed address", await holder("wifi_nameserver") == "9.9.9.9" && await holder("wifi_ntp") == "pool.ntp.org");
  check("other network is not affected", (await holder("wifi1_nameserver")).includes("From the router"));
  await p.fill("[data-k='g.wifi1_ntp']", "bad server");
  await p.click("#save_btn");
  check("addresses are checked", await p.isVisible(".err") && sent.length == 0);
  await p.fill("[data-k='g.wifi_netmask']", "255.255.255.0");
  await p.click("#save_btn");
  check("time server is checked", (await p.innerText(".err")).includes("name or an IP address") && sent.length == 0);
  await p.fill("[data-k='g.wifi1_ntp']", "ntp.example.com");
  await call("WiFi settings", () => p.click("#save_btn"), [["Shelly.SetWifiConfig", {
    ap: {enable: false}, sta_ps_mode: 1,
    sta: {enable: true, ssid: "home", ...sta, ip: "192.168.1.5", netmask: "255.255.255.0"},
    sta1: {enable: true, ssid: "second", ...sta, ntp_server: "ntp.example.com", pass: "password2"},
  }]]);
  await p.waitForSelector("#save_bar", {state: "hidden"});
  more.wifi_ap_def_pass = true;
  more.wifi_ap_pass = "**************";
  await p.click("#tab_control");
  await p.click(".note [data-go=network]");
  check("hint opens settings of the hotspot", (await p.getAttribute("#f-g-wifi_ap_pass", "placeholder")).includes("shelly-homekit"));
  sent = [];
  for (let bad of ["short", "shelly-homekit"]) {
    await p.fill("#f-g-wifi_ap_pass", bad);
    await p.click("#save_btn");
    check(`"${bad}" is refused`, await p.isVisible(".err") && sent.length == 0);
  }
  await p.fill("#f-g-wifi_ap_pass", "my own password");
  await p.click("#save_btn");
  await until(() => sent.length);
  check("new password is sent, others are not", sent.length == 1 && sent[0].ap.pass == "my own password" && !("pass" in sent[0].sta), sent);
  more.wifi_ap_def_pass = false;
  await p.waitForSelector("#save_bar", {state: "hidden"});
  await p.click("#tab_control");
  await p.waitForSelector(".note [data-go=network]", {state: "detached"});

  // Security.
  await p.click(".note [data-go=security]");
  await p.fill("[data-k='g.allowed_hosts']", "https://Dash.example.com:8443/x, *.home.example.com");
  await call("allowed hosts", () => p.click("#save_btn"), [["Shelly.SetConfig", {config: {allowed_hosts: "dash.example.com,*.home.example.com"}}]]);
  await p.waitForSelector("#save_bar", {state: "hidden"});
  await p.fill("[data-k='g.pass_new']", "secret88");
  await p.fill("[data-k='g.pass_new2']", "secret89");
  calls = [];
  await p.click("#save_btn");
  check("passwords have to be the same", await p.isVisible(".err") && calls.length == 0);
  await p.fill("[data-k='g.pass_new2']", "secret88");
  await call("password", () => p.click("#save_btn"), [["Shelly.SetAuth", {user: "admin", realm, ha1: sha256(`admin:${realm}:secret88`)}]]);
  Object.assign(more, {time: 1700000000, wifi_conn_auth: 7, wifi_conn_gw: "192.168.1.1", wifi_conn_dns: "9.9.9.9", wifi_conn_ntp: "pool.ntp.org"});
  await p.goto(`${dev}/#network`);
  await p.waitForFunction(() => /WPA2\/WPA3/.test((document.querySelector("#wifi_conn_auth") || {}).textContent));
  check("details of the connection", await p.textContent("#wifi_conn_dns") == "9.9.9.9" && await p.textContent("#wifi_conn_ntp") == "pool.ntp.org");
  check("no roaming settings if the device has none", !await p.$("[data-k='g.wifi_roam_thr']"));
  more.wifi_roam_thr = -80;
  await p.waitForSelector("[data-k='g.wifi_roam_thr']");
  check("802.11k/v/r is only shown if supported", !await p.$("[data-k='g.wifi_11k']"));
  Object.assign(more, {wifi_11k: false, wifi_11v: false, wifi_11r: false});
  await p.waitForSelector("[data-k='g.wifi_11k']", {state: "attached"});
  await shot(p, "network");
  await p.selectOption("[data-k='g.wifi_roam_thr']", "-70");
  await p.evaluate(() => document.querySelector("[data-k='g.wifi_11v']").click());
  sent = [];
  await p.click("#save_btn");
  await until(() => sent.length);
  check("roaming", sent[0].sta_roam_rssi_thr === -70 && sent[0].sta_11v === true && sent[0].sta_11k === false && sent[0].sta_11r === false, sent);
  await p.waitForSelector("#save_bar", {state: "hidden"});
  await p.goto(`${dev}/#system`);
  await p.waitForSelector("#time");
  check("time", (await p.textContent("#time")).includes("2023"));
  more.auth_en = true;
  await p.goto(`${dev}/#security`);
  await p.waitForSelector("[data-k='g.pass_old']", {timeout: 10000});
  await p.fill("[data-k='g.pass_new']", "secret99");
  await p.fill("[data-k='g.pass_new2']", "secret99");
  calls = [];
  await p.fill("[data-k='g.pass_old']", "wrong");
  await p.click("#save_btn");
  check("old password is checked", await p.isVisible(".err") && calls.length == 0);
  await p.click("#discard_btn");
  await p.fill("[data-k='g.pass_old']", "secret88");
  await p.click("#p-security summary");
  await call("remove password", () => p.click("#f-nopass"), [["Shelly.SetAuth", {user: "admin", realm, ha1: ""}]]);
  more.auth_en = false;

  // System.
  await p.click("#nav_system");
  await call("restart", () => p.click("#f-reboot"), [["Sys.Reboot", {delay_ms: 500}]]);
  await call("reset", () => p.click("#f-reset"), [["Shelly.WipeDevice", {}]]);
  p.dialogs.length = 0;
  p.accept = false;
  calls = [];
  for (let id of ["#f-reboot", "#f-reset"]) {
    await p.click(id);
    await wait(300);
  }
  check("nothing happens if cancelled", calls.length == 0 && p.dialogs.length == 2, [calls, p.dialogs]);
  online = false;
  p.sockets[p.sockets.length - 1].close();
  await p.waitForSelector(".note.bad");
  online = true;
  await p.waitForSelector(".note.bad", {state: "detached", timeout: 10000});
  check("connects again", true);
  more.ota_progress = 40;
  more.ota_version = "9.9.9";
  await p.waitForSelector(".bar", {timeout: 10000});
  check("update started elsewhere is shown", (await p.innerText("#update_status")) == "Installing 9.9.9: 40%" && !await p.isVisible("#tabs"));
  more.ota_progress = -1;
  await p.waitForSelector(".bar", {state: "detached", timeout: 10000});
  check("no errors", p.errors.length == 0, p.errors);
  await p.context().close();

  // Update.
  more.wifi_conn_rssi = -50;
  updates = [["^2\\.", {version: "2.19.0", rel_notes: "https://example.com/notes", urls: {Shelly1: `${web}/fw.zip`}}]];
  p = await open(`${dev}/`, true);
  await p.click(".note [data-go=system]");
  check("version is offered", (await p.innerText("#p-system")).includes("Version 2.19.0 is available"));
  await p.click("#update_btn");
  await until(() => uploads.length);
  await wait(500);
  check("update is installed", uploads.length == 1 && (await p.innerText("#update_status")) == "Update applied", uploads);
  await p.context().close();
  updates[0][1].version = "2.18.1";
  p = await open(`${dev}/#system`, true);
  await p.waitForSelector("#update_btn");
  await p.click("#update_btn");
  await p.waitForSelector("text=Up to date");
  check("nothing newer", !await p.$("text=is available"));
  online = false;
  await p.click("#update_btn");
  await p.waitForSelector("#update_status a");
  check("failed check", (await p.innerText("#update_status")).startsWith("Failed"));
  online = true;
  await p.click("#p-system summary");
  let chooser = p.waitForEvent("filechooser");
  await p.click("#fw_file_btn");
  await (await chooser).setFiles({name: "fw.zip", mimeType: "application/zip", buffer: Buffer.from("PK\x03\x04 file")});
  await until(() => uploads.length);
  check("file is installed", uploads.length == 1 && p.dialogs.pop().includes("fw.zip"), uploads);
  await p.context().close();
  // Previous version.
  const rel = (tag_name, more) => ({tag_name, draft: false, prerelease: false, ...more});
  async function previous(what, last, list, expected, files = /./) {
    more.fw_prev = last;
    releases = list;
    p = await open(`${dev}/`, true);
    let asked = [];
    await p.route(/githubusercontent.*\.zip/, (r) => {
      asked.push(`${r.request().method()} ${r.request().url().split("/updates/")[1]}`);
      return files.test(r.request().url()) ? r.fulfill({body: "PK\x03\x04 previous"}) : r.fulfill({status: 404});
    });
    await p.goto(`${dev}/#system`);
    if (expected) await p.waitForSelector("#previous_btn");
    else await wait(1000);
    let btn = await p.$("#previous_btn"), text = btn ? await btn.innerText() : "";
    check(`previous version: ${what}`, text == (expected ? `Go back to ${expected}` : ""), text);
    return asked;
  }
  let all4 = [rel("2.19.0"), rel("2.18.1"), rel("2.18.0"), rel("2.18.1-beta1", {prerelease: true}), rel("2.17.0")];
  let asked = await previous("the one that was installed", "2.17.0", all4, "2.17.0");
  await shot(p, "previous");
  p.accept = false;
  await p.click("#previous_btn");
  await wait(500);
  check("not installed if cancelled", uploads.length == 0 && p.dialogs.length == 1, p.dialogs);
  p.accept = true;
  await p.click("#previous_btn");
  await until(() => uploads.length);
  let zip = "2.17.0/shelly-homekit-Shelly1.zip";
  check("previous version is installed", uploads.length == 1 && JSON.stringify(asked) == JSON.stringify([`HEAD ${zip}`, `GET ${zip}`]), asked);
  await p.context().close();
  for (let args of [
         ["has not been released", "2.16.1", all4, ""],
         ["not known, last release before", "", all4, "2.18.0"],
         ["not known by older firmware", undefined, all4, "2.18.0"],
         ["a newer one was installed", "2.19.0", all4, "2.18.0"],
         ["no older release", "", [rel("2.18.1")], ""],
         ["no file for it", "2.18.0", all4, "", /none/],
         ["not a version", "<img src=x>", all4, "2.18.0"],
         ["unexpected answer", "2.18.0", {message: "rate limit"}, ""],
       ]) {
    await previous(...args);
    check("no errors", p.errors.length == 0, p.errors);
    await p.context().close();
  }
  delete more.fw_prev;
  releases = [];
  // Stock firmware.
  p = await open(`${dev}/#system`, true);
  await p.route(/api\.shelly\.cloud/, (r) => r.fulfill({json: {data: {"SHSW-1": {url: `${web}/fw.zip`}}}}));
  await p.route(/rojer\.me/, (r) => r.fulfill({body: "PK\x03\x04 mirror"}));
  await p.click("#p-system summary");
  await p.click("#f-stock");
  await p.waitForSelector("text=Cannot connect to Shelly");
  check("unexpected address is not used", uploads.length == 0);
  await p.click("#f-mirror");
  await until(() => uploads.length);
  check("stock firmware from the mirror", uploads.length == 1);
  check("no errors", p.errors.length == 0, p.errors);
  await p.context().close();

  // New device.
  more = {wifi_ssid: "", wifi1_ssid: "", wifi_conn_rssi: 0, wifi_ap_ssid: realm, wifi_ap_def_pass: true, wifi_ap_en: false, wifi_sta_ps_mode: 1};
  components = all().slice(0, 1);
  p = await open(`${dev}/`, true, {viewport: {width: 360, height: 700}});
  await p.waitForSelector("#setup_btn");
  await shot(p, "setup");
  calls = [];
  await p.click("#setup_btn");
  check("network is needed", await p.isVisible(".err") && calls.length == 0);
  await p.fill("[data-k='g.wifi_ssid']", "home");
  await p.fill("[data-k='g.wifi_pass']", "wifi password");
  await p.fill("[data-k='g.pass_new']", "my password");
  await p.fill("[data-k='g.name']", "hall");
  await p.click("#setup_btn");
  await p.waitForSelector("#setup_done", {timeout: 10000});
  check("new device is set up", JSON.stringify(calls) == JSON.stringify([
    ["Shelly.SetConfig", {config: {name: "hall"}}],
    ["Shelly.SetAuth", {user: "admin", realm, ha1: sha256(`admin:${realm}:my password`)}],
    ["Shelly.SetWifiConfig", {
      ap: {enable: false, pass: "my password"}, sta_ps_mode: 1,
      sta: {enable: true, ssid: "home", ...sta, pass: "wifi password"}, sta1: {enable: false, ssid: "", ...sta},
    }],
  ]), calls);
  check("new address is shown", (await p.innerText("#setup_done")).includes("http://hall.local"));
  check("no errors", p.errors.length == 0, p.errors);
  await p.context().close();
  p = await open(`${dev}/`, true);
  await p.click("#setup_skip_btn");
  check("can be skipped", await p.isVisible(".tile"));
  await p.context().close();

  // Sensors of a garage door.
  more = {gdo_avail: true, sys_mode: 2};
  components = [{...all()[5], in_close: 1, in_open: 1}];
  p = await open(`${dev}/#devices`, true);
  await p.click("#p-devices details[data-d='5-1'] summary");
  const isDoor = async () => [await p.innerText("[id='5-1-is-closed']"), await p.$("[id='5-1-is-open']") ? await p.innerText("[id='5-1-is-open']") : ""].join();
  check("closed, no other sensor", await isDoor() == "Yes,", await isDoor());
  await p.selectOption("[data-k='5-1.open_sensor_mode']", "1");
  check("other sensor is shown before saving", await isDoor() == "Yes,No", await isDoor());
  check("colours of the sensors", await p.$("[id='5-1-is-closed'].yes") && await p.$("[id='5-1-is-open'].no"));
  await shot(p, "sensors");
  check("the other type is recommended", (await p.innerText("[id='5-1-is-open-h']")).includes("choose “Normally closed (NC)”"));
  components[0].in_close = 0;
  let changedAt = Date.now();
  await p.waitForFunction(() => document.getElementById("5-1-is-closed").textContent == "No");
  check("sensors are live", Date.now() - changedAt < 2500, Date.now() - changedAt);
  await p.selectOption("[data-k='5-1.close_sensor_mode']", "1");
  check("type of the sensor is changed", await isDoor() == "Yes,No", await isDoor());
  await p.evaluate(() => document.querySelector("[data-k='5-1.sensor_swap']").click());
  check("sensors are swapped", await isDoor() == "No,Yes", await isDoor());
  delete components[0].in_close;
  delete components[0].in_open;
  await p.waitForFunction(() => !document.getElementById("5-1-is-closed"));
  check("no errors", p.errors.length == 0, p.errors);
  await p.context().close();

  // Backup: garage door of one device to another one that is a switch.
  const garage = {...all()[5], name: "My <b>door", move_time: 25, close_sensor_mode: 1, open_sensor_mode: 1, close_stop: true, settle_time_ms: 2500};
  const net = {
    wifi_ssid: "garden", wifi_en: true, wifi_pass: "***", wifi1_ssid: "", wifi_ap_en: true, wifi_ap_ssid: "garage", wifi_ap_pass: "***",
    wifi_ip: "192.168.1.7", wifi_netmask: "255.255.255.0", wifi_gw: "192.168.1.1", wifi_sta_ps_mode: 1, gdo_avail: true,
  };
  more = {...net, name: "garage", sys_mode: 2, allowed_hosts: "dash.example.com", wifi_ntp: "ntp.example.com"};
  components = [garage, {...all()[3], type: 9, name: "Side door", inverted: true, in_mode: 0, idle_time: 60}];
  let ready = components;
  components = [];  // Restarts them at the moment.
  p = await open(`${dev}/#system`, true);
  let dl = p.waitForEvent("download");
  await p.click("#f-export");
  components = ready;
  dl = await dl;
  let file = fs.readFileSync(await dl.path(), "utf8"), backup = JSON.parse(file);
  check("name of the backup", /^garage-\d{4}-\d\d-\d\d\.json$/.test(dl.suggestedFilename()), dl.suggestedFilename());
  check("backup has the settings", backup.devices.components[0].config.move_time == 25 && backup.devices.components[0].config.settle_time_ms == 2500 && backup.network.wifi.sta.ip == "192.168.1.7", backup);
  check("backup has no passwords", !/\*\*\*|"pass"/.test(file), file);
  const pick = async (s) => {
    let c = p.waitForEvent("filechooser");
    await p.click("#f-import");
    await (await c).setFiles({name: "b.json", mimeType: "application/json", buffer: Buffer.from(s)});
  };
  for (let [what, bad] of [["text", "hello"], ["other file", "{}"], ["null", "null"], ["damaged", JSON.stringify({...backup, devices: {}})],
         ["newer", JSON.stringify({...backup, format_version: 2})]]) {
    await p.evaluate(() => document.querySelector("#toast").textContent = "");
    await pick(bad);
    await p.waitForFunction(() => document.querySelector("#toast").textContent);
    check(`backup is refused: ${what}`, !await p.$("#restore"), await p.innerText("#toast"));
  }
  // The same device: nothing to do.
  calls = [];
  await pick(file);
  await p.waitForSelector("#restore");
  await p.click("#restore_btn");
  await p.waitForSelector("#restore_result", {timeout: 20000});
  check("nothing is changed on the same device", calls.length == 0, calls);
  await p.context().close();

  const other = {
    ...net, name: "new", sys_mode: 0, wifi_ssid: "home", wifi_ip: "", wifi_netmask: "", wifi_gw: "", wifi_ap_en: false, allowed_hosts: "",
    wifi_ntp: "",
  };
  modes = {2: [{...all()[5]}, {id: 1, type: 6, inverted: false, name: "Input", in_mode: 0, idle_time: 60}]};
  more = {...other};
  components = [all()[0]];
  p = await open(`${dev}/#system`, true);
  await pick(file);
  await p.waitForSelector("#restore");
  await shot(p, "restore");
  check("only devices are selected", await p.isChecked("#rs_devices") && !await p.isChecked("#rs_network") && !await p.isChecked("#rs_hosts"));
  check("names from the file are only text", !await p.$("#restore small b"));
  calls = [];
  await p.click("#restore_btn");
  await p.waitForSelector("#restore_result", {timeout: 30000});
  const same = (a, b) => Object.keys(b).every((k) => a[k] === b[k]);
  check("everything is restored", (await p.innerText("#restore_result")).trim() == "Settings have been restored.", await p.innerText("#restore_result"));
  check("garage door is the same", more.sys_mode == 2 && same(components[0], backup.devices.components[0].config), components[0]);
  check("input is the same", components[1].type == 9 && same(components[1], backup.devices.components[1].config), components[1]);
  check("name is the same", more.name == "garage");
  check("network and allowed hosts are kept", !calls.some((c) => c[0] != "Shelly.SetConfig") && !more.allowed_hosts && !more.wifi_ntp, calls);

  // Network needs the password.
  calls = [];
  await pick(file);
  await p.waitForSelector("#restore");
  await p.evaluate(() => ["devices", "network", "hosts"].forEach((n) => document.querySelector(`#rs_${n}`).click()));
  await p.click("#restore_btn");
  check("password is needed", (await p.innerText("#restore .err")).includes("garden") && !calls.length, calls);
  await shot(p, "restore-network");
  await p.fill("#rs_wifi_pass", "garden password");
  await p.click("#restore_btn");
  await p.waitForSelector("#restore_result", {timeout: 20000});
  check("network and allowed hosts are restored", JSON.stringify(calls) == JSON.stringify([
    ["Shelly.SetConfig", {config: {allowed_hosts: "dash.example.com"}}],
    ["Shelly.SetWifiConfig", {
      ap: {enable: true}, sta_ps_mode: 1,
      sta: {enable: true, ssid: "garden", ip: "192.168.1.7", netmask: "255.255.255.0", gw: "192.168.1.1", nameserver: "", ntp_server: "ntp.example.com", pass: "garden password"},
      sta1: {enable: false, ssid: "", ip: "", netmask: "", gw: "", nameserver: "", ntp_server: "", pass: ""},
    }],
  ]), calls);
  // Version 2.21.0 had one time server for both networks.
  let old = JSON.parse(file);
  old.network.ntp_server = "old.example.com";
  delete old.network.wifi.sta.ntp_server;
  delete old.network.wifi.sta1.ntp_server;
  calls = [];
  await pick(JSON.stringify(old));
  await p.waitForSelector("#restore");
  await p.evaluate(() => ["devices", "network"].forEach((n) => document.querySelector(`#rs_${n}`).click()));
  if (await p.$("#rs_wifi_pass")) await p.fill("#rs_wifi_pass", "garden password");
  await p.click("#restore_btn");
  await p.waitForSelector("#restore_result", {timeout: 20000});
  check("time server of an older backup", calls.length == 1 && ["sta", "sta1"].every((n) => calls[0][1][n].ntp_server == "old.example.com"), calls);
  check("no errors", p.errors.length == 0, p.errors);
  await p.context().close();

  // Less is there, or it cannot be used that way.
  modes = {2: [{...all()[5], open_sensor_mode: -1, out_mode: -1}]};
  more = {...other};
  components = [all()[0]];
  p = await open(`${dev}/#system`, true);
  await pick(file);
  await p.waitForSelector("#restore");
  await p.click("#restore_btn");
  await p.waitForSelector("#restore_result", {timeout: 30000});
  let left = await p.innerText("#restore_result");
  check("what is missing is listed", left.includes("Side door (input 1): not available") && !left.includes("My"), left);
  check("settings that do not exist are left out", components[0].open_sensor_mode == -1 && components[0].move_time == 25, components[0]);
  await p.context().close();
  more = {...other, gdo_avail: false};
  components = [all()[0]];
  p = await open(`${dev}/#system`, true);
  await pick(file);
  await p.waitForSelector("#restore");
  check("other kind of device", await p.isDisabled("#rs_devices") && (await p.innerText("#restore")).includes("Not possible"));
  await p.click("#restore_btn");
  check("nothing is selected", (await p.innerText("#restore .err")).includes("Nothing"));
  await p.click("#restore_cancel_btn");
  check("cancelled", !await p.$("#restore"));
  check("no errors", p.errors.length == 0, p.errors);
  await p.context().close();
  modes = {};

  // Older or simpler devices tell less.
  more = {wifi_ap_ssid: undefined, wifi_sta_ps_mode: undefined, name: "<img src=x onerror=alert(1)>"};
  components = [];
  p = await open(`${dev}/`, true);
  for (let id of ["devices", "homekit", "network", "security", "system", "log"]) {
    await p.goto(`${dev}/#${id}`);
    await p.waitForSelector(`#p-${id}`);
  }
  check("no errors with little information", p.errors.length == 0, p.errors);
  await p.context().close();
  failsafe = true;
  p = await open(`${dev}/`, true);
  await p.waitForSelector("#fw_file_btn", {state: "visible"});
  check("firmware can be installed in failsafe mode", !await p.isVisible("#tabs"));
  await p.context().close();
  failsafe = false;

  // Log.
  more = {wifi_conn_rssi: -50};
  components = all();
  p = await open(`${dev}/`, true, {viewport: {width: 1280, height: 800}});
  await p.click("#tab_devices");
  check("log is not read before it is needed", logs.length == 0);
  await p.click("#nav_log");
  const log = () => p.innerText("#log");
  const has = async (text) => {
    for (let i = 0; i < 60 && !(await log()).includes(text); i++) await wait(100);
    return (await log()).includes(text);
  };
  const atEnd = () => p.evaluate(() => {
    let e = document.getElementById("log");
    return e.scrollHeight > e.clientHeight && e.scrollTop + e.clientHeight > e.scrollHeight - 5;
  });
  check("log starts at once", await has("App: Shelly1") && (await p.innerText("#log_status")) == "Live");
  logs[0].write("1 mg_rpc.c:290 Shelly.GetInfoExt via WS_in 10.0.0.2:1\r\n2 a.cpp:1 par");
  await wait(300);
  logs[0].write("tial <b>line</b>\r\n" + Array.from({length: 100}, (x, i) => `${i} test.cpp:1 line\r\n`).join(""));
  check("log continues", await has("2 a.cpp:1 partial <b>line</b>\n0 test.cpp:1 line") && await has("99 test.cpp:1 line"));
  check("own requests are not shown", !(await log()).includes("GetInfoExt"));
  check("follows", await atEnd());
  check("can be copied", await p.isEnabled("#log_copy_btn"));
  await shot(p, "log");
  await p.click("label[for=log_follow]");
  await p.evaluate(() => document.getElementById("log").scrollTop = 0);
  logs[0].write("100 test.cpp:1 line\r\n");
  check("continues without following", await has("100 test.cpp:1 line") && (await p.evaluate(() => document.getElementById("log").scrollTop)) == 0);
  await wait(1500);
  check("follow stays off", !await p.isChecked("#log_follow"));
  await p.click("label[for=log_follow]");
  check("follows again", await atEnd());
  await p.click("#tab_control");
  logs[0].write("101 while elsewhere\r\n");
  await wait(300);
  await p.goto(`${dev}/#log`);
  check("continues on other pages", await has("101 while elsewhere") && logs.length == 1 && await atEnd());
  await p.evaluate(() => {
    let e = document.body.appendChild(document.createElement("textarea"));
    e.id = "paste";
  });
  await p.click("#log_copy_btn");
  await p.waitForSelector("text=Log copied");
  await p.focus("#paste");
  await p.keyboard.press("Control+V");
  let copied = await p.inputValue("#paste");
  check("everything is copied", copied.startsWith("App: Shelly1\n") && copied.endsWith("101 while elsewhere\n") && copied == await p.evaluate(() => logText), copied.length);
  logs[0].destroy();
  await p.waitForFunction(() => /trying again/.test(document.getElementById("log_status").textContent));
  check("connects again", await has("--- Connected again ---"));
  await until(() => logs.length);
  logs[0].write("x".repeat(99) + "\r\n" + ("y".repeat(99) + "\r\n").repeat(6000) + "end\r\n");
  await has("end");
  let size = await p.evaluate(() => [logText.length, document.getElementById("log").textContent == logText]);
  check("size is limited", size[0] > 90000 && size[0] <= 500000 && size[1], size);
  await p.evaluate(() => uploadFW(new Blob(["PK"])));
  await until(() => !logs.length);
  check("not read during an update", logs.length == 0);
  check("no errors", p.errors.length == 0, p.errors);
  await p.context().close();

  // Log in.
  password = true;
  p = await open(`${dev}/`, true);
  await p.waitForSelector("#auth_pass");
  await p.fill("#auth_pass", "wrong");
  await p.click("#auth_log_in_btn");
  await p.waitForSelector("#forgot_password");
  await p.fill("#auth_pass", "secret");
  await p.click("#auth_log_in_btn");
  await p.waitForSelector("#tab_control");
  await p.reload();
  await p.waitForSelector("#tab_control");
  check("stays logged in", !await p.$("#auth_pass"));
  await p.goto(`${dev}/#log`);
  await p.waitForSelector("#log:has-text('App: Shelly1')");
  check("log with a password", logs.length == 1);
  more = {resets: {reason: "crash", crash: 2, watchdog: 1, brownout: 0, report: true}};
  await p.waitForSelector("#crash pre:has-text('PC: 0x40212345')");
  check("crash report with a password", true);
  // Browsers must not ask for the password themselves. This is not visible in p because of its routes.
  let ctx = await browser.newContext({storageState: await p.context().storageState()});
  let q = await ctx.newPage(), cdp = await ctx.newCDPSession(q), asks = [];
  cdp.on("Fetch.authRequired", (e) => {
    asks.push(e.request.url);
    let authChallengeResponse = {response: "CancelAuth"};
    cdp.send("Fetch.continueWithAuth", {requestId: e.requestId, authChallengeResponse}).catch(() => {});
  });
  cdp.on("Fetch.requestPaused", (e) => cdp.send("Fetch.continueRequest", {requestId: e.requestId}).catch(() => {}));
  await cdp.send("Fetch.enable", {handleAuthRequests: true, patterns: [{urlPattern: `${dev}/*`}]});
  await q.goto(`${dev}/`);
  uploads = [];
  let text = await q.evaluate(async () => {
    await uploadFW(new Blob(["PK"]));
    return (await fetchDevice("/debug/crash")).text();
  });
  check("requests with a password", text.includes("PC:") && uploads.length == 2 && uploads[0] == 401, [text, uploads]);
  check("browser does not ask for the password", asks.length == 0, asks);
  await ctx.close();
  await p.goto(`${dev}/#system`);
  check("restarts", (await p.textContent("#reset_reason")).includes("Crash") && (await p.textContent("#reset_num")).includes("3"));
  await p.goto(`${dev}/#security`);
  more = {auth_en: true};
  await p.click("#f-logout");
  await p.waitForSelector("#auth_pass");
  // Too many attempts: short waits are not visible, long ones are.
  lock = 1;
  await p.fill("#auth_pass", "secret");
  await p.click("#auth_log_in_btn");
  await wait(1500);
  check("waits before the next attempt", !!await p.$("#auth_pass") && !await p.$("#locked"));
  lock = 0;
  await p.waitForSelector("#tab_control");
  check("logged in after waiting", true);
  lock = 6;
  await p.reload();
  await p.waitForSelector("#locked:has-text('Try again in 0:0')");
  check("locked", await p.isDisabled("#auth_log_in_btn"));
  if (shots) await shot(p, "locked");
  lock = 0;
  await p.waitForSelector("#tab_control");
  check("logged in after the lock", true);
  check("no errors", p.errors.length == 0, p.errors);
  await p.context().close();
  password = false;

  // Layout.
  more = {wc_avail: true, gdo_avail: true, wifi_ap_def_pass: true, auth_en: false, wifi_en: true, hap_running: true, hap_ip_conns_active: 1, hap_ip_conns_max: 8, hap_ip_conns_limit: 16,
    wifi_conn_rssi: -55, wifi_conn_ip: "192.168.1.5", allowed_hosts: "", mac_address: "A1B2C3D4E5F6", host: "test.local"};
  components = all();
  components[4].man_cal = true;
  for (let [width, colorScheme] of [[320, "light"], [390, "dark"], [768, "light"], [1280, "light"], [1280, "dark"]]) {
    p = await open(`${dev}/`, true, {viewport: {width, height: 800}, colorScheme});
    await p.waitForSelector(".tile");
    for (let id of ["control", "devices", "homekit", "network", "security", "system", "log"]) {
      await p.goto(`${dev}/#${id}`);
      await wait(100);
      await p.evaluate(() => document.querySelectorAll("details").forEach((d) => d.open = true));
      if (id == "homekit") {
        await p.click("#f-code");
        await p.waitForSelector("#qrcode svg");
      }
      await wait(100);
      let wide = await p.evaluate(() => [...document.querySelectorAll("body *:not(svg *)")].filter((e) => {
        let r = e.getBoundingClientRect();
        return r.width && !e.closest(".side") && (r.right > innerWidth + 1 || r.left < -1);
      }).map((e) => e.id || e.className || e.nodeName));
      check(`${id} fits into ${width} px`, wide.length == 0, wide);
      await shot(p, `${id}-${width}-${colorScheme}`);
    }
    check("no errors", p.errors.length == 0, p.errors);
    await p.context().close();
  }
  await browser.close();
  console.log(failed ? `${failed} failed` : "All good");
  process.exit(failed ? 1 : 0);
})();
