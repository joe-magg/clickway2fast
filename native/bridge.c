/// Native bridge for the KDE-only build:
///  - Unix-socket helpers for the unprivileged GUI <-> privileged cw2f-helper helper.
///  - XDG GlobalShortcuts portal client (KDE Plasma 6) on a background thread using sd-bus.
///
/// No keyboard/evdev access happens here. All raw mouse injection stays in cw2f-helper.
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/un.h>
#include <unistd.h>
#include <time.h>
#include <systemd/sd-bus.h>

#define AC_DEFAULT_SOCKET "/run/cw2f/control.sock"

static const char *ac_socket_path(void) {
    const char *p = getenv("CW2F_SOCKET");
    return (p && p[0]) ? p : AC_DEFAULT_SOCKET;
}

// Read ACTIVE_UID from systemd-logind's seat0 state file. Returns -1 if unavailable.
static int ac_active_seat_uid(void) {
    FILE *f = fopen("/run/systemd/seats/seat0", "re");
    if (!f) return -1;
    char line[256];
    int uid = -1;
    while (fgets(line, sizeof(line), f)) {
        if (strncmp(line, "ACTIVE_UID=", 11) == 0) {
            uid = atoi(line + 11);
            break;
        }
    }
    fclose(f);
    return uid;
}

int ac_unix_listen(int mode) {
    const char *path = ac_socket_path();
    char dir[sizeof(((struct sockaddr_un *)0)->sun_path)];
    if (strlen(path) >= sizeof(((struct sockaddr_un *)0)->sun_path)) return -ENAMETOOLONG;
    snprintf(dir, sizeof(dir), "%s", path);
    char *slash = strrchr(dir, '/');
    if (slash && slash != dir) {
        *slash = '\0';
        mkdir(dir, 0755);
    }
    unlink(path);
    int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    if (fd < 0) return -errno;
    struct sockaddr_un addr;
    memset(&addr, 0, sizeof(addr));
    addr.sun_family = AF_UNIX;
    snprintf(addr.sun_path, sizeof(addr.sun_path), "%s", path);
    if (bind(fd, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        int e = errno;
        close(fd);
        return -e;
    }
    chmod(path, (mode_t)mode);
    if (listen(fd, 8) < 0) {
        int e = errno;
        close(fd);
        unlink(path);
        return -e;
    }
    return fd;
}

// Accept one pending connection, accepting only the user of the active local seat.
// Returns client fd, -EAGAIN when no connection is pending, or another negative errno.
int ac_unix_accept(int listen_fd) {
    int cfd = accept4(listen_fd, NULL, NULL, SOCK_NONBLOCK | SOCK_CLOEXEC);
    if (cfd < 0) return errno == EAGAIN || errno == EWOULDBLOCK ? -EAGAIN : -errno;
    struct ucred cred;
    socklen_t clen = sizeof(cred);
    if (getsockopt(cfd, SOL_SOCKET, SO_PEERCRED, &cred, &clen) < 0) {
        int e = errno;
        close(cfd);
        return -e;
    }
    int active = ac_active_seat_uid();
    if (active >= 0 && (uid_t)active != cred.uid) {
        close(cfd);
        return -EACCES;
    }
    return cfd;
}

int ac_unix_connect(void) {
    const char *path = ac_socket_path();
    int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0) return -errno;
    struct sockaddr_un addr;
    memset(&addr, 0, sizeof(addr));
    addr.sun_family = AF_UNIX;
    if (strlen(path) >= sizeof(addr.sun_path)) {
        close(fd);
        return -ENAMETOOLONG;
    }
    snprintf(addr.sun_path, sizeof(addr.sun_path), "%s", path);
    if (connect(fd, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        int e = errno;
        close(fd);
        return -e;
    }
    int flags = fcntl(fd, F_GETFL, 0);
    if (flags >= 0) fcntl(fd, F_SETFL, flags | O_NONBLOCK);
    return fd;
}

// ---------------------------------------------------------------------------
// XDG GlobalShortcuts portal client (KDE Plasma 6)

#define PORTAL_DEST "org.freedesktop.portal.Desktop"
#define PORTAL_PATH "/org/freedesktop/portal/desktop"
#define GS_IFACE "org.freedesktop.portal.GlobalShortcuts"
#define REQ_IFACE "org.freedesktop.portal.Request"
#define REG_IFACE "org.freedesktop.host.portal.Registry"

static pthread_mutex_t g_trigger_lock = PTHREAD_MUTEX_INITIALIZER;
static char g_trigger[256];
static _Atomic int g_portal_status = 0; // 0 starting, 1 ready, 2 error
static _Atomic int g_portal_error = 0;
static _Atomic unsigned long long g_toggles = 0;
static _Atomic int g_want_configure = 0;
static _Atomic int g_portal_started = 0;

struct portal_ctx {
    sd_bus *bus;
    char app_id[128];
    char shortcut_id[64];
    char description[128];
    char preferred[64];
    char sender[128];
    char session[256];
    char pending_request[512];
    int got_response;
    uint32_t response_code;
    char result_session[256];
    char trigger[256];
    int configure_refresh;
};

static void set_trigger(const char *text) {
    pthread_mutex_lock(&g_trigger_lock);
    snprintf(g_trigger, sizeof(g_trigger), "%s", text ? text : "");
    pthread_mutex_unlock(&g_trigger_lock);
}

static int ctx_parse_shortcuts_array(sd_bus_message *m, struct portal_ctx *ctx) {
    int r;
    r = sd_bus_message_enter_container(m, 'a', "(sa{sv})");
    if (r < 0) return r;
    while ((r = sd_bus_message_enter_container(m, 'r', "sa{sv}")) > 0) {
        const char *id = NULL;
        if ((r = sd_bus_message_read(m, "s", &id)) < 0) return r;
        if ((r = sd_bus_message_enter_container(m, 'a', "{sv}")) < 0) return r;
        while ((r = sd_bus_message_enter_container(m, 'e', "sv")) > 0) {
            const char *key = NULL;
            if ((r = sd_bus_message_read(m, "s", &key)) < 0) return r;
            if (strcmp(key, "trigger_description") == 0) {
                const char *val = NULL;
                if ((r = sd_bus_message_read(m, "v", "s", &val)) < 0) return r;
                if (val) snprintf(ctx->trigger, sizeof(ctx->trigger), "%s", val);
            } else if (strcmp(key, "description") == 0) {
                const char *val = NULL;
                if ((r = sd_bus_message_read(m, "v", "s", &val)) < 0) return r;
            } else {
                if ((r = sd_bus_message_skip(m, NULL)) < 0) return r;
            }
            if ((r = sd_bus_message_exit_container(m)) < 0) return r;
        }
        if (r < 0) return r;
        if ((r = sd_bus_message_exit_container(m)) < 0) return r;
        if ((r = sd_bus_message_exit_container(m)) < 0) return r;
    }
    if (r < 0) return r;
    return sd_bus_message_exit_container(m);
}

static int on_portal_response(sd_bus_message *m, void *userdata, sd_bus_error *ret_error) {
    (void)ret_error;
    struct portal_ctx *ctx = userdata;
    const char *path = sd_bus_message_get_path(m);
    if (!path || strcmp(path, ctx->pending_request) != 0) return 0;
    uint32_t code = 999;
    int r = sd_bus_message_read(m, "u", &code);
    if (r < 0) return 0;
    ctx->response_code = code;
    if ((r = sd_bus_message_enter_container(m, 'a', "{sv}")) >= 0) {
        while ((r = sd_bus_message_enter_container(m, 'e', "sv")) > 0) {
            const char *key = NULL;
            if ((r = sd_bus_message_read(m, "s", &key)) < 0) break;
            if (strcmp(key, "session_handle") == 0) {
                const char *val = NULL;
                if ((r = sd_bus_message_read(m, "v", "s", &val)) >= 0 && val) {
                    snprintf(ctx->result_session, sizeof(ctx->result_session), "%s", val);
                    snprintf(ctx->session, sizeof(ctx->session), "%s", val);
                }
            } else if (strcmp(key, "shortcuts") == 0) {
                if ((r = sd_bus_message_enter_container(m, 'v', "a(sa{sv})")) >= 0) {
                    ctx_parse_shortcuts_array(m, ctx);
                    sd_bus_message_exit_container(m);
                }
            } else {
                sd_bus_message_skip(m, NULL);
            }
            sd_bus_message_exit_container(m);
        }
        sd_bus_message_exit_container(m);
    }
    ctx->got_response = 1;
    return 0;
}

// Actual Activated handler: signature (o session_handle, s shortcut_id, t timestamp, a{sv} options)
static int on_portal_activated_real(sd_bus_message *m, void *userdata, sd_bus_error *ret_error) {
    (void)ret_error;
    struct portal_ctx *ctx = userdata;
    const char *session = NULL, *id = NULL;
    uint64_t ts = 0;
    if (sd_bus_message_read(m, "o", &session) < 0) return 0;
    if (sd_bus_message_read(m, "s", &id) < 0) return 0;
    if (sd_bus_message_read(m, "t", &ts) < 0) return 0;
    sd_bus_message_skip(m, "a{sv}");
    (void)ts;
    if (id && strcmp(id, ctx->shortcut_id) == 0) {
        atomic_fetch_add(&g_toggles, 1);
    }
    return 0;
}

static int on_portal_shortcuts_changed(sd_bus_message *m, void *userdata, sd_bus_error *ret_error) {
    (void)ret_error;
    struct portal_ctx *ctx = userdata;
    const char *session = NULL;
    if (sd_bus_message_read(m, "o", &session) < 0) return 0;
    if (ctx_parse_shortcuts_array(m, ctx) >= 0) {
        set_trigger(ctx->trigger);
    }
    return 0;
}

static void ctx_request_path(struct portal_ctx *ctx, const char *token, char *out, size_t n) {
    snprintf(out, n, "/org/freedesktop/portal/desktop/request/%s/%s", ctx->sender, token);
}

static int ctx_call_request(struct portal_ctx *ctx, sd_bus_message *m, const char *request_path) {
    sd_bus_error err = SD_BUS_ERROR_NULL;
    sd_bus_message *reply = NULL;
    snprintf(ctx->pending_request, sizeof(ctx->pending_request), "%s", request_path);
    ctx->got_response = 0;
    ctx->response_code = 999;
    int r = sd_bus_call(ctx->bus, m, 5000000, &err, &reply);
    sd_bus_error_free(&err);
    if (reply) sd_bus_message_unref(reply);
    if (r < 0) return r;
    int waited = 0;
    while (!ctx->got_response && waited < 5000) {
        r = sd_bus_process(ctx->bus, NULL);
        if (r < 0) return r;
        if (r > 0) continue;
        r = sd_bus_wait(ctx->bus, 50 * 1000);
        if (r < 0) return r;
        waited += 50;
    }
    if (!ctx->got_response) return -ETIMEDOUT;
    if (ctx->response_code != 0) return (int)ctx->response_code + 1000;
    return 0;
}

static int append_sv_str(sd_bus_message *m, const char *key, const char *val) {
    int r = sd_bus_message_open_container(m, 'e', "sv");
    if (r < 0) return r;
    if ((r = sd_bus_message_append(m, "s", key)) < 0) return r;
    if ((r = sd_bus_message_append(m, "v", "s", val)) < 0) return r;
    return sd_bus_message_close_container(m);
}

static int portal_create_session(struct portal_ctx *ctx) {
    char token[96], stoken[96], req[512];
    int seq = (int)(getpid() % 100000);
    snprintf(token, sizeof(token), "ac_create_%d", seq);
    snprintf(stoken, sizeof(stoken), "ac_session_%d", seq);
    ctx_request_path(ctx, token, req, sizeof(req));
    sd_bus_message *m = NULL;
    int r = sd_bus_message_new_method_call(ctx->bus, &m, PORTAL_DEST, PORTAL_PATH, GS_IFACE, "CreateSession");
    if (r < 0) return r;
    sd_bus_message_open_container(m, 'a', "{sv}");
    append_sv_str(m, "handle_token", token);
    append_sv_str(m, "session_handle_token", stoken);
    sd_bus_message_close_container(m);
    ctx->result_session[0] = 0;
    r = ctx_call_request(ctx, m, req);
    sd_bus_message_unref(m);
    if (r < 0) return r;
    if (!ctx->result_session[0]) return -ENOENT;
    snprintf(ctx->session, sizeof(ctx->session), "%s", ctx->result_session);
    return 0;
}

static int portal_bind_shortcuts(struct portal_ctx *ctx) {
    char token[96], req[512];
    int seq = (int)(getpid() % 100000);
    snprintf(token, sizeof(token), "ac_bind_%d", seq);
    ctx_request_path(ctx, token, req, sizeof(req));
    sd_bus_message *m = NULL;
    int r = sd_bus_message_new_method_call(ctx->bus, &m, PORTAL_DEST, PORTAL_PATH, GS_IFACE, "BindShortcuts");
    if (r < 0) return r;
    sd_bus_message_append(m, "o", ctx->session);
    sd_bus_message_open_container(m, 'a', "(sa{sv})");
    sd_bus_message_open_container(m, 'r', "sa{sv}");
    sd_bus_message_append(m, "s", ctx->shortcut_id);
    sd_bus_message_open_container(m, 'a', "{sv}");
    append_sv_str(m, "description", ctx->description);
    if (ctx->preferred[0]) append_sv_str(m, "preferred_trigger", ctx->preferred);
    sd_bus_message_close_container(m);
    sd_bus_message_close_container(m);
    sd_bus_message_close_container(m);
    sd_bus_message_append(m, "s", "");
    sd_bus_message_open_container(m, 'a', "{sv}");
    append_sv_str(m, "handle_token", token);
    sd_bus_message_close_container(m);
    ctx->trigger[0] = 0;
    r = ctx_call_request(ctx, m, req);
    sd_bus_message_unref(m);
    if (r < 0) return r;
    set_trigger(ctx->trigger);
    return 0;
}

static int portal_list_shortcuts(struct portal_ctx *ctx) {
    char token[96], req[512];
    int seq = (int)((getpid() + ctx->configure_refresh * 7919) % 100000);
    snprintf(token, sizeof(token), "ac_list_%d", seq);
    ctx_request_path(ctx, token, req, sizeof(req));
    sd_bus_message *m = NULL;
    int r = sd_bus_message_new_method_call(ctx->bus, &m, PORTAL_DEST, PORTAL_PATH, GS_IFACE, "ListShortcuts");
    if (r < 0) return r;
    sd_bus_message_append(m, "o", ctx->session);
    sd_bus_message_open_container(m, 'a', "{sv}");
    append_sv_str(m, "handle_token", token);
    sd_bus_message_close_container(m);
    r = ctx_call_request(ctx, m, req);
    sd_bus_message_unref(m);
    if (r < 0) return r;
    set_trigger(ctx->trigger);
    return 0;
}

static int portal_configure_shortcuts(struct portal_ctx *ctx) {
    sd_bus_message *m = NULL;
    int r = sd_bus_message_new_method_call(ctx->bus, &m, PORTAL_DEST, PORTAL_PATH, GS_IFACE, "ConfigureShortcuts");
    if (r < 0) return r;
    sd_bus_message_append(m, "o", ctx->session);
    sd_bus_message_append(m, "s", "");
    sd_bus_message_open_container(m, 'a', "{sv}");
    sd_bus_message_close_container(m);
    sd_bus_error err = SD_BUS_ERROR_NULL;
    sd_bus_message *reply = NULL;
    r = sd_bus_call(ctx->bus, m, 5000000, &err, &reply);
    sd_bus_error_free(&err);
    if (reply) sd_bus_message_unref(reply);
    sd_bus_message_unref(m);
    return r < 0 ? r : 0;
}

static uint64_t mono_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000u + (uint64_t)ts.tv_nsec / 1000000u;
}

