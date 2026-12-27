use std::{
    collections::HashMap,
    sync::{
        atomic::{AtomicU64, Ordering},
        Arc,
    },
    time::Duration,
};

use btleplug::{
    api::{Central, Characteristic, Manager as _, Peripheral as _, ScanFilter, WriteType},
    platform::{Adapter, Manager, Peripheral},
};
use futures::StreamExt;
use serde::{Deserialize, Serialize};
use sha2::{Digest, Sha256};
use tauri::{AppHandle, Emitter, State};
use tokio::{sync::Mutex, time};
use uuid::Uuid;

const SERVICE_UUID: Uuid = Uuid::from_u128(0xf3641400_00b0_4240_ba50_05ca45bf8abc);
const INFO_UUID: Uuid = Uuid::from_u128(0xf3641401_00b0_4240_ba50_05ca45bf8abc);
const SETTINGS_UUID: Uuid = Uuid::from_u128(0xf3641402_00b0_4240_ba50_05ca45bf8abc);
const BINDINGS_UUID: Uuid = Uuid::from_u128(0xf3641403_00b0_4240_ba50_05ca45bf8abc);
const CONTROL_UUID: Uuid = Uuid::from_u128(0xf3641404_00b0_4240_ba50_05ca45bf8abc);
const TELEMETRY_UUID: Uuid = Uuid::from_u128(0xf3641405_00b0_4240_ba50_05ca45bf8abc);
const MOTION_UUID: Uuid = Uuid::from_u128(0xf3641406_00b0_4240_ba50_05ca45bf8abc);
const VARIATION_UUID: Uuid = Uuid::from_u128(0xf3641407_00b0_4240_ba50_05ca45bf8abc);
const RADIAL_UUID: Uuid = Uuid::from_u128(0xf3641408_00b0_4240_ba50_05ca45bf8abc);
const DIAGNOSTICS_UUID: Uuid = Uuid::from_u128(0xf3641409_00b0_4240_ba50_05ca45bf8abc);
const HOST_DIAGNOSTICS_UUID: Uuid = Uuid::from_u128(0xf364140a_00b0_4240_ba50_05ca45bf8abc);
const ACTION_BINDINGS_UUID: Uuid = Uuid::from_u128(0xf364140b_00b0_4240_ba50_05ca45bf8abc);
const ACTION_BINDINGS_V2_UUID: Uuid = Uuid::from_u128(0xf3641417_00b0_4240_ba50_05ca45bf8abc);
const ACTION_EXTRA_TIMING_UUID: Uuid = Uuid::from_u128(0xf3641418_00b0_4240_ba50_05ca45bf8abc);
const ACTION_LOADER_UUID: Uuid = Uuid::from_u128(0xf3641419_00b0_4240_ba50_05ca45bf8abc);
const ACTION_TIMING_UUID: Uuid = Uuid::from_u128(0xf364140c_00b0_4240_ba50_05ca45bf8abc);
const TRANSITION_DIAGNOSTICS_UUID: Uuid = Uuid::from_u128(0xf364140d_00b0_4240_ba50_05ca45bf8abc);
const TRACE_CONTROL_UUID: Uuid = Uuid::from_u128(0xf364140e_00b0_4240_ba50_05ca45bf8abc);
const TRACE_RECORD_UUID: Uuid = Uuid::from_u128(0xf364140f_00b0_4240_ba50_05ca45bf8abc);
const NATIVE_PROXY_UUID: Uuid = Uuid::from_u128(0xf3641410_00b0_4240_ba50_05ca45bf8abc);
const OTA_CONTROL_UUID: Uuid = Uuid::from_u128(0xf3641411_00b0_4240_ba50_05ca45bf8abc);
const OTA_DATA_UUID: Uuid = Uuid::from_u128(0xf3641412_00b0_4240_ba50_05ca45bf8abc);
const NATIVE_AXES_UUID: Uuid = Uuid::from_u128(0xf3641413_00b0_4240_ba50_05ca45bf8abc);
const USB_COMPLETIONS_UUID: Uuid = Uuid::from_u128(0xf3641414_00b0_4240_ba50_05ca45bf8abc);
const DIAGNOSTIC_TIMELINE_UUID: Uuid = Uuid::from_u128(0xf3641415_00b0_4240_ba50_05ca45bf8abc);
const PHYSICAL_IDENTITY_UUID: Uuid = Uuid::from_u128(0xf3641416_00b0_4240_ba50_05ca45bf8abc);

const CTRL_SELECT_EDIT: u8 = 0x01;
const CTRL_ACTIVATE: u8 = 0x02;
const CTRL_SAVE_ALL: u8 = 0x03;
const CTRL_RESET_EDIT: u8 = 0x04;
const CTRL_RESET_ALL: u8 = 0x05;

#[derive(Clone)]
struct BleConnection {
    peripheral: Peripheral,
    info: Characteristic,
    settings: Characteristic,
    bindings: Characteristic,
    motion: Option<Characteristic>,
    variation: Option<Characteristic>,
    radial: Option<Characteristic>,
    diagnostics: Option<Characteristic>,
    host_diagnostics: Option<Characteristic>,
    transition_diagnostics: Option<Characteristic>,
    usb_completions: Option<Characteristic>,
    trace_control: Option<Characteristic>,
    trace_record: Option<Characteristic>,
    diagnostic_timeline: Option<Characteristic>,
    native_proxy: Option<Characteristic>,
    physical_identity: Option<Characteristic>,
    native_axes: Option<Characteristic>,
    ota_control: Option<Characteristic>,
    ota_data: Option<Characteristic>,
    action_bindings: Option<Characteristic>,
    action_extra_timing: Option<Characteristic>,
    action_loader: Option<Characteristic>,
    action_timing: Option<Characteristic>,
    control: Characteristic,
    telemetry: Characteristic,
}

#[derive(Clone)]
struct AppState {
    adapter: Arc<Mutex<Option<Adapter>>>,
    devices: Arc<Mutex<HashMap<String, Peripheral>>>,
    connection: Arc<Mutex<Option<BleConnection>>>,
    session: Arc<AtomicU64>,
}

impl Default for AppState {
    fn default() -> Self {
        Self {
            adapter: Arc::new(Mutex::new(None)),
            devices: Arc::new(Mutex::new(HashMap::new())),
            connection: Arc::new(Mutex::new(None)),
            session: Arc::new(AtomicU64::new(0)),
        }
    }
}

#[derive(Debug, Clone, Serialize)]
struct DeviceSummary {
    id: String,
    name: String,
    rssi: Option<i16>,
}

#[derive(Debug, Clone, Serialize)]
struct BridgeInfo {
    protocol_version: u8,
    profile_count: u8,
    active_profile: u8,
    edit_profile: u8,
    dirty: bool,
    telemetry_supported: bool,
    telemetry_hz: u8,
    profile_schema_version: u16,
    firmware_version: String,
}

#[derive(Debug, Clone, Serialize, Deserialize)]
struct ProfileConfig {
    index: u8,
    wasd_smoothing: bool,
    wasd_attack_ms: u16,
    wasd_release_ms: u16,
    walk_percent: u8,
    wasd_model: u8,
    wasd_turn_ms: u16,
    wasd_ease_percent: u8,
    wasd_rotation_dps: u16,
    wasd_spring_response_ms: u16,
    wasd_radial_speed_x100: u16,
    wasd_opening_variation_x100: u16,
    wasd_settle_ms: u16,
    wasd_held_drift_x100: u16,
    wasd_variation_pace_ms: u16,
    wasd_normal_min_percent: u8,
    wasd_normal_max_percent: u8,
    wasd_walk_min_percent: u8,
    wasd_walk_max_percent: u8,
    wasd_held_radius_drift_x100: u16,
    wasd_radius_variation_pace_ms: u16,
    mouse_scale_div: u16,
    mouse_smoothing_ms: u16,
    mouse_curve_strength: u8,
    ads_percent: u8,
    ads_blend_ms: u16,
    wheel_up_button: u8,
    wheel_down_button: u8,
    wheel_pulse_ms: u16,
    bindings: Vec<u8>,
}

#[derive(Debug, Clone, Serialize, Deserialize)]
struct ActionBindings {
    index: u8,
    enabled: bool,
    bindings: Vec<u8>,
}

fn encode_action_bindings(map: &ActionBindings) -> Result<Vec<u8>, String> {
    if map.index >= 3 || (map.bindings.len() != 5 && map.bindings.len() != 13) {
        return Err("invalid action-profile index or binding count".to_string());
    }
    let mut output = vec![0u8; 3 + map.bindings.len()];
    output[0] = if map.bindings.len() == 5 { 1 } else { 2 };
    output[1] = map.index;
    output[2] = u8::from(map.enabled);
    for (i, &code) in map.bindings.iter().enumerate() {
        if !(code == 0
            || code == 0x80
            || code == 0x81
            || ((4..=0x52).contains(&code)
                && ![0x04, 0x07, 0x16, 0x1a, 0x29, 0x2c].contains(&code)))
        {
            return Err("choose a supported key that is not WASD, Space, or Escape".to_string());
        }
        if code != 0 && map.bindings[..i].contains(&code) {
            return Err("two actions cannot share the same activation key".to_string());
        }
        output[i + 3] = code;
    }
    Ok(output)
}
fn decode_action_bindings(data: &[u8]) -> Result<ActionBindings, String> {
    if (data.len() != 8 && data.len() != 16)
        || data.first() != Some(&(if data.len() == 8 { 1 } else { 2 }))
        || data[1] >= 3
        || data[2] > 1
    {
        return Err("unsupported action bindings packet".to_string());
    }
    let map = ActionBindings {
        index: data[1],
        enabled: data[2] != 0,
        bindings: data[3..].to_vec(),
    };
    encode_action_bindings(&map)?;
    Ok(map)
}

#[derive(Debug, Clone, Serialize, Deserialize)]
struct NativeAxisScale {
    index: u8,
    x_percent: u16,
    y_percent: u16,
}

fn encode_native_axes(scale: &NativeAxisScale) -> Result<[u8; 6], String> {
    if scale.index >= 3
        || !(25..=400).contains(&scale.x_percent)
        || !(25..=400).contains(&scale.y_percent)
    {
        return Err("native HID mouse scale must be 25-400%".to_string());
    }
    let mut packet = [1, scale.index, 0, 0, 0, 0];
    packet[2..4].copy_from_slice(&scale.x_percent.to_le_bytes());
    packet[4..6].copy_from_slice(&scale.y_percent.to_le_bytes());
    Ok(packet)
}

fn decode_native_axes(packet: &[u8]) -> Result<NativeAxisScale, String> {
    if packet.len() != 6 || packet[0] != 1 {
        return Err("unsupported native HID axis scale packet".to_string());
    }
    let scale = NativeAxisScale {
        index: packet[1],
        x_percent: u16::from_le_bytes([packet[2], packet[3]]),
        y_percent: u16::from_le_bytes([packet[4], packet[5]]),
    };
    encode_native_axes(&scale)?;
    Ok(scale)
}

#[derive(Debug, Clone, Serialize, Deserialize)]
struct ActionTiming {
    index: u8,
    tap_pulse_ms: u16,
    tap_duration_ms: u16,
    neo_step_ms: u16,
    bunny_period_ms: u16,
    bunny_down_ms: u16,
    super_stagger_ms: u16,
    super_hold_ms: u16,
    mantle_jump_gap_ms: u16,
}

