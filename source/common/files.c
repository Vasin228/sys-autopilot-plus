#include "files.h"
#include "json.h"
#include "log.h"
#include "scratch.h"
#include "sha256.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <dirent.h>
#include <unistd.h>
#include <sys/stat.h>

#define IO_BUF_SIZE 0x8000 // 32 KB
#define g_io_buf ((char *)g_scratch_buf)

bool files_resolve(const char *userpath, char *out, size_t outsz, const char **err) {
    if (userpath == NULL || userpath[0] == '\0') {
        *err = "missing path";
        return false;
    }
    if (userpath[0] != '/') {
        *err = "path must be absolute (start with /)";
        return false;
    }
    // Reject any ".." path segment.
    const char *p = userpath;
    while ((p = strstr(p, "..")) != NULL) {
        bool start_ok = (p == userpath) || p[-1] == '/';
        bool end_ok = p[2] == '\0' || p[2] == '/';
        if (start_ok && end_ok) {
            *err = "path traversal not allowed";
            return false;
        }
        p += 2;
    }
    if ((size_t)snprintf(out, outsz, FILES_ROOT "%s", userpath) >= outsz) {
        *err = "path too long";
        return false;
    }
    return true;
}

void files_mkdirs_for(const char *fspath) {
    char tmp[768];
    snprintf(tmp, sizeof(tmp), "%s", fspath);
    // Skip the root prefix ("sdmc:/").
    char *p = strchr(tmp, '/');
    if (!p)
        return;
    p++;
    for (; *p; p++) {
        if (*p == '/') {
            *p = '\0';
            mkdir(tmp, 0777);
            *p = '/';
        }
    }
}

// Resolves the "path" query param. On failure sends a 400 and returns false.
static bool resolve_query_path(HttpRequest *req, char *out, size_t outsz) {
    char path[512];
    if (!http_query_get(req, "path", path, sizeof(path)) || path[0] == '\0') {
        http_send_error(req->fd, 400, "missing 'path' query parameter");
        return false;
    }
    const char *err = NULL;
    if (!files_resolve(path, out, outsz, &err)) {
        http_send_error(req->fd, 400, err);
        return false;
    }
    return true;
}

// Appends to a heap-grown buffer, doubling as needed up to 256 KB. Returns false on OOM/cap.
#define LISTING_MAX_BYTES (256 * 1024)
static bool buf_append(char **buf, size_t *len, size_t *cap, const char *data, size_t n) {
    if (*len + n + 1 > LISTING_MAX_BYTES)
        return false;
    if (*len + n + 1 > *cap) {
        size_t newcap = *cap ? *cap : 1024;
        while (*len + n + 1 > newcap)
            newcap *= 2;
        if (newcap > LISTING_MAX_BYTES)
            newcap = LISTING_MAX_BYTES;
        char *nb = realloc(*buf, newcap);
        if (!nb)
            return false;
        *buf = nb;
        *cap = newcap;
    }
    memcpy(*buf + *len, data, n);
    *len += n;
    (*buf)[*len] = '\0';
    return true;
}

static const char *content_type_for(const char *path) {
    const char *ext = strrchr(path, '.');
    if (!ext)
        return "application/octet-stream";
    ext++;
    if (strcasecmp(ext, "txt") == 0 || strcasecmp(ext, "log") == 0 ||
        strcasecmp(ext, "ini") == 0 || strcasecmp(ext, "cfg") == 0 ||
        strcasecmp(ext, "md") == 0)
        return "text/plain";
    if (strcasecmp(ext, "json") == 0)
        return "application/json";
    if (strcasecmp(ext, "html") == 0 || strcasecmp(ext, "htm") == 0)
        return "text/html";
    if (strcasecmp(ext, "jpg") == 0 || strcasecmp(ext, "jpeg") == 0)
        return "image/jpeg";
    if (strcasecmp(ext, "png") == 0)
        return "image/png";
    return "application/octet-stream";
}

