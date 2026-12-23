// Runtime firmware storage for the OpenWrt port.
// Keeps the same public functions as the ESP32 storage.c so identity.h and
// printer.c can share model metadata and SHA-256 verification rules.
#include "identity.h"
#include "pb_common.h"
#include "sha256.h"
#include "storage.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static pthread_mutex_t storage_lock = PTHREAD_MUTEX_INITIALIZER;
static char fw_dir[256] = "/etc/printbridge/fw";
static uint8_t *cached;
static driver_id_t cached_id = DRIVER_NONE;

static void slot_path(char *out, size_t cap)
{
    snprintf(out, cap, "%s/firmware.bin", fw_dir);
}

static bool valid(driver_id_t id, const uint8_t *data, size_t n)
{
    const driver_entry_t *e = driver_lookup(id);
    if (!e || !e->needs_fw || n != e->fw_bytes)
        return false;
    uint8_t out[32];
    pb_sha256(data, n, out);
    return memcmp(out, e->fw_sha, 32) == 0;
}

static bool load_locked(void)
{
    char path[512];
    slot_path(path, sizeof path);
    size_t len = 0;
    /* Largest supported firmware is bounded by the registry table. */
    char *buf = pb_read_file(path, &len, 2 * 1024 * 1024);
    if (!buf)
        return false;
    for (unsigned i = 0; i < DRIVER_COUNT; i++) {
        const driver_entry_t *e = &driver_table[i];
        if (!e->needs_fw || e->fw_bytes != len)
            continue;
        if (valid(e->id, (const uint8_t *)buf, len)) {
            free(cached);
            cached = (uint8_t *)buf;
            cached_id = e->id;
            LOGI("已加载已校验的 %s %s 启动固件（%u 字节）", e->brand, e->model,
                 (unsigned)e->fw_bytes);
            return true;
        }
    }
    free(buf);
    return false;
}

void storage_dir(const char *dir)
{
    if (dir && *dir)
        snprintf(fw_dir, sizeof fw_dir, "%s", dir);
}

const char *storage_path(void)
{
    static char path[512];
    slot_path(path, sizeof path);
    return path;
}

void storage_init(const char *dir)
{
    storage_dir(dir);
    if (mkdir(fw_dir, 0700) != 0 && errno != EEXIST) {
        LOGW("无法创建固件目录 %s: %s", fw_dir, strerror(errno));
    } else {
        chmod(fw_dir, 0700);
    }
    pthread_mutex_lock(&storage_lock);
    load_locked();
    pthread_mutex_unlock(&storage_lock);
}

bool hp_store(driver_id_t id, const uint8_t *b, size_t n)
{
    if (!valid(id, b, n))
        return false;
    pthread_mutex_lock(&storage_lock);
    uint8_t *nb = malloc(n);
    if (!nb) {
        pthread_mutex_unlock(&storage_lock);
        return false;
    }
    memcpy(nb, b, n);
    bool ok = false;
    if (mkdir(fw_dir, 0700) == 0 || errno == EEXIST) {
        chmod(fw_dir, 0700);
        char path[512];
        slot_path(path, sizeof path);
        ok = pb_write_file_atomic(path, nb, n);
    }
    if (ok) {
        free(cached);
        cached = nb;
        cached_id = id;
    } else {
        free(nb);
    }
    const driver_entry_t *e = driver_lookup(id);
    pthread_mutex_unlock(&storage_lock);
    if (ok && e)
        LOGI("已保存 %s %s 启动固件（%u 字节）", e->brand, e->model, (unsigned)n);
    return ok;
}

// USB owns a bounded copy. A concurrent model change cannot invalidate it.
uint8_t *hp_copy(driver_id_t id, size_t n)
{
    const driver_entry_t *e = driver_lookup(id);
    if (!e || !e->needs_fw || n != e->fw_bytes)
        return NULL;
    pthread_mutex_lock(&storage_lock);
    uint8_t *p = NULL;
    if (cached && cached_id == id) {
        p = malloc(n);
        if (p)
            memcpy(p, cached, n);
    }
    pthread_mutex_unlock(&storage_lock);
    return p;
}

bool hp_installed(driver_id_t id)
{
    bool ok;
    pthread_mutex_lock(&storage_lock);
    ok = id != DRIVER_NONE && cached_id == id;
    pthread_mutex_unlock(&storage_lock);
    return ok;
}

bool hp_any_installed(void)
{
    bool ok;
    pthread_mutex_lock(&storage_lock);
    ok = cached_id != DRIVER_NONE;
    pthread_mutex_unlock(&storage_lock);
    return ok;
}

const char *hp_installed_key(void)
{
    const char *key = "";
    pthread_mutex_lock(&storage_lock);
    const driver_entry_t *e = driver_lookup(cached_id);
    if (e)
        key = e->key;
    pthread_mutex_unlock(&storage_lock);
    /* The registry strings are static, so returning this pointer is safe. */
    return key;
}
