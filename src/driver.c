// Background fetch of official HP runtime firmware for supported ZjStream
// models. Nothing is bundled: the plugin is downloaded from the official
// OpenPrinting/HP mirror, unpacked with tinf, and verified by exact length and
// SHA-256 (registry.h) before it is stored.
#include "driver.h"
#include "config.h"
#include "pb_common.h"
#include "storage.h"
#include "identity.h"
#include "drivers/registry.h"
#include "tinf.h"

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#define PLUGIN_MAX (256 * 1024)
#define TAR_MAX (512 * 1024)
#define AUTO_FAILS 3
#define FETCH_RETRY_MS 4000

enum {
    AS_NONE = 0,
    AS_PENDING = 1,
    AS_FETCHING = 2,
    AS_DONE = 3,
    AS_ERROR = 4
};

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t cond = PTHREAD_COND_INITIALIZER;
static int auto_state = AS_NONE;
static char auto_key[32];
static char auto_msg[160];
static unsigned auto_generation;
static unsigned auto_fails;
static int64_t retry_at;
static bool worker_started;
static bool stopping;

static size_t tar_size(const uint8_t *p, int n)
{
    size_t v = 0;
    for (int i = 0; i < n; i++) {
        if (p[i] == 0 || p[i] == ' ')
            continue;
        if (p[i] < '0' || p[i] > '7')
            break;
        v = (v << 3) + (size_t)(p[i] - '0');
    }
    return v;
}

static const uint8_t *tar_find(const uint8_t *tar, size_t len,
                               const char *name, size_t *size)
{
    size_t want = strlen(name), off = 0;
    while (off + 512 <= len) {
        const uint8_t *h = tar + off;
        if (!h[0])
            break;
        size_t sz = tar_size(h + 124, 12);
        if (off + 512 + sz > len)
            break;
        size_t nl = strnlen((const char *)h, 100);
        if (sz && nl >= want && !memcmp(h + nl - want, name, want)) {
            *size = sz;
            return tar + off + 512;
        }
        off += 512 + ((sz + 511) & ~(size_t)511);
    }
    return NULL;
}

/* Run curl / wget / uclient-fetch (whichever exists) with no shell involved. */
static bool fetch_to_file(const char *url, const char *tmp)
{
    const char *tool = NULL;
    char *argv[12];
    int ac = 0;

    if (access("/usr/bin/curl", X_OK) == 0) {
        tool = "/usr/bin/curl";
        argv[ac++] = "curl";
        argv[ac++] = "-fsSL";
        argv[ac++] = "--connect-timeout";
        argv[ac++] = "15";
        argv[ac++] = "--max-time";
        argv[ac++] = "45";
        argv[ac++] = "-o";
        argv[ac++] = (char *)tmp;
        argv[ac++] = (char *)url;
    } else if (access("/usr/bin/wget", X_OK) == 0) {
        tool = "/usr/bin/wget";
        argv[ac++] = "wget";
        argv[ac++] = "-q";
        argv[ac++] = "-T";
        argv[ac++] = "45";
        argv[ac++] = "-O";
        argv[ac++] = (char *)tmp;
        argv[ac++] = (char *)url;
    } else if (access("/bin/uclient-fetch", X_OK) == 0 ||
               access("/usr/bin/uclient-fetch", X_OK) == 0) {
        tool = access("/bin/uclient-fetch", X_OK) == 0
                   ? "/bin/uclient-fetch"
                   : "/usr/bin/uclient-fetch";
        argv[ac++] = "uclient-fetch";
        argv[ac++] = "-q";
        argv[ac++] = "-T";
        argv[ac++] = "45";
        argv[ac++] = "-O";
        argv[ac++] = (char *)tmp;
        argv[ac++] = (char *)url;
    } else {
        LOGE("未找到 curl / wget / uclient-fetch，无法下载官方驱动");
        return false;
    }
    argv[ac] = NULL;

    pid_t pid = fork();
    if (pid < 0)
        return false;
    if (pid == 0) {
        int devnull = open("/dev/null", O_RDWR);
        if (devnull >= 0) {
            dup2(devnull, STDIN_FILENO);
            dup2(devnull, STDOUT_FILENO);
            dup2(devnull, STDERR_FILENO);
            if (devnull > 2)
                close(devnull);
        }
        alarm(50);
        execv(tool, argv);
        _exit(127);
    }
    int status = 0;
    while (waitpid(pid, &status, 0) < 0) {
        if (errno != EINTR)
            return false;
    }
    return WIFEXITED(status) && WEXITSTATUS(status) == 0;
}