char *files_build_listing(const char *fspath, const char *userpath,
                          size_t *out_len, const char **err) {
    DIR *dir = opendir(fspath);
    if (!dir) {
        *err = "directory not found";
        return NULL;
    }

    char *json = NULL;
    size_t len = 0, cap = 0;
    bool ok = true;

    char head[600];
    char escaped[520];
    if (json_escape(userpath, strlen(userpath), escaped, sizeof(escaped)) == (size_t)-1) {
        closedir(dir);
        *err = "path too long";
        return NULL;
    }
    int n = snprintf(head, sizeof(head), "{\"path\":\"%s\",\"entries\":[", escaped);
    ok = (n > 0 && (size_t)n < sizeof(head)) && buf_append(&json, &len, &cap, head, (size_t)n);

    struct dirent *ent;
    bool first = true;
    while (ok && (ent = readdir(dir)) != NULL) {
        if (strcmp(ent->d_name, ".") == 0 || strcmp(ent->d_name, "..") == 0)
            continue;

        char full[1025];
        int fn = snprintf(full, sizeof(full), "%s%s%s", fspath,
                          fspath[strlen(fspath) - 1] == '/' ? "" : "/", ent->d_name);
        struct stat st;
        bool have_st = fn > 0 && (size_t)fn < sizeof(full) && stat(full, &st) == 0;
        bool is_dir = have_st && S_ISDIR(st.st_mode);

        if (json_escape(ent->d_name, strlen(ent->d_name), escaped,
                        sizeof(escaped)) == (size_t)-1)
            continue;

        char entry[640];
        if (is_dir) {
            n = snprintf(entry, sizeof(entry), "%s{\"name\":\"%s\",\"type\":\"dir\"}",
                         first ? "" : ",", escaped);
        } else {
            n = snprintf(entry, sizeof(entry),
                         "%s{\"name\":\"%s\",\"type\":\"file\",\"size\":%lld,\"mtime\":%lld}",
                         first ? "" : ",", escaped,
                         have_st ? (long long)st.st_size : 0LL,
                         have_st ? (long long)st.st_mtime : 0LL);
        }
        if (n <= 0 || (size_t)n >= sizeof(entry))
            continue;
        ok = buf_append(&json, &len, &cap, entry, (size_t)n);
        first = false;
    }
    closedir(dir);

    if (ok)
        ok = buf_append(&json, &len, &cap, "]}", 2);

    if (!ok) {
        free(json);
        *err = "out of memory building listing";
        return NULL;
    }
    *out_len = len;
    return json;
}

bool files_delete_path(const char *fspath, const char **err) {
    struct stat st;
    if (stat(fspath, &st) != 0) {
        *err = "no such file or directory";
        return false;
    }
    if (S_ISDIR(st.st_mode)) {
        if (rmdir(fspath) != 0) {
            *err = "rmdir failed (directory not empty?)";
            return false;
        }
    } else if (remove(fspath) != 0) {
        *err = "delete failed";
        return false;
    }
    return true;
}

bool files_hash_sha256(const char *fspath, char out_hex[65], long long *out_size,
                       const char **err) {
    struct stat st;
    if (stat(fspath, &st) != 0) {
        *err = "no such file or directory";
        return false;
    }
    if (S_ISDIR(st.st_mode)) {
        *err = "is a directory";
        return false;
    }

    FILE *f = fopen(fspath, "rb");
    if (!f) {
        *err = "open failed";
        return false;
    }

    Sha256Stream sha;
    sha256_stream_init(&sha);

    long long total = 0;
    size_t n;
    while ((n = fread(g_io_buf, 1, IO_BUF_SIZE, f)) > 0) {
        sha256_stream_update(&sha, g_io_buf, n);
        total += (long long)n;
    }
    bool read_err = ferror(f) != 0;
    fclose(f);
    if (read_err) {
        *err = "read failed";
        return false;
    }

    uint8_t digest[32];
    sha256_stream_final(&sha, digest);

    static const char hex[] = "0123456789abcdef";
    for (int i = 0; i < 32; i++) {
        out_hex[i * 2]     = hex[digest[i] >> 4];
        out_hex[i * 2 + 1] = hex[digest[i] & 0xF];
    }
    out_hex[64] = '\0';

    if (out_size)
        *out_size = total;
    return true;
}