fn encode_action_timing(t: &ActionTiming) -> Result<[u8; 18], String> {
    if t.index >= 3
        || !(2..=100).contains(&t.tap_pulse_ms)
        || !(50..=500).contains(&t.tap_duration_ms)
        || !(5..=250).contains(&t.neo_step_ms)
        || !(40..=500).contains(&t.bunny_period_ms)
        || !(2..=30).contains(&t.bunny_down_ms)
        || t.bunny_down_ms >= t.bunny_period_ms
        || !(1..=25).contains(&t.super_stagger_ms)
        || !(30..=120).contains(&t.super_hold_ms)
        || t.super_stagger_ms >= t.super_hold_ms
        || !(2..=150).contains(&t.mantle_jump_gap_ms)
    {
        return Err("movement-action timing is out of range".to_string());
    }
    let mut packet = [0u8; 18];
    packet[0] = 1;
    packet[1] = t.index;
    let values = [
        t.tap_pulse_ms,
        t.tap_duration_ms,
        t.neo_step_ms,
        t.bunny_period_ms,
        t.bunny_down_ms,
        t.super_stagger_ms,
        t.super_hold_ms,
        t.mantle_jump_gap_ms,
    ];
    for (i, value) in values.iter().enumerate() {
        packet[2 + i * 2..4 + i * 2].copy_from_slice(&value.to_le_bytes());
    }
    Ok(packet)
}

fn decode_action_timing(packet: &[u8]) -> Result<ActionTiming, String> {
    if packet.len() != 18 || packet[0] != 1 {
        return Err("unsupported movement-action timing packet".to_string());
    }
    let value = |i: usize| u16::from_le_bytes([packet[2 + 2 * i], packet[3 + 2 * i]]);
    let t = ActionTiming {
        index: packet[1],
        tap_pulse_ms: value(0),
        tap_duration_ms: value(1),
        neo_step_ms: value(2),
        bunny_period_ms: value(3),
        bunny_down_ms: value(4),
        super_stagger_ms: value(5),
        super_hold_ms: value(6),
        mantle_jump_gap_ms: value(7),
    };
    encode_action_timing(&t)?;
    Ok(t)
}

#[derive(Debug, Clone, Serialize, Deserialize)]
struct ActionExtraTiming {
    index: u8,
    bridge_step_ms: u16,
    yuki_step_ms: u16,
    raf_step_ms: u16,
    loot_cadence_ms: u16,
    inspect_cadence_ms: u16,
    finisher_hold_ms: u16,
    armour_step_ms: u16,
    utility_press_ms: u16,
}
fn encode_action_extra_timing(t: &ActionExtraTiming) -> Result<[u8; 18], String> {
    if t.index >= 3
        || !(5..=250).contains(&t.bridge_step_ms)
        || !(5..=250).contains(&t.yuki_step_ms)
        || !(5..=250).contains(&t.raf_step_ms)
        || !(30..=500).contains(&t.loot_cadence_ms)
        || !(30..=500).contains(&t.inspect_cadence_ms)
        || !(100..=1500).contains(&t.finisher_hold_ms)
        || !(20..=400).contains(&t.armour_step_ms)
        || !(2..=90).contains(&t.utility_press_ms)
        || t.utility_press_ms >= t.loot_cadence_ms
        || t.utility_press_ms >= t.inspect_cadence_ms
    {
        return Err("extra-action timing is out of range".to_string());
    }
    let mut data = [0u8; 18];
    data[0] = 1;
    data[1] = t.index;
    for (i, v) in [
        t.bridge_step_ms,
        t.yuki_step_ms,
        t.raf_step_ms,
        t.loot_cadence_ms,
        t.inspect_cadence_ms,
        t.finisher_hold_ms,
        t.armour_step_ms,
        t.utility_press_ms,
    ]
    .iter()
    .enumerate()
    {
        data[2 + i * 2..4 + i * 2].copy_from_slice(&v.to_le_bytes());
    }
    Ok(data)
}
fn decode_action_extra_timing(data: &[u8]) -> Result<ActionExtraTiming, String> {
    if data.len() != 18 || data[0] != 1 {
        return Err("unsupported extra-action timing packet".to_string());
    }
    let v = |i: usize| u16::from_le_bytes([data[2 + i * 2], data[3 + i * 2]]);
    let t = ActionExtraTiming {
        index: data[1],
        bridge_step_ms: v(0),
        yuki_step_ms: v(1),
        raf_step_ms: v(2),
        loot_cadence_ms: v(3),
        inspect_cadence_ms: v(4),
        finisher_hold_ms: v(5),
        armour_step_ms: v(6),
        utility_press_ms: v(7),
    };
    encode_action_extra_timing(&t)?;
    Ok(t)
}

#[derive(Debug, Clone, Serialize, Deserialize)]
struct ActionLoader {
    index: u8,
    fps_target: u16,
    jump_key: u8,
    crouch_key: u8,
    jump_press_ms: u8,
    crouch_press_ms: u8,
    strafe_chord: bool,
    strafe_directions: u8,
    socd_policy: u8,
}

fn valid_loader_output(code: u8) -> bool {
    ((4..=0x52).contains(&code) && code != 0x29) || (0xe0..=0xe7).contains(&code)
}
fn encode_action_loader(v: &ActionLoader) -> Result<[u8; 11], String> {
    if v.index >= 3
        || (v.fps_target != 0 && !(60..=360).contains(&v.fps_target))
        || !valid_loader_output(v.jump_key)
        || !valid_loader_output(v.crouch_key)
        || !(1..=30).contains(&v.jump_press_ms)
        || !(1..=30).contains(&v.crouch_press_ms)
        || (v.fps_target != 0 && u32::from(v.jump_press_ms) * u32::from(v.fps_target) >= 1000)
        || ![4, 8].contains(&v.strafe_directions)
        || v.socd_policy > 2
    {
        return Err("invalid native input timing or key assignment".into());
    }
    let fps = v.fps_target.to_le_bytes();
    Ok([
        1,
        v.index,
        fps[0],
        fps[1],
        v.jump_key,
        v.crouch_key,
        v.jump_press_ms,
        v.crouch_press_ms,
        u8::from(v.strafe_chord),
        v.strafe_directions,
        v.socd_policy,
    ])
}
fn decode_action_loader(data: &[u8]) -> Result<ActionLoader, String> {
    if data.len() != 11 || data[0] != 1 || data[8] > 1 {
        return Err("unsupported action loader packet".into());
    }
    let v = ActionLoader {
        index: data[1],
        fps_target: u16::from_le_bytes([data[2], data[3]]),
        jump_key: data[4],
        crouch_key: data[5],
        jump_press_ms: data[6],
        crouch_press_ms: data[7],
        strafe_chord: data[8] != 0,
        strafe_directions: data[9],
        socd_policy: data[10],
    };
    encode_action_loader(&v)?;
    Ok(v)
}

#[derive(Debug, Clone, Serialize)]
struct Telemetry {
    active_profile: u8,
    lx: i8,
    ly: i8,
    rx: i8,
    ry: i8,
    raw_dx: i16,
    raw_dy: i16,
    ema_x: i16,
    ema_y: i16,
    ads_percent: u8,
    saturated: bool,
    passthrough: bool,
}

#[derive(Debug, Clone, Serialize)]
struct HostInputDiagnostics {
    available: bool,
    interfaces: u8,
    received_reports: u16,
    unhandled_reports: u16,
    transfer_errors: u16,
    age_ms: u16,
}

fn decode_host_input_diagnostics(data: &[u8]) -> Result<HostInputDiagnostics, String> {
    if data.len() != 12 || data[0] != 1 {
        return Err("unsupported physical HID host diagnostics packet".to_string());
    }
    Ok(HostInputDiagnostics {
        available: data[1] & 1 != 0,
        interfaces: data[2],
        received_reports: u16::from_le_bytes([data[4], data[5]]),
        unhandled_reports: u16::from_le_bytes([data[6], data[7]]),
        transfer_errors: u16::from_le_bytes([data[8], data[9]]),
        age_ms: u16::from_le_bytes([data[10], data[11]]),
    })
}

#[derive(Debug, Clone, Serialize)]
struct NativeTransitionDiagnostics {
    active: bool,
    source_overflows: u32,
    output_overflows: u32,
    pending_transitions: u8,
}

fn decode_native_transition_diagnostics(
    data: &[u8],
) -> Result<NativeTransitionDiagnostics, String> {
    if data.len() != 12 || data[0] != 1 {
        return Err("unsupported native transition diagnostics packet".to_string());
    }
    Ok(NativeTransitionDiagnostics {
        active: data[1] & 1 != 0,
        source_overflows: u32::from_le_bytes([data[2], data[3], data[4], data[5]]),
        output_overflows: u32::from_le_bytes([data[6], data[7], data[8], data[9]]),
        pending_transitions: data[10],
    })
}

#[derive(Debug, Clone, Serialize)]
struct DiagnosticTimelineStatus {
    mode: u8,
    count: u16,
    cursor: u16,
    duration_ms: u32,
    cancelled: u8,
    native_ready: bool,
    physical_neutral: bool,
}

fn decode_timeline_status(bytes: &[u8]) -> Result<DiagnosticTimelineStatus, String> {
    if bytes.len() != 12 || bytes[0] != 1 || bytes[1] > 3 || bytes[11] & !3 != 0 {
        return Err("invalid diagnostic timeline status packet".to_string());
    }
    Ok(DiagnosticTimelineStatus {
        mode: bytes[1],
        count: u16::from_le_bytes([bytes[2], bytes[3]]),
        cursor: u16::from_le_bytes([bytes[4], bytes[5]]),
        duration_ms: u32::from_le_bytes([bytes[6], bytes[7], bytes[8], bytes[9]]),
        cancelled: bytes[10],
        native_ready: bytes[11] & 1 != 0,
        physical_neutral: bytes[11] & 2 != 0,
    })
}

#[derive(Debug, Clone, Serialize)]
struct PhysicalIdentityStatus {
    requested: bool,
    eligible: bool,
    active: bool,
    proxy_active: bool,
    interface_count: u8,
    source_address: u8,
    vid: u16,
    pid: u16,
    has_manufacturer: bool,
    has_product: bool,
    has_serial: bool,
}

fn decode_physical_identity(bytes: &[u8]) -> Result<PhysicalIdentityStatus, String> {
    if bytes.len() != 12 || bytes[0] != 1 || bytes[1] & !0x0f != 0 || bytes[11] != 0 {
        return Err("invalid physical HID identity status".to_string());
    }
    Ok(PhysicalIdentityStatus {
        requested: bytes[1] & 1 != 0,
        eligible: bytes[1] & 2 != 0,
        active: bytes[1] & 4 != 0,
        proxy_active: bytes[1] & 8 != 0,
        interface_count: bytes[2],
        source_address: bytes[3],
        vid: u16::from_le_bytes([bytes[4], bytes[5]]),
        pid: u16::from_le_bytes([bytes[6], bytes[7]]),
        has_manufacturer: bytes[8] != 0,
        has_product: bytes[9] != 0,
        has_serial: bytes[10] != 0,
    })
}

