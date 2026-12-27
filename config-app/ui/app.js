(() => {
  "use strict";

  const tauri = window.__TAURI__;
  if (!tauri?.core?.invoke || !tauri?.event?.listen) {
    document.body.innerHTML = "<p style='padding:24px;font-family:sans-serif'>This interface must run inside the Tauri desktop app.</p>";
    return;
  }

  const { invoke } = tauri.core;
  const { listen } = tauri.event;

  const PROFILE_NAMES = ["Raw", "FPS", "Precision"];
  const INPUT_NAMES = [
    "Mouse 1", "Mouse 2", "Mouse 3", "Mouse 4", "Mouse 5",
    "Space", "Left Shift", "Left Ctrl", "E", "Q", "R", "F", "Tab", "Esc"
  ];
  const ACTION_NAMES = [
    "Tap Strafe", "Neo Strafe", "Bunny Hop", "Superglide", "Mantle Jump",
    "A ↔ D Bridge", "W ↔ S Bridge", "Yuki preset", "RAF preset",
    "Turbo Loot", "Spam Inspect", "Finisher", "Armour Swap"
  ];
  const ACTION_DETAILS = [
    "Hold A/D + assigned key · forward pulses",
    "Hold to steer with physical WASD · opposing keys retain last direction",
    "Repeated jump pulses · hold key",
    "Jump / crouch timing · tap once",
    "Mantle-cancel / jump sequence · tap once",
    "Alternating five-phase lateral direction transition · tap once",
    "Alternating five-phase forward/back direction transition · tap once",
    "Three-phase airborne direction preset · tap once; no game-state sensing",
    "Forward-biased alternating strafe + jump pulses · hold key",
    "Repeat interact while held · manual aiming",
    "Repeat the inspect input while held",
    "Hold interact for configured duration · manual target",
    "Open/interact + click current cursor target · manual placement required"
  ];
  const DEFAULT_ACTION_BINDINGS = [
    0x81, 0x80, 0x1d, 0x06, 0x1b, 0x14, 0x17, 0x19, 0x05, 0x08, 0x11, 0x09, 0x0a
  ];
  const EXTRA_TIMING_FIELDS = [
    {id:"extra-bridge-step",field:"bridge_step_ms",min:5,max:250},
    {id:"extra-yuki-step",field:"yuki_step_ms",min:5,max:250},
    {id:"extra-raf-step",field:"raf_step_ms",min:5,max:250},
    {id:"extra-loot-cadence",field:"loot_cadence_ms",min:30,max:500},
    {id:"extra-inspect-cadence",field:"inspect_cadence_ms",min:30,max:500},
    {id:"extra-finisher-hold",field:"finisher_hold_ms",min:100,max:1500},
    {id:"extra-armour-step",field:"armour_step_ms",min:20,max:400},
    {id:"extra-utility-press",field:"utility_press_ms",min:2,max:90}
  ];
  const ACTION_TIMING_FIELDS = [{"id":"action-tap-pulse","field":"tap_pulse_ms","min":2,"max":100},{"id":"action-tap-duration","field":"tap_duration_ms","min":50,"max":500},{"id":"action-neo-step","field":"neo_step_ms","min":5,"max":250},{"id":"action-bunny-period","field":"bunny_period_ms","min":40,"max":500},{"id":"action-bunny-down","field":"bunny_down_ms","min":2,"max":30},{"id":"action-super-stagger","field":"super_stagger_ms","min":1,"max":25},{"id":"action-super-hold","field":"super_hold_ms","min":30,"max":120},{"id":"action-mantle-gap","field":"mantle_jump_gap_ms","min":2,"max":150}];

  const BUTTON_NAMES = [
    "Disabled", "RT", "LT", "R3", "A", "L3", "B", "X", "Y", "LB", "RB", "View", "Menu"
  ];

  const state = {
    connected: false,
    connecting: false,
    deviceName: "",
    info: null,
    profile: null,
    actions: null,
    actionTiming: null,
    extraTiming: null,
    loader: null,
    nativeAxes: null,
    captureAction: null,
    selectedProfile: 1,
    telemetry: null,
    diagnosticsPending: false,
    traceStatus: null,
    timelineStatus: null,
    timelinePending: false,
    proxyStatus: null,
    identityStatus: null,
    otaStatus: null,
    otaUploading: false,
    hydrating: false,
    profileLoadId: 0,
    unsaved: false,
    liveWriteTimer: null,
    writeChain: Promise.resolve(),
    writeEpoch: 0,
    writeRevision: 0,
    actionWriteRevision: 0,
    timingWriteRevision: 0,
    extraWriteRevision: 0,
    loaderWriteRevision: 0,
    nativeAxesWriteRevision: 0,
    toastTimer: null
  };

  const $ = (id) => document.getElementById(id);
  const qsa = (selector) => [...document.querySelectorAll(selector)];

  function showToast(message, error = false) {
    const toast = $("toast");
    toast.textContent = message;
    toast.classList.toggle("is-error", error);
    toast.classList.add("is-visible");
    clearTimeout(state.toastTimer);
    state.toastTimer = setTimeout(() => toast.classList.remove("is-visible"), 2800);
  }

  function errorMessage(error) {
    if (typeof error === "string") return error;
    if (error?.message) return error.message;
    return String(error);
  }

  function setBusy(message) {
    $("live-state").textContent = message;
  }

  // Input Lab runs in an isolated, same-origin iframe. Only explicitly mapped
  // device-backed fields are copied from the preview into a connected bridge.
  function labSend(type, profile = null) {
    const frame = $("lab-frame");
    if (!frame?.contentWindow) return;
    frame.contentWindow.postMessage({ type, profile }, window.location.origin);
  }

  function wireLab() {
    $("lab-frame").addEventListener("load", () => {
      if (state.profile) labSend("lab-load-profile", state.profile);
    });
    $("lab-sync").addEventListener("click", () => {
      if (!state.profile) {
        showToast("Connect a bridge to load its tuning, or use the lab offline.");
        return;
      }
      labSend("lab-load-profile", state.profile);
      showToast("Compatible device tuning loaded into the local preview.");
    });
    $("lab-import").addEventListener("click", () => {
      if (!state.connected || !state.profile) return;
      labSend("lab-export");
    });
    window.addEventListener("message", event => {
      if (event.origin !== window.location.origin ||
          event.source !== $("lab-frame").contentWindow ||
          event.data?.type !== "lab-compatible-tuning") return;
      if (!state.connected || !state.profile) return;
      const tuning = event.data.tuning || {};
      const fields = {
        wasd_attack_ms: "wasd-attack",
        wasd_release_ms: "wasd-release",
        walk_percent: "walk-percent",
        mouse_smoothing_ms: "mouse-smoothing",
        mouse_curve_strength: "curve-strength",
        ads_percent: "ads-percent",
        ...(state.info?.protocol_version >= 2 ? {
          wasd_turn_ms: "wasd-turn",
          wasd_ease_percent: "wasd-ease",
          wasd_rotation_dps: "rotation-rate",
          wasd_spring_response_ms: "spring-response",
          wasd_radial_speed_x100: "radial-speed"
        } : {}),
        ...(state.info?.protocol_version >= 3 ? {
          wasd_opening_variation_x100: "opening-variation",
          wasd_settle_ms: "variation-settle",
          wasd_held_drift_x100: "held-drift",
          wasd_variation_pace_ms: "variation-pace"
        } : {}),
        ...(state.info?.protocol_version >= 5 ? {
          wasd_normal_min_percent: "normal-min-radius",
          wasd_normal_max_percent: "normal-max-radius",
          wasd_walk_min_percent: "walk-min-radius",
          wasd_walk_max_percent: "walk-max-radius",
          wasd_held_radius_drift_x100: "held-radius-drift",
          wasd_radius_variation_pace_ms: "radial-variation-pace"
        } : {})
      };
      for (const [field, id] of Object.entries(fields)) {
        const control = $(id);
        const val = Number(tuning[field]);
        if (!Number.isFinite(val)) continue;
        control.value = String(Math.round(Math.max(Number(control.min),
                                   Math.min(Number(control.max), val))));
      }
      if (state.info?.protocol_version >= 2 && Number.isFinite(Number(tuning.wasd_model))) {
        $("wasd-model").value = String(tuning.wasd_model);
      }
      updateModelUi();
      updateValueLabels();
      queueLiveWrite();
      showToast("Supported tuning, including motion variation when available, is applying to the bridge.");
    });
  }


  function actionLabel(code) {
    if (!code) return "Unbound";
    if (code === 0x80) return "MOUSE4";
    if (code === 0x81) return "MOUSE5";
    if (code >= 0x04 && code <= 0x1d) return String.fromCharCode(65 + code - 0x04);
    if (code >= 0x1e && code <= 0x27) return "1234567890"[code - 0x1e];
    if (code >= 0x3a && code <= 0x45) return "F" + (code - 0x39);
    return ({
      0x28: "Enter", 0x2b: "Tab", 0x2d: "-", 0x2e: "=",
      0x35: "Backtick", 0x4f: "Right", 0x50: "Left",
      0x51: "Down", 0x52: "Up"
    })[code] || ("HID " + code);
  }

  function codeFromKeyboard(code) {
    if (/^Key[A-Z]$/.test(code)) return 0x04 + code.charCodeAt(3) - 65;
    if (/^Digit[0-9]$/.test(code)) return 0x1e + "1234567890".indexOf(code[5]);
    if (/^F([1-9]|1[0-2])$/.test(code)) return 0x39 + Number(code.slice(1));
    return ({
      Enter: 0x28, Tab: 0x2b, Minus: 0x2d, Equal: 0x2e,
      Backquote: 0x35, ArrowRight: 0x4f, ArrowLeft: 0x50,
      ArrowDown: 0x51, ArrowUp: 0x52
    })[code] ?? null;
  }

  function validActionCode(code) {
    if (code === 0 || code === 0x80 || code === 0x81) return true;
    return code >= 4 && code <= 0x52 &&
      ![0x04, 0x07, 0x16, 0x1a, 0x29, 0x2c].includes(code);
  }

  function renderActionBindings() {
    const supported = Boolean(state.connected && !state.hydrating && !state.connecting && state.actions);
    $("actions-support").textContent = supported
      ? (PROFILE_NAMES[state.selectedProfile] + " profile · " + state.actions.bindings.length +
        " independent actions · native HID only")
      : state.connected
        ? "This firmware does not expose movement-action bindings. Update the s3pad firmware."
        : "Connect a compatible s3pad to edit action keys.";
    $("actions-master").disabled = !supported;
    $("actions-master").checked = supported ? state.actions.enabled : false;
    $("reset-actions").disabled = !supported;

    const list = $("action-bindings-list");
    list.replaceChildren();
    ACTION_NAMES.slice(0, supported ? state.actions.bindings.length : ACTION_NAMES.length).forEach((name, index) => {
      const article = document.createElement("article");
      article.className = "action-binding panel";
      const label = document.createElement("div");
      label.className = "action-copy";
      const title = document.createElement("strong");
      title.textContent = name;
      const detail = document.createElement("small");
      detail.textContent = ACTION_DETAILS[index];
      label.append(title, detail);

      const bind = document.createElement("div");
      bind.className = "action-bind-controls";
      const button = document.createElement("button");
      button.type = "button";
      button.className = "action-bind";
      button.disabled = !supported;
      button.dataset.actionIndex = String(index);
      button.textContent = state.captureAction === index ? "Press a key…" :
        supported ? actionLabel(state.actions.bindings[index]) : "—";
      button.setAttribute("aria-label", "Bind " + name + ": " + button.textContent);
      button.addEventListener("click", () => {
        if (!state.actions) return;
        state.captureAction = state.captureAction === index ? null : index;
        renderActionBindings();
        if (state.captureAction !== null)
          list.querySelector('.action-bind[data-action-index="' + index + '"]')?.focus();
      });
      bind.append(button);

      if (state.captureAction === index) {
        /* The physical input keyboard is invisible to Windows in XInput mode.
         * This select lets users choose a key without re-enumerating USB. */
        const picker = document.createElement("select");
        picker.className = "action-picker";
        picker.setAttribute("aria-label", "Choose a key for " + name);
        const placeholder = document.createElement("option");
        placeholder.value = "";
        placeholder.textContent = "Choose a key…";
        picker.append(placeholder);
        const candidateKeys = [
          ...Array.from({ length: 26 }, (_, i) => 0x04 + i),
          ...Array.from({ length: 10 }, (_, i) => 0x1e + i),
          ...Array.from({ length: 12 }, (_, i) => 0x3a + i),
          0x28, 0x2b, 0x2d, 0x2e, 0x35, 0x4f, 0x50, 0x51, 0x52
        ];
        for (const code of candidateKeys.filter(validActionCode)) {
          const option = document.createElement("option");
          option.value = String(code);
          option.textContent = actionLabel(code);
          picker.append(option);
        }
        picker.addEventListener("change", () => {
          if (picker.value) void updateActionBinding(index, Number(picker.value));
        });
        bind.append(picker);
        const options = document.createElement("div");
        options.className = "action-quickbinds";
        for (const [code, text] of [[0x80, "MOUSE4"], [0x81, "MOUSE5"], [0, "Clear"]]) {
          const quick = document.createElement("button");
          quick.type = "button";
          quick.textContent = text;
          quick.addEventListener("click", () => { void updateActionBinding(index, code); });
          options.append(quick);
        }
        bind.append(options);
      }
      article.append(label, bind);
      list.append(article);
    });
  }

  function enqueueActionWrite(next) {
    const epoch = state.writeEpoch;
    const revision = ++state.actionWriteRevision;
    const snapshot = { ...next, bindings: next.bindings.slice() };
    const operation = state.writeChain.then(async () => {
      if (!state.connected || epoch !== state.writeEpoch ||
          revision !== state.actionWriteRevision) return false;
      await invoke("write_action_bindings", { actions: snapshot });
      if (epoch !== state.writeEpoch) return false;
      state.unsaved = true;
      updateConnectionUi();
      return true;
    });
    state.writeChain = operation.catch(() => {});
    return operation;
  }

  async function updateActionBinding(index, code) {
    if (!state.actions || !validActionCode(code)) {
      showToast("That key is reserved or unsupported. Choose another single key.", true);
      return;
    }
    if (code !== 0 && state.actions.bindings.some((value, i) => i !== index && value === code)) {
      showToast(actionLabel(code) + " is already assigned to another action.", true);
      return;
    }
    const previous = { ...state.actions, bindings: state.actions.bindings.slice() };
    state.actions.bindings[index] = code;
    state.captureAction = null;
    renderActionBindings();
    try {
      await enqueueActionWrite(state.actions);
      showToast(ACTION_NAMES[index] + " bound to " + actionLabel(code) + ".");
    } catch (error) {
      if (state.actions?.index === previous.index) state.actions = previous;
      renderActionBindings();
      showToast(errorMessage(error), true);
    }
  }


  function renderActionTiming() {
    const supported = Boolean(state.connected && !state.hydrating && !state.connecting && state.actionTiming);
    $("action-timing-support").textContent = supported
      ? PROFILE_NAMES[state.selectedProfile] +
        " profile · applies live; Save to device persists timings"
      : state.connected
        ? "Update s3pad firmware to configure movement timing over BLE."
        : "Connect a compatible s3pad to edit timing.";
    for (const item of ACTION_TIMING_FIELDS) {
      const control = $(item.id);
      const current = state.actionTiming?.[item.field];
      control.disabled = !supported;
      if (current !== undefined) control.value = String(current);
      $(item.id + "-value").textContent = current === undefined ? "—" : current + " ms";
    }
  }

  function enqueueTimingWrite(timing) {
    const epoch = state.writeEpoch;
    const revision = ++state.timingWriteRevision;
    const snapshot = { ...timing };
    const operation = state.writeChain.then(async () => {
      if (!state.connected || epoch !== state.writeEpoch ||
          revision !== state.timingWriteRevision) return false;
      await invoke("write_action_timing", { timing: snapshot });
      if (epoch !== state.writeEpoch) return false;
      state.unsaved = true;
      updateConnectionUi();
      return true;
    });
    state.writeChain = operation.catch(() => {});
    return operation;
  }

  function wireActionTiming() {
    for (const item of ACTION_TIMING_FIELDS) {
      $(item.id).addEventListener("input", () => {
        $(item.id + "-value").textContent = $(item.id).value + " ms";
      });
      $(item.id).addEventListener("change", async () => {
        if (!state.actionTiming) return;
        const previous = { ...state.actionTiming };
        const value = Number($(item.id).value);
        if (!Number.isInteger(value) || value < item.min || value > item.max) {
          renderActionTiming();
          return;
        }
        state.actionTiming[item.field] = value;
        try {
          await enqueueTimingWrite(state.actionTiming);
          showToast("Movement timing updated. Save to device to persist.");
        } catch (error) {
          if (state.actionTiming?.index === previous.index)
            state.actionTiming = previous;
          showToast(errorMessage(error), true);
        }
        renderActionTiming();
      });
    }
    renderActionTiming();
  }


  function renderExtraTiming() {
    const supported = Boolean(state.connected && !state.hydrating && !state.connecting && state.extraTiming &&
      state.actions?.bindings?.length === ACTION_NAMES.length);
    $("action-extra-support").textContent = supported
      ? PROFILE_NAMES[state.selectedProfile] + " profile · applies live; Save to device persists"
      : state.connected ? "Expanded timing requires updated s3pad firmware."
        : "Connect a compatible s3pad to edit utility and bridge timing.";
    for (const item of EXTRA_TIMING_FIELDS) {
      const control = $(item.id);
      const current = state.extraTiming?.[item.field];
      control.disabled = !supported;
      if (current !== undefined) control.value = String(current);
      $(item.id + "-value").textContent = current === undefined ? "—" : current + " ms";
    }
  }

  function enqueueExtraWrite(timing) {
    const epoch = state.writeEpoch;
    const revision = ++state.extraWriteRevision;
    const snapshot = { ...timing };
    const operation = state.writeChain.then(async () => {
      if (!state.connected || epoch !== state.writeEpoch ||
          revision !== state.extraWriteRevision) return false;
      await invoke("write_action_extra_timing", { timing: snapshot });
      if (epoch !== state.writeEpoch) return false;
      state.unsaved = true;
      updateConnectionUi();
      return true;
    });
    state.writeChain = operation.catch(() => {});
    return operation;
  }

  function wireExtraTiming() {
    for (const item of EXTRA_TIMING_FIELDS) {
      $(item.id).addEventListener("input", () => {
        $(item.id + "-value").textContent = $(item.id).value + " ms";
      });
      $(item.id).addEventListener("change", async () => {
        if (!state.extraTiming) return;
        const previous = { ...state.extraTiming };
        const value = Number($(item.id).value);
        if (!Number.isInteger(value) || value < item.min || value > item.max) {
          renderExtraTiming();
          return;
        }
        const next = { ...state.extraTiming, [item.field]: value };
        if (next.utility_press_ms >= next.loot_cadence_ms ||
            next.utility_press_ms >= next.inspect_cadence_ms) {
          showToast("Press duration must be shorter than loot and inspect cadence.", true);
          renderExtraTiming();
          return;
        }
        state.extraTiming = next;
        try {
          await enqueueExtraWrite(next);
          showToast("Additional action timing updated. Save to device to persist.");
        } catch (error) {
          if (state.extraTiming?.index === previous.index) state.extraTiming = previous;
          showToast(errorMessage(error), true);
        }
        renderExtraTiming();
      });
    }
    renderExtraTiming();
  }


  const LOADER_FIELDS = [
    {id:"loader-fps-target",field:"fps_target",min:0,max:360},
    {id:"loader-jump-key",field:"jump_key"},
    {id:"loader-crouch-key",field:"crouch_key"},
    {id:"loader-jump-press",field:"jump_press_ms",min:1,max:30},
    {id:"loader-crouch-press",field:"crouch_press_ms",min:1,max:30},
    {id:"loader-strafe-chord",field:"strafe_chord"},
    {id:"loader-strafe-directions",field:"strafe_directions"},
    {id:"loader-socd-policy",field:"socd_policy"}
  ];
  function validateLoaderPolicy(v) {
    if (!v || !Number.isInteger(v.fps_target) ||
        (v.fps_target !== 0 && (v.fps_target < 60 || v.fps_target > 360)) ||
        ![4,8].includes(v.strafe_directions) ||
        ![0,1,2].includes(v.socd_policy) ||
        !Number.isInteger(v.jump_press_ms) || !Number.isInteger(v.crouch_press_ms) ||
        v.jump_press_ms < 1 || v.jump_press_ms > 30 ||
        v.crouch_press_ms < 1 || v.crouch_press_ms > 30 ||
        (v.fps_target !== 0 && v.jump_press_ms * v.fps_target >= 1000))
      return false;
    return true;
  }
  function renderActionLoader() {
    const supported = Boolean(state.connected && !state.hydrating &&
      !state.connecting && state.loader);
    $("action-loader-support").textContent = supported
      ? PROFILE_NAMES[state.selectedProfile] + " profile · applies live · Save to device persists"
      : state.connected ? "Update s3pad firmware for native input policy and FPS timing."
        : "Connect a compatible s3pad to configure loader-style input behavior.";
    for (const item of LOADER_FIELDS) {
      const el = $(item.id);
      el.disabled = !supported;
      const current = state.loader?.[item.field];
      if (current !== undefined) el.value = String(
        item.field === "strafe_chord" ? Number(current) : current
      );
    }
    const fps = state.loader?.fps_target;
    $("loader-fps-info").textContent = fps === undefined ? "—"
      : fps === 0 ? "Manual stagger (Action timing)"
        : (1000 / fps).toFixed(2) + " ms per target frame";
    // The separate Neo activation key is deliberately inactive in chord mode.
    const neo = $("action-bindings-list");
    if (neo) neo.setAttribute("data-strafer-chord", String(Boolean(state.loader?.strafe_chord)));
  }
  function enqueueLoaderWrite(loader) {
    const epoch = state.writeEpoch;
    const revision = ++state.loaderWriteRevision;
    const snapshot = { ...loader };
    const operation = state.writeChain.then(async () => {
      if (!state.connected || epoch !== state.writeEpoch ||
          revision !== state.loaderWriteRevision) return false;
      await invoke("write_action_loader", { loader: snapshot });
      if (epoch !== state.writeEpoch) return false;
      state.unsaved = true;
      updateConnectionUi();
      return true;
    });
    state.writeChain = operation.catch(() => {});
    return operation;
  }
  function wireActionLoader() {
    for (const item of LOADER_FIELDS) {
      $(item.id).addEventListener("change", async () => {
        if (!state.loader) return;
        const before = {...state.loader};
        const value = Number($(item.id).value);
        const next = { ...state.loader, [item.field]:
          item.field === "strafe_chord" ? Boolean(value) : value
        };
        if (!Number.isInteger(value) || !validateLoaderPolicy(next)) {
          showToast("Invalid policy: FPS must be 0 or 60–360, and jump pulse shorter than one frame.", true);
          renderActionLoader();
          return;
        }
        state.loader = next;
        try {
          await enqueueLoaderWrite(next);
          showToast("Input policy updated. Save to device to persist.");
        } catch (error) {
          if (state.loader?.index === before.index) state.loader = before;
          showToast(errorMessage(error), true);
        }
        renderActionLoader();
        renderActionBindings();
      });
    }
    renderActionLoader();
  }

  function wireActionBindings() {
    renderActionBindings();
    $("actions-master").addEventListener("change", async (event) => {
      if (!state.actions) return;
      const previous = { ...state.actions, bindings: state.actions.bindings.slice() };
      state.actions.enabled = event.target.checked;
      try {
        await enqueueActionWrite(state.actions);
        showToast(state.actions.enabled ? "Movement actions enabled." : "Movement actions disabled.");
      } catch (error) {
        state.actions = previous;
        showToast(errorMessage(error), true);
      }
      renderActionBindings();
    });

    $("reset-actions").addEventListener("click", async () => {
      if (!state.actions) return;
      const previous = { ...state.actions, bindings: state.actions.bindings.slice() };
      state.actions = { ...state.actions, enabled: true, bindings: DEFAULT_ACTION_BINDINGS.slice(0, state.actions.bindings.length) };
      renderActionBindings();
      try {
        await enqueueActionWrite(state.actions);
        showToast("Nearby-key defaults applied (Superglide = C). Save to device to persist.");
      } catch (error) {
        state.actions = previous;
        renderActionBindings();
        showToast(errorMessage(error), true);
      }
    });

    document.addEventListener("keydown", (event) => {
      if (state.captureAction === null) return;
      /* Keep Tab navigation and keyboard activation of the fallback picker usable. */
      if (event.key === "Tab" ||
          event.target?.closest?.(".action-picker, .action-quickbinds")) return;
      event.preventDefault();
      event.stopImmediatePropagation();
      if (event.key === "Escape") {
        state.captureAction = null;
        renderActionBindings();
        return;
      }
      if (event.key === "Backspace" || event.key === "Delete") {
        void updateActionBinding(state.captureAction, 0);
        return;
      }
      if (event.repeat || event.ctrlKey || event.altKey || event.metaKey ||
          ["Shift", "Control", "Alt", "Meta"].includes(event.key)) return;
      const code = codeFromKeyboard(event.code);
      if (code === null) {
        showToast("Use a letter, number, F-key, or supported navigation key.", true);
        return;
      }
      void updateActionBinding(state.captureAction, code);
    }, true);

    document.addEventListener("pointerdown", (event) => {
      if (state.captureAction === null || (event.button !== 3 && event.button !== 4)) return;
      event.preventDefault();
      event.stopPropagation();
      void updateActionBinding(state.captureAction, event.button === 3 ? 0x80 : 0x81);
    }, true);
    window.addEventListener("blur", () => {
      if (state.captureAction !== null) {
        state.captureAction = null;
        renderActionBindings();
      }
    });
  }

  function updateConnectionUi() {
    const card = $("connection-card");
    card.classList.toggle("is-connected", state.connected);
    $("connection-title").textContent = state.connected ? state.deviceName || "KBM XInput Bridge" : "Bridge offline";
    $("connection-subtitle").textContent = state.connected
      ? "BLE settings link connected"
      : state.connecting
        ? "Connecting…"
        : "Select to connect over BLE";

    $("offline-banner").classList.toggle("is-hidden", state.connected);
    $("save-profile").disabled = !state.connected || state.hydrating || state.connecting || !state.profile || !state.unsaved;
    $("activate-profile").disabled = !state.connected || state.hydrating || state.connecting || !state.profile || state.info?.active_profile === state.selectedProfile;
    $("reset-profile").disabled = !state.connected || state.hydrating || state.connecting || !state.profile;
    $("lab-import").disabled = !state.connected || !state.profile;
    renderActionBindings();
    renderActionTiming();
    renderExtraTiming();
    renderActionLoader();
    renderNativeAxes();
    renderProfileBackup();
    renderNativeProxy();
    renderOta();
    renderTimeline();
    if (!state.connected) {
      state.traceStatus = null;
      state.timelineStatus = null;
      state.proxyStatus = null;
      state.identityStatus = null;
      state.otaStatus = null;
      renderTraceStatus();
      renderTimeline();
      renderOta();
      renderNativeProxy();
    }

    if (!state.connected) {
      $("live-state").textContent = state.connecting ? "Connecting…" : "Not connected";
    } else if (state.unsaved) {
      $("live-state").textContent = "Unsaved live changes";
    } else {
      $("live-state").textContent = "Synced";
    }

    const disable = !state.connected || state.hydrating || state.connecting;
    document.querySelectorAll(".view input, .view select").forEach((control) => {
      control.disabled = disable;
    });
    const motionSupported = state.connected && state.info?.protocol_version >= 2;
    document.querySelectorAll(".motion-v2").forEach(control => {
      control.disabled = !motionSupported;
    });
    $("motion-support").textContent = motionSupported
      ? "Device-backed · saved with profile"
      : "Requires firmware / BLE config v2";
    const variationSupported = state.connected && state.info?.protocol_version >= 3;
    document.querySelectorAll(".variation-v3").forEach(control => {
      control.disabled = !variationSupported;
    });
    $("variation-support").textContent = variationSupported
      ? "Device-backed · saved with profile"
      : "Requires firmware / BLE config v3";
    const radialSupported = state.connected && state.info?.protocol_version >= 4;
    document.querySelectorAll(".radial-v4").forEach(control => {
      control.disabled = !radialSupported;
    });
    $("radial-support").textContent = radialSupported
      ? state.info?.protocol_version >= 5
        ? "Measured model · saved with profile"
        : "Legacy v4 range model"
      : "Requires firmware / BLE config v4";
    /* Generic form enabling above must not override characteristic support. */
    renderActionTiming();
    renderExtraTiming();
    renderActionLoader();
    renderNativeAxes();
  }

  function updateInfoUi() {
    const info = state.info;
    if (!info) {
      $("firmware-label").textContent = "Firmware —";
      $("protocol-label").textContent = "BLE protocol —";
      $("diag-telemetry-rate").textContent = "—";
      $("diag-protocol").textContent = "—";
      $("diag-schema").textContent = "—";
      updateProfileTabs();
      return;
    }

    $("firmware-label").textContent = `Firmware ${info.firmware_version || "unknown"}`;
    $("protocol-label").textContent = `BLE protocol v${info.protocol_version}`;
    $("diag-telemetry-rate").textContent = `${info.telemetry_hz} Hz`;
    $("diag-protocol").textContent = `v${info.protocol_version}`;
    $("diag-schema").textContent = `v${info.profile_schema_version}`;
    updateProfileTabs();
  }

  function updateProfileTabs() {
    qsa(".profile-tab").forEach((button) => {
      const index = Number(button.dataset.profile);
      button.classList.toggle("is-selected", index === state.selectedProfile);
      button.classList.toggle("is-active-profile", state.info?.active_profile === index);
      button.setAttribute("aria-selected", String(index === state.selectedProfile));
    });
    $("activate-profile").disabled = !state.connected || state.hydrating || state.connecting || !state.profile || state.info?.active_profile === state.selectedProfile;
    renderProfileBackup();
  }

  function buildButtonOptions(select, selected = 0) {
    select.replaceChildren();
    BUTTON_NAMES.forEach((label, value) => {
      const option = document.createElement("option");
      option.value = String(value);
      option.textContent = label;
      option.selected = value === Number(selected);
      select.append(option);
    });
  }

  function buildMappings() {
    const list = $("mapping-list");
    list.replaceChildren();

    INPUT_NAMES.forEach((inputName, index) => {
      const row = document.createElement("div");
      row.className = "mapping-row";

      const label = document.createElement("label");
      const select = document.createElement("select");
      select.id = `mapping-${index}`;
      label.htmlFor = select.id;
      label.textContent = inputName;

      buildButtonOptions(select, 0);
      select.addEventListener("change", () => {
        if (!state.profile) return;
        state.profile.bindings[index] = Number(select.value);
        queueLiveWrite();
      });

      row.append(label, select);
      list.append(row);
    });

    buildButtonOptions($("wheel-up"), 0);
    buildButtonOptions($("wheel-down"), 0);
  }

  function setOutput(id, value) {
    $(id).textContent = value;
  }

  function updateCurve() {
    const strength = Number($("curve-strength").value) / 100;
    const points = [];
    for (let i = 0; i <= 40; i += 1) {
      const x = i / 40;
      const y = (1 - strength) * x + strength * x * x;
      const px = 20 + x * 280;
      const py = 170 - y * 150;
      points.push(`${i === 0 ? "M" : "L"}${px.toFixed(1)} ${py.toFixed(1)}`);
    }
    $("curve-path").setAttribute("d", points.join(" "));
    setOutput("curve-value", `${Math.round(strength * 100)}%`);
    updateCurveLiveDot();
  }

  function updateCurveLiveDot() {
    const telemetry = state.telemetry;
    if (!telemetry) {
      $("curve-live-dot").setAttribute("cx", "20");
      $("curve-live-dot").setAttribute("cy", "170");
      return;
    }
    const magnitude = Math.min(1, Math.hypot(telemetry.rx, telemetry.ry) / 127);
    const strength = Number($("curve-strength").value) / 100;
    const y = (1 - strength) * magnitude + strength * magnitude * magnitude;
    $("curve-live-dot").setAttribute("cx", String(20 + magnitude * 280));
    $("curve-live-dot").setAttribute("cy", String(170 - y * 150));
  }

  function syncProfileToForm() {
    const p = state.profile;
    if (!p) return;

    state.hydrating = true;
    $("wasd-smoothing").checked = p.wasd_smoothing;
    $("wasd-attack").value = p.wasd_attack_ms;
    $("wasd-release").value = p.wasd_release_ms;
    $("walk-percent").value = p.walk_percent;
    $("wasd-model").value = p.wasd_model ?? 1;
    $("wasd-turn").value = p.wasd_turn_ms ?? 90;
    $("wasd-ease").value = p.wasd_ease_percent ?? 100;
    $("rotation-rate").value = p.wasd_rotation_dps ?? 540;
    $("spring-response").value = p.wasd_spring_response_ms ?? 90;
    $("radial-speed").value = p.wasd_radial_speed_x100 ?? 1200;
    $("opening-variation").value = p.wasd_opening_variation_x100 ?? 650;
    $("variation-settle").value = p.wasd_settle_ms ?? 200;
    $("held-drift").value = p.wasd_held_drift_x100 ?? 0;
    $("variation-pace").value = p.wasd_variation_pace_ms ?? 750;
    $("normal-min-radius").value = p.wasd_normal_min_percent ?? 100;
    $("normal-max-radius").value = p.wasd_normal_max_percent ?? 100;
    $("walk-min-radius").value = p.wasd_walk_min_percent ?? 20;
    $("walk-max-radius").value = p.wasd_walk_max_percent ?? 80;
    $("held-radius-drift").value = p.wasd_held_radius_drift_x100 ?? 0;
    $("radial-variation-pace").value = p.wasd_radius_variation_pace_ms ?? 650;
    $("mouse-scale").value = p.mouse_scale_div;
    $("mouse-smoothing").value = p.mouse_smoothing_ms;
    $("curve-strength").value = p.mouse_curve_strength;
    $("ads-percent").value = p.ads_percent;
    $("ads-blend").value = p.ads_blend_ms;
    $("wheel-up").value = p.wheel_up_button;
    $("wheel-down").value = p.wheel_down_button;
    $("wheel-pulse").value = p.wheel_pulse_ms;

    p.bindings.forEach((value, index) => {
      const select = $(`mapping-${index}`);
      if (select) select.value = value;
    });

    updateModelUi();
    updateValueLabels();
    updateCurve();
    state.hydrating = false;
    labSend("lab-load-profile", p);
  }

  function updateModelUi() {
    $("arc-tuning").hidden = $("wasd-model").value !== "0";
    $("spring-tuning").hidden = $("wasd-model").value !== "1";
  }

  function updateValueLabels() {
    setOutput("wasd-attack-value", `${$("wasd-attack").value} ms`);
    setOutput("wasd-release-value", `${$("wasd-release").value} ms`);
    setOutput("walk-percent-value", `${$("walk-percent").value}%`);
    setOutput("wasd-turn-value", `${$("wasd-turn").value} ms`);
    setOutput("wasd-ease-value", `${$("wasd-ease").value}%`);
    setOutput("rotation-rate-value", `${$("rotation-rate").value}°/s`);
    setOutput("spring-response-value", `${$("spring-response").value} ms`);
    setOutput("radial-speed-value", `${(Number($("radial-speed").value) / 100).toFixed(1)}×/s`);
    setOutput("opening-variation-value", `${(Number($("opening-variation").value) / 100).toFixed(2)}°`);
    setOutput("variation-settle-value", `${$("variation-settle").value} ms`);
    setOutput("held-drift-value", `${(Number($("held-drift").value) / 100).toFixed(2)}°`);
    setOutput("variation-pace-value", `${$("variation-pace").value} ms`);
    setOutput("normal-min-radius-value", `${$("normal-min-radius").value}%`);
    setOutput("normal-max-radius-value", `${$("normal-max-radius").value}%`);
    setOutput("walk-min-radius-value", `${$("walk-min-radius").value}%`);
    setOutput("walk-max-radius-value", `${$("walk-max-radius").value}%`);
    setOutput("held-radius-drift-value", `±${(Number($("held-radius-drift").value) / 100).toFixed(2)}%`);
    setOutput("radial-variation-pace-value", `${$("radial-variation-pace").value} ms`);
    setOutput("mouse-scale-value", $("mouse-scale").value);
    setOutput("mouse-smoothing-value", `${$("mouse-smoothing").value} ms`);
    setOutput("ads-percent-value", `${$("ads-percent").value}%`);
    setOutput("ads-blend-value", `${$("ads-blend").value} ms`);
    setOutput("wheel-pulse-value", `${$("wheel-pulse").value} ms`);
    $("mouse-scale-hint").textContent =
      `Full stick at ~${(Number($("mouse-scale").value) * 400).toLocaleString()} counts/s`;
    updateCurve();
  }

  function formToProfile() {
    if (!state.profile) return null;
    return {
      ...state.profile,
      wasd_smoothing: $("wasd-smoothing").checked,
      wasd_attack_ms: Number($("wasd-attack").value),
      wasd_release_ms: Number($("wasd-release").value),
      walk_percent: Number($("walk-percent").value),
      wasd_model: Number($("wasd-model").value),
      wasd_turn_ms: Number($("wasd-turn").value),
      wasd_ease_percent: Number($("wasd-ease").value),
      wasd_rotation_dps: Number($("rotation-rate").value),
      wasd_spring_response_ms: Number($("spring-response").value),
      wasd_radial_speed_x100: Number($("radial-speed").value),
      wasd_opening_variation_x100: Number($("opening-variation").value),
      wasd_settle_ms: Number($("variation-settle").value),
      wasd_held_drift_x100: Number($("held-drift").value),
      wasd_variation_pace_ms: Number($("variation-pace").value),
      wasd_normal_min_percent: Number($("normal-min-radius").value),
      wasd_normal_max_percent: Number($("normal-max-radius").value),
      wasd_walk_min_percent: Number($("walk-min-radius").value),
      wasd_walk_max_percent: Number($("walk-max-radius").value),
      wasd_held_radius_drift_x100: Number($("held-radius-drift").value),
      wasd_radius_variation_pace_ms: Number($("radial-variation-pace").value),
      mouse_scale_div: Number($("mouse-scale").value),
      mouse_smoothing_ms: Number($("mouse-smoothing").value),
      mouse_curve_strength: Number($("curve-strength").value),
      ads_percent: Number($("ads-percent").value),
      ads_blend_ms: Number($("ads-blend").value),
      wheel_up_button: Number($("wheel-up").value),
      wheel_down_button: Number($("wheel-down").value),
      wheel_pulse_ms: Number($("wheel-pulse").value),
      bindings: state.profile.bindings.slice()
    };
  }

  function enqueueSessionCommand(command, args = {}) {
    const epoch = state.writeEpoch;
    const operation = state.writeChain.then(async () => {
      if (!state.connected || epoch !== state.writeEpoch)
        throw Error("The BLE session changed before the operation.");
      const result = await invoke(command, args);
      if (epoch !== state.writeEpoch)
        throw Error("The BLE session changed during the operation.");
      return result;
    });
    state.writeChain = operation.catch(() => {});
    return operation;
  }

  function enqueueProfileWrite(profile) {
    /* Serialize all GATT writes, including requests that are still in flight when
     * a new slider event arrives. Never let an old session write to a new bridge. */
    const epoch = state.writeEpoch;
    const revision = ++state.writeRevision;
    const snapshot = { ...profile, bindings: profile.bindings.slice() };
    const operation = state.writeChain.then(async () => {
      if (!state.connected || epoch !== state.writeEpoch ||
          revision !== state.writeRevision) return false;
      await invoke("write_profile", { profile: snapshot });
      if (epoch !== state.writeEpoch) return false;
      state.unsaved = true;
      updateConnectionUi();
      return true;
    });
    /* Keep the queue usable after errors without hiding errors from the caller. */
    state.writeChain = operation.catch(() => {});
    return operation;
  }

  async function flushLiveWrite() {
    clearTimeout(state.liveWriteTimer);
    state.liveWriteTimer = null;
    if (!state.connected || !state.profile || state.hydrating) return;

    const profile = formToProfile();
    if (!profile) return;
    state.profile = profile;

    await enqueueProfileWrite(profile);
  }

  function queueLiveWrite() {
    if (state.hydrating || state.connecting || !state.connected || !state.profile) return;
    state.profile = formToProfile();
    updateValueLabels();
    clearTimeout(state.liveWriteTimer);
    setBusy("Applying live…");
    state.liveWriteTimer = setTimeout(async () => {
      state.liveWriteTimer = null;
      try {
        await enqueueProfileWrite(state.profile);
      } catch (error) {
        showToast(errorMessage(error), true);
        setBusy("Write failed");
      }
    }, 120);
  }

  async function loadProfile(index, strict = false, flushPending = true) {
    if (!state.connected) {
      state.selectedProfile = index;
      updateProfileTabs();
      return;
    }

    const epoch = state.writeEpoch;
    const requestId = ++state.profileLoadId;
    try {
      // Only flush edits for the currently displayed profile and bridge.
      // The initial load on a new bridge must be read-only.
      if (flushPending) await flushLiveWrite();
      await state.writeChain;
      if (epoch !== state.writeEpoch || requestId !== state.profileLoadId) return;
      state.hydrating = true;
      updateConnectionUi();
      setBusy(`Loading ${PROFILE_NAMES[index]}…`);

      // Stage all reads; never pair one profile's index with another's form.
      const profile = await invoke("read_profile", { index });
      const actions = await invoke("read_action_bindings", { index });
      const actionTiming = await invoke("read_action_timing", { index });
      const extraTiming = await invoke("read_action_extra_timing", { index });
      const loader = await invoke("read_action_loader", { index });
      const nativeAxes = await invoke("read_native_axes", { index });
      if (epoch !== state.writeEpoch || requestId !== state.profileLoadId) return;
      if (profile?.index !== index || (actions && actions.index !== index) ||
          (actionTiming && actionTiming.index !== index) ||
          (extraTiming && extraTiming.index !== index) ||
          (loader && loader.index !== index) ||
          (nativeAxes && nativeAxes.index !== index))
        throw Error("Bridge returned settings for the wrong profile.");

      state.profile = profile;
      state.actions = actions;
      state.actionTiming = actionTiming;
      state.extraTiming = extraTiming;
      state.loader = loader;
      state.nativeAxes = nativeAxes;
      state.captureAction = null;
      state.selectedProfile = index;
      syncProfileToForm();
      updateProfileTabs();
    } catch (error) {
      if (strict) throw error;
      showToast(errorMessage(error), true);
    } finally {
      if (requestId === state.profileLoadId) {
        state.hydrating = false;
        updateConnectionUi();
      }
    }
  }

  async function connectDevice(device) {
    if (state.connecting) return;
    const replacing = state.connected;
    if (replacing && (state.unsaved || state.liveWriteTimer !== null) &&
        !window.confirm("The current bridge has unsaved live settings. Switch without saving them?"))
      return;
    state.connecting = true;
    state.writeEpoch++;
    state.profileLoadId++;
    clearTimeout(state.liveWriteTimer);
    state.liveWriteTimer = null;

    // No cached values from bridge A may be applied to bridge B.
    state.connected = false;
    state.info = null;
    state.profile = null;
    state.actions = null;
    state.actionTiming = null;
    state.extraTiming = null;
    state.loader = null;
    state.nativeAxes = null;
    state.captureAction = null;
    state.unsaved = false;
    state.deviceName = device.name;
    updateConnectionUi();
    setBusy("Connecting…");

    try {
      await state.writeChain; // drain any in-flight write against bridge A
      if (replacing) await invoke("disconnect_bridge");
      const info = await invoke("connect_bridge", { id: device.id });
      state.connected = true;
      state.info = info;
      state.unsaved = info.dirty;
      await loadProfile(info.active_profile, true, false);
      if (!state.profile) throw Error("Bridge profile could not be loaded.");
      if ($("device-dialog").open) $("device-dialog").close();
      updateInfoUi();
      showToast("Bridge connected. Changes now apply live.");
    } catch (error) {
      state.writeEpoch++;
      state.profileLoadId++;
      await invoke("disconnect_bridge").catch(() => {});
      showToast(`Could not load secure bridge settings: ${errorMessage(error)}. Pair the bridge in Windows Bluetooth settings.`, true);
      state.connected = false;
      state.info = null;
      state.profile = null;
      state.actions = null;
      state.actionTiming = null;
      state.extraTiming = null;
    state.loader = null;
      state.nativeAxes = null;
      state.captureAction = null;
      state.unsaved = false;
    } finally {
      state.connecting = false;
      state.hydrating = false;
      updateConnectionUi();
      updateInfoUi();
    }
  }

  async function disconnectCurrent() {
    state.writeEpoch++;
    state.profileLoadId++;
    clearTimeout(state.liveWriteTimer);
    state.liveWriteTimer = null;
    try {
      await state.writeChain;
      await invoke("disconnect_bridge");
    } catch (error) {
      showToast(errorMessage(error), true);
    }
    state.connected = false;
    state.info = null;
    state.profile = null;
    state.actions = null;
    state.timelineStatus = null;
    state.actionTiming = null;
    state.extraTiming = null;
    state.loader = null;
    state.nativeAxes = null;
    state.captureAction = null;
    state.unsaved = false;
    updateConnectionUi();
    updateInfoUi();
  }

  function renderDevices(devices) {
    const list = $("device-list");
    list.replaceChildren();

    if (state.connected) {
      const disconnect = document.createElement("button");
      disconnect.type = "button";
      disconnect.className = "device-option";
      const copy = document.createElement("span");
      const title = document.createElement("strong");
      title.textContent = "Disconnect current bridge";
      const sub = document.createElement("small");
      sub.textContent = state.deviceName || "KBM XInput Bridge";
      copy.append(title, sub);
      disconnect.append(copy);
      disconnect.addEventListener("click", async () => {
        await disconnectCurrent();
        $("device-dialog").close();
      });
      list.append(disconnect);
    }

    if (!devices.length) {
      const empty = document.createElement("div");
      empty.className = "empty-state";
      empty.textContent = "No KBM XInput configuration service was found. Make sure the s3pad is powered and BLE configuration is enabled.";
      list.append(empty);
      return;
    }

    devices.forEach((device) => {
      const button = document.createElement("button");
      button.type = "button";
      button.className = "device-option";

      const copy = document.createElement("span");
      const title = document.createElement("strong");
      title.textContent = device.name;
      const sub = document.createElement("small");
      sub.textContent = device.id;
      copy.append(title, sub);

      const rssi = document.createElement("span");
      rssi.className = "rssi";
      rssi.textContent = device.rssi === null || device.rssi === undefined ? "BLE" : `${device.rssi} dBm`;

      button.append(copy, rssi);
      button.addEventListener("click", () => connectDevice(device));
      list.append(button);
    });
  }

  async function scanDevices(showDialog = true, autoConnectSingle = false) {
    const dialog = $("device-dialog");
    if (showDialog && !dialog.open) dialog.showModal();

    $("scan-state").style.display = "flex";
    $("scan-state").lastElementChild.textContent = "Scanning nearby BLE devices…";
    $("device-list").replaceChildren();
    $("rescan-button").disabled = true;

    try {
      const devices = await invoke("scan_bridges");
      renderDevices(devices);
      $("scan-state").style.display = "none";

      if (autoConnectSingle && devices.length === 1 && !state.connected) {
        await connectDevice(devices[0]);
      }
    } catch (error) {
      $("scan-state").style.display = "flex";
      $("scan-state").querySelector(".spinner").style.display = "none";
      $("scan-state").lastElementChild.textContent = errorMessage(error);
      showToast(errorMessage(error), true);
    } finally {
      $("rescan-button").disabled = false;
    }
  }

  function moveStick(dot, x, y) {
    const px = 50 + Math.max(-1, Math.min(1, x / 127)) * 45;
    const py = 50 + Math.max(-1, Math.min(1, y / 127)) * 45;
    dot.style.left = `${px}%`;
    dot.style.top = `${py}%`;
  }

  function updateTelemetry(telemetry) {
    state.telemetry = telemetry;
    moveStick($("left-stick-dot"), telemetry.lx, telemetry.ly);
    moveStick($("diag-left-dot"), telemetry.lx, telemetry.ly);
    moveStick($("diag-right-dot"), telemetry.rx, telemetry.ry);

    $("left-stick-readout").textContent = `${telemetry.lx}, ${telemetry.ly}`;
    $("diag-left-readout").textContent = `${telemetry.lx}, ${telemetry.ly}`;
    $("diag-right-readout").textContent = `${telemetry.rx}, ${telemetry.ry}`;

    $("metric-raw-x").textContent = telemetry.raw_dx;
    $("metric-raw-y").textContent = telemetry.raw_dy;
    $("metric-ema-x").textContent = telemetry.ema_x;
    $("metric-ema-y").textContent = telemetry.ema_y;
    $("metric-ads").textContent = `${telemetry.ads_percent}%`;
    $("metric-saturation").textContent = telemetry.saturated ? "Yes" : "No";
    $("metric-saturation").style.color = telemetry.saturated ? "var(--warning)" : "";

    if (state.info && state.info.active_profile !== telemetry.active_profile) {
      state.info.active_profile = telemetry.active_profile;
      updateProfileTabs();
    }
    updateCurveLiveDot();
  }



  function renderNativeAxes() {
    const ready = Boolean(state.connected && !state.hydrating && !state.connecting && state.nativeAxes);
    const axes = state.nativeAxes;
    $("native-scale-support").textContent = !state.connected
      ? "Connect to check native mouse scaling support."
      : !ready ? "Update the pad firmware for independent native mouse scaling."
      : PROFILE_NAMES[state.selectedProfile] +
        " profile · applies live in generic native HID; Save to device persists.";
    for (const [axis, field] of [["x", "x_percent"], ["y", "y_percent"]]) {
      const control = $("native-scale-" + axis);
      const value = axes?.[field];
      control.disabled = !ready;
      if (value !== undefined) control.value = String(value);
      $("native-scale-" + axis + "-value").textContent =
        value === undefined ? "—" : value + "%";
    }
  }

  function enqueueNativeAxesWrite(scale) {
    const epoch = state.writeEpoch;
    const revision = ++state.nativeAxesWriteRevision;
    const snapshot = { ...scale };
    const operation = state.writeChain.then(async () => {
      if (!state.connected || epoch !== state.writeEpoch ||
          revision !== state.nativeAxesWriteRevision) return false;
      await invoke("write_native_axes", { scale: snapshot });
      if (epoch !== state.writeEpoch) return false;
      state.unsaved = true;
      updateConnectionUi();
      return true;
    });
    state.writeChain = operation.catch(() => {});
    return operation;
  }

  function wireNativeAxes() {
    for (const [axis, field] of [["x", "x_percent"], ["y", "y_percent"]]) {
      const control = $("native-scale-" + axis);
      control.addEventListener("input", () => {
        $("native-scale-" + axis + "-value").textContent = control.value + "%";
      });
      control.addEventListener("change", async () => {
        if (!state.nativeAxes) return;
        const before = { ...state.nativeAxes };
        const next = Number(control.value);
        if (!Number.isInteger(next) || next < 25 || next > 400) {
          renderNativeAxes();
          return;
        }
        state.nativeAxes[field] = next;
        const revision = state.nativeAxesWriteRevision + 1;
        try {
          const written = await enqueueNativeAxesWrite(state.nativeAxes);
          if (written) showToast("Native mouse scaling updated. Save to device to persist.");
        } catch (error) {
          if (state.nativeAxesWriteRevision === revision &&
              state.nativeAxes?.index === before.index) {
            state.nativeAxes = before;
          }
          showToast(errorMessage(error), true);
        }
        renderNativeAxes();
      });
    }
    renderNativeAxes();
  }

  function renderNativeProxy() {
    const p = state.proxyStatus;
    const supported = Boolean(state.connected && p);
    $("native-backend").disabled = !supported;
    $("native-backend").value = p?.requested ? "proxy" : "generic";
    $("native-refresh").disabled = !state.connected;
    $("native-backend-support").textContent = !state.connected
      ? "Connect to check native HID output options."
      : !p ? "This firmware supports generic HID but not report proxying."
      : p.available ? "A physical HID descriptor is available."
      : "No compatible physical HID descriptor received yet.";
    $("native-proxy-active").textContent = !p ? "—" : p.active ? "Proxy active" :
      p.requested ? "Requested (awaiting native USB)" : "Generic native HID";
    $("native-proxy-interface").textContent = !p?.available ? "—" :
      String(p.interface_count) + " of " + String(p.interface_capacity) +
      " · first " + String(p.address) + " / " + String(p.interface_number);
    $("native-proxy-descriptor").textContent = p?.available
      ? String(p.descriptor_length) + " bytes" : "—";
    $("native-proxy-drops").textContent = p ? p.dropped_reports.toLocaleString() : "—";
    const id = state.identityStatus;
    const canEnable = Boolean(state.connected && id && id.eligible);
    const toggle = $("native-physical-identity");
    toggle.disabled = !canEnable && !(state.connected && id?.requested);
    toggle.checked = Boolean(id?.requested);
    const vidpid = id?.eligible
      ? [id.vid, id.pid].map(n => n.toString(16).toUpperCase().padStart(4, "0")).join(":")
      : "—";
    $("native-identity-vidpid").textContent = vidpid;
    $("native-identity-state").textContent = id?.active
      ? "Attached peripheral VID/PID active"
      : id?.requested ? "Requested; waiting for native USB" : "Bridge HID";
    $("native-identity-support").textContent = !state.connected
      ? "Connect to check physical HID compatibility."
      : !id ? "The connected firmware lacks attached-device identity support."
      : !id.eligible
      ? "No single matching physical HID device found. Connect one compatible device with one or two HID interfaces."
      : "Detected on physical USB host address " + id.source_address +
        " · " + id.interface_count + " compatible HID interface(s)" +
        (id.has_product ? " · product string available" : " · no product string") +
        ". Only HID functions are forwarded.";
  }
  async function refreshNativeProxy() {
    if (!state.connected) {
      state.proxyStatus = null;
      state.identityStatus = null;
      renderNativeProxy();
      return;
    }
    try {
      state.proxyStatus = await invoke("read_native_proxy_status");
      state.identityStatus = await invoke("read_physical_identity_status");
    }
    catch (error) {
      state.proxyStatus = null;
      state.identityStatus = null;
      showToast("Native proxy status read failed: " + errorMessage(error), true);
    }
    renderNativeProxy();
  }
  function wireNativeProxy() {
    $("native-backend").addEventListener("change", async () => {
      if (!state.proxyStatus) return;
      const previous = state.proxyStatus;
      const enabled = $("native-backend").value === "proxy";
      try {
        state.proxyStatus = await invoke("set_native_proxy", { enabled });
        state.unsaved = true;
        updateConnectionUi();
        showToast("Native backend changed. Save to device to persist.");
      } catch (error) {
        state.proxyStatus = previous;
        showToast(errorMessage(error), true);
      }
      renderNativeProxy();
    });
    $("native-physical-identity").addEventListener("change", async () => {
      const previous = state.identityStatus;
      if (!previous) return;
      const enabled = $("native-physical-identity").checked;
      $("native-physical-identity").disabled = true;
      try {
        state.identityStatus = await invoke("set_physical_identity", { enabled });
        showToast(enabled
          ? "Physical HID identity selected; USB will re-enumerate in native proxy mode."
          : "Bridge USB identity restored after re-enumeration.");
      } catch (error) {
        state.identityStatus = previous;
        showToast(errorMessage(error), true);
      }
      renderNativeProxy();
    });
    $("native-refresh").addEventListener("click", () => { void refreshNativeProxy(); });
    renderNativeProxy();
  }


  function otaSelectedTarget() {
    return Number($("ota-target").value) === 1 ? 1 : 0;
  }
  function renderOta() {
    const ota = state.otaStatus;
    const supported = state.connected && ota;
    const busy = state.otaUploading;
    const selected = $("ota-bin-file").files?.[0];
    $("ota-file-name").textContent = selected
      ? selected.name + " · " + selected.size.toLocaleString() + " bytes"
      : "No firmware image selected.";
    $("ota-bin-file").disabled = !supported || busy;
    $("ota-target").disabled = busy;
    $("ota-refresh").disabled = !state.connected || busy;
    $("ota-upload").disabled = !supported || busy || !selected ||
      ota.state === 1 || ota.state === 2;
    $("ota-abort").disabled = !supported || busy || ota.state !== 1;
    $("ota-status").textContent = !state.connected
      ? "Connect to check firmware update availability."
      : !ota ? "No OTA delivery service found. Flash the dual-slot pad variant first."
      : ota.state === 2 ? "Image verified, next boot slot selected. Restart the pad deliberately."
      : ota.state === 1 ? "Firmware transfer in progress. Keep the device powered."
      : ota.state === 3 ? "Last transfer failed, error code " + ota.error
      : ota.physical_confirmed ? "Physical confirmation is active. Device is ready to receive."
      : "Hold the device's OTA confirmation button to authorize a new transfer.";
  }
  async function refreshOta() {
    if (!state.connected) { state.otaStatus = null; renderOta(); return; }
    try { state.otaStatus = await invoke("read_ota_status", {
      target: otaSelectedTarget()
    }); }
    catch (error) {
      state.otaStatus = null;
      showToast("OTA status unavailable: " + errorMessage(error), true);
    }
    renderOta();
  }
  function wireOta() {
    $("ota-bin-file").addEventListener("change", renderOta);
    $("ota-target").addEventListener("change", () => {
      state.otaStatus = null;
      renderOta();
      void refreshOta();
    });
    $("ota-refresh").addEventListener("click", () => { void refreshOta(); });
    $("ota-upload").addEventListener("click", async () => {
      const file = $("ota-bin-file").files?.[0];
      if (!file || !state.connected || state.otaUploading) return;
      if (file.size < 512 || file.size > 1900544) {
        showToast("Application image must be 512 bytes to 1.81 MiB.", true);
        return;
      }
      state.otaUploading = true;
      renderOta();
      try {
        const data = [...new Uint8Array(await file.arrayBuffer())];
        if (data[0] !== 0xe9) throw Error("Invalid ESP32 application binary magic.");
        state.otaStatus = await invoke("upload_ota_image", {
          image: data, target: otaSelectedTarget()
        });
        $("ota-progress").value = 100;
        $("ota-progress-label").textContent = "100% · Image verified";
        showToast("OTA image staged and validated. Restart the selected board when ready.");
      } catch (error) {
        showToast("Firmware update failed: " + errorMessage(error), true);
        await refreshOta();
      } finally {
        state.otaUploading = false;
        renderOta();
      }
    });
    $("ota-abort").addEventListener("click", async () => {
      try {
        state.otaStatus = await invoke("abort_ota_update", {
          target: otaSelectedTarget()
        });
        showToast("Incomplete update discarded.");
      } catch (error) { showToast(errorMessage(error), true); }
      renderOta();
    });
    renderOta();
  }

  function renderTimeline() {
    const status = state.timelineStatus;
    const mode = status?.mode ?? 0;
    const ready = Boolean(state.connected && status);
    const nativeReady = Boolean(status?.native_ready);
    const idle = Boolean(status?.physical_neutral);
    $("timeline-record").disabled = !ready || !nativeReady || mode === 3;
    $("timeline-stop").disabled = !ready || mode !== 1;
    $("timeline-play").disabled = !ready || !nativeReady || !idle ||
      mode !== 2 || status.count < 2;
    $("timeline-cancel").disabled = !ready || mode !== 3;
    $("timeline-clear").disabled = !ready || mode === 3;
    $("timeline-refresh").disabled = !state.connected;
    const label = ["Empty", "Capturing", "Ready", "Replaying"][mode] || "Unknown";
    $("timeline-status").textContent = !state.connected
      ? "Connect to configure diagnostic replay."
      : !status ? "This firmware has no diagnostic replay service."
      : label + " · " + status.count + "/128 captured states · " +
        (status.duration_ms / 1000).toFixed(2) + " s · " +
        (nativeReady ? "Native USB connected" : "Native USB not ready") +
        (idle ? "" : " · Physical input active");
  }

  async function refreshTimeline() {
    if (!state.connected || state.timelinePending) {
      if (!state.connected) { state.timelineStatus = null; renderTimeline(); }
      return;
    }
    state.timelinePending = true;
    try {
      state.timelineStatus = await invoke("get_diagnostic_timeline");
    } catch (error) {
      state.timelineStatus = null;
      showToast("Cannot read diagnostic timeline: " + errorMessage(error), true);
    } finally {
      state.timelinePending = false;
      renderTimeline();
    }
  }

  function wireTimeline() {
    for (const [id, command, message] of [
      ["timeline-record", 1, "Physical sequence recording started."],
      ["timeline-stop", 2, "Sequence captured in device RAM."],
      ["timeline-play", 3, "Diagnostic sequence playback started."],
      ["timeline-cancel", 4, "Diagnostic playback stopped."],
      ["timeline-clear", 5, "Recorded sequence cleared."]
    ]) {
      $(id).addEventListener("click", async () => {
        if (!state.connected || state.timelinePending) return;
        state.timelinePending = true;
        $(id).disabled = true;
        try {
          state.timelineStatus = await invoke("control_diagnostic_timeline", { command });
          showToast(message);
        } catch (error) {
          showToast(errorMessage(error), true);
        } finally {
          state.timelinePending = false;
          renderTimeline();
        }
      });
    }
    $("timeline-refresh").addEventListener("click", () => { void refreshTimeline(); });
    renderTimeline();
  }

  function renderTraceStatus() {
    const status = state.traceStatus;
    const compatible = Boolean(state.connected && status);
    $("trace-start").disabled = !compatible || status.enabled;
    $("trace-stop").disabled = !compatible || !status.enabled;
    $("trace-export").disabled = !compatible || status.enabled || status.next === status.oldest;
    $("trace-clear").disabled = !compatible;
    $("trace-status").textContent = !state.connected
      ? "Connect to a compatible bridge to enable tracing."
      : !status
        ? "This firmware does not expose input trace capture. Update s3pad firmware."
        : (status.enabled ? "Recording" : "Stopped") + " · " +
          (status.next - status.oldest) + " / " + status.capacity +
          " records · " + status.overwritten + " overwritten";
  }

  async function refreshTraceStatus() {
    if (!state.connected) { state.traceStatus = null; renderTraceStatus(); return; }
    try {
      state.traceStatus = await invoke("get_trace_status");
    } catch (error) {
      state.traceStatus = null;
      showToast("Cannot read device trace status: " + errorMessage(error), true);
    }
    renderTraceStatus();
  }

  function decodeTraceSnapshot(snapshot) {
    let epoch = 0, previous = 0;
    const rows = [];
    for (const event of snapshot.records) {
      if (rows.length && event.timestamp_us < previous) epoch += 2 ** 32;
      previous = event.timestamp_us;
      const bytes = event.payload;
      const stage = event.stage === 1 ? "physical" : "emitted";
      const row = { timestamp_us: epoch + event.timestamp_us, stage };
      if (event.kind === 1) {
        row.kind = "keyboard";
        row.modifiers = bytes[0] || 0;
        row.keys = bytes.slice(2, 8).filter(v => v !== 0);
      } else if (event.kind === 3) {
        row.kind = "consumer";
        row.usage = ((bytes[1] || 0) << 8) | (bytes[0] || 0);
      } else if (event.kind === 2) {
        row.kind = "mouse";
        row.buttons = bytes[0] || 0;
        if (event.stage === 1 && bytes.length === 11) {
          const signed32 = n => ((bytes[n] || 0) |
              ((bytes[n + 1] || 0) << 8) |
              ((bytes[n + 2] || 0) << 16) |
              ((bytes[n + 3] || 0) << 24));
          row.dx = signed32(1);
          row.dy = signed32(5);
          row.wheel = ((bytes[10] << 8) | bytes[9]) << 16 >> 16;
        } else {
          const signed16 = n => (((bytes[n + 1] || 0) << 8) | (bytes[n] || 0)) << 16 >> 16;
          row.dx = signed16(1);
          row.dy = signed16(3);
          row.wheel = (bytes[5] || 0) << 24 >> 24;
        }
      } else continue;
      rows.push(JSON.stringify(row));
    }
    return rows.join("\n") + (rows.length ? "\n" : "");
  }

  function wireTrace() {
    $("trace-start").addEventListener("click", async () => {
      if (!state.traceStatus) return;
      try {
        state.traceStatus = await invoke("set_trace_enabled", { enabled: true });
        renderTraceStatus();
        showToast("Native input recording started.");
      } catch (error) { showToast(errorMessage(error), true); }
    });
    $("trace-stop").addEventListener("click", async () => {
      if (!state.traceStatus) return;
      try {
        state.traceStatus = await invoke("set_trace_enabled", { enabled: false });
        renderTraceStatus();
        showToast("Input trace stopped. You can export the snapshot.");
      } catch (error) { showToast(errorMessage(error), true); }
    });
    $("trace-clear").addEventListener("click", async () => {
      if (!state.traceStatus) return;
      try {
        state.traceStatus = await invoke("clear_trace");
        renderTraceStatus();
        showToast("Device trace cleared.");
      } catch (error) { showToast(errorMessage(error), true); }
    });
    $("trace-export").addEventListener("click", async () => {
      if (!state.traceStatus || state.traceStatus.enabled) return;
      $("trace-export").disabled = true;
      try {
        const snapshot = await invoke("read_trace_snapshot");
        const ndjson = decodeTraceSnapshot(snapshot);
        const url = URL.createObjectURL(new Blob([ndjson], { type: "application/x-ndjson" }));
        const a = document.createElement("a");
        a.href = url;
        a.download = "esp32-kk-native-trace.jsonl";
        document.body.append(a);
        a.click();
        a.remove();
        setTimeout(() => URL.revokeObjectURL(url), 1500);
        state.traceStatus = snapshot.status;
        showToast("Captured trace exported. It may contain pressed keys.");
      } catch (error) { showToast(errorMessage(error), true); }
      renderTraceStatus();
    });
    renderTraceStatus();
  }

  async function refreshTransportDiagnostics() {
    if (!state.connected || state.diagnosticsPending ||
        !$("view-diagnostics").classList.contains("is-visible")) return;
    state.diagnosticsPending = true;
    try {
      const diagnostics = await invoke("read_transport_diagnostics");
      if (!state.connected) return;
      if (!diagnostics) {
        $("transport-health-status").textContent = "Update the firmware for transport counters.";
        return;
      }
      $("transport-health-status").textContent = diagnostics.link_enabled
        ? "Read-only hardware diagnostics" : "Input link is not configured on this build.";
      $("transport-peer").textContent = diagnostics.link_enabled
        ? (diagnostics.peer_alive ? "Connected" : "No recent frames") : "Disabled";
      $("transport-usb").textContent = diagnostics.usb_mounted ? "Connected" : "Disconnected";
      $("transport-mode").textContent = diagnostics.usb_passthrough ? "Keyboard + mouse" : "XInput";
      $("transport-frames").textContent = diagnostics.received_frames.toLocaleString();
      $("transport-crc").textContent = diagnostics.crc_errors.toLocaleString();
      $("transport-gaps").textContent = diagnostics.sequence_gaps.toLocaleString();
      $("transport-timeouts").textContent = diagnostics.peer_timeouts.toLocaleString();
      $("transport-queued").textContent = diagnostics.queued_usb_reports.toLocaleString();
      $("transport-busy").textContent = diagnostics.busy_usb_reports.toLocaleString();
      const transfers = diagnostics.usb_completions;
      $("usb-completed").textContent = transfers
        ? transfers.completed.toLocaleString() : "Requires firmware update";
      $("usb-failed").textContent = transfers ? transfers.failed.toLocaleString() : "—";
      $("usb-last-us").textContent = transfers?.last_interval_us
        ? transfers.last_interval_us.toLocaleString() + " µs" : "—";
      $("usb-max-us").textContent = transfers?.max_interval_us
        ? transfers.max_interval_us.toLocaleString() + " µs" : "—";
      const transitions = diagnostics.transitions;
      $("native-source-overflow").textContent =
        transitions ? transitions.source_overflows.toLocaleString() : "Requires firmware update";
      $("native-output-overflow").textContent =
        transitions ? transitions.output_overflows.toLocaleString() : "—";
      $("native-queue-depth").textContent =
        transitions ? transitions.pending_transitions.toLocaleString() : "—";
      const host = diagnostics.host;
      $("host-input-state").textContent = !host
        ? "Unsupported firmware" : host.available ? "Reporting" : "Offline / stale";
      $("host-input-ifaces").textContent = host?.available ? host.interfaces.toLocaleString() : "—";
      $("host-input-reports").textContent = host?.available ? host.received_reports.toLocaleString() : "—";
      $("host-input-unhandled").textContent = host?.available ? host.unhandled_reports.toLocaleString() : "—";
      $("host-input-errors").textContent = host?.available ? host.transfer_errors.toLocaleString() : "—";
    } catch (error) {
      if (state.connected) {
        $("transport-health-status").textContent = `Transport read failed: ${errorMessage(error)}`;
      }
    } finally {
      state.diagnosticsPending = false;
    }
  }

  function bindRange(id, field) {
    $(id).addEventListener("input", () => {
      if (!state.profile) return;
      state.profile[field] = Number($(id).value);
      queueLiveWrite();
    });
  }

  function bindRangePair(minId, maxId, minField, maxField) {
    const sync = (changedMin) => {
      if (!state.profile) return;
      let minValue = Number($(minId).value);
      let maxValue = Number($(maxId).value);
      if (minValue > maxValue) {
        if (changedMin) {
          maxValue = minValue;
          $(maxId).value = String(maxValue);
        } else {
          minValue = maxValue;
          $(minId).value = String(minValue);
        }
      }
      state.profile[minField] = minValue;
      state.profile[maxField] = maxValue;
      queueLiveWrite();
    };
    $(minId).addEventListener("input", () => sync(true));
    $(maxId).addEventListener("input", () => sync(false));
  }

  function bindWalkBaseline() {
    $("walk-percent").addEventListener("input", () => {
      if (!state.profile) return;
      const baseline = Number($("walk-percent").value);
      let minValue = Number($("walk-min-radius").value);
      let maxValue = Number($("walk-max-radius").value);
      if (baseline < minValue) {
        minValue = baseline;
        $("walk-min-radius").value = String(minValue);
        state.profile.wasd_walk_min_percent = minValue;
      }
      if (baseline > maxValue) {
        maxValue = baseline;
        $("walk-max-radius").value = String(maxValue);
        state.profile.wasd_walk_max_percent = maxValue;
      }
      state.profile.walk_percent = baseline;
      updateValueLabels();
      queueLiveWrite();
    });
  }

  function bindWalkBounds() {
    const sync = (changedMin) => {
      if (!state.profile) return;
      let minValue = Number($("walk-min-radius").value);
      let maxValue = Number($("walk-max-radius").value);
      if (minValue > maxValue) {
        if (changedMin) {
          maxValue = minValue;
          $("walk-max-radius").value = String(maxValue);
        } else {
          minValue = maxValue;
          $("walk-min-radius").value = String(minValue);
        }
      }
      let baseline = Number($("walk-percent").value);
      baseline = Math.max(minValue, Math.min(maxValue, baseline));
      $("walk-percent").value = String(baseline);
      state.profile.walk_percent = baseline;
      state.profile.wasd_walk_min_percent = minValue;
      state.profile.wasd_walk_max_percent = maxValue;
      updateValueLabels();
      queueLiveWrite();
    };
    $("walk-min-radius").addEventListener("input", () => sync(true));
    $("walk-max-radius").addEventListener("input", () => sync(false));
  }


  function renderProfileBackup() {
    const ready = Boolean(state.connected && state.profile);
    $("backup-profile-name").textContent = PROFILE_NAMES[state.selectedProfile];
    for (const id of ["export-profile-json", "copy-profile-json", "import-profile-trigger"])
      $(id).disabled = !ready;
    $("profile-file-status").textContent = ready
      ? PROFILE_NAMES[state.selectedProfile] +
        (state.unsaved ? " · unsaved live changes" : " · synced with device")
      : "Connect to a bridge to import or export device-backed settings.";
  }

  async function profileJson() {
    if (!state.connected || !state.profile) throw Error("Connect to a bridge first.");
    await flushLiveWrite();
    await state.writeChain;
    const bundle = {
      format: "esp32-kk-profile",
      version: 1,
      profile: { ...state.profile, bindings: state.profile.bindings.slice() },
      actions: state.actions
        ? { ...state.actions, bindings: state.actions.bindings.slice() } : null,
      actionTiming: state.actionTiming ? { ...state.actionTiming } : null,
      extraTiming: state.extraTiming ? { ...state.extraTiming } : null,
      loader: state.loader ? { ...state.loader } : null,
      nativeAxes: state.nativeAxes ? { ...state.nativeAxes } : null
    };
    if (bundle.profile.index !== state.selectedProfile)
      throw Error("Profile selection changed during export.");
    return JSON.stringify(bundle, null, 2);
  }

  function validateImportedProfile(raw) {
    if (!raw || raw.format !== "esp32-kk-profile" || raw.version !== 1 ||
        !raw.profile || typeof raw.profile !== "object" ||
        !Array.isArray(raw.profile.bindings) || !state.profile ||
        raw.profile.bindings.length !== state.profile.bindings.length)
      throw Error("The file is not a compatible ESP32-KK profile backup.");
    for (const [key, value] of Object.entries(state.profile)) {
      if (!(key in raw.profile)) throw Error("Missing profile field: " + key);
      if (key === "bindings") {
        if (!raw.profile.bindings.every(b => Number.isInteger(b) && b >= 0 && b <= 12))
          throw Error("Invalid controller mappings.");
      } else if (typeof raw.profile[key] !== typeof value ||
                 (typeof value === "number" && !Number.isInteger(raw.profile[key]))) {
        throw Error("Invalid profile field: " + key);
      }
    }
    const next = {
      profile: { ...raw.profile, index: state.selectedProfile,
                 bindings: raw.profile.bindings.slice() },
      actions: state.actions,
      timing: state.actionTiming,
      extra: state.extraTiming,
      loader: state.loader,
      nativeAxes: state.nativeAxes,
      haveActions: false,
      haveTiming: false,
      haveExtra: false,
      haveLoader: false,
      haveNativeAxes: false
    };
    if (raw.actions !== null && raw.actions !== undefined) {
      if (!state.actions || !Array.isArray(raw.actions.bindings) ||
          (raw.actions.bindings.length !== state.actions.bindings.length &&
           raw.actions.bindings.length !== 5) ||
          !raw.actions.bindings.every(validActionCode) ||
          typeof raw.actions.enabled !== "boolean")
        throw Error("Unsupported or invalid movement action bindings.");
      const bound = raw.actions.bindings.filter(x => x !== 0);
      if (new Set(bound).size !== bound.length)
        throw Error("An action activation key is assigned more than once.");
      const importedBindings = raw.actions.bindings.slice();
      if (importedBindings.length === 5 && state.actions.bindings.length > 5) {
        const extras = DEFAULT_ACTION_BINDINGS.slice(5);
        for (const k of extras) importedBindings.push(k && importedBindings.includes(k) ? 0 : k);
      }
      next.actions = { ...raw.actions, index: state.selectedProfile,
                       bindings: importedBindings };
      next.haveActions = true;
    }
    if (raw.actionTiming !== null && raw.actionTiming !== undefined) {
      if (!state.actionTiming || typeof raw.actionTiming !== "object")
        throw Error("The connected firmware does not support action timing.");
      for (const {field,min,max} of ACTION_TIMING_FIELDS) {
        const value = raw.actionTiming[field];
        if (!Number.isInteger(value) || value < min || value > max)
          throw Error("Invalid movement timing field: " + field);
      }
      next.timing = { ...raw.actionTiming, index: state.selectedProfile };
      next.haveTiming = true;
    }
    if (raw.extraTiming !== null && raw.extraTiming !== undefined) {
      if (!state.extraTiming || typeof raw.extraTiming !== "object")
        throw Error("Connected firmware does not support expanded action timing.");
      for (const {field,min,max} of EXTRA_TIMING_FIELDS) {
        const value = raw.extraTiming[field];
        if (!Number.isInteger(value) || value < min || value > max)
          throw Error("Invalid extra timing field: " + field);
      }
      if (raw.extraTiming.utility_press_ms >= raw.extraTiming.loot_cadence_ms ||
          raw.extraTiming.utility_press_ms >= raw.extraTiming.inspect_cadence_ms)
        throw Error("Utility press duration must be shorter than repeat cadence.");
      next.extra = { ...raw.extraTiming, index: state.selectedProfile };
      next.haveExtra = true;
    }
    if (raw.loader !== null && raw.loader !== undefined) {
      if (!state.loader || typeof raw.loader !== "object")
        throw Error("Connected firmware does not support the native input policy.");
      if (!validateLoaderPolicy(raw.loader) ||
          ![4,6,27,29,44,224,225].includes(raw.loader.jump_key) ||
          ![4,6,27,29,44,224,225].includes(raw.loader.crouch_key) ||
          typeof raw.loader.strafe_chord !== "boolean")
        throw Error("Invalid loader input policy.");
      next.loader = { ...raw.loader, index: state.selectedProfile };
      next.haveLoader = true;
    }
    if (raw.nativeAxes !== null && raw.nativeAxes !== undefined) {
      if (!state.nativeAxes || typeof raw.nativeAxes !== "object" ||
          !["x_percent", "y_percent"].every(field =>
            Number.isInteger(raw.nativeAxes[field]) &&
            raw.nativeAxes[field] >= 25 && raw.nativeAxes[field] <= 400))
        throw Error("The connected firmware does not support this native axis configuration.");
      next.nativeAxes = { ...raw.nativeAxes, index: state.selectedProfile };
      next.haveNativeAxes = true;
    }
    return next;
  }

  async function importProfileJson(raw) {
    if (!state.connected || !state.profile) throw Error("Connect to a bridge first.");
    await flushLiveWrite();
    await state.writeChain;
    const next = validateImportedProfile(raw);
    const epoch = state.writeEpoch;
    const before = {
      profile: { ...state.profile, bindings: state.profile.bindings.slice() },
      actions: state.actions ? { ...state.actions, bindings: state.actions.bindings.slice() } : null,
      timing: state.actionTiming ? { ...state.actionTiming } : null,
      extra: state.extraTiming ? { ...state.extraTiming } : null,
      loader: state.loader ? { ...state.loader } : null,
      nativeAxes: state.nativeAxes ? { ...state.nativeAxes } : null
    };
    let profileWritten = false, actionsWritten = false, timingWritten = false;
    let extraWritten = false, loaderWritten = false, nativeAxesWritten = false;
    try {
      await invoke("write_profile", { profile: next.profile });
      profileWritten = true;
      if (next.haveActions) {
        await invoke("write_action_bindings", { actions: next.actions });
        actionsWritten = true;
      }
      if (next.haveTiming) {
        await invoke("write_action_timing", { timing: next.timing });
        timingWritten = true;
      }
      if (next.haveExtra) {
        await invoke("write_action_extra_timing", { timing: next.extra });
        extraWritten = true;
      }
      if (next.haveLoader) {
        await invoke("write_action_loader", { loader: next.loader });
        loaderWritten = true;
      }
      if (next.haveNativeAxes) {
        await invoke("write_native_axes", { scale: next.nativeAxes });
        nativeAxesWritten = true;
      }
      if (epoch !== state.writeEpoch) throw Error("The BLE session changed.");
      state.profile = next.profile;
      state.actions = next.actions;
      state.actionTiming = next.timing;
      state.extraTiming = next.extra;
      state.loader = next.loader;
      state.nativeAxes = next.nativeAxes;
      state.unsaved = true;
      syncProfileToForm();
      renderActionBindings();
      renderActionTiming();
      renderExtraTiming();
      renderActionLoader();
      renderNativeAxes();
      updateConnectionUi();
      showToast("Profile imported live. Save to device to persist.");
    } catch (error) {
      let restoreFailed = false;
      if (epoch === state.writeEpoch) {
        for (const [written, command, value] of [
          [nativeAxesWritten, "write_native_axes", {scale: before.nativeAxes}],
          [loaderWritten, "write_action_loader", {loader: before.loader}],
          [extraWritten, "write_action_extra_timing", {timing: before.extra}],
          [timingWritten, "write_action_timing", {timing: before.timing}],
          [actionsWritten, "write_action_bindings", {actions: before.actions}],
          [profileWritten, "write_profile", {profile: before.profile}]
        ]) {
          if (!written) continue;
          try { await invoke(command, value); } catch (_) { restoreFailed = true; }
        }
        state.profile = before.profile;
        state.actions = before.actions;
        state.actionTiming = before.timing;
        state.extraTiming = before.extra;
        state.loader = before.loader;
        state.nativeAxes = before.nativeAxes;
        syncProfileToForm();
        renderActionBindings();
        renderActionTiming();
        renderExtraTiming();
        renderActionLoader();
        renderNativeAxes();
        updateConnectionUi();
      }
      throw Error(errorMessage(error) +
        (restoreFailed ? "; rollback incomplete, reconnect and verify." : ""));
    }
  }

  function wireProfileBackup() {
    $("export-profile-json").addEventListener("click", async () => {
      try {
        const json = await profileJson();
        const url = URL.createObjectURL(new Blob([json], {type: "application/json"}));
        const a = document.createElement("a");
        a.href = url;
        a.download = "esp32-kk-" + PROFILE_NAMES[state.selectedProfile].toLowerCase() + ".json";
        document.body.append(a);
        a.click();
        a.remove();
        setTimeout(() => URL.revokeObjectURL(url), 1500);
        showToast("Export requested.");
      } catch (error) { showToast(errorMessage(error), true); }
    });
    $("copy-profile-json").addEventListener("click", async () => {
      try {
        await navigator.clipboard.writeText(await profileJson());
        showToast("Profile JSON copied.");
      } catch (error) { showToast(errorMessage(error), true); }
    });
    $("import-profile-trigger").addEventListener("click", () => $("import-profile-file").click());
    $("import-profile-file").addEventListener("change", async () => {
      const file = $("import-profile-file").files?.[0];
      $("import-profile-file").value = "";
      if (!file) return;
      if (file.size > 128 * 1024) {
        showToast("The profile exceeds 128 KiB.", true);
        return;
      }
      try { await importProfileJson(JSON.parse(await file.text())); }
      catch (error) { showToast(errorMessage(error), true); }
    });
    renderProfileBackup();
  }

  function wireUi() {
    buildMappings();
    wireLab();
    wireActionBindings();
    wireActionTiming();
    wireExtraTiming();
    wireActionLoader();
    wireNativeAxes();
    wireProfileBackup();
    wireTrace();
    wireTimeline();
    wireNativeProxy();
    wireOta();
    updateCurve();

    qsa(".nav-item").forEach((button) => {
      button.addEventListener("click", () => {
        qsa(".nav-item").forEach((item) => item.classList.toggle("is-active", item === button));
        qsa(".view").forEach((view) => view.classList.remove("is-visible"));
        $(`view-${button.dataset.view}`).classList.add("is-visible");
        if (button.dataset.view === "native") void refreshNativeProxy();
        if (button.dataset.view === "updates") void refreshOta();
        if (button.dataset.view === "diagnostics") {
          refreshTransportDiagnostics();
          void refreshTraceStatus();
          void refreshTimeline();
        }
        if (button.dataset.view !== "actions") {
          state.captureAction = null;
          renderActionBindings();
        }
      });
    });

    qsa(".profile-tab").forEach((button) => {
      button.addEventListener("click", () => loadProfile(Number(button.dataset.profile)));
    });

    $("connection-card").addEventListener("click", () => scanDevices(true));
    $("banner-connect").addEventListener("click", () => scanDevices(true));
    $("rescan-button").addEventListener("click", () => scanDevices(false));

    $("wasd-smoothing").addEventListener("change", () => {
      if (!state.profile) return;
      state.profile.wasd_smoothing = $("wasd-smoothing").checked;
      queueLiveWrite();
    });

    bindRange("wasd-attack", "wasd_attack_ms");
    bindRange("wasd-release", "wasd_release_ms");
    bindWalkBaseline();
    for (const [id, field] of [
      ["wasd-turn", "wasd_turn_ms"],
      ["wasd-ease", "wasd_ease_percent"],
      ["rotation-rate", "wasd_rotation_dps"],
      ["spring-response", "wasd_spring_response_ms"],
      ["radial-speed", "wasd_radial_speed_x100"],
      ["opening-variation", "wasd_opening_variation_x100"],
      ["variation-settle", "wasd_settle_ms"],
      ["held-drift", "wasd_held_drift_x100"],
      ["variation-pace", "wasd_variation_pace_ms"],
      ["held-radius-drift", "wasd_held_radius_drift_x100"],
      ["radial-variation-pace", "wasd_radius_variation_pace_ms"]
    ]) bindRange(id, field);
    bindRangePair("normal-min-radius", "normal-max-radius",
                  "wasd_normal_min_percent", "wasd_normal_max_percent");
    bindWalkBounds();
    $("wasd-model").addEventListener("change", () => {
      if (!state.profile) return;
      state.profile.wasd_model = Number($("wasd-model").value);
      updateModelUi();
      queueLiveWrite();
    });
    bindRange("mouse-scale", "mouse_scale_div");
    bindRange("mouse-smoothing", "mouse_smoothing_ms");
    bindRange("curve-strength", "mouse_curve_strength");
    bindRange("ads-percent", "ads_percent");
    bindRange("ads-blend", "ads_blend_ms");
    bindRange("wheel-pulse", "wheel_pulse_ms");

    $("wheel-up").addEventListener("change", () => {
      if (!state.profile) return;
      state.profile.wheel_up_button = Number($("wheel-up").value);
      queueLiveWrite();
    });
    $("wheel-down").addEventListener("change", () => {
      if (!state.profile) return;
      state.profile.wheel_down_button = Number($("wheel-down").value);
      queueLiveWrite();
    });

    $("save-profile").addEventListener("click", async () => {
      try {
        await flushLiveWrite();
        const info = await enqueueSessionCommand("save_profiles");
        state.info = info;
        state.unsaved = info.dirty;
        updateConnectionUi();
        updateInfoUi();
        showToast("Profiles saved to the ESP32.");
      } catch (error) {
        showToast(errorMessage(error), true);
      }
    });

    $("activate-profile").addEventListener("click", async () => {
      try {
        await flushLiveWrite();
        const index = state.selectedProfile;
        state.info = await enqueueSessionCommand("activate_profile", { index });
        updateInfoUi();
        updateConnectionUi();
        showToast(`${PROFILE_NAMES[index]} is now active.`);
      } catch (error) {
        showToast(errorMessage(error), true);
      }
    });

    $("reset-profile").addEventListener("click", async () => {
      if (!state.connected || state.hydrating) return;
      const index = state.selectedProfile;
      const name = PROFILE_NAMES[index];
      if (!window.confirm(`Reset ${name} to firmware defaults? Only this profile will be saved; other profiles' unsaved edits remain unsaved.`))
        return;
      clearTimeout(state.liveWriteTimer);
      state.liveWriteTimer = null;
      const epoch = state.writeEpoch;
      let resetApplied = false;
      state.hydrating = true;
      updateConnectionUi();
      try {
        await enqueueSessionCommand("reset_profile", { index });
        resetApplied = true;
        await loadProfile(index, true, false);
        if (epoch !== state.writeEpoch) return;
        state.info = await invoke("get_bridge_info");
        if (epoch !== state.writeEpoch) return;
        state.unsaved = state.info.dirty;
        updateInfoUi();
        showToast(`${name} reset to defaults. Other pending edits were not saved.`);
      } catch (error) {
        if (resetApplied && epoch === state.writeEpoch) {
          // Never allow an old form to write back over a successfully reset profile.
          state.profile = null;
          state.actions = null;
          state.actionTiming = null;
          state.extraTiming = null;
    state.loader = null;
          state.nativeAxes = null;
        }
        showToast(errorMessage(error) + (resetApplied ? " Reconnect to verify the reset." : ""), true);
      } finally {
        state.hydrating = false;
        updateConnectionUi();
      }
    });

    updateConnectionUi();
    updateInfoUi();
  }

  async function bootstrap() {
    wireUi();

    await listen("ota-progress", (event) => {
      if (!state.otaUploading) return;
      const { sent, total } = event.payload;
      const pct = total > 0 ? Math.round(100 * sent / total) : 0;
      $("ota-progress").value = pct;
      $("ota-progress-label").textContent = String(pct) + "% · " +
        Number(sent).toLocaleString() + " / " + Number(total).toLocaleString() + " bytes";
    });

    await listen("bridge-telemetry", (event) => {
      updateTelemetry(event.payload);
    });

    await listen("bridge-disconnected", () => {
      if (state.connecting) return;
      state.writeEpoch++;
      state.profileLoadId++;
      clearTimeout(state.liveWriteTimer);
      state.liveWriteTimer = null;
      if (!state.connected && !state.connecting) return;
      state.connected = false;
      state.connecting = false;
      state.info = null;
      state.profile = null;
      state.actions = null;
      state.actionTiming = null;
      state.extraTiming = null;
    state.loader = null;
      state.nativeAxes = null;
      state.captureAction = null;
      state.unsaved = false;
      state.hydrating = false;
      updateConnectionUi();
      updateInfoUi();
      showToast("BLE settings link disconnected.", true);
    });

    await listen("bridge-connected", (event) => {
      if (state.connecting) return;
      state.info = event.payload;
      updateInfoUi();
    });

    scanDevices(false, true).catch(() => {});
    /* Low-rate, read-only BLE polling. No serial COM port or high-rate USB traffic. */
    setInterval(refreshTransportDiagnostics, 3000);
    setInterval(() => {
      if (state.connected && $("view-diagnostics").classList.contains("is-visible") &&
          state.timelineStatus &&
          (state.timelineStatus.mode === 1 || state.timelineStatus.mode === 3))
        void refreshTimeline();
    }, 1200);
  }

  bootstrap();
})();