static bool fetch_driver(const driver_entry_t *e, unsigned gen,
                         char *msg, size_t cap)
{
    uint8_t *plug = NULL, *tar = NULL, *fw = NULL;
    bool ok = false;
    char tmp[] = "/tmp/pb-plugin-XXXXXX";
    int tmp_fd = -1;

    if (!e) {
        snprintf(msg, cap, "暂不支持该型号的官方驱动");
        return false;
    }
    if (!e->needs_fw) {
        snprintf(msg, cap, "%s %s 无需上传驱动文件，连接后可直接打印",
                 e->brand, e->model);
        return true;
    }
    if (hp_installed(e->id)) {
        snprintf(msg, cap, "%s %s 的官方驱动已保存，无需重复获取",
                 e->brand, e->model);
        return true;
    }

    tmp_fd = mkstemp(tmp);
    if (tmp_fd < 0) {
        snprintf(msg, cap, "无法创建临时文件，请检查 /tmp 空间");
        return false;
    }
    close(tmp_fd);

    if (!fetch_to_file(e->url, tmp)) {
        snprintf(msg, cap, "下载失败，请检查路由器网络后重试，或手动导入官方插件");
        unlink(tmp);
        return false;
    }

    size_t pn = 0;
    plug = (uint8_t *)pb_read_file(tmp, &pn, PLUGIN_MAX);
    unlink(tmp);
    if (!plug || pn < 512) {
        snprintf(msg, cap, "下载失败（文件过小或过大），请稍后重试");
        goto out;
    }

    tar = malloc(TAR_MAX);
    if (!tar) {
        snprintf(msg, cap, "内存不足，请稍后重试");
        goto out;
    }
    unsigned int tl = TAR_MAX;
    int rc = tinf_gzip_uncompress(tar, &tl, plug, (unsigned int)pn);
    if (rc != TINF_OK) {
        snprintf(msg, cap, "官方驱动包解压失败（%d），请稍后重试", rc);
        goto out;
    }

    size_t fz = 0;
    const uint8_t *entry = tar_find(tar, tl, e->fw_name, &fz);
    if (!entry) {
        snprintf(msg, cap, "官方插件中未找到 %s %s 的驱动文件",
                 e->brand, e->model);
        goto out;
    }

    fw = malloc(e->fw_bytes);
    if (!fw) {
        snprintf(msg, cap, "内存不足，请稍后重试");
        goto out;
    }
    unsigned int fl = e->fw_bytes;
    rc = tinf_gzip_uncompress(fw, &fl, entry, (unsigned int)fz);
    if (rc != TINF_OK || fl != e->fw_bytes) {
        snprintf(msg, cap, "驱动文件解压或长度校验失败（%u）", (unsigned)fl);
        goto out;
    }

    /* Commit only if this fetch was not cancelled or superseded meanwhile. */
    pthread_mutex_lock(&lock);
    bool current = gen == auto_generation && auto_state == AS_FETCHING &&
                   !strcmp(auto_key, e->key);
    pthread_mutex_unlock(&lock);
    if (!current) {
        snprintf(msg, cap, "下载任务已取消或被替换");
        goto out;
    }

    if (!hp_store(e->id, fw, fl)) {
        snprintf(msg, cap, "驱动校验未通过或写入失败，请重试");
        goto out;
    }
    ok = true;
    snprintf(msg, cap,
             "%s %s 官方驱动已从官方源获取并校验通过，已保存并启用",
             e->brand, e->model);
out:
    free(plug);
    free(tar);
    free(fw);
    return ok;
}

static const char *state_name(int s)
{
    switch (s) {
    case AS_PENDING:
        return "pending";
    case AS_FETCHING:
        return "fetching";
    case AS_DONE:
        return "done";
    case AS_ERROR:
        return "error";
    default:
        return "";
    }
}