static void *portal_thread(void *arg) {
    struct portal_ctx *ctx = arg;
    sd_bus *bus = NULL;
    int r = sd_bus_open_user(&bus);
    if (r < 0) { atomic_store(&g_portal_error, -r); atomic_store(&g_portal_status, 2); goto done; }
    ctx->bus = bus;
    const char *unique = NULL;
    if (sd_bus_get_unique_name(bus, &unique) < 0 || !unique) { atomic_store(&g_portal_error, ENOTCONN); atomic_store(&g_portal_status, 2); goto done; }
    size_t j = 0;
    for (size_t i = 0; unique[i] && j + 1 < sizeof(ctx->sender); i++) {
        if (unique[i] == ':') continue;
        ctx->sender[j++] = unique[i] == '.' ? '_' : unique[i];
    }
    ctx->sender[j] = 0;

    // Host apps must register their desktop-file app id before any other portal call.
    sd_bus_error err = SD_BUS_ERROR_NULL;
    r = sd_bus_call_method(bus, PORTAL_DEST, PORTAL_PATH, REG_IFACE, "Register", &err, NULL, "sa{sv}", ctx->app_id, 0);
    sd_bus_error_free(&err);
    if (r < 0) { atomic_store(&g_portal_error, -r); atomic_store(&g_portal_status, 2); goto done; }

    // Signals: Request.Response, GlobalShortcuts.Activated, GlobalShortcuts.ShortcutsChanged.
    if (sd_bus_add_match(bus, NULL,
            "type='signal',interface='org.freedesktop.portal.Request',member='Response'",
            on_portal_response, ctx) < 0) { atomic_store(&g_portal_error, EIO); atomic_store(&g_portal_status, 2); goto done; }
    if (sd_bus_add_match(bus, NULL,
            "type='signal',interface='org.freedesktop.portal.GlobalShortcuts',member='Activated'",
            on_portal_activated_real, ctx) < 0) { atomic_store(&g_portal_error, EIO); atomic_store(&g_portal_status, 2); goto done; }
    if (sd_bus_add_match(bus, NULL,
            "type='signal',interface='org.freedesktop.portal.GlobalShortcuts',member='ShortcutsChanged'",
            on_portal_shortcuts_changed, ctx) < 0) { atomic_store(&g_portal_error, EIO); atomic_store(&g_portal_status, 2); goto done; }
    sd_bus_flush(bus);

    r = portal_create_session(ctx);
    if (r < 0) { atomic_store(&g_portal_error, r); atomic_store(&g_portal_status, 2); goto done; }
    r = portal_bind_shortcuts(ctx);
    if (r < 0) { atomic_store(&g_portal_error, r); atomic_store(&g_portal_status, 2); goto done; }
    atomic_store(&g_portal_status, 1);

    uint64_t refresh_at = 0;
    int refresh_count = 0;
    for (;;) {
        if (atomic_exchange(&g_want_configure, 0)) {
            int cr = portal_configure_shortcuts(ctx);
            if (cr < 0) {
                atomic_store(&g_portal_error, -cr);
            } else {
                refresh_at = mono_ms() + 600;
                refresh_count = 2;
            }
        }
        if (refresh_count > 0 && mono_ms() >= refresh_at) {
            ctx->configure_refresh = refresh_count;
            portal_list_shortcuts(ctx);
            refresh_count--;
            refresh_at = mono_ms() + 900;
        }
        r = sd_bus_process(bus, NULL);
        if (r < 0) {
            atomic_store(&g_portal_error, -r);
            break;
        }
        if (r > 0) continue;
        sd_bus_wait(bus, 50 * 1000);
    }
done:
    if (bus) sd_bus_unref(bus);
    free(ctx);
    return NULL;
}

