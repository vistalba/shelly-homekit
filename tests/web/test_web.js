// Tests of the web UI in a browser with a simulated device.
// Usage: node test_web.js <index.html.gz>
const fs = require("fs"), http = require("http");
const {chromium} = require("playwright");

const page = fs.readFileSync(process.argv[2]);
const realm = "shelly1-A1B2C3";
const sha256 = (s) => require("crypto").createHash("sha256").update(s).digest("hex");
const ha1 = sha256(`admin:${realm}:secret`);

let password = false, polls = [], uploads = [], failsafe = false, sent = [];
let components = [], wifi = {};

function info() {
  if (failsafe) return {name: "test", model: "Shelly1", device_id: realm, version: "2.18.1", fw_build: "x", failsafe_mode: true};
  return {
    name: "test", model: "Shelly1", stock_fw_model: "SHSW-1", device_id: realm, version: "2.18.1", fw_build: "x",
    uptime: 1, failsafe_mode: false, auth_en: password, wifi_conn_rssi: 0, sys_mode: 0, wc_avail: false,
    gdo_avail: false, debug_en: false, components: components, ...wifi,
  };
}

function rpc(ws, msg) {
  let req = JSON.parse(msg), a = req.auth;
  let ok = !password || (a && a.response == sha256(`${ha1}:${a.nonce}:00000001:${a.cnonce}:auth:${sha256("dummy_method:dummy_uri")}`));
  if (!ok) {
    let auth = {auth_type: "digest", nonce: "77", nc: "00000001", realm: realm, algorithm: "SHA-256"};
    ws.send(JSON.stringify({id: req.id, error: {code: 401, message: JSON.stringify(auth)}}));
    return;
  }
  if (req.method.startsWith("Shelly.GetInfo")) polls.push(Date.now());
  if (req.method == "Shelly.SetWifiConfig") sent.push(req.params);
  ws.send(JSON.stringify({id: req.id, result: req.method.startsWith("Shelly.GetInfo") ? info() : {}}));
}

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

(async () => {
  await new Promise((resolve) => device.listen(0, "127.0.0.1", resolve));
  await new Promise((resolve) => site.listen(0, "127.0.0.1", resolve));
  dev = `http://127.0.0.1:${device.address().port}`;
  web = `http://localhost:${site.address().port}`;
  const browser = await chromium.launch({args: ["--no-proxy-server"]});

  async function open(url, accept) {
    uploads = [];
    polls = [];
    let ctx = await browser.newContext(), p = await ctx.newPage();
    p.dialogs = [];
    p.errors = [];
    p.on("pageerror", (e) => p.errors.push(`${e}`));
    p.on("dialog", (d) => {
      p.dialogs.push(d.message());
      return accept ? d.accept() : d.dismiss();
    });
    await p.routeWebSocket(/\/rpc$/, (ws) => ws.onMessage((m) => rpc(ws, m)));
    await p.goto(url).catch(() => {});
    return p;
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
    uploadFW(new Blob(["PK"]), el("fw_spinner"), el("update_status"));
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
  await p.click("#gs_container", {position: {x: 2, y: 2}});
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

  components = [];
  wifi = {wifi_en: true, wifi_ap_en: false, wifi_ap_ssid: realm, wifi_ap_pass: "**************", wifi_ap_def_pass: true};
  p = await open(`${dev}/`, true);
  await p.waitForSelector("#notify_ap_pass", {state: "visible"});
  await p.click("#notify_ap_pass");
  check("hint opens settings of the hotspot", await p.isVisible("#wifi_ap_pass") && await p.isVisible("#wifi_ap_def_pass_container"));
  sent = [];
  await p.click("#wifi_save_btn");
  await until(() => sent.length);
  check("password is not sent if not changed", sent.length == 1 && sent[0].ap.pass === undefined && sent[0].ap.ssid == realm, sent);
  sent = [];
  await p.fill("#wifi_ap_pass", "my own password");
  await p.click("#wifi_save_btn");
  await until(() => sent.length);
  check("new password is sent", sent.length == 1 && sent[0].ap.pass == "my own password", sent);
  wifi.wifi_ap_def_pass = false;
  await p.waitForSelector("#notify_ap_pass", {state: "hidden"});
  check("no hint with own password", !await p.isVisible("#wifi_ap_def_pass_container"));
  check("no errors", p.errors.length == 0, p.errors);
  await browser.close();
  console.log(failed ? `${failed} failed` : "All good");
  process.exit(failed ? 1 : 0);
})();
