/*
 * In-memory NVS. Enforces what the real one does and the firmware depends on:
 * keys and namespaces of 1-15 characters, read-only handles, string/blob length checks,
 * and typed entries (reading a key with the wrong type is "not found").
 */
#include <stdio.h>
#include <string.h>
#include "nvs.h"
#include "mocks.h"

#define MAX_ENTRIES 64
#define MAX_VALUE   512
#define MAX_HANDLES 8

typedef enum { T_STR = 1, T_U8, T_U16, T_BLOB } nvs_type_t;

typedef struct {
    char ns[16];
    char key[16];
    nvs_type_t type;
    size_t len;
    uint8_t data[MAX_VALUE];
} entry_t;

static entry_t s_entries[MAX_ENTRIES];
static int s_count = 0;
static struct { bool used; char ns[16]; nvs_open_mode_t mode; } s_handles[MAX_HANDLES];

int g_mock_nvs_writes = 0;
int g_mock_nvs_rejected_keys = 0;
int g_mock_nvs_open_handles = 0;

void mock_nvs_reset(void) {
    memset(s_entries, 0, sizeof(s_entries));
    memset(s_handles, 0, sizeof(s_handles));
    s_count = 0;
    g_mock_nvs_writes = 0;
    g_mock_nvs_rejected_keys = 0;
    g_mock_nvs_open_handles = 0;
}

bool mock_nvs_save_file(const char *path) {
    FILE *f = fopen(path, "wb");
    if (!f) return false;
    bool ok = fwrite(&s_count, sizeof(s_count), 1, f) == 1 &&
              fwrite(s_entries, sizeof(entry_t), (size_t)s_count, f) == (size_t)s_count;
    fclose(f);
    return ok;
}

bool mock_nvs_load_file(const char *path) {
    mock_nvs_reset();
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    bool ok = fread(&s_count, sizeof(s_count), 1, f) == 1 && s_count >= 0 && s_count <= MAX_ENTRIES &&
              fread(s_entries, sizeof(entry_t), (size_t)s_count, f) == (size_t)s_count;
    fclose(f);
    if (!ok) mock_nvs_reset();
    return ok;
}

int mock_nvs_entry_count(void) { return s_count; }
const char *mock_nvs_entry_key(int i) { return (i >= 0 && i < s_count) ? s_entries[i].key : NULL; }

static bool name_ok(const char *s) {
    size_t n = s ? strlen(s) : 0;
    return n >= 1 && n <= NVS_KEY_NAME_MAX_SIZE - 1;
}

static bool handle_ok(nvs_handle_t h) {
    return h >= 1 && h <= MAX_HANDLES && s_handles[h - 1].used;
}

static bool ns_has_entries(const char *ns) {
    for (int i = 0; i < s_count; i++) {
        if (strcmp(s_entries[i].ns, ns) == 0) return true;
    }
    return false;
}

esp_err_t nvs_open(const char *ns, nvs_open_mode_t mode, nvs_handle_t *out) {
    if (!name_ok(ns)) return ESP_ERR_NVS_INVALID_NAME;
    // Like the real NVS, a namespace that was never written cannot be opened read-only.
    if (mode == NVS_READONLY && !ns_has_entries(ns)) return ESP_ERR_NVS_NOT_FOUND;
    for (int i = 0; i < MAX_HANDLES; i++) {
        if (!s_handles[i].used) {
            s_handles[i].used = true;
            snprintf(s_handles[i].ns, sizeof(s_handles[i].ns), "%s", ns);
            s_handles[i].mode = mode;
            *out = (nvs_handle_t)(i + 1);
            g_mock_nvs_open_handles++;
            return ESP_OK;
        }
    }
    return ESP_FAIL;
}

void nvs_close(nvs_handle_t h) {
    if (handle_ok(h)) {
        s_handles[h - 1].used = false;
        g_mock_nvs_open_handles--;
    }
}

esp_err_t nvs_commit(nvs_handle_t h) { return handle_ok(h) ? ESP_OK : ESP_ERR_INVALID_ARG; }