#[derive(Debug, Clone, Serialize)]
struct NativeProxyStatus {
    requested: bool,
    available: bool,
    active: bool,
    address: u8,
    interface_number: u8,
    descriptor_length: u16,
    dropped_reports: u32,
    interface_count: u8,
    interface_capacity: u8,
}
fn decode_native_proxy_status(bytes: &[u8]) -> Result<NativeProxyStatus, String> {
    if bytes.len() != 12 || bytes[0] != 1 || bytes[1] & !7 != 0 {
        return Err("invalid or unsupported native proxy status".to_string());
    }
    Ok(NativeProxyStatus {
        requested: bytes[1] & 1 != 0,
        available: bytes[1] & 2 != 0,
        active: bytes[1] & 4 != 0,
        address: bytes[2],
        interface_number: bytes[3],
        descriptor_length: u16::from_le_bytes([bytes[4], bytes[5]]),
        dropped_reports: u32::from_le_bytes([bytes[6], bytes[7], bytes[8], bytes[9]]),
        interface_count: if bytes[10] > 0 {
            bytes[10]
        } else {
            u8::from(bytes[1] & 2 != 0)
        },
        interface_capacity: if bytes[11] > 0 { bytes[11] } else { 1 },
    })
}

#[derive(Debug, Clone, Serialize)]
struct OtaStatus {
    state: u8,
    error: u8,
    hash_parts: u8,
    total_bytes: u32,
    received_bytes: u32,
    physical_confirmed: bool,
    partition: u8,
}
#[derive(Debug, Clone, Serialize)]
struct OtaProgress {
    sent: usize,
    total: usize,
}
fn decode_ota_status(payload: &[u8]) -> Result<OtaStatus, String> {
    if payload.len() != 20 || payload[0] != 1 || payload[1] > 3 {
        return Err("unsupported OTA status from device".to_string());
    }
    let read32 = |offset: usize| {
        u32::from_le_bytes([
            payload[offset],
            payload[offset + 1],
            payload[offset + 2],
            payload[offset + 3],
        ])
    };
    Ok(OtaStatus {
        state: payload[1],
        error: payload[2],
        hash_parts: payload[3],
        total_bytes: read32(4),
        received_bytes: read32(8),
        physical_confirmed: payload[12] == 1,
        partition: payload[13],
    })
}
async fn read_ota_from(conn: &BleConnection) -> Result<OtaStatus, String> {
    let ch = conn
        .ota_control
        .as_ref()
        .ok_or_else(|| "OTA is not available on this firmware".to_string())?;
    let bytes = conn
        .peripheral
        .read(ch)
        .await
        .map_err(|e| format!("cannot read firmware update status: {e}"))?;
    decode_ota_status(&bytes)
}
async fn ota_command(
    conn: &BleConnection,
    op: u8,
    payload: &[u8],
    target: u8,
) -> Result<(), String> {
    if target > 1 {
        return Err("unknown OTA target".to_string());
    }
    if payload.len() > 18 {
        return Err("OTA control payload exceeds BLE characteristic limit".to_string());
    }
    let ch = conn
        .ota_control
        .as_ref()
        .ok_or_else(|| "firmware OTA control characteristic is missing".to_string())?;
    let mut bytes = [0u8; 20];
    bytes[0] = 1;
    bytes[1] = op;
    bytes[18] = target;
    bytes[2..2 + payload.len()].copy_from_slice(payload);
    conn.peripheral
        .write(ch, &bytes, WriteType::WithResponse)
        .await
        .map_err(|e| format!("OTA operation {op} rejected: {e}"))
}
#[derive(Debug, Clone, Serialize)]
struct InputTraceStatus {
    enabled: bool,
    capacity: u16,
    oldest: u32,
    next: u32,
    overwritten: u32,
}
#[derive(Debug, Clone, Serialize)]
struct InputTraceRecord {
    sequence: u32,
    timestamp_us: u32,
    stage: u8,
    kind: u8,
    payload: Vec<u8>,
}
#[derive(Debug, Clone, Serialize)]
struct InputTraceSnapshot {
    status: InputTraceStatus,
    records: Vec<InputTraceRecord>,
}
fn parse_trace_status(data: &[u8]) -> Result<InputTraceStatus, String> {
    if data.len() != 16 || data[0] != 1 {
        return Err("unsupported device trace status".to_string());
    }
    let u32le = |i: usize| u32::from_le_bytes([data[i], data[i + 1], data[i + 2], data[i + 3]]);
    let oldest = u32le(4);
    let next = u32le(8);
    let capacity = u16::from_le_bytes([data[2], data[3]]);
    if capacity == 0 || capacity > 4096 || next < oldest || next - oldest > u32::from(capacity) {
        return Err("device trace status is internally inconsistent".to_string());
    }
    Ok(InputTraceStatus {
        enabled: data[1] == 1,
        capacity,
        oldest,
        next,
        overwritten: u32le(12),
    })
}
fn parse_trace_event(sequence: u32, data: &[u8]) -> Result<InputTraceRecord, String> {
    if data.len() != 20
        || data[0] != 1
        || !(1..=2).contains(&data[1])
        || !(1..=3).contains(&data[2])
        || data[3] == 0
        || data[3] > 12
    {
        return Err("invalid or unsupported input trace record".to_string());
    }
    Ok(InputTraceRecord {
        sequence,
        timestamp_us: u32::from_le_bytes([data[4], data[5], data[6], data[7]]),
        stage: data[1],
        kind: data[2],
        payload: data[8..8 + usize::from(data[3])].to_vec(),
    })
}
async fn trace_write(connection: &BleConnection, op: u8, argument: u32) -> Result<(), String> {
    let ch = connection
        .trace_control
        .as_ref()
        .ok_or_else(|| "update s3pad firmware to use device input tracing".to_string())?;
    let mut cmd = [0u8; 5];
    cmd[0] = op;
    cmd[1..5].copy_from_slice(&argument.to_le_bytes());
    connection
        .peripheral
        .write(ch, &cmd, WriteType::WithResponse)
        .await
        .map_err(|err| format!("cannot control input trace: {err}"))
}

#[derive(Debug, Clone, Serialize)]
struct UsbCompletionDiagnostics {
    completed: u32,
    failed: u32,
    last_interval_us: u32,
    max_interval_us: u32,
}

fn decode_usb_completions(packet: &[u8]) -> Result<UsbCompletionDiagnostics, String> {
    if packet.len() != 20 || packet[0] != 1 || packet[1] & !3 != 0 {
        return Err("unsupported USB completion diagnostics packet".to_string());
    }
    let word = |pos: usize| {
        u32::from_le_bytes([
            packet[pos],
            packet[pos + 1],
            packet[pos + 2],
            packet[pos + 3],
        ])
    };
    Ok(UsbCompletionDiagnostics {
        completed: word(4),
        failed: word(8),
        last_interval_us: word(12),
        max_interval_us: word(16),
    })
}

#[derive(Debug, Clone, Serialize)]
struct TransportDiagnostics {
    link_enabled: bool,
    peer_alive: bool,
    usb_mounted: bool,
    usb_passthrough: bool,
    received_frames: u32,
    crc_errors: u32,
    sequence_gaps: u32,
    peer_timeouts: u16,
    queued_usb_reports: u16,
    busy_usb_reports: u16,
    host: Option<HostInputDiagnostics>,
    transitions: Option<NativeTransitionDiagnostics>,
    usb_completions: Option<UsbCompletionDiagnostics>,
}

fn decode_transport_diagnostics(data: &[u8]) -> Result<TransportDiagnostics, String> {
    if data.len() != 20 || data[0] != 1 {
        return Err("unsupported transport diagnostics packet".to_string());
    }
    let word = |offset: usize| {
        u32::from_le_bytes([
            data[offset],
            data[offset + 1],
            data[offset + 2],
            data[offset + 3],
        ])
    };
    Ok(TransportDiagnostics {
        link_enabled: data[1] & 0x08 != 0,
        peer_alive: data[1] & 0x01 != 0,
        usb_mounted: data[1] & 0x04 != 0,
        usb_passthrough: data[1] & 0x02 != 0,
        received_frames: word(2),
        crc_errors: word(6),
        sequence_gaps: word(10),
        peer_timeouts: u16::from_le_bytes([data[14], data[15]]),
        queued_usb_reports: u16::from_le_bytes([data[16], data[17]]),
        busy_usb_reports: u16::from_le_bytes([data[18], data[19]]),
        host: None,
        transitions: None,
        usb_completions: None,
    })
}

fn get_u16(data: &[u8], offset: usize) -> Result<u16, String> {
    let bytes = data
        .get(offset..offset + 2)
        .ok_or_else(|| "short BLE response".to_string())?;
    Ok(u16::from_le_bytes([bytes[0], bytes[1]]))
}

fn put_u16(data: &mut [u8], offset: usize, value: u16) {
    let bytes = value.to_le_bytes();
    data[offset] = bytes[0];
    data[offset + 1] = bytes[1];
}

fn decode_info(data: &[u8]) -> Result<BridgeInfo, String> {
    if data.len() < 8 {
        return Err(format!("device info is only {} bytes", data.len()));
    }

    let firmware_version = if data.len() > 8 {
        let bytes = &data[8..];
        let end = bytes.iter().position(|b| *b == 0).unwrap_or(bytes.len());
        String::from_utf8_lossy(&bytes[..end]).trim().to_string()
    } else {
        String::new()
    };

    Ok(BridgeInfo {
        protocol_version: data[0],
        profile_count: data[1],
        active_profile: data[2],
        edit_profile: data[3],
        dirty: data[4] & 0x01 != 0,
        telemetry_supported: data[4] & 0x02 != 0,
        telemetry_hz: data[5],
        profile_schema_version: get_u16(data, 6)?,
        firmware_version,
    })
}

