#!/usr/bin/env bash
set -euo pipefail
root="$(cd "$(dirname "$0")/.." && pwd)"
out="$root/.native-test-input-curve"
cc -std=c11 -Wall -Wextra -Werror -I"$root/firmware/main" \
  "$root/firmware/main/input_curve.c" "$root/tests/test_input_curve.c" -o "$out"
"$out"
rm -f "$out"

out="$root/.native-test-input-spring"
cc -std=c11 -Wall -Wextra -Werror -I"$root/firmware/main" \
  "$root/firmware/main/input_spring.c" "$root/tests/test_input_spring.c" -lm -o "$out"
"$out"
rm -f "$out"

out="$root/.native-test-input-variation"
cc -std=c11 -Wall -Wextra -Werror -I"$root/firmware/main" \
  "$root/firmware/main/input_variation.c" "$root/tests/test_input_variation.c" -lm -o "$out"
"$out"
rm -f "$out"

out="$root/.native-test-right-stick"
cc -std=c11 -Wall -Wextra -Werror -I"$root/firmware/main" \
  "$root/firmware/main/input_right_stick.c" "$root/tests/test_input_right_stick.c" -lm -o "$out"
"$out"
rm -f "$out"

out="$root/.native-test-wasd-pipeline"
cc -std=c11 -Wall -Wextra -Werror -I"$root/firmware/main" \
  "$root/firmware/main/input_curve.c" "$root/firmware/main/input_variation.c" \
  "$root/tests/test_wasd_pipeline.c" -lm -o "$out"
"$out"
rm -f "$out"

out="$root/.native-test-wasd-stateful"
cc -std=c11 -Wall -Wextra -Werror -I"$root/firmware/main" \
  "$root/firmware/main/input_curve.c" "$root/firmware/main/input_spring.c" \
  "$root/firmware/main/input_variation.c" "$root/tests/test_wasd_stateful_pipeline.c" \
  -lm -o "$out"
"$out"
rm -f "$out"

out="$root/.native-test-link-motion"
cc -std=c11 -Wall -Wextra -Werror -I"$root/firmware/main" \
  "$root/firmware/main/link_motion_backlog.c" "$root/tests/test_link_motion_backlog.c" -o "$out"
"$out"
rm -f "$out"

out="$root/.native-test-xinput-codec"
cc -std=c11 -Wall -Wextra -Werror -I"$root/firmware/main" \
  "$root/firmware/main/xinput_report.c" "$root/tests/test_xinput_report.c" -o "$out"
"$out"
rm -f "$out"

out="$root/.native-test-physical-identity"
cc -std=c11 -Wall -Wextra -Werror -I"$root/firmware/main" \
  "$root/firmware/main/usb_identity.c" "$root/tests/test_usb_identity.c" -o "$out"
"$out"
rm -f "$out"

out="$root/.native-test-proxy-get"
cc -std=c11 -Wall -Wextra -Werror -I"$root/firmware/main" \
  "$root/firmware/main/link_proxy_get.c" "$root/tests/test_link_proxy_get.c" -o "$out"
"$out"
rm -f "$out"

out="$root/.native-test-proxy-link"
cc -std=c11 -Wall -Wextra -Werror -I"$root/firmware/main" \
  "$root/firmware/main/link_proxy_transport.c" "$root/tests/test_link_proxy_transport.c" -o "$out"
"$out"
rm -f "$out"

out="$root/.native-test-link-mgmt"
cc -std=c11 -Wall -Wextra -Werror -I"$root/firmware/main" \
  "$root/firmware/main/link_management.c" "$root/tests/test_link_management.c" -o "$out"
"$out"
rm -f "$out"

out="$root/.native-test-link-health"
cc -std=c11 -Wall -Wextra -Werror -I"$root/firmware/main" \
  "$root/tests/test_link_health.c" -o "$out"
"$out"
rm -f "$out"

out="$root/.native-test-accumulator"
cc -std=c11 -Wall -Wextra -Werror -I"$root/firmware/main" \
  "$root/tests/test_input_accumulator.c" -o "$out"
"$out"
rm -f "$out"

out="$root/.native-test-hid-merge"
cc -std=c11 -Wall -Wextra -Werror -I"$root/firmware/main" \
  "$root/firmware/main/hid_input_merge.c" "$root/tests/test_hid_input_merge.c" -o "$out"
"$out"
rm -f "$out"

out="$root/.native-test-hid-mouse16"
cc -std=c11 -Wall -Wextra -Werror -I"$root/firmware/main" \
  "$root/tests/test_hid_mouse_report.c" -o "$out"
"$out"
rm -f "$out"

