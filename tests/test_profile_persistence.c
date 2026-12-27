/* Actual bridge_profile.c linked against a deliberately tiny in-memory NVS.
 * Covers a simulated reboot and deterministic NVS failures; physical flash
 * power-loss recovery remains a separate hardware release gate. */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "../firmware/main/bridge_profile.h"
#include "nvs.h"

#define SLOTS 24
#define MAX_BLOB 4096
typedef struct {
    char key[16];
    size_t len;
    uint8_t value[MAX_BLOB];
} value_t;
static value_t saved[SLOTS], pending[SLOTS];
static unsigned saved_count, pending_count;
static bool fail_next_commit;

static int lookup(value_t *values, unsigned count, const char *key) {
    for (unsigned i = 0; i < count; ++i)
        if (strcmp(values[i].key, key) == 0) return (int)i;
    return -1;
}
esp_err_t nvs_open(const char *name, int access, nvs_handle_t *handle) {
    assert(strcmp(name, "bridge_cfg") == 0);
    assert(access == NVS_READONLY || access == NVS_READWRITE);
    if (access == NVS_READONLY && saved_count == 0) return ESP_ERR_NVS_NOT_FOUND;
    *handle = 1;
    return ESP_OK;
}
void nvs_close(nvs_handle_t h) {
    assert(h == 1);
    pending_count = 0;
}
esp_err_t nvs_get_blob(nvs_handle_t h, const char *key, void *out, size_t *len) {
    assert(h == 1 && len);
    int index = lookup(saved, saved_count, key);
    if (index < 0) return ESP_ERR_NVS_NOT_FOUND;
    if (*len < saved[index].len) return ESP_FAIL;
    memcpy(out, saved[index].value, saved[index].len);
    *len = saved[index].len;
    return ESP_OK;
}
esp_err_t nvs_set_blob(nvs_handle_t h, const char *key, const void *value, size_t len) {
    assert(h == 1 && value && len <= MAX_BLOB);
    /* The real NVS key limit is 15 bytes, excluding the null terminator. */
    assert(strlen(key) <= 15);
    int index = lookup(pending, pending_count, key);
    if (index < 0) { assert(pending_count < SLOTS); index = (int)pending_count++; }
    memset(&pending[index], 0, sizeof(pending[index]));
    strcpy(pending[index].key, key);
    pending[index].len = len;
    memcpy(pending[index].value, value, len);
    return ESP_OK;
}
esp_err_t nvs_get_u8(nvs_handle_t h, const char *key, uint8_t *out) {
    size_t size = 1;
    return nvs_get_blob(h, key, out, &size);
}
esp_err_t nvs_set_u8(nvs_handle_t h, const char *key, uint8_t value) {
    return nvs_set_blob(h, key, &value, 1);
}
esp_err_t nvs_commit(nvs_handle_t h) {
    assert(h == 1);
    if (fail_next_commit) { fail_next_commit = false; return ESP_FAIL; }
    for (unsigned i = 0; i < pending_count; ++i) {
        int index = lookup(saved, saved_count, pending[i].key);
        if (index < 0) { assert(saved_count < SLOTS); index = (int)saved_count++; }
        saved[index] = pending[i];
    }
    pending_count = 0;
    return ESP_OK;
}

int main(void) {
    assert(bridge_profiles_init() == ESP_OK);
    assert(saved_count >= 5); /* first boot wrote every profile family */
    bridge_profile_t p0;
    bridge_profile_t p1;
    assert(bridge_profile_get(0, &p0) == ESP_OK);
    assert(bridge_profile_get(1, &p1) == ESP_OK);
    const uint16_t baseline_mouse = p0.mouse_scale_div;
    const uint16_t baseline_attack = p1.wasd_attack_ms;

    /* Save customized B; change A live but DO NOT persist it. */
    p1.wasd_attack_ms = baseline_attack + 10;
    assert(bridge_profile_set(1, &p1) == ESP_OK);
    assert(bridge_profiles_save() == ESP_OK);
    p0.mouse_scale_div = baseline_mouse + 25;
    assert(bridge_profile_set(0, &p0) == ESP_OK);
    bridge_action_extra_timing_t extra0;
    assert(bridge_action_extra_timing_get(0, &extra0) == ESP_OK);
    native_action_loader_t loader0;
    assert(bridge_action_loader_get(0, &loader0) == ESP_OK);
    const uint16_t baseline_fps = loader0.fps_target;
    assert(baseline_fps == 140);
    loader0.fps_target = 120;
    assert(bridge_action_loader_set(0, &loader0) == ESP_OK);
    assert(bridge_action_loader_get(0, &loader0) == ESP_OK);
    assert(loader0.fps_target == 120);
    const uint16_t baseline_cadence = extra0.loot_cadence_ms;
    extra0.loot_cadence_ms = baseline_cadence + 75;
    assert(bridge_action_extra_timing_set(0, &extra0) == ESP_OK);

    assert(bridge_profile_reset_persist(1) == ESP_OK);
    assert(bridge_profile_get(0, &p0) == ESP_OK);
    assert(p0.mouse_scale_div == baseline_mouse + 25);
    assert(bridge_action_extra_timing_get(0, &extra0) == ESP_OK);
    assert(extra0.loot_cadence_ms == baseline_cadence + 75);
    assert(bridge_action_loader_get(0, &loader0) == ESP_OK);
    assert(loader0.fps_target == 120);
    assert(bridge_profile_get(1, &p1) == ESP_OK);
    assert(p1.wasd_attack_ms == baseline_attack);

    /* A power-cycle: only B's reset survives; A's live edits do not. */
    assert(bridge_profiles_init() == ESP_OK);
    assert(bridge_profile_get(0, &p0) == ESP_OK);
    assert(p0.mouse_scale_div == baseline_mouse);
    assert(bridge_action_extra_timing_get(0, &extra0) == ESP_OK);
    assert(extra0.loot_cadence_ms == baseline_cadence);
    assert(bridge_action_loader_get(0, &loader0) == ESP_OK);
    assert(loader0.fps_target == baseline_fps);
    assert(bridge_profile_get(1, &p1) == ESP_OK);
    assert(p1.wasd_attack_ms == baseline_attack);

    /* Failed NVS activation cannot change the live active index. */
    const uint8_t before = bridge_profile_active_index();
    fail_next_commit = true;
    assert(bridge_profile_set_active(2) == ESP_FAIL);
    assert(bridge_profile_active_index() == before);
    assert(bridge_profiles_init() == ESP_OK);
    assert(bridge_profile_active_index() == before);
    assert(bridge_profile_set_active(2) == ESP_OK);
    assert(bridge_profile_active_index() == 2);
    assert(bridge_profiles_init() == ESP_OK);
    assert(bridge_profile_active_index() == 2);

    /* Failed profile reset must not replace the live profile or NVS state. */
    assert(bridge_profile_get(1, &p1) == ESP_OK);
    p1.wasd_attack_ms += 5;
    assert(bridge_profile_set(1, &p1) == ESP_OK);
    fail_next_commit = true;
    assert(bridge_profile_reset_persist(1) == ESP_FAIL);
    bridge_profile_t current;
    assert(bridge_profile_get(1, &current) == ESP_OK);
    assert(current.wasd_attack_ms == p1.wasd_attack_ms);
    assert(bridge_profiles_init() == ESP_OK);
    assert(bridge_profile_get(1, &current) == ESP_OK);
    assert(current.wasd_attack_ms == baseline_attack);

    puts("profile persistence: scoped reset/reboot/activation rollback passed");
    return 0;
}
