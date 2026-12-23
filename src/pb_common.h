#pragma once
#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <pthread.h>

#define PB_VERSION "2.4.2-openwrt"

void pb_log(const char *level, const char *fmt, ...)
    __attribute__((format(printf, 2, 3)));
#define LOGI(...) pb_log("INFO", __VA_ARGS__)
#define LOGW(...) pb_log("WARN", __VA_ARGS__)
#define LOGE(...) pb_log("ERROR", __VA_ARGS__)

int64_t pb_now_ms(void);
int64_t pb_now_us(void);
int64_t pb_monotonic_ms(void);

char *pb_read_file(const char *path, size_t *len_out, size_t max_len);
bool pb_write_file_atomic(const char *path, const void *data, size_t len);
bool pb_file_exists(const char *path);
int pb_parse_int(const char *s, int def);
int pb_write_all(int fd, const void *buf, size_t len);

/* Primary IPv4 address / interface and stable UUID derived from its MAC. */
int pb_primary_ip(char *ip, size_t ip_cap, char *ifname, size_t if_cap);
const char *pb_uuid(void);

/* Small growable string buffer used for JSON and HTTP responses. */
typedef struct {
    char *data;
    size_t len, cap;
} strbuf_t;

void sb_init(strbuf_t *sb);
void sb_free(strbuf_t *sb);
bool sb_append(strbuf_t *sb, const char *s);
bool sb_appendn(strbuf_t *sb, const char *s, size_t n);
bool sb_printf(strbuf_t *sb, const char *fmt, ...)
    __attribute__((format(printf, 2, 3)));
bool sb_append_json_string(strbuf_t *sb, const char *s);

/* Firmware / image helpers. */
void pb_hex(const uint8_t *in, size_t n, char *out);