esp_err_t nvs_erase_all(nvs_handle_t h) {
    if (!handle_ok(h) || s_handles[h - 1].mode != NVS_READWRITE) return ESP_ERR_INVALID_ARG;
    int j = 0;
    for (int i = 0; i < s_count; i++) {
        if (strcmp(s_entries[i].ns, s_handles[h - 1].ns) != 0) s_entries[j++] = s_entries[i];
    }
    s_count = j;
    return ESP_OK;
}

static entry_t *find(nvs_handle_t h, const char *key) {
    for (int i = 0; i < s_count; i++) {
        if (strcmp(s_entries[i].ns, s_handles[h - 1].ns) == 0 && strcmp(s_entries[i].key, key) == 0) {
            return &s_entries[i];
        }
    }
    return NULL;
}

static esp_err_t set(nvs_handle_t h, const char *key, nvs_type_t type, const void *data, size_t len) {
    if (!handle_ok(h) || s_handles[h - 1].mode != NVS_READWRITE) return ESP_ERR_INVALID_ARG;
    if (!name_ok(key)) {
        g_mock_nvs_rejected_keys++;
        return ESP_ERR_NVS_INVALID_NAME;
    }
    if (len > MAX_VALUE) return ESP_ERR_INVALID_SIZE;
    entry_t *e = find(h, key);
    if (!e) {
        if (s_count == MAX_ENTRIES) return ESP_FAIL;
        e = &s_entries[s_count++];
        snprintf(e->ns, sizeof(e->ns), "%s", s_handles[h - 1].ns);
        snprintf(e->key, sizeof(e->key), "%s", key);
    }
    e->type = type;
    e->len = len;
    memcpy(e->data, data, len);
    g_mock_nvs_writes++;
    return ESP_OK;
}

static esp_err_t get(nvs_handle_t h, const char *key, nvs_type_t type, entry_t **out) {
    if (!handle_ok(h)) return ESP_ERR_INVALID_ARG;
    if (!name_ok(key)) return ESP_ERR_NVS_INVALID_NAME;
    entry_t *e = find(h, key);
    if (!e || e->type != type) return ESP_ERR_NVS_NOT_FOUND;
    *out = e;
    return ESP_OK;
}

esp_err_t nvs_set_str(nvs_handle_t h, const char *key, const char *value) {
    return set(h, key, T_STR, value, strlen(value) + 1);
}

esp_err_t nvs_get_str(nvs_handle_t h, const char *key, char *out, size_t *len) {
    entry_t *e;
    esp_err_t err = get(h, key, T_STR, &e);
    if (err != ESP_OK) return err;
    if (out == NULL) { *len = e->len; return ESP_OK; }
    if (*len < e->len) return ESP_ERR_NVS_INVALID_LENGTH;
    memcpy(out, e->data, e->len);
    *len = e->len;
    return ESP_OK;
}

esp_err_t nvs_set_u8(nvs_handle_t h, const char *key, uint8_t value) { return set(h, key, T_U8, &value, 1); }
esp_err_t nvs_set_u16(nvs_handle_t h, const char *key, uint16_t value) { return set(h, key, T_U16, &value, 2); }

esp_err_t nvs_get_u8(nvs_handle_t h, const char *key, uint8_t *out) {
    entry_t *e;
    esp_err_t err = get(h, key, T_U8, &e);
    if (err == ESP_OK) memcpy(out, e->data, 1);
    return err;
}

esp_err_t nvs_get_u16(nvs_handle_t h, const char *key, uint16_t *out) {
    entry_t *e;
    esp_err_t err = get(h, key, T_U16, &e);
    if (err == ESP_OK) memcpy(out, e->data, 2);
    return err;
}

esp_err_t nvs_set_blob(nvs_handle_t h, const char *key, const void *value, size_t len) {
    return set(h, key, T_BLOB, value, len);
}

esp_err_t nvs_get_blob(nvs_handle_t h, const char *key, void *out, size_t *len) {
    entry_t *e;
    esp_err_t err = get(h, key, T_BLOB, &e);
    if (err != ESP_OK) return err;
    if (out == NULL) { *len = e->len; return ESP_OK; }
    if (*len < e->len) return ESP_ERR_NVS_INVALID_LENGTH;
    memcpy(out, e->data, e->len);
    *len = e->len;
    return ESP_OK;
}
