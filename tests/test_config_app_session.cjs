/* Browser UI regression with mocked Tauri BLE calls: test the actual app.js.
 * No DOM packages, device hardware, or external network required. */
"use strict";
const assert = require("node:assert/strict");
const fs = require("node:fs");
const vm = require("node:vm");
const path = require("node:path");

class Element {
  constructor(id = "") {
    this.id = id;
    this.dataset = {};
    this.children = [];
    this.listeners = new Map();
    this.className = "";
    this.classList = {
      values: new Set(),
      toggle: (name, enabled) => enabled === undefined
        ? (this.classList.values.has(name)
          ? this.classList.values.delete(name) : this.classList.values.add(name))
        : (enabled ? this.classList.values.add(name) : this.classList.values.delete(name)),
      add: name => this.classList.values.add(name),
      remove: name => this.classList.values.delete(name),
      contains: name => this.classList.values.has(name)
    };
    this.style = {};
    this.value = "";
    this.textContent = "";
    this.disabled = false;
    this.checked = false;
    this.files = [];
    this.open = false;
    this.placeholder = new ElementPlaceholder();
  }
  get lastElementChild() { return this.children.at(-1) || this.placeholder; }
  addEventListener(event, callback) {
    const existing = this.listeners.get(event) || [];
    existing.push(callback);
    this.listeners.set(event, existing);
  }
  dispatch(event, options = {}) {
    const details = {
      target: this, button: 0, key: "", repeat: false,
      preventDefault() {}, stopPropagation() {},
      stopImmediatePropagation() {}, ...options
    };
    return Promise.all((this.listeners.get(event) || []).map(fn => fn(details)));
  }
  append(...children) { this.children.push(...children); }
  replaceChildren(...children) { this.children = children; }
  querySelector() { return new Element("nested"); }
  setAttribute() {}
  getAttribute() { return null; }
  showModal() { this.open = true; }
  close() { this.open = false; }
  focus() {}
  remove() {}
  click() { return this.dispatch("click"); }
}
class ElementPlaceholder { constructor() { this.textContent = ""; this.style = {}; } }