static void send_file(HttpRequest *req, const char *fspath, const struct stat *st) {
    long long offset = 0;
    long long length = -1;
    char val[32];
    if (http_query_get(req, "offset", val, sizeof(val))) {
        char *end = NULL;
        errno = 0;
        long long v = strtoll(val, &end, 10);
        if (errno != 0 || end == val || *end != '\0') {
            http_send_error(req->fd, 400, "invalid 'offset'");
            return;
        }
        offset = v;
    }
    if (http_query_get(req, "length", val, sizeof(val))) {
        char *end = NULL;
        errno = 0;
        long long v = strtoll(val, &end, 10);
        if (errno != 0 || end == val || *end != '\0') {
            http_send_error(req->fd, 400, "invalid 'length'");
            return;
        }
        length = v;
    }

    long long fsize = (long long)st->st_size;
    if (offset < 0) {
        // Negative offset: read the last N bytes (tail).
        offset = fsize + offset;
        if (offset < 0)
            offset = 0;
    }
    if (offset > fsize)
        offset = fsize;
    long long avail = fsize - offset;
    if (length < 0 || length > avail)
        length = avail;

    FILE *f = fopen(fspath, "rb");
    if (!f) {
        http_send_error(req->fd, 404, "file not found");
        return;
    }
    if (offset > 0 && fseek(f, (long)offset, SEEK_SET) != 0) {
        fclose(f);
        http_send_error(req->fd, 500, "seek failed");
        return;
    }

    http_send_header(req->fd, 200, content_type_for(fspath), (size_t)length);

    long long remaining = length;
    while (remaining > 0) {
        size_t chunk = remaining > IO_BUF_SIZE ? IO_BUF_SIZE : (size_t)remaining;
        size_t n = fread(g_io_buf, 1, chunk, f);
        if (n == 0)
            break;
        if (!http_write_all(req->fd, g_io_buf, n))
            break;
        remaining -= (long long)n;
    }
    fclose(f);
    if (remaining > 0)
        req->keep_alive = false;
}

void files_handle_get(HttpRequest *req) {
    char fspath[768];
    if (!resolve_query_path(req, fspath, sizeof(fspath)))
        return;

    size_t rootlen = strlen(FILES_ROOT);

    // Trailing slash forces a directory interpretation.
    size_t plen = strlen(fspath);
    bool want_dir = plen > rootlen + 1 && fspath[plen - 1] == '/';
    if (want_dir)
        fspath[plen - 1] = '\0'; // stat without trailing slash

    struct stat st;
    if (stat(fspath, &st) != 0) {
        http_send_error(req->fd, 404, "no such file or directory");
        return;
    }

    if (S_ISDIR(st.st_mode)) {
        const char *err = NULL;
        size_t len = 0;
        char *json = files_build_listing(fspath, fspath + rootlen, &len, &err);
        if (!json) {
            http_send_error(req->fd, 500, err);
            return;
        }
        http_send_response(req->fd, 200, "application/json", json, len);
        free(json);
    } else if (want_dir) {
        http_send_error(req->fd, 400, "not a directory");
    } else {
        send_file(req, fspath, &st);
    }
}

void files_handle_hash(HttpRequest *req) {
    char fspath[768];
    if (!resolve_query_path(req, fspath, sizeof(fspath)))
        return;

    char hexbuf[65];
    long long size = 0;
    const char *err = NULL;
    if (!files_hash_sha256(fspath, hexbuf, &size, &err)) {
        int code = (err && strstr(err, "no such")) ? 404
                 : (err && strstr(err, "directory")) ? 400
                 : 500;
        http_send_error(req->fd, code, err);
        return;
    }
    char escaped[768];
    const char *rel = fspath + strlen(FILES_ROOT);
    if (json_escape(rel, strlen(rel), escaped, sizeof(escaped)) == (size_t)-1)
        snprintf(escaped, sizeof(escaped), "%s", rel);
    http_send_json(req->fd, 200,
                   "{\"path\":\"%s\",\"algorithm\":\"sha256\",\"hash\":\"%s\",\"size\":%lld}",
                   escaped, hexbuf, size);
}