fn decode_profile(
    settings: &[u8],
    bindings: &[u8],
    motion: Option<&[u8]>,
    variation: Option<&[u8]>,
    radial: Option<&[u8]>,
) -> Result<ProfileConfig, String> {
    if settings.len() != 20 {
        return Err(format!(
            "settings response is {} bytes, expected 20",
            settings.len()
        ));
    }
    if bindings.len() != 15 {
        return Err(format!(
            "bindings response is {} bytes, expected 15",
            bindings.len()
        ));
    }
    if settings[0] != bindings[0] {
        return Err("settings and bindings refer to different profiles".to_string());
    }
    if let Some(data) = motion {
        if data.len() != 11 || data[0] != settings[0] {
            return Err(
                "extended steering data has an invalid length or profile index".to_string(),
            );
        }
    }
    if let Some(data) = variation {
        if data.len() != 9 || data[0] != settings[0] {
            return Err("motion variation data has an invalid length or profile index".to_string());
        }
    }
    if let Some(data) = radial {
        if data.len() != 9 || data[0] != settings[0] {
            return Err("radial variation data has an invalid length or profile index".to_string());
        }
    }

    Ok(ProfileConfig {
        index: settings[0],
        wasd_smoothing: settings[1] & 0x01 != 0,
        wasd_attack_ms: get_u16(settings, 2)?,
        wasd_release_ms: get_u16(settings, 4)?,
        walk_percent: settings[6],
        wasd_model: motion.map_or(0, |m| m[1]),
        wasd_turn_ms: motion.map_or(u16::from_le_bytes([settings[2], settings[3]]), |m| {
            u16::from_le_bytes([m[2], m[3]])
        }),
        wasd_ease_percent: motion.map_or(100, |m| m[4]),
        wasd_rotation_dps: motion.map_or(540, |m| u16::from_le_bytes([m[5], m[6]])),
        wasd_spring_response_ms: motion.map_or(90, |m| u16::from_le_bytes([m[7], m[8]])),
        wasd_radial_speed_x100: motion.map_or(600, |m| u16::from_le_bytes([m[9], m[10]])),
        wasd_opening_variation_x100: variation.map_or(900, |v| u16::from_le_bytes([v[1], v[2]])),
        wasd_settle_ms: variation.map_or(900, |v| u16::from_le_bytes([v[3], v[4]])),
        wasd_held_drift_x100: variation.map_or(80, |v| u16::from_le_bytes([v[5], v[6]])),
        wasd_variation_pace_ms: variation.map_or(750, |v| u16::from_le_bytes([v[7], v[8]])),
        wasd_normal_min_percent: radial.map_or(60, |v| v[1]),
        wasd_normal_max_percent: radial.map_or(100, |v| v[2]),
        wasd_walk_min_percent: radial.map_or(20, |v| v[3]),
        wasd_walk_max_percent: radial.map_or(45, |v| v[4]),
        wasd_held_radius_drift_x100: radial.map_or(150, |v| u16::from_le_bytes([v[5], v[6]])),
        wasd_radius_variation_pace_ms: radial.map_or(650, |v| u16::from_le_bytes([v[7], v[8]])),
        mouse_scale_div: get_u16(settings, 7)?,
        mouse_smoothing_ms: get_u16(settings, 9)?,
        mouse_curve_strength: settings[11],
        ads_percent: settings[12],
        ads_blend_ms: get_u16(settings, 13)?,
        wheel_up_button: settings[15],
        wheel_down_button: settings[16],
        wheel_pulse_ms: get_u16(settings, 17)?,
        bindings: bindings[1..].to_vec(),
    })
}

fn encode_settings(profile: &ProfileConfig) -> Result<[u8; 20], String> {
    validate_profile(profile)?;

    let mut data = [0u8; 20];
    data[0] = profile.index;
    data[1] = u8::from(profile.wasd_smoothing);
    put_u16(&mut data, 2, profile.wasd_attack_ms);
    put_u16(&mut data, 4, profile.wasd_release_ms);
    data[6] = profile.walk_percent;
    put_u16(&mut data, 7, profile.mouse_scale_div);
    put_u16(&mut data, 9, profile.mouse_smoothing_ms);
    data[11] = profile.mouse_curve_strength;
    data[12] = profile.ads_percent;
    put_u16(&mut data, 13, profile.ads_blend_ms);
    data[15] = profile.wheel_up_button;
    data[16] = profile.wheel_down_button;
    put_u16(&mut data, 17, profile.wheel_pulse_ms);
    Ok(data)
}

fn encode_motion(profile: &ProfileConfig) -> Result<[u8; 11], String> {
    validate_profile(profile)?;
    let mut data = [0u8; 11];
    data[0] = profile.index;
    data[1] = profile.wasd_model;
    put_u16(&mut data, 2, profile.wasd_turn_ms);
    data[4] = profile.wasd_ease_percent;
    put_u16(&mut data, 5, profile.wasd_rotation_dps);
    put_u16(&mut data, 7, profile.wasd_spring_response_ms);
    put_u16(&mut data, 9, profile.wasd_radial_speed_x100);
    Ok(data)
}

fn encode_variation(profile: &ProfileConfig) -> Result<[u8; 9], String> {
    validate_profile(profile)?;
    let mut data = [0u8; 9];
    data[0] = profile.index;
    put_u16(&mut data, 1, profile.wasd_opening_variation_x100);
    put_u16(&mut data, 3, profile.wasd_settle_ms);
    put_u16(&mut data, 5, profile.wasd_held_drift_x100);
    put_u16(&mut data, 7, profile.wasd_variation_pace_ms);
    Ok(data)
}

fn encode_radial(profile: &ProfileConfig) -> Result<[u8; 9], String> {
    validate_profile(profile)?;
    let mut data = [0u8; 9];
    data[0] = profile.index;
    data[1] = profile.wasd_normal_min_percent;
    data[2] = profile.wasd_normal_max_percent;
    data[3] = profile.wasd_walk_min_percent;
    data[4] = profile.wasd_walk_max_percent;
    put_u16(&mut data, 5, profile.wasd_held_radius_drift_x100);
    put_u16(&mut data, 7, profile.wasd_radius_variation_pace_ms);
    Ok(data)
}

fn encode_bindings(profile: &ProfileConfig) -> Result<[u8; 15], String> {
    validate_profile(profile)?;
    let mut data = [0u8; 15];
    data[0] = profile.index;
    data[1..].copy_from_slice(&profile.bindings);
    Ok(data)
}

fn validate_profile(profile: &ProfileConfig) -> Result<(), String> {
    if profile.index >= 3
        || profile.wasd_attack_ms > 250
        || profile.wasd_release_ms > 250
        || profile.wasd_model > 1
        || profile.wasd_turn_ms > 320
        || profile.wasd_ease_percent > 100
        || !(90..=1440).contains(&profile.wasd_rotation_dps)
        || !(15..=240).contains(&profile.wasd_spring_response_ms)
        || !(100..=1200).contains(&profile.wasd_radial_speed_x100)
        || profile.wasd_opening_variation_x100 > 1600
        || !(200..=2000).contains(&profile.wasd_settle_ms)
        || profile.wasd_held_drift_x100 > 250
        || !(200..=1500).contains(&profile.wasd_variation_pace_ms)
        || !(1..=100).contains(&profile.wasd_normal_min_percent)
        || !(profile.wasd_normal_min_percent..=100).contains(&profile.wasd_normal_max_percent)
        || !(1..=100).contains(&profile.wasd_walk_min_percent)
        || !(profile.wasd_walk_min_percent..=100).contains(&profile.wasd_walk_max_percent)
        || profile.wasd_held_radius_drift_x100 > 1000
        || !(200..=1500).contains(&profile.wasd_radius_variation_pace_ms)
        || !(1..=100).contains(&profile.walk_percent)
        || (profile.wasd_smoothing
            && !(profile.wasd_walk_min_percent..=profile.wasd_walk_max_percent)
                .contains(&profile.walk_percent))
        || !(1..=512).contains(&profile.mouse_scale_div)
        || profile.mouse_smoothing_ms > 500
        || profile.mouse_curve_strength > 100
        || !(1..=100).contains(&profile.ads_percent)
        || profile.ads_blend_ms > 250
        || profile.wheel_up_button > 12
        || profile.wheel_down_button > 12
        || !(1..=250).contains(&profile.wheel_pulse_ms)
        || profile.bindings.len() != 14
        || profile.bindings.iter().any(|button| *button > 12)
    {
        return Err("profile contains a value outside the firmware limits".to_string());
    }
    Ok(())
}

fn decode_telemetry(data: &[u8]) -> Result<Telemetry, String> {
    if data.len() != 16 {
        return Err(format!("telemetry is {} bytes, expected 16", data.len()));
    }
    Ok(Telemetry {
        active_profile: data[1],
        lx: data[2] as i8,
        ly: data[3] as i8,
        rx: data[4] as i8,
        ry: data[5] as i8,
        raw_dx: i16::from_le_bytes([data[6], data[7]]),
        raw_dy: i16::from_le_bytes([data[8], data[9]]),
        ema_x: i16::from_le_bytes([data[10], data[11]]),
        ema_y: i16::from_le_bytes([data[12], data[13]]),
        ads_percent: data[14],
        saturated: data[15] & 0x01 != 0,
        passthrough: data[15] & 0x02 != 0,
    })
}

fn find_characteristic(
    peripheral: &Peripheral,
    uuid: Uuid,
    label: &str,
) -> Result<Characteristic, String> {
    peripheral
        .characteristics()
        .into_iter()
        .find(|characteristic| characteristic.uuid == uuid)
        .ok_or_else(|| format!("bridge is missing the {label} characteristic"))
}

async fn read_info_from(connection: &BleConnection) -> Result<BridgeInfo, String> {
    let bytes = connection
        .peripheral
        .read(&connection.info)
        .await
        .map_err(|err| format!("cannot read device info: {err}"))?;
    let info = decode_info(&bytes)?;
    /* v3-v5 are already shipped by the firmware. Old desktop builds incorrectly
     * rejected them before exposing their settings. */
    if !(1..=5).contains(&info.protocol_version) {
        return Err(format!(
            "unsupported BLE configuration protocol {}",
            info.protocol_version
        ));
    }
    if info.protocol_version >= 2 && connection.motion.is_none() {
        return Err("bridge is missing extended steering settings".to_string());
    }
    if info.protocol_version >= 3 && connection.variation.is_none() {
        return Err("bridge is missing angular variation settings".to_string());
    }
    if info.protocol_version >= 4 && connection.radial.is_none() {
        return Err("bridge is missing radial variation settings".to_string());
    }
    Ok(info)
}

async fn send_control(
    connection: &BleConnection,
    command: u8,
    arg: Option<u8>,
) -> Result<(), String> {
    let payload = match arg {
        Some(value) => vec![command, value],
        None => vec![command],
    };
    connection
        .peripheral
        .write(&connection.control, &payload, WriteType::WithResponse)
        .await
        .map_err(|err| format!("configuration command failed: {err}"))
}

#[tauri::command]
async fn scan_bridges(state: State<'_, AppState>) -> Result<Vec<DeviceSummary>, String> {
    let manager = Manager::new()
        .await
        .map_err(|err| format!("cannot initialize Bluetooth: {err}"))?;
    let adapters = manager
        .adapters()
        .await
        .map_err(|err| format!("cannot enumerate Bluetooth adapters: {err}"))?;
    let adapter = adapters
        .into_iter()
        .next()
        .ok_or_else(|| "no Bluetooth adapter is available".to_string())?;

    adapter
        .start_scan(ScanFilter {
            services: vec![SERVICE_UUID],
        })
        .await
        .map_err(|err| format!("cannot start BLE scan: {err}"))?;
    time::sleep(Duration::from_millis(2200)).await;
    let _ = adapter.stop_scan().await;

    let peripherals = adapter
        .peripherals()
        .await
        .map_err(|err| format!("cannot read BLE scan results: {err}"))?;

    let mut summaries = Vec::new();
    let mut devices = HashMap::new();

    for peripheral in peripherals {
        let Some(properties) = peripheral
            .properties()
            .await
            .map_err(|err| format!("cannot read BLE device properties: {err}"))?
        else {
            continue;
        };

        let name = properties
            .local_name
            .clone()
            .unwrap_or_else(|| "KBM XInput Bridge".to_string());
        let service_match = properties.services.iter().any(|uuid| *uuid == SERVICE_UUID);
        let name_match = name.contains("KBM XInput");
        if !service_match && !name_match {
            continue;
        }

        let id = peripheral.id().to_string();
        summaries.push(DeviceSummary {
            id: id.clone(),
            name,
            rssi: properties.rssi,
        });
        devices.insert(id, peripheral);
    }

    summaries.sort_by(|a, b| b.rssi.unwrap_or(i16::MIN).cmp(&a.rssi.unwrap_or(i16::MIN)));
    *state.adapter.lock().await = Some(adapter);
    *state.devices.lock().await = devices;
    Ok(summaries)
}

