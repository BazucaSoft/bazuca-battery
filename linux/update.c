// Bazuca Battery for Linux — updates from the latest GitHub release.
//
// Once a day (and from the menu) it reads GitHub's releases/latest. When there is a newer version, the menu offers
// it. Installed from a .deb or .rpm, it downloads the package for this computer, checks its size and SHA-256 against
// what GitHub reports, and installs it through PackageKit, the service the software centers use: the system asks for
// the administrator password in its own window, then the app starts again. Built from source, or where there is no
// PackageKit, "Update" opens the release page instead.
#include "update.h"

#include <gio/gio.h>
#include <json-glib/json-glib.h>
#include <libsoup/soup.h>
#include <stdlib.h>
#include <string.h>

#ifndef VERSION
#define VERSION "0"
#endif
#ifndef CHANNEL  // deb, rpm or source: how this copy was installed (set by the Makefile)
#define CHANNEL "source"
#endif
#ifndef ASSET  // the release file for this computer, with %s for the version
#define ASSET ""
#endif
#ifndef BINDIR
#define BINDIR "/usr/local/bin"
#endif

#ifndef LATEST  // only tests point it elsewhere (at build time, never from the environment)
#define LATEST "https://api.github.com/repos/BazucaSoft/bazuca-battery/releases/latest"
#endif
#define PK_NAME "org.freedesktop.PackageKit"
#define PK_TRANSACTION "org.freedesktop.PackageKit.Transaction"

static void (*on_changed)(void);
static void (*on_notify)(const char *, const char *);
static SoupSession *session;
static gboolean busy;
static char *available, *release_page, *asset_name, *asset_url, *asset_digest, *pk_error;
static gint64 asset_size = -1;
static GDBusConnection *system_bus;
static guint pk_subscription;

// ---- Small things ----

/// "1.10" is newer than "1.9"; missing parts count as 0 ("1.1" == "1.1.0").
static gboolean is_newer(const char *candidate, const char *current) {
    char **a = g_strsplit(candidate, ".", -1), **b = g_strsplit(current, ".", -1);
    guint na = g_strv_length(a), nb = g_strv_length(b);
    int order = 0;
    for (guint i = 0; i < MAX(na, nb) && !order; i++) {
        long x = i < na ? atol(a[i]) : 0, y = i < nb ? atol(b[i]) : 0;
        order = (x > y) - (x < y);
    }
    g_strfreev(a);
    g_strfreev(b);
    return order > 0;
}

static char *settings_path(void) {
    return g_build_filename(g_get_user_config_dir(), "bazuca-battery", "settings.ini", NULL);
}

static gint64 last_check(void) {
    GKeyFile *k = g_key_file_new();
    char *path = settings_path();
    gint64 t = g_key_file_load_from_file(k, path, G_KEY_FILE_NONE, NULL)
                   ? g_key_file_get_int64(k, "updates", "last-check", NULL) : 0;
    g_free(path);
    g_key_file_free(k);
    return t;
}

static void remember_check(void) {
    GKeyFile *k = g_key_file_new();
    char *path = settings_path(), *dir = g_path_get_dirname(path);
    g_key_file_load_from_file(k, path, G_KEY_FILE_KEEP_COMMENTS, NULL);
    g_key_file_set_int64(k, "updates", "last-check", g_get_real_time() / G_USEC_PER_SEC);
    g_mkdir_with_parents(dir, 0700);
    g_key_file_save_to_file(k, path, NULL);
    g_free(dir);
    g_free(path);
    g_key_file_free(k);
}

static void open_release_page(void) {
    if (release_page) g_app_info_launch_default_for_uri(release_page, NULL, NULL);
}

static void fail(const char *message) {
    busy = FALSE;
    on_notify("The update didn't install", message);
    on_changed();
}

const char *updater_available(void) { return available; }
gboolean updater_busy(void) { return busy; }

// ---- Checking ----