async function main() {
  const elements = new Map();
  const $ = id => {
    if (!elements.has(id)) elements.set(id, new Element(id));
    return elements.get(id);
  };
  const tabs = [0, 1, 2].map(index => {
    const button = new Element("profile-tab-" + index);
    button.dataset.profile = String(index);
    return button;
  });
  const timers = new Map();
  let nextTimer = 1;
  const schedule = (fn, ms) => {
    const id = nextTimer++;
    timers.set(id, {fn, ms});
    return id;
  };
  const cancel = id => timers.delete(id);
  const fireDebounce = async () => {
    for (const [id, t] of [...timers]) {
      if (t.ms < 500) {
        timers.delete(id);
        await t.fn();
      }
    }
  };
  const devices = {
    A: { profiles: [45, 72, 96], dirty: false, active: 1 },
    B: { profiles: [61, 88, 109], dirty: false, active: 1 }
  };
  let scanned = ["A"];
  let connected = null;
  let failProfileRead = null;
  const commands = [];
  const payload = (index, scale) => ({
    index, wasd_smoothing: true, wasd_attack_ms: 110, wasd_release_ms: 70,
    walk_percent: 70, wasd_model: 1, wasd_turn_ms: 90,
    wasd_ease_percent: 100, wasd_rotation_dps: 540, wasd_spring_response_ms: 90,
    wasd_radial_speed_x100: 1200, wasd_opening_variation_x100: 650,
    wasd_settle_ms: 200, wasd_held_drift_x100: 0, wasd_variation_pace_ms: 750,
    wasd_normal_min_percent: 100, wasd_normal_max_percent: 100,
    wasd_walk_min_percent: 20, wasd_walk_max_percent: 80,
    wasd_held_radius_drift_x100: 0, wasd_radius_variation_pace_ms: 650,
    mouse_scale_div: scale, mouse_smoothing_ms: 20, mouse_curve_strength: 25,
    ads_percent: 85, ads_blend_ms: 30, wheel_up_button: 0,
    wheel_down_button: 0, wheel_pulse_ms: 30, bindings: Array(14).fill(0)
  });
  const info = () => ({
    firmware_version: "test", protocol_version: 5,
    profile_schema_version: 8, active_profile: devices[connected].active,
    telemetry_hz: 20, dirty: devices[connected].dirty
  });
  const invoke = async (command, args = {}) => {
    commands.push({ command, args: structuredClone(args), device: connected });
    switch (command) {
      case "scan_bridges": return scanned.map(id => ({id, name: "Bridge " + id, rssi: -49}));
      case "connect_bridge": connected = args.id; return info();
      case "disconnect_bridge": connected = null; return null;
      case "read_profile": return payload(args.index, devices[connected].profiles[args.index]);
      case "read_action_bindings": return {index: args.index, enabled: true, bindings: Array(13).fill(0)};
      case "read_action_timing":
        if (args.index === failProfileRead) throw Error("injected profile timing read failure");
        return {index: args.index};
      case "read_action_extra_timing": return {index: args.index};
      case "read_action_loader": return {
        index: args.index, fps_target: 140, jump_key: 44, crouch_key: 224,
        jump_press_ms: 2, crouch_press_ms: 2, strafe_chord: true,
        strafe_directions: 8, socd_policy: 0
      };
      case "read_native_axes": return {index: args.index, x_percent: 100, y_percent: 100};
      case "write_action_loader":
        devices[connected].dirty = true;
        return null;
      case "write_profile":
        devices[connected].profiles[args.profile.index] = args.profile.mouse_scale_div;
        devices[connected].dirty = true;
        return null;
      case "get_bridge_info": return info();
      case "read_transport_diagnostics": return null;
      case "read_native_proxy_status": return null;
      case "read_ota_status": return null;
      case "read_timeline_status": return null;
      default:
        if (command.startsWith("read_")) return null;
        throw Error("Unexpected BLE command in UI regression: " + command);
    }
  };
  const document = {
    body: new Element("body"),
    getElementById: $,
    createElement: tag => new Element(tag),
    querySelectorAll: selector => selector === ".profile-tab" ? tabs : [],
    addEventListener() {}
  };
  let confirmations = 0;
  const window = {
    __TAURI__: { core: {invoke}, event: {listen: async () => () => {}} },
    location: {origin: "tauri://localhost"},
    confirm: () => { confirmations++; return true; },
    addEventListener() {}
  };
  const context = {
    window, document, navigator: {clipboard: {}},
    setTimeout: schedule, clearTimeout: cancel, setInterval: () => 0,
    console, URL, Blob, structuredClone
  };
  const code = fs.readFileSync(path.resolve(__dirname, "../config-app/ui/app.js"), "utf8");
  vm.runInNewContext(code, context, {filename: "app.js"});

  async function settle() {
    for (let i = 0; i < 50; i++) await new Promise(resolve => setImmediate(resolve));
  }
  await settle();
  assert.equal(connected, "A", "auto-connect must select A");
  assert.equal($("mouse-scale").value, 72);

  // Deliberately leave an A edit in the debounce timer, then switch to B.
  $("mouse-scale").value = "99";
  await $("mouse-scale").dispatch("input");
  scanned = ["B"];
  await $("connection-card").dispatch("click");
  await settle();
  const options = $("device-list").children;
  assert.equal(options.length, 2, "disconnect option plus bridge B should be visible");
  await options[1].dispatch("click");
  await settle();
  await fireDebounce();
  await settle();
  assert.equal(connected, "B");
  assert.equal(confirmations, 1, "pending changes must trigger a switch warning");
  assert.equal($("mouse-scale").value, 88, "B's settings, not A's, must be displayed");
  assert(!commands.some(x => x.device === "B" && x.command.startsWith("write_")),
    "first read of B must be strictly read-only");

  // A failed secondary read of profile 0 must not change profile index or form.
  failProfileRead = 0;
  await tabs[0].dispatch("click");
  await settle();
  assert.equal($("mouse-scale").value, 88);
  $("mouse-scale").value = "91";
  await $("mouse-scale").dispatch("input");
  await fireDebounce();
  await settle();
  const writes = commands.filter(x => x.device === "B" && x.command === "write_profile");
  assert(writes.length >= 1, "the remaining visible profile must stay editable");
  assert.equal(writes.at(-1).args.profile.index, 1, "failed B-profile load cannot redirect edits to 0");
  assert.equal(devices.B.profiles[0], 61, "profile 0 was never overwritten");
  assert.equal(devices.B.profiles[1], 91, "the visible profile 1 received its own edits");
  assert.equal(devices.A.profiles[1], 72, "unapplied A edits must not leak to B");

  // Loader settings use a separate verified BLE write, after explicit user input.
  assert.equal($("loader-fps-target").value, "140");
  $("loader-fps-target").value = "120";
  await $("loader-fps-target").dispatch("change");
  await settle();
  const loaderWrites = commands.filter(x => x.device === "B" && x.command === "write_action_loader");
  assert.equal(loaderWrites.length, 1);
  assert.equal(loaderWrites[0].args.loader.index, 1);
  assert.equal(loaderWrites[0].args.loader.fps_target, 120);
  assert.equal(loaderWrites[0].args.loader.strafe_chord, true);
  $("loader-fps-target").value = "1";
  await $("loader-fps-target").dispatch("change");
  await settle();
  assert.equal(commands.filter(x => x.command === "write_action_loader").length, 1,
    "invalid FPS values must fail before transport");
  assert.equal($("loader-fps-target").value, "120");

  process.stdout.write("desktop session profile regression passed\n");
}
main().catch(error => { console.error(error); process.exitCode = 1; });