#[tauri::command]
async fn connect_bridge(
    id: String,
    app: AppHandle,
    state: State<'_, AppState>,
) -> Result<BridgeInfo, String> {
    /* A device-picker reconnect must not leave the previous peripheral subscribed in the
     * background. Invalidate its notification task before establishing the new session. */
    state.session.fetch_add(1, Ordering::SeqCst);
    if let Some(old) = state.connection.lock().await.take() {
        let _ = old.peripheral.unsubscribe(&old.telemetry).await;
        if old.peripheral.is_connected().await.unwrap_or(false) {
            let _ = old.peripheral.disconnect().await;
        }
    }

    let peripheral = state
        .devices
        .lock()
        .await
        .get(&id)
        .cloned()
        .ok_or_else(|| "that device is no longer in the scan results".to_string())?;

    if !peripheral
        .is_connected()
        .await
        .map_err(|err| format!("cannot query connection state: {err}"))?
    {
        peripheral
            .connect()
            .await
            .map_err(|err| format!("cannot connect to bridge: {err}"))?;
    }

    peripheral
        .discover_services()
        .await
        .map_err(|err| format!("cannot discover bridge services: {err}"))?;

    let connection = BleConnection {
        info: find_characteristic(&peripheral, INFO_UUID, "info")?,
        settings: find_characteristic(&peripheral, SETTINGS_UUID, "settings")?,
        bindings: find_characteristic(&peripheral, BINDINGS_UUID, "bindings")?,
        motion: peripheral
            .characteristics()
            .into_iter()
            .find(|ch| ch.uuid == MOTION_UUID),
        variation: peripheral
            .characteristics()
            .into_iter()
            .find(|ch| ch.uuid == VARIATION_UUID),
        radial: peripheral
            .characteristics()
            .into_iter()
            .find(|ch| ch.uuid == RADIAL_UUID),
        diagnostics: peripheral
            .characteristics()
            .into_iter()
            .find(|ch| ch.uuid == DIAGNOSTICS_UUID),
        host_diagnostics: peripheral
            .characteristics()
            .into_iter()
            .find(|ch| ch.uuid == HOST_DIAGNOSTICS_UUID),
        action_bindings: peripheral
            .characteristics()
            .into_iter()
            .find(|ch| ch.uuid == ACTION_BINDINGS_V2_UUID)
            .or_else(|| {
                peripheral
                    .characteristics()
                    .into_iter()
                    .find(|ch| ch.uuid == ACTION_BINDINGS_UUID)
            }),
        transition_diagnostics: peripheral
            .characteristics()
            .into_iter()
            .find(|ch| ch.uuid == TRANSITION_DIAGNOSTICS_UUID),
        usb_completions: peripheral
            .characteristics()
            .into_iter()
            .find(|ch| ch.uuid == USB_COMPLETIONS_UUID),
        trace_control: peripheral
            .characteristics()
            .into_iter()
            .find(|ch| ch.uuid == TRACE_CONTROL_UUID),
        trace_record: peripheral
            .characteristics()
            .into_iter()
            .find(|ch| ch.uuid == TRACE_RECORD_UUID),
        diagnostic_timeline: peripheral
            .characteristics()
            .into_iter()
            .find(|ch| ch.uuid == DIAGNOSTIC_TIMELINE_UUID),
        native_proxy: peripheral
            .characteristics()
            .into_iter()
            .find(|ch| ch.uuid == NATIVE_PROXY_UUID),
        physical_identity: peripheral
            .characteristics()
            .into_iter()
            .find(|ch| ch.uuid == PHYSICAL_IDENTITY_UUID),
        native_axes: peripheral
            .characteristics()
            .into_iter()
            .find(|ch| ch.uuid == NATIVE_AXES_UUID),
        ota_control: peripheral
            .characteristics()
            .into_iter()
            .find(|ch| ch.uuid == OTA_CONTROL_UUID),
        ota_data: peripheral
            .characteristics()
            .into_iter()
            .find(|ch| ch.uuid == OTA_DATA_UUID),
        action_extra_timing: peripheral
            .characteristics()
            .into_iter()
            .find(|ch| ch.uuid == ACTION_EXTRA_TIMING_UUID),
        action_loader: peripheral
            .characteristics()
            .into_iter()
            .find(|ch| ch.uuid == ACTION_LOADER_UUID),
        action_timing: peripheral
            .characteristics()
            .into_iter()
            .find(|ch| ch.uuid == ACTION_TIMING_UUID),
        control: find_characteristic(&peripheral, CONTROL_UUID, "control")?,
        telemetry: find_characteristic(&peripheral, TELEMETRY_UUID, "telemetry")?,
        peripheral: peripheral.clone(),
    };

    let info = read_info_from(&connection).await?;

    let mut notifications = peripheral
        .notifications()
        .await
        .map_err(|err| format!("cannot open telemetry stream: {err}"))?;
    peripheral
        .subscribe(&connection.telemetry)
        .await
        .map_err(|err| format!("cannot subscribe to telemetry: {err}"))?;

    let session_id = state.session.fetch_add(1, Ordering::SeqCst) + 1;
    *state.connection.lock().await = Some(connection.clone());

    let session = state.session.clone();
    let connection_slot = state.connection.clone();
    let event_app = app.clone();
    tokio::spawn(async move {
        while let Some(notification) = notifications.next().await {
            if session.load(Ordering::SeqCst) != session_id {
                return;
            }
            if notification.uuid == TELEMETRY_UUID {
                if let Ok(telemetry) = decode_telemetry(&notification.value) {
                    let _ = event_app.emit("bridge-telemetry", telemetry);
                }
            }
        }

        if session.load(Ordering::SeqCst) == session_id {
            *connection_slot.lock().await = None;
            let _ = event_app.emit("bridge-disconnected", ());
        }
    });

    let _ = app.emit("bridge-connected", info.clone());
    Ok(info)
}

#[tauri::command]
async fn disconnect_bridge(app: AppHandle, state: State<'_, AppState>) -> Result<(), String> {
    state.session.fetch_add(1, Ordering::SeqCst);
    let connection = state.connection.lock().await.take();
    if let Some(connection) = connection {
        let _ = connection
            .peripheral
            .unsubscribe(&connection.telemetry)
            .await;
        if connection.peripheral.is_connected().await.unwrap_or(false) {
            connection
                .peripheral
                .disconnect()
                .await
                .map_err(|err| format!("cannot disconnect bridge: {err}"))?;
        }
    }
    let _ = app.emit("bridge-disconnected", ());
    Ok(())
}

#[tauri::command]
async fn get_bridge_info(state: State<'_, AppState>) -> Result<BridgeInfo, String> {
    let guard = state.connection.lock().await;
    let connection = guard
        .as_ref()
        .ok_or_else(|| "bridge is not connected".to_string())?;
    read_info_from(connection).await
}

#[tauri::command]
async fn read_transport_diagnostics(
    state: State<'_, AppState>,
) -> Result<Option<TransportDiagnostics>, String> {
    let guard = state.connection.lock().await;
    let connection = guard
        .as_ref()
        .ok_or_else(|| "bridge is not connected".to_string())?;
    let Some(characteristic) = connection.diagnostics.as_ref() else {
        return Ok(None); // Older firmware: diagnostics are optional.
    };
    let payload = connection
        .peripheral
        .read(characteristic)
        .await
        .map_err(|err| format!("cannot read transport diagnostics: {err}"))?;
    let mut diagnostics = decode_transport_diagnostics(&payload)?;
    if let Some(host_characteristic) = connection.host_diagnostics.as_ref() {
        let host_payload = connection
            .peripheral
            .read(host_characteristic)
            .await
            .map_err(|err| format!("cannot read physical USB host diagnostics: {err}"))?;
        diagnostics.host = Some(decode_host_input_diagnostics(&host_payload)?);
    }
    if let Some(transition_characteristic) = connection.transition_diagnostics.as_ref() {
        let transition_packet = connection
            .peripheral
            .read(transition_characteristic)
            .await
            .map_err(|err| format!("cannot read native input transition counters: {err}"))?;
        diagnostics.transitions = Some(decode_native_transition_diagnostics(&transition_packet)?);
    }
    if let Some(ch) = connection.usb_completions.as_ref() {
        let packet = connection
            .peripheral
            .read(ch)
            .await
            .map_err(|err| format!("cannot read USB completion counters: {err}"))?;
        diagnostics.usb_completions = Some(decode_usb_completions(&packet)?);
    }
    Ok(Some(diagnostics))
}

#[tauri::command]
async fn read_ota_status(
    target: Option<u8>,
    state: State<'_, AppState>,
) -> Result<Option<OtaStatus>, String> {
    let guard = state.connection.lock().await;
    let conn = guard
        .as_ref()
        .ok_or_else(|| "bridge is not connected".to_string())?;
    if conn.ota_control.is_none() || conn.ota_data.is_none() {
        return Ok(None);
    }
    ota_command(conn, 7, &[], target.unwrap_or(0)).await?;
    Ok(Some(read_ota_from(conn).await?))
}

#[tauri::command]
async fn upload_ota_image(
    image: Vec<u8>,
    target: u8,
    app: AppHandle,
    state: State<'_, AppState>,
) -> Result<OtaStatus, String> {
    if image.len() < 512 || image.len() > 1_900_544 || image[0] != 0xe9 {
        return Err("Select an ESP32 application .bin that fits the OTA partition".to_string());
    }
    let guard = state.connection.lock().await;
    let conn = guard
        .as_ref()
        .ok_or_else(|| "bridge is not connected".to_string())?;
    let data_ch = conn
        .ota_data
        .as_ref()
        .ok_or_else(|| "the device does not support BLE OTA image delivery".to_string())?;
    ota_command(conn, 7, &[], target).await?;
    let status = read_ota_from(conn).await?;
    if !status.physical_confirmed {
        return Err(
            "Hold the device's physical OTA confirmation button before starting".to_string(),
        );
    }
    if status.state == 1 || status.state == 2 {
        return Err(
            "Device has an active or already validated update; abort or reboot first".to_string(),
        );
    }
    let image_len =
        u32::try_from(image.len()).map_err(|_| "firmware image is too large".to_string())?;
    const PAD_MARKER: &[u8] = b"ESP32KK_OTA_PAD_ROLE_V1";
    const INPUT_MARKER: &[u8] = b"ESP32KK_OTA_INPUT_ROLE_V1";
    let contains = |needle: &[u8]| image.windows(needle.len()).any(|window| window == needle);
    let valid_role = match target {
        0 => contains(PAD_MARKER) && !contains(INPUT_MARKER),
        1 => contains(INPUT_MARKER) && !contains(PAD_MARKER),
        _ => false,
    };
    if !valid_role {
        return Err("firmware is missing the matching pad/input OTA image role marker".to_string());
    }
    let digest = Sha256::digest(&image);
    ota_command(conn, 1, &image_len.to_le_bytes(), target).await?;
    let send_result: Result<(), String> = async {
        for (idx, block) in image.chunks(16).enumerate() {
            let offset = idx * 16;
            let mut packet = Vec::with_capacity(20);
            packet.extend_from_slice(&(offset as u32).to_le_bytes());
            packet.extend_from_slice(block);
            conn.peripheral
                .write(data_ch, &packet, WriteType::WithResponse)
                .await
                .map_err(|e| format!("firmware write at offset {offset} failed: {e}"))?;
            if idx % 64 == 0 || offset + block.len() == image.len() {
                let _ = app.emit(
                    "ota-progress",
                    OtaProgress {
                        sent: offset + block.len(),
                        total: image.len(),
                    },
                );
            }
        }
        ota_command(conn, 2, &digest[..16], target).await?;
        ota_command(conn, 3, &digest[16..], target).await?;
        ota_command(conn, 4, &[], target).await?;
        Ok(())
    }
    .await;
    if let Err(reason) = send_result {
        let _ = ota_command(conn, 5, &[], target).await;
        return Err(reason);
    }
    let status = read_ota_from(conn).await?;
    if status.state != 2 || status.received_bytes != image_len {
        return Err(format!(
            "device did not validate the complete OTA image; error {}",
            status.error
        ));
    }
    Ok(status)
}