static void got_release(GObject *source, GAsyncResult *result, gpointer data) {
    gboolean user_initiated = GPOINTER_TO_INT(data);
    GError *err = NULL;
    GBytes *body = soup_session_send_and_read_finish(SOUP_SESSION(source), result, &err);
    SoupMessage *msg = soup_session_get_async_result_message(SOUP_SESSION(source), result);
    busy = FALSE;
    JsonParser *parser = json_parser_new();
    gsize size = 0;
    const char *text = body ? g_bytes_get_data(body, &size) : NULL;
    if (!body || soup_message_get_status(msg) != SOUP_STATUS_OK ||
        !json_parser_load_from_data(parser, text, size, NULL) ||
        !JSON_NODE_HOLDS_OBJECT(json_parser_get_root(parser))) {
        if (user_initiated) on_notify("Couldn't check for updates", err ? err->message : "GitHub didn't answer.");
        goto done;
    }
    JsonObject *release = json_node_get_object(json_parser_get_root(parser));
    const char *tag = json_object_get_string_member_with_default(release, "tag_name", "");
    const char *version = tag[0] == 'v' ? tag + 1 : tag;
    remember_check();
    if (!*version || !is_newer(version, VERSION)) {
        if (user_initiated) on_notify("Bazuca Battery is up to date", "Version " VERSION);
        goto done;
    }
    g_free(available), g_free(release_page), g_free(asset_name), g_free(asset_url), g_free(asset_digest);
    available = g_strdup(version);
    release_page = g_strdup(json_object_get_string_member_with_default(release, "html_url", ""));
    if (*ASSET) {  // "bazuca-battery_%s-1_amd64.deb" with the version in place of %s
        char **parts = g_strsplit(ASSET, "%s", 2);
        asset_name = g_strjoinv(version, parts);
        g_strfreev(parts);
    } else {
        asset_name = NULL;  // built from source: no package to download
    }
    asset_url = asset_digest = NULL;
    asset_size = -1;
    JsonArray *assets = json_object_has_member(release, "assets") ? json_object_get_array_member(release, "assets") : NULL;
    for (guint i = 0; assets && asset_name && i < json_array_get_length(assets); i++) {
        JsonObject *a = json_array_get_object_element(assets, i);
        if (g_strcmp0(json_object_get_string_member_with_default(a, "name", ""), asset_name)) continue;
        asset_url = g_strdup(json_object_get_string_member_with_default(a, "browser_download_url", ""));
        asset_size = json_object_get_int_member_with_default(a, "size", -1);
        // GitHub reports "sha256:…" for files uploaded since 2025.
        if (json_object_has_member(a, "digest") && !json_object_get_null_member(a, "digest"))
            asset_digest = g_strdup(json_object_get_string_member(a, "digest"));
    }
    char *title = g_strdup_printf("Bazuca Battery %s is available", version);
    on_notify(title, "Open its menu in the top bar to update.");
    g_free(title);
done:
    g_object_unref(parser);
    if (body) g_bytes_unref(body);
    g_clear_error(&err);
    on_changed();
}

void updater_check(gboolean user_initiated) {
    if (busy) return;
    busy = TRUE;
    SoupMessage *msg = soup_message_new("GET", LATEST);
    soup_message_headers_append(soup_message_get_request_headers(msg), "Accept", "application/vnd.github+json");
    soup_session_send_and_read_async(session, msg, G_PRIORITY_DEFAULT, NULL, got_release,
                                     GINT_TO_POINTER(user_initiated));
    g_object_unref(msg);
}

static gboolean check_if_due(gpointer data) {
    (void)data;
    if (g_get_real_time() / G_USEC_PER_SEC - last_check() >= 24 * 3600) updater_check(FALSE);
    return G_SOURCE_CONTINUE;
}

static gboolean first_check(gpointer data) {
    check_if_due(data);
    return G_SOURCE_REMOVE;
}

// ---- Installing ----

static void (*on_quit)(void);

/// The new copy starts once this one has gone (it holds the single-instance name until then).
static void restart(void) {
    char *argv[] = {"sh", "-c", "sleep 1; exec \"$0\"", BINDIR "/bazuca-battery", NULL};
    g_spawn_async(NULL, argv, NULL, G_SPAWN_SEARCH_PATH, NULL, NULL, NULL, NULL);
    on_quit();
}

static void pk_signal(GDBusConnection *c, const char *sender, const char *path, const char *iface,
                      const char *signal, GVariant *args, gpointer data) {
    (void)c, (void)sender, (void)path, (void)iface, (void)data;
    if (!strcmp(signal, "ErrorCode")) {
        guint code;
        const char *details;
        g_variant_get(args, "(u&s)", &code, &details);
        g_free(pk_error);
        pk_error = g_strdup(details);
    } else if (!strcmp(signal, "Finished")) {
        guint exit_code, runtime;
        g_variant_get(args, "(uu)", &exit_code, &runtime);
        g_dbus_connection_signal_unsubscribe(system_bus, pk_subscription);
        pk_subscription = 0;
        if (exit_code == 1) {  // PK_EXIT_ENUM_SUCCESS
            restart();
        } else {
            fail(pk_error ? pk_error : exit_code == 3 ? "It was cancelled." : "The system couldn't install the package.");
        }
    }
}

static void install_files_replied(GObject *source, GAsyncResult *result, gpointer data) {
    (void)data;
    GError *err = NULL;
    GVariant *r = g_dbus_connection_call_finish(G_DBUS_CONNECTION(source), result, &err);
    if (r) {
        g_variant_unref(r);
        return;  // the transaction runs; Finished says how it ended
    }
    if (pk_subscription) g_dbus_connection_signal_unsubscribe(system_bus, pk_subscription), pk_subscription = 0;
    fail(err->message);
    g_error_free(err);
}