void files_handle_put(HttpRequest *req) {
    char fspath[768];
    if (!resolve_query_path(req, fspath, sizeof(fspath)))
        return;

    if (!req->has_content_length) {
        http_send_error(req->fd, 411, "Content-Length required");
        return;
    }

    size_t fplen = strlen(fspath);
    if (fplen == 0 || fspath[fplen - 1] == '/') {
        req->keep_alive = false;
        http_send_error(req->fd, 400, "path must be a file, not a directory");
        return;
    }
    struct stat st;
    if (stat(fspath, &st) == 0 && S_ISDIR(st.st_mode)) {
        req->keep_alive = false;
        http_send_error(req->fd, 400, "target path is a directory");
        return;
    }

    char tmppath[784];
    if ((size_t)snprintf(tmppath, sizeof(tmppath), "%s.tmp", fspath) >= sizeof(tmppath)) {
        http_send_error(req->fd, 400, "path too long");
        return;
    }

    files_mkdirs_for(fspath);

    // Stage into a temp file first so an aborted or failed upload never clobbers an existing file.
    FILE *f = fopen(tmppath, "wb");
    if (!f) {
        req->keep_alive = false;
        http_send_error(req->fd, 500, "failed to open temp file for writing");
        return;
    }

    size_t total = 0;
    bool write_err = false;
    while (total < req->content_length) {
        ssize_t n = http_read_body(req, g_io_buf, IO_BUF_SIZE);
        if (n <= 0)
            break;
        if (fwrite(g_io_buf, 1, (size_t)n, f) != (size_t)n) {
            write_err = true;
            break;
        }
        total += (size_t)n;
    }
    if (fflush(f) != 0 || ferror(f))
        write_err = true;
    if (fclose(f) != 0)
        write_err = true;

    if (write_err) {
        req->keep_alive = false;
        remove(tmppath);
        http_send_error(req->fd, 507, "write failed (sd card full?)");
        return;
    }
    if (total != req->content_length) {
        req->keep_alive = false;
        remove(tmppath);
        http_send_error(req->fd, 400, "incomplete upload");
        return;
    }

    // Try direct rename first; fall back to remove+rename on FatFS/newlib targets that fail EEXIST.
    if (rename(tmppath, fspath) != 0) {
        remove(fspath);
        if (rename(tmppath, fspath) != 0) {
            remove(tmppath);
            http_send_error(req->fd, 500, "failed to move uploaded file into place");
            return;
        }
    }

    LOGF("files: wrote %zu bytes to %s\n", total, fspath);
    char escaped[768];
    const char *rel = fspath + strlen(FILES_ROOT);
    if (json_escape(rel, strlen(rel), escaped, sizeof(escaped)) == (size_t)-1)
        snprintf(escaped, sizeof(escaped), "%s", rel);
    http_send_json(req->fd, 201, "{\"written\":%zu,\"path\":\"%s\"}", total, escaped);
}

void files_handle_delete(HttpRequest *req) {
    char fspath[768];
    if (!resolve_query_path(req, fspath, sizeof(fspath)))
        return;

    const char *err = NULL;
    if (!files_delete_path(fspath, &err)) {
        http_send_error(req->fd, err && strstr(err, "no such") ? 404 : 500, err);
        return;
    }
    char escaped[768];
    const char *rel = fspath + strlen(FILES_ROOT);
    if (json_escape(rel, strlen(rel), escaped, sizeof(escaped)) == (size_t)-1)
        snprintf(escaped, sizeof(escaped), "%s", rel);
    http_send_json(req->fd, 200, "{\"deleted\":\"%s\"}", escaped);
}