#[tauri::command]
async fn abort_ota_update(
    target: Option<u8>,
    state: State<'_, AppState>,
) -> Result<OtaStatus, String> {
    let guard = state.connection.lock().await;
    let conn = guard
        .as_ref()
        .ok_or_else(|| "bridge is not connected".to_string())?;
    ota_command(conn, 7, &[], target.unwrap_or(0)).await?;
    ota_command(conn, 5, &[], target.unwrap_or(0)).await?;
    read_ota_from(conn).await
}

#[tauri::command]
async fn get_diagnostic_timeline(
    state: State<'_, AppState>,
) -> Result<Option<DiagnosticTimelineStatus>, String> {
    let guard = state.connection.lock().await;
    let connection = guard
        .as_ref()
        .ok_or_else(|| "bridge is not connected".to_string())?;
    let Some(ch) = connection.diagnostic_timeline.as_ref() else {
        return Ok(None);
    };
    let bytes = connection
        .peripheral
        .read(ch)
        .await
        .map_err(|err| format!("cannot read diagnostic timeline state: {err}"))?;
    Ok(Some(decode_timeline_status(&bytes)?))
}

#[tauri::command]
async fn control_diagnostic_timeline(
    command: u8,
    state: State<'_, AppState>,
) -> Result<DiagnosticTimelineStatus, String> {
    if !(1..=5).contains(&command) {
        return Err("invalid timeline control command".to_string());
    }
    let guard = state.connection.lock().await;
    let connection = guard
        .as_ref()
        .ok_or_else(|| "bridge is not connected".to_string())?;
    let ch = connection
        .diagnostic_timeline
        .as_ref()
        .ok_or_else(|| "update the pad firmware for diagnostic timeline controls".to_string())?;
    connection
        .peripheral
        .write(ch, &[1, command], WriteType::WithResponse)
        .await
        .map_err(|err| format!("could not control diagnostic timeline: {err}"))?;
    let bytes = connection
        .peripheral
        .read(ch)
        .await
        .map_err(|err| format!("cannot read back diagnostic timeline state: {err}"))?;
    Ok(decode_timeline_status(&bytes)?)
}

#[tauri::command]
async fn read_physical_identity_status(
    state: State<'_, AppState>,
) -> Result<Option<PhysicalIdentityStatus>, String> {
    let guard = state.connection.lock().await;
    let connection = guard
        .as_ref()
        .ok_or_else(|| "bridge is not connected".to_string())?;
    let Some(ch) = connection.physical_identity.as_ref() else {
        return Ok(None);
    };
    let packet = connection
        .peripheral
        .read(ch)
        .await
        .map_err(|err| format!("cannot read physical HID identity: {err}"))?;
    Ok(Some(decode_physical_identity(&packet)?))
}

#[tauri::command]
async fn set_physical_identity(
    enabled: bool,
    state: State<'_, AppState>,
) -> Result<PhysicalIdentityStatus, String> {
    let guard = state.connection.lock().await;
    let connection = guard
        .as_ref()
        .ok_or_else(|| "bridge is not connected".to_string())?;
    let ch = connection
        .physical_identity
        .as_ref()
        .ok_or_else(|| "physical HID identity requires updated two-wire firmware".to_string())?;
    connection
        .peripheral
        .write(ch, &[1, u8::from(enabled)], WriteType::WithResponse)
        .await
        .map_err(|err| format!("cannot choose attached device identity: {err}"))?;
    let status = decode_physical_identity(
        &connection
            .peripheral
            .read(ch)
            .await
            .map_err(|err| format!("cannot confirm physical HID identity: {err}"))?,
    )?;
    if status.requested != enabled {
        return Err("device did not retain requested physical HID identity".to_string());
    }
    Ok(status)
}

#[tauri::command]
async fn read_native_proxy_status(
    state: State<'_, AppState>,
) -> Result<Option<NativeProxyStatus>, String> {
    let guard = state.connection.lock().await;
    let connection = guard
        .as_ref()
        .ok_or_else(|| "bridge is not connected".to_string())?;
    let Some(ch) = connection.native_proxy.as_ref() else {
        return Ok(None);
    };
    let bytes = connection
        .peripheral
        .read(ch)
        .await
        .map_err(|err| format!("cannot read native proxy state: {err}"))?;
    Ok(Some(decode_native_proxy_status(&bytes)?))
}

#[tauri::command]
async fn set_native_proxy(
    enabled: bool,
    state: State<'_, AppState>,
) -> Result<NativeProxyStatus, String> {
    let guard = state.connection.lock().await;
    let connection = guard
        .as_ref()
        .ok_or_else(|| "bridge is not connected".to_string())?;
    let ch = connection
        .native_proxy
        .as_ref()
        .ok_or_else(|| "proxy transport is not supported on this firmware".to_string())?;
    connection
        .peripheral
        .write(ch, &[1, u8::from(enabled)], WriteType::WithResponse)
        .await
        .map_err(|err| format!("could not select native proxy backend: {err}"))?;
    let bytes = connection
        .peripheral
        .read(ch)
        .await
        .map_err(|err| format!("cannot verify native proxy state: {err}"))?;
    let status = decode_native_proxy_status(&bytes)?;
    if status.requested != enabled {
        return Err("device did not retain the requested native backend".to_string());
    }
    Ok(status)
}

#[tauri::command]
async fn get_trace_status(state: State<'_, AppState>) -> Result<Option<InputTraceStatus>, String> {
    let guard = state.connection.lock().await;
    let connection = guard
        .as_ref()
        .ok_or_else(|| "bridge is not connected".to_string())?;
    let Some(ch) = connection.trace_control.as_ref() else {
        return Ok(None);
    };
    let bytes = connection
        .peripheral
        .read(ch)
        .await
        .map_err(|err| format!("cannot read trace status: {err}"))?;
    Ok(Some(parse_trace_status(&bytes)?))
}

#[tauri::command]
async fn set_trace_enabled(
    enabled: bool,
    state: State<'_, AppState>,
) -> Result<InputTraceStatus, String> {
    let guard = state.connection.lock().await;
    let connection = guard
        .as_ref()
        .ok_or_else(|| "bridge is not connected".to_string())?;
    trace_write(connection, if enabled { 1 } else { 2 }, 0).await?;
    let ch = connection
        .trace_control
        .as_ref()
        .ok_or_else(|| "trace unsupported".to_string())?;
    let bytes = connection
        .peripheral
        .read(ch)
        .await
        .map_err(|err| format!("cannot verify trace status: {err}"))?;
    let status = parse_trace_status(&bytes)?;
    if status.enabled != enabled {
        return Err("device failed to apply trace recording state".to_string());
    }
    Ok(status)
}

#[tauri::command]
async fn clear_trace(state: State<'_, AppState>) -> Result<InputTraceStatus, String> {
    let guard = state.connection.lock().await;
    let connection = guard
        .as_ref()
        .ok_or_else(|| "bridge is not connected".to_string())?;
    trace_write(connection, 3, 0).await?;
    let ch = connection
        .trace_control
        .as_ref()
        .ok_or_else(|| "trace unsupported".to_string())?;
    let bytes = connection
        .peripheral
        .read(ch)
        .await
        .map_err(|err| format!("cannot verify cleared trace: {err}"))?;
    let status = parse_trace_status(&bytes)?;
    if status.next != 0 || status.overwritten != 0 {
        return Err("device did not clear the trace".to_string());
    }
    Ok(status)
}

#[tauri::command]
async fn read_trace_snapshot(state: State<'_, AppState>) -> Result<InputTraceSnapshot, String> {
    let guard = state.connection.lock().await;
    let connection = guard
        .as_ref()
        .ok_or_else(|| "bridge is not connected".to_string())?;
    let status_ch = connection
        .trace_control
        .as_ref()
        .ok_or_else(|| "the connected firmware does not support input tracing".to_string())?;
    let record_ch = connection
        .trace_record
        .as_ref()
        .ok_or_else(|| "trace record characteristic not found".to_string())?;
    let initial = connection
        .peripheral
        .read(status_ch)
        .await
        .map_err(|err| format!("cannot read trace status: {err}"))?;
    let status = parse_trace_status(&initial)?;
    if status.enabled {
        return Err("Stop recording before exporting a stable snapshot".to_string());
    }
    let mut records = Vec::with_capacity((status.next - status.oldest) as usize);
    for sequence in status.oldest..status.next {
        trace_write(connection, 4, sequence).await?;
        let bytes = connection
            .peripheral
            .read(record_ch)
            .await
            .map_err(|err| format!("trace record {sequence} could not be read: {err}"))?;
        records.push(parse_trace_event(sequence, &bytes)?);
    }
    Ok(InputTraceSnapshot { status, records })
}

#[tauri::command]
async fn read_profile(index: u8, state: State<'_, AppState>) -> Result<ProfileConfig, String> {
    if index >= 3 {
        return Err("profile index is out of range".to_string());
    }

    let guard = state.connection.lock().await;
    let connection = guard
        .as_ref()
        .ok_or_else(|| "bridge is not connected".to_string())?;

    send_control(connection, CTRL_SELECT_EDIT, Some(index)).await?;
    let settings = connection
        .peripheral
        .read(&connection.settings)
        .await
        .map_err(|err| format!("cannot read profile tuning: {err}"))?;
    let bindings = connection
        .peripheral
        .read(&connection.bindings)
        .await
        .map_err(|err| format!("cannot read profile mappings: {err}"))?;
    let motion = if let Some(ch) = &connection.motion {
        Some(
            connection
                .peripheral
                .read(ch)
                .await
                .map_err(|err| format!("cannot read extended steering settings: {err}"))?,
        )
    } else {
        None
    };
    let variation = if let Some(ch) = &connection.variation {
        Some(
            connection
                .peripheral
                .read(ch)
                .await
                .map_err(|err| format!("cannot read motion variation settings: {err}"))?,
        )
    } else {
        None
    };
    let radial = if let Some(ch) = &connection.radial {
        Some(
            connection
                .peripheral
                .read(ch)
                .await
                .map_err(|err| format!("cannot read radial variation settings: {err}"))?,
        )
    } else {
        None
    };
    decode_profile(
        &settings,
        &bindings,
        motion.as_deref(),
        variation.as_deref(),
        radial.as_deref(),
    )
}