/// Hands the package to PackageKit, which asks for the administrator password (polkit) and installs it.
static void install_with_packagekit(const char *file) {
    GError *err = NULL;
    if (!system_bus) system_bus = g_bus_get_sync(G_BUS_TYPE_SYSTEM, NULL, NULL);
    GVariant *r = system_bus ? g_dbus_connection_call_sync(system_bus, PK_NAME, "/org/freedesktop/PackageKit", PK_NAME,
                                                           "CreateTransaction", NULL, G_VARIANT_TYPE("(o)"),
                                                           G_DBUS_CALL_FLAGS_NONE, 10000, NULL, &err) : NULL;
    if (!r) {  // no PackageKit on this system: the release page, as for builds from source
        g_clear_error(&err);
        busy = FALSE;
        open_release_page();
        on_changed();
        return;
    }
    char *transaction = NULL;
    g_variant_get(r, "(o)", &transaction);
    g_variant_unref(r);
    g_clear_pointer(&pk_error, g_free);
    pk_subscription = g_dbus_connection_signal_subscribe(system_bus, PK_NAME, PK_TRANSACTION, NULL, transaction,
                                                         NULL, G_DBUS_SIGNAL_FLAGS_NONE, pk_signal, NULL, NULL);
    // interactive: PackageKit may ask for the password (the system's polkit window).
    const char *hints[] = {"interactive=true", NULL};
    r = g_dbus_connection_call_sync(system_bus, PK_NAME, transaction, PK_TRANSACTION, "SetHints",
                                    g_variant_new("(^as)", hints), NULL, G_DBUS_CALL_FLAGS_NONE, 10000, NULL, NULL);
    if (r) g_variant_unref(r);
    const char *files[] = {file, NULL};
    // Flags 0: the package isn't from a signed repository, so PackageKit asks before installing it.
    g_dbus_connection_call(system_bus, PK_NAME, transaction, PK_TRANSACTION, "InstallFiles",
                           g_variant_new("(t^as)", (guint64)0, files), NULL, G_DBUS_CALL_FLAGS_NONE, -1, NULL,
                           install_files_replied, NULL);
    g_free(transaction);
}

static void got_package(GObject *source, GAsyncResult *result, gpointer data) {
    (void)data;
    GError *err = NULL;
    GBytes *body = soup_session_send_and_read_finish(SOUP_SESSION(source), result, &err);
    SoupMessage *msg = soup_session_get_async_result_message(SOUP_SESSION(source), result);
    if (!body || soup_message_get_status(msg) != SOUP_STATUS_OK) {
        fail(err ? err->message : "The download failed.");
        g_clear_error(&err);
        if (body) g_bytes_unref(body);
        return;
    }
    gsize size;
    const guint8 *bytes = g_bytes_get_data(body, &size);
    char *sum = g_compute_checksum_for_data(G_CHECKSUM_SHA256, bytes, size);
    char *dir = g_build_filename(g_get_user_cache_dir(), "bazuca-battery", NULL);
    char *file = g_build_filename(dir, asset_name, NULL);
    if (asset_size >= 0 && (gint64)size != asset_size) {
        fail("The download was incomplete.");
    } else if (asset_digest && g_str_has_prefix(asset_digest, "sha256:") && g_ascii_strcasecmp(sum, asset_digest + 7)) {
        fail("The download doesn't match the release.");
    } else if (g_mkdir_with_parents(dir, 0700) || !g_file_set_contents(file, (const char *)bytes, size, &err)) {
        fail(err ? err->message : "Couldn't save the download.");
        g_clear_error(&err);
    } else {
        install_with_packagekit(file);
    }
    g_free(file);
    g_free(dir);
    g_free(sum);
    g_bytes_unref(body);
}

void updater_install(void) {
    if (!available || busy) return;
    if (!strcmp(CHANNEL, "source") || !asset_url || !*asset_url) {
        open_release_page();
        return;
    }
    busy = TRUE;
    on_changed();
    SoupMessage *msg = soup_message_new("GET", asset_url);
    soup_session_send_and_read_async(session, msg, G_PRIORITY_DEFAULT, NULL, got_package, NULL);
    g_object_unref(msg);
}

void updater_init(void (*changed)(void), void (*notify)(const char *, const char *), void (*quit)(void)) {
    on_changed = changed;
    on_notify = notify;
    on_quit = quit;
    session = soup_session_new_with_options("user-agent", "Bazuca-Battery/" VERSION, "timeout", 30, NULL);
    // A minute after login (not competing with it), then every hour: checks when the last one is a day old.
    g_timeout_add_seconds(60, first_check, NULL);
    g_timeout_add_seconds(3600, check_if_due, NULL);
}