int ac_portal_start(const char *app_id, const char *shortcut_id, const char *description, const char *preferred) {
    if (atomic_load(&g_portal_started)) return 0;
    struct portal_ctx *ctx = calloc(1, sizeof(*ctx));
    if (!ctx) return -ENOMEM;
    snprintf(ctx->app_id, sizeof(ctx->app_id), "%s", app_id ? app_id : "");
    snprintf(ctx->shortcut_id, sizeof(ctx->shortcut_id), "%s", shortcut_id ? shortcut_id : "toggle");
    snprintf(ctx->description, sizeof(ctx->description), "%s", description ? description : "Toggle clicking");
    snprintf(ctx->preferred, sizeof(ctx->preferred), "%s", preferred ? preferred : "");
    atomic_store(&g_portal_status, 0);
    atomic_store(&g_portal_error, 0);
    atomic_store(&g_toggles, 0);
    atomic_store(&g_want_configure, 0);
    set_trigger("");
    pthread_t th;
    int r = pthread_create(&th, NULL, portal_thread, ctx);
    if (r != 0) {
        free(ctx);
        atomic_store(&g_portal_status, 2);
        atomic_store(&g_portal_error, r);
        return -r;
    }
    pthread_detach(th);
    atomic_store(&g_portal_started, 1);
    return 0;
}

unsigned long long ac_portal_take_toggles(void) {
    return atomic_exchange(&g_toggles, 0);
}

int ac_portal_status(void) { return atomic_load(&g_portal_status); }
int ac_portal_error(void) { return atomic_load(&g_portal_error); }
int ac_portal_configure(void) {
    if (atomic_load(&g_portal_status) != 1) return -1;
    atomic_store(&g_want_configure, 1);
    return 0;
}

int ac_portal_trigger(char *buf, size_t n) {
    if (!buf || n == 0) return 0;
    pthread_mutex_lock(&g_trigger_lock);
    size_t len = strlen(g_trigger);
    if (len >= n) len = n - 1;
    memcpy(buf, g_trigger, len);
    buf[len] = 0;
    pthread_mutex_unlock(&g_trigger_lock);
    return (int)len;
}