static void *worker_main(void *arg)
{
    (void)arg;
    pthread_mutex_lock(&lock);
    for (;;) {
        if (auto_state == AS_PENDING &&
            (retry_at == 0 || pb_monotonic_ms() >= retry_at)) {
            const driver_entry_t *e = driver_from_key(auto_key);
            unsigned gen = auto_generation;
            retry_at = 0;
            auto_state = AS_FETCHING;
            pthread_mutex_unlock(&lock);

            char msg[160] = {0};
            bool ok = fetch_driver(e, gen, msg, sizeof msg);

            pthread_mutex_lock(&lock);
            if (gen == auto_generation && auto_state == AS_FETCHING) {
                snprintf(auto_msg, sizeof auto_msg, "%s", msg);
                if (ok) {
                    auto_state = AS_DONE;
                    auto_fails = 0;
                } else {
                    auto_fails++;
                    if (auto_fails >= AUTO_FAILS) {
                        auto_state = AS_ERROR;
                    } else {
                        auto_state = AS_PENDING;
                        retry_at = pb_monotonic_ms() + FETCH_RETRY_MS;
                    }
                }
                pthread_cond_broadcast(&cond);
            }
            continue;
        }
        if (stopping)
            break;
        struct timespec ts;
        clock_gettime(CLOCK_REALTIME, &ts);
        ts.tv_nsec += 200 * 1000000L;
        if (ts.tv_nsec >= 1000000000L) {
            ts.tv_sec++;
            ts.tv_nsec -= 1000000000L;
        }
        pthread_cond_timedwait(&cond, &lock, &ts);
    }
    pthread_mutex_unlock(&lock);
    return NULL;
}

void driver_init(void)
{
    pthread_mutex_lock(&lock);
    auto_state = AS_NONE;
    auto_key[0] = 0;
    auto_msg[0] = 0;
    auto_generation = 0;
    auto_fails = 0;
    retry_at = 0;
    pthread_mutex_unlock(&lock);
}

void driver_start(void)
{
    if (worker_started)
        return;
    pthread_t tid;
    if (pthread_create(&tid, NULL, worker_main, NULL) == 0) {
        pthread_detach(tid);
        worker_started = true;
    } else {
        LOGE("无法创建驱动下载线程");
    }
}

bool driver_set_auto(const char *key, unsigned *generation_out)
{
    const driver_entry_t *e = driver_from_key(key);
    bool pending_key = key && *key;
    if (pending_key && (!e || !e->needs_fw))
        return false;

    pthread_mutex_lock(&lock);
    if (!pending_key) {
        auto_generation++;
        auto_fails = 0;
        retry_at = 0;
        auto_key[0] = 0;
        auto_msg[0] = 0;
        auto_state = AS_NONE;
        pthread_cond_broadcast(&cond);
        pthread_mutex_unlock(&lock);
        if (generation_out)
            *generation_out = auto_generation;
        return true;
    }
    if (!worker_started) {
        pthread_mutex_unlock(&lock);
        return false;
    }

    auto_generation++;
    auto_fails = 0;
    retry_at = 0;
    snprintf(auto_key, sizeof auto_key, "%s", e->key);
    auto_msg[0] = 0;
    if (hp_installed(e->id))
        auto_state = AS_DONE;
    else
        auto_state = AS_PENDING;
    unsigned gen = auto_generation;
    pthread_cond_broadcast(&cond);
    pthread_mutex_unlock(&lock);
    if (generation_out)
        *generation_out = gen;
    return true;
}

bool driver_cancel(void)
{
    return driver_set_auto(NULL, NULL);
}

void driver_get_report(driver_report_t *out)
{
    pthread_mutex_lock(&lock);
    memset(out, 0, sizeof *out);
    snprintf(out->state, sizeof out->state, "%s", state_name(auto_state));
    if (auto_state != AS_NONE) {
        snprintf(out->key, sizeof out->key, "%s", auto_key);
        snprintf(out->msg, sizeof out->msg, "%s", auto_msg);
    }
    out->generation = auto_generation;
    pthread_mutex_unlock(&lock);
}