#[tauri::command]
async fn write_profile(profile: ProfileConfig, state: State<'_, AppState>) -> Result<(), String> {
    let settings = encode_settings(&profile)?;
    let bindings = encode_bindings(&profile)?;
    let motion = encode_motion(&profile)?;
    let variation = encode_variation(&profile)?;
    let radial = encode_radial(&profile)?;
    let guard = state.connection.lock().await;
    let connection = guard
        .as_ref()
        .ok_or_else(|| "bridge is not connected".to_string())?;

    /* A profile uses two GATT characteristics. Snapshot the old values so that
     * a partial write or failed readback cannot silently leave mixed settings. */
    send_control(connection, CTRL_SELECT_EDIT, Some(profile.index)).await?;
    let previous_settings = connection
        .peripheral
        .read(&connection.settings)
        .await
        .map_err(|err| format!("cannot snapshot profile tuning: {err}"))?;
    let previous_bindings = connection
        .peripheral
        .read(&connection.bindings)
        .await
        .map_err(|err| format!("cannot snapshot profile bindings: {err}"))?;
    let previous_motion = if let Some(ch) = &connection.motion {
        Some(
            connection
                .peripheral
                .read(ch)
                .await
                .map_err(|err| format!("cannot snapshot steering values: {err}"))?,
        )
    } else {
        None
    };
    let previous_variation = if let Some(ch) = &connection.variation {
        Some(
            connection
                .peripheral
                .read(ch)
                .await
                .map_err(|err| format!("cannot snapshot variation values: {err}"))?,
        )
    } else {
        None
    };
    let previous_radial = if let Some(ch) = &connection.radial {
        Some(
            connection
                .peripheral
                .read(ch)
                .await
                .map_err(|err| format!("cannot snapshot radial variation values: {err}"))?,
        )
    } else {
        None
    };
    if previous_settings.len() != settings.len()
        || previous_bindings.len() != bindings.len()
        || previous_motion
            .as_ref()
            .is_some_and(|data| data.len() != motion.len())
        || previous_variation
            .as_ref()
            .is_some_and(|data| data.len() != variation.len())
        || previous_radial
            .as_ref()
            .is_some_and(|data| data.len() != radial.len())
    {
        return Err("bridge profile schema differs from desktop app".to_string());
    }

    let apply_result: Result<(), String> = async {
        connection
            .peripheral
            .write(&connection.settings, &settings, WriteType::WithResponse)
            .await
            .map_err(|err| format!("cannot update profile tuning: {err}"))?;
        connection
            .peripheral
            .write(&connection.bindings, &bindings, WriteType::WithResponse)
            .await
            .map_err(|err| format!("cannot update profile mappings: {err}"))?;
        if let Some(ch) = &connection.motion {
            connection
                .peripheral
                .write(ch, &motion, WriteType::WithResponse)
                .await
                .map_err(|err| format!("cannot update steering values: {err}"))?;
        }
        if let Some(ch) = &connection.variation {
            connection
                .peripheral
                .write(ch, &variation, WriteType::WithResponse)
                .await
                .map_err(|err| format!("cannot update variation values: {err}"))?;
        }
        if let Some(ch) = &connection.radial {
            connection
                .peripheral
                .write(ch, &radial, WriteType::WithResponse)
                .await
                .map_err(|err| format!("cannot update radial variation values: {err}"))?;
        }
        let stored_settings = connection
            .peripheral
            .read(&connection.settings)
            .await
            .map_err(|err| format!("cannot verify profile tuning: {err}"))?;
        let stored_bindings = connection
            .peripheral
            .read(&connection.bindings)
            .await
            .map_err(|err| format!("cannot verify profile mappings: {err}"))?;
        let stored_motion = if let Some(ch) = &connection.motion {
            Some(
                connection
                    .peripheral
                    .read(ch)
                    .await
                    .map_err(|err| format!("cannot verify steering values: {err}"))?,
            )
        } else {
            None
        };
        let stored_variation = if let Some(ch) = &connection.variation {
            Some(
                connection
                    .peripheral
                    .read(ch)
                    .await
                    .map_err(|err| format!("cannot verify variation values: {err}"))?,
            )
        } else {
            None
        };
        let stored_radial = if let Some(ch) = &connection.radial {
            Some(
                connection
                    .peripheral
                    .read(ch)
                    .await
                    .map_err(|err| format!("cannot verify radial variation values: {err}"))?,
            )
        } else {
            None
        };
        if stored_settings != settings
            || stored_bindings != bindings
            || stored_motion
                .as_deref()
                .is_some_and(|data| data != motion.as_slice())
            || stored_variation
                .as_deref()
                .is_some_and(|data| data != variation.as_slice())
            || stored_radial
                .as_deref()
                .is_some_and(|data| data != radial.as_slice())
        {
            return Err("bridge returned different values after profile update".to_string());
        }
        Ok(())
    }
    .await;

    if let Err(reason) = apply_result {
        /* Rollback is best effort: the BLE link itself may be gone. Surface a
         * separate error if restoration could not be confirmed. */
        let restore_settings = connection
            .peripheral
            .write(
                &connection.settings,
                &previous_settings,
                WriteType::WithResponse,
            )
            .await;
        let restore_bindings = connection
            .peripheral
            .write(
                &connection.bindings,
                &previous_bindings,
                WriteType::WithResponse,
            )
            .await;
        let restore_motion = if let (Some(ch), Some(data)) = (&connection.motion, &previous_motion)
        {
            connection
                .peripheral
                .write(ch, data, WriteType::WithResponse)
                .await
        } else {
            Ok(())
        };
        let restore_variation =
            if let (Some(ch), Some(data)) = (&connection.variation, &previous_variation) {
                connection
                    .peripheral
                    .write(ch, data, WriteType::WithResponse)
                    .await
            } else {
                Ok(())
            };
        let restore_radial = if let (Some(ch), Some(data)) = (&connection.radial, &previous_radial)
        {
            connection
                .peripheral
                .write(ch, data, WriteType::WithResponse)
                .await
        } else {
            Ok(())
        };
        if restore_settings.is_err()
            || restore_bindings.is_err()
            || restore_motion.is_err()
            || restore_variation.is_err()
            || restore_radial.is_err()
        {
            return Err(format!(
                "{reason}; rollback failed, reconnect and verify the profile"
            ));
        }
        return Err(format!("{reason}; previous profile values were restored"));
    }
    Ok(())
}

#[tauri::command]
async fn read_action_bindings(
    index: u8,
    state: State<'_, AppState>,
) -> Result<Option<ActionBindings>, String> {
    if index >= 3 {
        return Err("profile index is out of range".to_string());
    }
    let guard = state.connection.lock().await;
    let connection = guard
        .as_ref()
        .ok_or_else(|| "bridge is not connected".to_string())?;
    let Some(characteristic) = connection.action_bindings.as_ref() else {
        return Ok(None);
    };
    send_control(connection, CTRL_SELECT_EDIT, Some(index)).await?;
    let packet = connection
        .peripheral
        .read(characteristic)
        .await
        .map_err(|err| format!("cannot read movement action keys: {err}"))?;
    let map = decode_action_bindings(&packet)?;
    if map.index != index {
        return Err("device returned the wrong movement-action profile".to_string());
    }
    Ok(Some(map))
}

#[tauri::command]
async fn write_action_bindings(
    actions: ActionBindings,
    state: State<'_, AppState>,
) -> Result<(), String> {
    let new_data = encode_action_bindings(&actions)?;
    let guard = state.connection.lock().await;
    let connection = guard
        .as_ref()
        .ok_or_else(|| "bridge is not connected".to_string())?;
    let characteristic = connection
        .action_bindings
        .as_ref()
        .ok_or_else(|| "update s3pad firmware to configure movement action keys".to_string())?;
    send_control(connection, CTRL_SELECT_EDIT, Some(actions.index)).await?;
    let previous = connection
        .peripheral
        .read(characteristic)
        .await
        .map_err(|err| format!("cannot snapshot movement action keys: {err}"))?;
    if previous.len() != new_data.len() || previous.first() != new_data.first() {
        return Err("device movement action key schema is incompatible".to_string());
    }
    let result: Result<(), String> = async {
        connection
            .peripheral
            .write(characteristic, &new_data, WriteType::WithResponse)
            .await
            .map_err(|err| format!("cannot change movement action keys: {err}"))?;
        let verified = connection
            .peripheral
            .read(characteristic)
            .await
            .map_err(|err| format!("cannot verify movement action keys: {err}"))?;
        if verified != new_data {
            return Err("device did not retain the requested movement action keys".to_string());
        }
        Ok(())
    }
    .await;
    if let Err(reason) = result {
        if connection
            .peripheral
            .write(characteristic, &previous, WriteType::WithResponse)
            .await
            .is_err()
        {
            return Err(format!("{reason}; rollback failed, reconnect and verify"));
        }
        return Err(format!("{reason}; original action keys restored"));
    }
    Ok(())
}

#[tauri::command]
async fn read_action_timing(
    index: u8,
    state: State<'_, AppState>,
) -> Result<Option<ActionTiming>, String> {
    if index >= 3 {
        return Err("profile index is out of range".to_string());
    }
    let guard = state.connection.lock().await;
    let connection = guard
        .as_ref()
        .ok_or_else(|| "bridge is not connected".to_string())?;
    let Some(characteristic) = connection.action_timing.as_ref() else {
        return Ok(None);
    };
    send_control(connection, CTRL_SELECT_EDIT, Some(index)).await?;
    let packet = connection
        .peripheral
        .read(characteristic)
        .await
        .map_err(|err| format!("cannot read movement-action timing: {err}"))?;
    let config = decode_action_timing(&packet)?;
    if config.index != index {
        return Err("device returned the wrong movement-action timing profile".to_string());
    }
    Ok(Some(config))
}

#[tauri::command]
async fn write_action_timing(
    timing: ActionTiming,
    state: State<'_, AppState>,
) -> Result<(), String> {
    let payload = encode_action_timing(&timing)?;
    let guard = state.connection.lock().await;
    let connection = guard
        .as_ref()
        .ok_or_else(|| "bridge is not connected".to_string())?;
    let characteristic = connection
        .action_timing
        .as_ref()
        .ok_or_else(|| "update device firmware for movement-action timing".to_string())?;
    send_control(connection, CTRL_SELECT_EDIT, Some(timing.index)).await?;
    let original = connection
        .peripheral
        .read(characteristic)
        .await
        .map_err(|err| format!("cannot snapshot previous timing: {err}"))?;
    if original.len() != payload.len() {
        return Err("movement-action timing schema mismatch".to_string());
    }
    let apply: Result<(), String> = async {
        connection
            .peripheral
            .write(characteristic, &payload, WriteType::WithResponse)
            .await
            .map_err(|err| format!("cannot write movement-action timing: {err}"))?;
        let readback = connection
            .peripheral
            .read(characteristic)
            .await
            .map_err(|err| format!("cannot verify movement-action timing: {err}"))?;
        if readback != payload {
            return Err("movement-action timing readback differed".to_string());
        }
        Ok(())
    }
    .await;
    if let Err(reason) = apply {
        if connection
            .peripheral
            .write(characteristic, &original, WriteType::WithResponse)
            .await
            .is_err()
        {
            return Err(format!("{reason}; rollback failed; reconnect and verify"));
        }
        return Err(format!("{reason}; previous timing restored"));
    }
    Ok(())
}