out="$root/.native-test-host-diag"
cc -std=c11 -Wall -Wextra -Werror -I"$root/firmware/main" \
  "$root/tests/test_host_diag_wire.c" -o "$out"
"$out"
rm -f "$out"

out="$root/.native-test-movement-actions"
cc -std=c11 -Wall -Wextra -Werror -I"$root/firmware/main" \
  "$root/firmware/main/movement_actions.c" "$root/tests/test_movement_actions.c" -o "$out"
"$out"

out="$root/.native-test-steered-strafe"
cc -std=c11 -Wall -Wextra -Werror -I"$root/firmware/main" \
  "$root/firmware/main/movement_actions.c" "$root/tests/test_steered_strafe.c" -o "$out"
"$out"
rm -f "$out"

out="$root/.native-test-movement-loader"
cc -std=c11 -Wall -Wextra -Werror -I"$root/firmware/main" \
  "$root/firmware/main/movement_actions.c" "$root/tests/test_movement_loader.c" -o "$out"
"$out"
rm -f "$out"

out="$root/.native-test-movement-extended"
cc -std=c11 -Wall -Wextra -Werror -I"$root/firmware/main" \
  "$root/firmware/main/movement_actions.c" "$root/tests/test_movement_actions_extended.c" -o "$out"
"$out"
rm -f "$out"

out="$root/.native-test-profile-persistence"
cc -std=c11 -Wall -Wextra -Werror -I"$root/tests/stubs" -I"$root/firmware/main" \
  "$root/firmware/main/bridge_profile.c" "$root/tests/test_profile_persistence.c" -o "$out"
"$out"
rm -f "$out"

out="$root/.native-test-ota-role"
cc -std=c11 -Wall -Wextra -Werror -I"$root/firmware/main" \
  "$root/firmware/main/ota_image_role.c" "$root/tests/test_ota_image_role.c" -o "$out"
"$out"
rm -f "$out"

out="$root/.native-test-input-trace"
cc -std=c11 -Wall -Wextra -Werror -I"$root/firmware/main" \
  "$root/firmware/main/input_trace.c" "$root/tests/test_input_trace_ring.c" -o "$out"
"$out"
rm -f "$out"

out="$root/.native-test-diagnostic-timeline"
cc -std=c11 -Wall -Wextra -Werror -I"$root/firmware/main" \
  "$root/firmware/main/diagnostic_timeline.c" "$root/tests/test_diagnostic_timeline.c" -o "$out"
"$out"
rm -f "$out"

out="$root/.native-test-native-scale"
cc -std=c11 -Wall -Wextra -Werror -I"$root/firmware/main" \
  "$root/firmware/main/native_mouse_scale.c" "$root/tests/test_native_mouse_scale.c" -o "$out"
"$out"
rm -f "$out"

out="$root/.native-test-hid-transitions"
cc -std=c11 -Wall -Wextra -Werror -I"$root/firmware/main" \
  "$root/firmware/main/hid_transition_queue.c" "$root/tests/test_hid_transition_queue.c" -o "$out"
"$out"
rm -f "$out"

out="$root/.native-test-descriptor-gate"
cc -std=c11 -Wall -Wextra -Werror -I"$root/firmware/main" \
  "$root/firmware/main/hid_descriptor_validate.c" "$root/tests/test_hid_descriptor_validate.c" -o "$out"
"$out"
rm -f "$out"

out="$root/.native-test-hid-parser"
cc -std=c11 -Wall -Wextra -Werror -I"$root/firmware/main" \
  "$root/firmware/main/hid_report_parser.c" "$root/tests/test_hid_report_parser.c" -o "$out"
"$out"
rm -f "$out"

node "$root/tests/test_config_app_session.cjs"

python3 -m py_compile "$root/scripts/capture_xinput.py" "$root/scripts/compare_input_traces.py" \
  "$root/scripts/analyze_stick_physics.py" "$root/scripts/analyze_gameplay_statistics.py" \
  "$root/scripts/calibrate_input.py"
python3 -m unittest discover -s "$root/tests" -p 'test_*analyzer.py' -v
python3 -m unittest discover -s "$root/tests" -p 'test_gameplay_statistics.py' -v
python3 -m unittest discover -s "$root/tests" -p 'test_calibrate_input.py' -v
python3 -m unittest discover -s "$root/tests" -p 'test_input_trace.py' -v
python3 -m unittest discover -s "$root/tests" -p 'test_trace_replay.py' -v
python3 -m unittest discover -s "$root/tests" -p 'test_ota_partition.py' -v
python3 "$root/scripts/validate_ota_partition.py" "$root/firmware/partitions-ota-4mb.csv"