#[tauri::command]
async fn read_action_extra_timing(
    index: u8,
    state: State<'_, AppState>,
) -> Result<Option<ActionExtraTiming>, String> {
    if index >= 3 {
        return Err("profile index is out of range".to_string());
    }
    let guard = state.connection.lock().await;
    let connection = guard
        .as_ref()
        .ok_or_else(|| "bridge is not connected".to_string())?;
    let Some(ch) = connection.action_extra_timing.as_ref() else {
        return Ok(None);
    };
    send_control(connection, CTRL_SELECT_EDIT, Some(index)).await?;
    let data = connection
        .peripheral
        .read(ch)
        .await
        .map_err(|e| format!("cannot read extra-action timing: {e}"))?;
    let timing = decode_action_extra_timing(&data)?;
    if timing.index != index {
        return Err("device returned wrong extra-action profile".to_string());
    }
    Ok(Some(timing))
}
#[tauri::command]
async fn write_action_extra_timing(
    timing: ActionExtraTiming,
    state: State<'_, AppState>,
) -> Result<(), String> {
    let data = encode_action_extra_timing(&timing)?;
    let guard = state.connection.lock().await;
    let connection = guard
        .as_ref()
        .ok_or_else(|| "bridge is not connected".to_string())?;
    let ch = connection
        .action_extra_timing
        .as_ref()
        .ok_or_else(|| "update s3pad firmware for expanded action timing".to_string())?;
    send_control(connection, CTRL_SELECT_EDIT, Some(timing.index)).await?;
    let old = connection
        .peripheral
        .read(ch)
        .await
        .map_err(|e| format!("cannot snapshot extra-action timing: {e}"))?;
    if old.len() != data.len() {
        return Err("extra-action timing schema mismatch".to_string());
    }
    let applied: Result<(), String> = async {
        connection
            .peripheral
            .write(ch, &data, WriteType::WithResponse)
            .await
            .map_err(|e| format!("cannot update extra-action timing: {e}"))?;
        let readback = connection
            .peripheral
            .read(ch)
            .await
            .map_err(|e| format!("cannot verify extra-action timing: {e}"))?;
        if readback != data {
            return Err("extra-action timing verification differed".to_string());
        }
        Ok(())
    }
    .await;
    if let Err(err) = applied {
        if connection
            .peripheral
            .write(ch, &old, WriteType::WithResponse)
            .await
            .is_err()
        {
            return Err(format!("{err}; rollback failed, reconnect and verify"));
        }
        return Err(format!("{err}; previous timing restored"));
    }
    Ok(())
}

#[tauri::command]
async fn read_action_loader(
    index: u8,
    state: State<'_, AppState>,
) -> Result<Option<ActionLoader>, String> {
    if index >= 3 {
        return Err("profile index is out of range".into());
    }
    let guard = state.connection.lock().await;
    let connection = guard
        .as_ref()
        .ok_or_else(|| "bridge is not connected".to_string())?;
    let Some(ch) = connection.action_loader.as_ref() else {
        return Ok(None);
    };
    send_control(connection, CTRL_SELECT_EDIT, Some(index)).await?;
    let packet = connection
        .peripheral
        .read(ch)
        .await
        .map_err(|e| format!("cannot read native input policy: {e}"))?;
    let policy = decode_action_loader(&packet)?;
    if policy.index != index {
        return Err("device returned wrong native input profile".into());
    }
    Ok(Some(policy))
}

#[tauri::command]
async fn write_action_loader(
    loader: ActionLoader,
    state: State<'_, AppState>,
) -> Result<(), String> {
    let new_data = encode_action_loader(&loader)?;
    let guard = state.connection.lock().await;
    let connection = guard
        .as_ref()
        .ok_or_else(|| "bridge is not connected".to_string())?;
    let ch = connection
        .action_loader
        .as_ref()
        .ok_or_else(|| "update the s3pad firmware to configure loader-style input".to_string())?;
    send_control(connection, CTRL_SELECT_EDIT, Some(loader.index)).await?;
    let original = connection
        .peripheral
        .read(ch)
        .await
        .map_err(|e| format!("cannot snapshot native input policy: {e}"))?;
    if original.len() != new_data.len() {
        return Err("native input policy schema mismatch".into());
    }
    let result: Result<(), String> = async {
        connection
            .peripheral
            .write(ch, &new_data, WriteType::WithResponse)
            .await
            .map_err(|e| format!("cannot write native input policy: {e}"))?;
        let readback = connection
            .peripheral
            .read(ch)
            .await
            .map_err(|e| format!("cannot verify native input policy: {e}"))?;
        if readback != new_data {
            return Err("native input settings were not retained".into());
        }
        Ok(())
    }
    .await;
    if let Err(reason) = result {
        if connection
            .peripheral
            .write(ch, &original, WriteType::WithResponse)
            .await
            .is_err()
        {
            return Err(format!("{reason}; rollback failed, reconnect and verify"));
        }
        return Err(format!("{reason}; previous policy restored"));
    }
    Ok(())
}

#[tauri::command]
async fn read_native_axes(
    index: u8,
    state: State<'_, AppState>,
) -> Result<Option<NativeAxisScale>, String> {
    if index >= 3 {
        return Err("profile index is out of range".to_string());
    }
    let guard = state.connection.lock().await;
    let connection = guard
        .as_ref()
        .ok_or_else(|| "bridge is not connected".to_string())?;
    let Some(characteristic) = connection.native_axes.as_ref() else {
        return Ok(None);
    };
    send_control(connection, CTRL_SELECT_EDIT, Some(index)).await?;
    let packet = connection
        .peripheral
        .read(characteristic)
        .await
        .map_err(|err| format!("cannot read native HID scaling: {err}"))?;
    let value = decode_native_axes(&packet)?;
    if value.index != index {
        return Err("device returned the wrong native scaling profile".to_string());
    }
    Ok(Some(value))
}

#[tauri::command]
async fn write_native_axes(
    scale: NativeAxisScale,
    state: State<'_, AppState>,
) -> Result<(), String> {
    let packet = encode_native_axes(&scale)?;
    let guard = state.connection.lock().await;
    let connection = guard
        .as_ref()
        .ok_or_else(|| "bridge is not connected".to_string())?;
    let characteristic = connection
        .native_axes
        .as_ref()
        .ok_or_else(|| "update the device firmware for native axis scaling".to_string())?;
    send_control(connection, CTRL_SELECT_EDIT, Some(scale.index)).await?;
    let previous = connection
        .peripheral
        .read(characteristic)
        .await
        .map_err(|err| format!("cannot snapshot prior native scaling: {err}"))?;
    decode_native_axes(&previous)?;
    let result: Result<(), String> = async {
        connection
            .peripheral
            .write(characteristic, &packet, WriteType::WithResponse)
            .await
            .map_err(|err| format!("cannot write native HID scaling: {err}"))?;
        let readback = connection
            .peripheral
            .read(characteristic)
            .await
            .map_err(|err| format!("cannot verify native HID scaling: {err}"))?;
        if readback != packet {
            return Err("native HID scaling readback differed".to_string());
        }
        Ok(())
    }
    .await;
    if let Err(reason) = result {
        if connection
            .peripheral
            .write(characteristic, &previous, WriteType::WithResponse)
            .await
            .is_err()
        {
            return Err(format!("{reason}; rollback failed, reconnect and verify"));
        }
        return Err(format!("{reason}; prior native HID scaling restored"));
    }
    Ok(())
}

#[tauri::command]
async fn activate_profile(index: u8, state: State<'_, AppState>) -> Result<BridgeInfo, String> {
    if index >= 3 {
        return Err("profile index is out of range".to_string());
    }
    let guard = state.connection.lock().await;
    let connection = guard
        .as_ref()
        .ok_or_else(|| "bridge is not connected".to_string())?;
    send_control(connection, CTRL_ACTIVATE, Some(index)).await?;
    read_info_from(connection).await
}

#[tauri::command]
async fn save_profiles(state: State<'_, AppState>) -> Result<BridgeInfo, String> {
    let guard = state.connection.lock().await;
    let connection = guard
        .as_ref()
        .ok_or_else(|| "bridge is not connected".to_string())?;
    send_control(connection, CTRL_SAVE_ALL, None).await?;
    read_info_from(connection).await
}

#[tauri::command]
async fn reset_profile(index: u8, state: State<'_, AppState>) -> Result<ProfileConfig, String> {
    if index >= 3 {
        return Err("profile index is out of range".to_string());
    }
    let guard = state.connection.lock().await;
    let connection = guard
        .as_ref()
        .ok_or_else(|| "bridge is not connected".to_string())?;
    send_control(connection, CTRL_SELECT_EDIT, Some(index)).await?;
    send_control(connection, CTRL_RESET_EDIT, None).await?;

    let settings = connection
        .peripheral
        .read(&connection.settings)
        .await
        .map_err(|err| format!("cannot read reset profile tuning: {err}"))?;
    let bindings = connection
        .peripheral
        .read(&connection.bindings)
        .await
        .map_err(|err| format!("cannot read reset profile mappings: {err}"))?;
    let motion = if let Some(ch) = &connection.motion {
        Some(
            connection
                .peripheral
                .read(ch)
                .await
                .map_err(|err| format!("cannot read reset steering values: {err}"))?,
        )
    } else {
        None
    };
    let variation = if let Some(ch) = &connection.variation {
        Some(
            connection
                .peripheral
                .read(ch)
                .await
                .map_err(|err| format!("cannot read reset variation values: {err}"))?,
        )
    } else {
        None
    };
    let radial = if let Some(ch) = &connection.radial {
        Some(
            connection
                .peripheral
                .read(ch)
                .await
                .map_err(|err| format!("cannot read reset radial variation values: {err}"))?,
        )
    } else {
        None
    };
    decode_profile(
        &settings,
        &bindings,
        motion.as_deref(),
        variation.as_deref(),
        radial.as_deref(),
    )
}

#[tauri::command]
async fn reset_all_profiles(state: State<'_, AppState>) -> Result<BridgeInfo, String> {
    let guard = state.connection.lock().await;
    let connection = guard
        .as_ref()
        .ok_or_else(|| "bridge is not connected".to_string())?;
    send_control(connection, CTRL_RESET_ALL, None).await?;
    read_info_from(connection).await
}

pub fn run() {
    tauri::Builder::default()
        .manage(AppState::default())
        .invoke_handler(tauri::generate_handler![
            scan_bridges,
            connect_bridge,
            disconnect_bridge,
            get_bridge_info,
            read_transport_diagnostics,
            read_native_proxy_status,
            set_native_proxy,
            read_physical_identity_status,
            set_physical_identity,
            get_diagnostic_timeline,
            control_diagnostic_timeline,
            read_ota_status,
            upload_ota_image,
            abort_ota_update,
            get_trace_status,
            set_trace_enabled,
            clear_trace,
            read_trace_snapshot,
            read_action_bindings,
            write_action_bindings,
            read_action_timing,
            write_action_timing,
            read_action_extra_timing,
            write_action_extra_timing,
            read_action_loader,
            write_action_loader,
            read_native_axes,
            write_native_axes,
            read_profile,
            write_profile,
            activate_profile,
            save_profiles,
            reset_profile,
            reset_all_profiles
        ])
        .run(tauri::generate_context!())
        .expect("error while running KBM XInput Control");
}
