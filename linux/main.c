// Bazuca Battery for Linux — top bar icon to limit how far the battery charges. Same icon and menu as the
// macOS app. The icon is a StatusNotifierItem (shown by GNOME's AppIndicator support, KDE, XFCE, Cinnamon…)
// with a com.canonical.dbusmenu menu, using only GLib/GIO.
//
// The limit is set by bazuca-battery-helper (root) through pkexec; its polkit action lets the person at the
// computer do it without a password. Laptops whose kernel driver has charge_control_end_threshold can be read
// without it; Intel Macs are read through the helper too (the SMC).
#include <gio/gio.h>
#include <glob.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "update.h"

#ifndef HELPER  // set by the Makefile, under its PREFIX
#define HELPER "/usr/local/libexec/bazuca-battery/bazuca-battery-helper"
#endif
#ifndef ICONDIR
#define ICONDIR "/usr/local/share/bazuca-battery/icons"
#endif
#define SUPPORTED_URL "https://github.com/BazucaSoft/bazuca-battery#which-computers"
#define MENU_PATH "/MenuBar"
#define ITEM_PATH "/StatusNotifierItem"

typedef struct { const char *title; int limit; } Preset;
static const Preset presets[] = {
    {"Server — 60%", 60},          // always plugged in (recommended)
    {"Balanced — 80%", 80},        // mixed use, plugged in and on battery
    {"Full charge — 100%", 100},   // only before unplugging
};
#define NPRESETS 3

enum { ACT_NONE, ACT_PRESET, ACT_QUIT, ACT_UPDATE, ACT_CHECK, ACT_SUPPORTED };
// Fixed menu ids: a click always means the same item, even when lines come and go above it.
enum { ID_STATE = 1, ID_HEALTH, ID_ABOVE, ID_SEP1, ID_PRESET, ID_CURRENT = ID_PRESET + NPRESETS, ID_NOTE,
       ID_SUPPORTED, ID_SEP2, ID_UPDATE, ID_QUIT };
typedef struct { char label[160]; gboolean separator, enabled, toggle, on; int id, action, arg; } Item;

static GDBusConnection *bus;
static GMainLoop *loop;
static Item items[24], published[24];  // published: what the top bar last got
static int nitems, npublished = -1;
static guint revision = 1;
static int limit = -1;  // -1: unknown
static char icon[64] = "", tooltip[128] = "";

// ---- Helper and battery ----

static int run(char **argv, char **out) {
    int status = -1;
    GError *err = NULL;
    if (!g_spawn_sync(NULL, argv, NULL, G_SPAWN_SEARCH_PATH | G_SPAWN_STDERR_TO_DEV_NULL, NULL, NULL, out, NULL,
                      &status, &err)) {
        g_printerr("%s: %s\n", argv[0], err->message);
        g_error_free(err);
        return -1;
    }
    return g_spawn_check_wait_status(status, NULL) ? 0 : -1;
}

/// The kernel driver's charge limit file, if this laptop has one (ThinkPad, ASUS, Dell, Framework, System76…).
static char *threshold_file(void) {
    static char path[256];
    glob_t g;
    if (glob("/sys/class/power_supply/BAT*/charge_control_end_threshold", 0, NULL, &g)) return NULL;
    g_strlcpy(path, g.gl_pathv[0], sizeof path);
    globfree(&g);
    return path;
}

static gboolean is_mac(void) {
#if defined(__x86_64__) || defined(__i386__)
    char *vendor = NULL;
    gboolean mac = g_file_get_contents("/sys/class/dmi/id/sys_vendor", &vendor, NULL, NULL) &&
                   g_str_has_prefix(vendor, "Apple");
    g_free(vendor);
    return mac;
#else
    return FALSE;  // only Intel Macs have the SMC the helper writes to
#endif
}

/// Whether this computer can limit its charge at all: the driver's file, or the SMC of an Intel Mac.
static gboolean supported(void) { return threshold_file() || is_mac(); }

static int read_limit(void) {
    char *file = threshold_file(), *out = NULL;
    if (file) {  // readable by everyone
        int v = -1;
        if (g_file_get_contents(file, &out, NULL, NULL)) v = atoi(out);
        g_free(out);
        return v > 0 ? v : -1;
    }
    if (!is_mac()) return -1;
    char *argv[] = {"pkexec", HELPER, "read", NULL};
    int v = run(argv, &out) == 0 ? atoi(out) : -1;
    g_free(out);
    return v > 0 ? v : -1;
}

static gboolean set_limit(int v) {
    char arg[8];
    snprintf(arg, sizeof arg, "%d", v);
    char *argv[] = {"pkexec", HELPER, "write", arg, NULL};
    return run(argv, NULL) == 0;
}

typedef struct { int percent, health, cycles; gboolean on_ac, charging, found; } Battery;

static long read_long(const char *dir, const char *name) {
    char *path = g_build_filename(dir, name, NULL), *s = NULL;
    long v = -1;
    if (g_file_get_contents(path, &s, NULL, NULL)) v = strtol(s, NULL, 10);
    g_free(path);
    g_free(s);
    return v;
}

static gboolean file_is(const char *dir, const char *name, const char *value) {
    char *path = g_build_filename(dir, name, NULL), *s = NULL;
    gboolean same = g_file_get_contents(path, &s, NULL, NULL) && g_str_has_prefix(s, value);
    g_free(path);
    g_free(s);
    return same;
}

static Battery read_battery(void) {
    Battery b = {0, -1, -1, FALSE, FALSE, FALSE};
    GDir *d = g_dir_open("/sys/class/power_supply", 0, NULL);
    if (!d) return b;
    const char *name;
    while ((name = g_dir_read_name(d))) {
        char *dir = g_build_filename("/sys/class/power_supply", name, NULL);
        if (file_is(dir, "type", "Mains") && read_long(dir, "online") == 1) b.on_ac = TRUE;
        // The laptop's own battery (not a mouse's or keyboard's, whose scope is "Device").
        if (!b.found && file_is(dir, "type", "Battery") && !file_is(dir, "scope", "Device")) {
            b.found = TRUE;
            b.percent = read_long(dir, "capacity");
            b.charging = file_is(dir, "status", "Charging");
            long full = read_long(dir, "charge_full"), design = read_long(dir, "charge_full_design");
            if (full < 0) full = read_long(dir, "energy_full"), design = read_long(dir, "energy_full_design");
            if (full > 0 && design > 0) b.health = (int)(100.0 * full / design + 0.5);
            long c = read_long(dir, "cycle_count");
            if (c > 0) b.cycles = c;
        }
        g_free(dir);
    }
    g_dir_close(d);
    return b;
}

// ---- Menu ----

static Item *add(int id) {
    Item *it = &items[nitems++];
    memset(it, 0, sizeof *it);  // whole items, so the menu can be compared with memcmp
    it->id = id;
    return it;
}

static void info(int id, const char *s) { g_strlcpy(add(id)->label, s, sizeof items[0].label); }

static Item *action(int id, const char *label, int act, gboolean enabled) {
    Item *it = add(id);
    g_strlcpy(it->label, label, sizeof it->label);
    it->enabled = enabled;
    it->action = act;
    return it;
}

static void separator(int id) { add(id)->separator = TRUE; }

static Item *find(int id) {
    for (int i = 0; i < nitems; i++)
        if (items[i].id == id) return &items[i];
    return NULL;
}

static void emit(const char *path, const char *iface, const char *signal, GVariant *args) {
    g_dbus_connection_emit_signal(bus, NULL, path, iface, signal, args, NULL);
}

/// Rebuilds the menu, icon and tooltip. The limit only changes from this menu, so it is read at startup and when
/// a change fails (read_again): reading it runs pkexec, too slow for when the menu opens.
static void refresh(gboolean read_again) {
    if (read_again) limit = read_limit();
    Battery b = read_battery();

    // Leaf = a limit is on; bolt = full charge (stays visible so it isn't forgotten).
    const char *new_icon = (limit < 0 || limit >= 100) ? "bazuca-battery-full-symbolic" : "bazuca-battery-limited-symbolic";
    char new_tip[128];
    if (limit > 0) snprintf(new_tip, sizeof new_tip, "Battery %d%% · limit %d%%", b.percent, limit);
    else snprintf(new_tip, sizeof new_tip, "Battery %d%% · limit ?", b.percent);
    if (strcmp(new_icon, icon)) {
        g_strlcpy(icon, new_icon, sizeof icon);
        emit(ITEM_PATH, "org.kde.StatusNotifierItem", "NewIcon", NULL);
    }
    if (strcmp(new_tip, tooltip)) {
        g_strlcpy(tooltip, new_tip, sizeof tooltip);
        emit(ITEM_PATH, "org.kde.StatusNotifierItem", "NewToolTip", NULL);
    }

    nitems = 0;
    char s[160];
    const char *state;
    if (!b.on_ac) state = "on battery";
    else if (b.charging) state = "charging";
    else if (limit > 0 && limit < 100 && b.percent >= limit - 5) state = "paused (limit)";
    else state = "plugged in";
    snprintf(s, sizeof s, "Battery %d%% — %s", b.percent, state);
    info(ID_STATE, s);
    if (b.health > 0) {
        if (b.cycles > 0) snprintf(s, sizeof s, "Health %d%% · %d cycles", b.health, b.cycles);
        else snprintf(s, sizeof s, "Health %d%%", b.health);
        info(ID_HEALTH, s);
    }
    if (limit > 0 && b.on_ac && b.percent > limit + 5) {
        snprintf(s, sizeof s, "Above the limit: unplug until %d%%", limit);
        info(ID_ABOVE, s);
    }
    separator(ID_SEP1);

    gboolean can = supported(), preset = FALSE;
    for (int i = 0; i < NPRESETS; i++) {
        Item *it = action(ID_PRESET + i, presets[i].title, ACT_PRESET, can);
        it->toggle = TRUE;
        it->on = limit == presets[i].limit;
        it->arg = i;
        preset |= it->on;
    }
    if (limit > 0 && !preset) {
        snprintf(s, sizeof s, "Current limit: %d%%", limit);
        info(ID_CURRENT, s);
    }
    if (!can) {
        info(ID_NOTE, "This computer can't limit its charge");
        action(ID_SUPPORTED, "Which computers can…", ACT_SUPPORTED, TRUE);
    } else if (limit < 0) {
        info(ID_NOTE, "Could not read the limit");
    }

    separator(ID_SEP2);
    const char *update = updater_available();
    if (update && updater_busy()) {
        action(ID_UPDATE, "Updating Bazuca Battery…", ACT_NONE, FALSE);
    } else if (update) {
        snprintf(s, sizeof s, "Update to Bazuca Battery %s…", update);
        action(ID_UPDATE, s, ACT_UPDATE, TRUE);
    } else {
        action(ID_UPDATE, "Check for Updates", ACT_CHECK, !updater_busy());
    }
    action(ID_QUIT, "Quit Bazuca Battery", ACT_QUIT, TRUE);

    // Only a real change goes to the top bar: GNOME's AppIndicator extension adds the items again when the
    // layout is announced while it builds the menu, so announcing it every time showed them twice.
    if (nitems != npublished || memcmp(items, published, sizeof items[0] * nitems)) {
        memcpy(published, items, sizeof items);
        npublished = nitems;
        emit(MENU_PATH, "com.canonical.dbusmenu", "LayoutUpdated", g_variant_new("(ui)", ++revision, 0));
    }
}

static GVariant *item_props(int id) {
    GVariantBuilder p;
    g_variant_builder_init(&p, G_VARIANT_TYPE("a{sv}"));
    if (id == 0) {
        g_variant_builder_add(&p, "{sv}", "children-display", g_variant_new_string("submenu"));
        return g_variant_builder_end(&p);
    }
    Item *it = find(id);
    if (!it) {
        return g_variant_builder_end(&p);
    } else if (it->separator) {
        g_variant_builder_add(&p, "{sv}", "type", g_variant_new_string("separator"));
    } else {
        g_variant_builder_add(&p, "{sv}", "label", g_variant_new_string(it->label));
        g_variant_builder_add(&p, "{sv}", "enabled", g_variant_new_boolean(it->enabled));
        if (it->toggle) {
            g_variant_builder_add(&p, "{sv}", "toggle-type", g_variant_new_string("checkmark"));
            g_variant_builder_add(&p, "{sv}", "toggle-state", g_variant_new_int32(it->on));
        }
    }
    return g_variant_builder_end(&p);
}

static GVariant *layout(void) {
    GVariantBuilder kids;
    g_variant_builder_init(&kids, G_VARIANT_TYPE("av"));
    for (int i = 0; i < nitems; i++)
        g_variant_builder_add(&kids, "v", g_variant_new("(i@a{sv}@av)", items[i].id, item_props(items[i].id),
                                                        g_variant_new_array(G_VARIANT_TYPE_VARIANT, NULL, 0)));
    return g_variant_new("(u(i@a{sv}@av))", revision, 0, item_props(0), g_variant_builder_end(&kids));
}

static void notify(const char *title, const char *body) {
    g_dbus_connection_call(bus, "org.freedesktop.Notifications", "/org/freedesktop/Notifications",
                           "org.freedesktop.Notifications", "Notify",
                           g_variant_new("(susssasa{sv}i)", "Bazuca Battery", 0, "bazuca-battery", title, body,
                                         NULL, NULL, -1),
                           NULL, G_DBUS_CALL_FLAGS_NONE, -1, NULL, NULL, NULL);
}

static void quit(void) {
    g_dbus_connection_flush_sync(bus, NULL, NULL);  // the last notification goes out first
    g_main_loop_quit(loop);
}

static void menu_changed(void) { refresh(FALSE); }

// Runs after the click's D-Bus reply, so the password prompt doesn't hold the menu's call.
static gboolean clicked(gpointer data) {
    Item *it = find(GPOINTER_TO_INT(data));
    if (!it) return G_SOURCE_REMOVE;
    switch (it->action) {
    case ACT_QUIT:
        quit();
        break;
    case ACT_PRESET: {
        int v = presets[it->arg].limit;
        if (set_limit(v)) {  // the helper reads the limit back before it says yes
            limit = v;
            refresh(FALSE);
        } else {
            notify("Couldn't change the limit", "The system didn't allow it, or the battery refused that value.");
            refresh(TRUE);
        }
        break;
    }
    case ACT_UPDATE:
        updater_install();
        break;
    case ACT_CHECK:
        updater_check(TRUE);
        break;
    case ACT_SUPPORTED:
        g_app_info_launch_default_for_uri(SUPPORTED_URL, NULL, NULL);
        break;
    }
    return G_SOURCE_REMOVE;
}

static void event(int id, const char *kind) {
    if (find(id) && !strcmp(kind, "clicked")) g_idle_add(clicked, GINT_TO_POINTER(id));
}

static void menu_call(GDBusConnection *c, const char *sender, const char *path, const char *iface, const char *method,
                      GVariant *args, GDBusMethodInvocation *inv, gpointer data) {
    (void)c, (void)sender, (void)path, (void)iface, (void)data;
    if (!strcmp(method, "GetLayout")) {
        g_dbus_method_invocation_return_value(inv, layout());
    } else if (!strcmp(method, "GetGroupProperties")) {
        GVariantIter *ids;
        int id;
        g_variant_get(args, "(aias)", &ids, NULL);
        GVariantBuilder r;
        g_variant_builder_init(&r, G_VARIANT_TYPE("a(ia{sv})"));
        while (g_variant_iter_next(ids, "i", &id))
            if (id == 0 || find(id)) g_variant_builder_add(&r, "(i@a{sv})", id, item_props(id));
        g_variant_iter_free(ids);
        g_dbus_method_invocation_return_value(inv, g_variant_new("(a(ia{sv}))", &r));
    } else if (!strcmp(method, "GetProperty")) {
        int id;
        const char *name;
        g_variant_get(args, "(i&s)", &id, &name);
        GVariant *props = id == 0 || find(id) ? item_props(id) : NULL;
        GVariant *v = props ? g_variant_lookup_value(props, name, NULL) : NULL;
        if (props) g_variant_unref(g_variant_ref_sink(props));
        if (v) g_dbus_method_invocation_return_value(inv, g_variant_new("(v)", v));
        else g_dbus_method_invocation_return_dbus_error(inv, "com.canonical.dbusmenu.Error", "No such property");
    } else if (!strcmp(method, "Event")) {
        int id;
        const char *kind;
        g_variant_get(args, "(i&svu)", &id, &kind, NULL, NULL);
        event(id, kind);
        g_dbus_method_invocation_return_value(inv, NULL);
    } else if (!strcmp(method, "EventGroup")) {
        GVariantIter *events;
        int id;
        const char *kind;
        g_variant_get(args, "(a(isvu))", &events);
        while (g_variant_iter_next(events, "(i&svu)", &id, &kind, NULL, NULL)) event(id, kind);
        g_variant_iter_free(events);
        g_dbus_method_invocation_return_value(inv, g_variant_new("(@ai)", g_variant_new_array(G_VARIANT_TYPE_INT32, NULL, 0)));
    } else if (!strcmp(method, "AboutToShow")) {
        // The menu is already current (UPower changes, clicks, updates refresh it): nothing to fetch again.
        g_dbus_method_invocation_return_value(inv, g_variant_new("(b)", FALSE));
    } else if (!strcmp(method, "AboutToShowGroup")) {
        GVariant *none = g_variant_new_array(G_VARIANT_TYPE_INT32, NULL, 0);
        g_dbus_method_invocation_return_value(inv, g_variant_new("(@ai@ai)", none, g_variant_new_array(G_VARIANT_TYPE_INT32, NULL, 0)));
    } else {
        g_dbus_method_invocation_return_dbus_error(inv, "org.freedesktop.DBus.Error.UnknownMethod", method);
    }
}

static GVariant *menu_prop(GDBusConnection *c, const char *sender, const char *path, const char *iface,
                           const char *name, GError **err, gpointer data) {
    (void)c, (void)sender, (void)path, (void)iface, (void)err, (void)data;
    if (!strcmp(name, "Version")) return g_variant_new_uint32(3);
    if (!strcmp(name, "TextDirection")) return g_variant_new_string("ltr");
    if (!strcmp(name, "Status")) return g_variant_new_string("normal");
    if (!strcmp(name, "IconThemePath")) return g_variant_new_strv(NULL, 0);
    return NULL;
}

// ---- StatusNotifierItem ----

static void item_call(GDBusConnection *c, const char *sender, const char *path, const char *iface, const char *method,
                      GVariant *args, GDBusMethodInvocation *inv, gpointer data) {
    (void)c, (void)sender, (void)path, (void)iface, (void)method, (void)args, (void)data;
    g_dbus_method_invocation_return_value(inv, NULL);  // Activate, ContextMenu…: the menu does everything
}

static GVariant *item_prop(GDBusConnection *c, const char *sender, const char *path, const char *iface,
                           const char *name, GError **err, gpointer data) {
    (void)c, (void)sender, (void)path, (void)iface, (void)err, (void)data;
    if (!strcmp(name, "Category")) return g_variant_new_string("Hardware");
    if (!strcmp(name, "Id")) return g_variant_new_string("bazuca-battery");
    if (!strcmp(name, "Title")) return g_variant_new_string("Bazuca Battery");
    if (!strcmp(name, "Status")) return g_variant_new_string("Active");
    if (!strcmp(name, "WindowId")) return g_variant_new_int32(0);
    if (!strcmp(name, "IconName")) return g_variant_new_string(icon);
    if (!strcmp(name, "IconThemePath")) return g_variant_new_string(ICONDIR);
    if (!strcmp(name, "IconPixmap") || !strcmp(name, "OverlayIconPixmap") || !strcmp(name, "AttentionIconPixmap"))
        return g_variant_new_array(G_VARIANT_TYPE("(iiay)"), NULL, 0);
    if (!strcmp(name, "OverlayIconName") || !strcmp(name, "AttentionIconName") || !strcmp(name, "AttentionMovieName"))
        return g_variant_new_string("");
    if (!strcmp(name, "ToolTip"))
        return g_variant_new("(s@a(iiay)ss)", "", g_variant_new_array(G_VARIANT_TYPE("(iiay)"), NULL, 0),
                             "Bazuca Battery", tooltip);
    if (!strcmp(name, "ItemIsMenu")) return g_variant_new_boolean(TRUE);
    if (!strcmp(name, "Menu")) return g_variant_new_object_path(MENU_PATH);
    return NULL;
}

static const char item_xml[] =
    "<node><interface name='org.kde.StatusNotifierItem'>"
    "<property name='Category' type='s' access='read'/><property name='Id' type='s' access='read'/>"
    "<property name='Title' type='s' access='read'/><property name='Status' type='s' access='read'/>"
    "<property name='WindowId' type='i' access='read'/><property name='IconName' type='s' access='read'/>"
    "<property name='IconThemePath' type='s' access='read'/><property name='IconPixmap' type='a(iiay)' access='read'/>"
    "<property name='OverlayIconName' type='s' access='read'/>"
    "<property name='OverlayIconPixmap' type='a(iiay)' access='read'/>"
    "<property name='AttentionIconName' type='s' access='read'/>"
    "<property name='AttentionIconPixmap' type='a(iiay)' access='read'/>"
    "<property name='AttentionMovieName' type='s' access='read'/>"
    "<property name='ToolTip' type='(sa(iiay)ss)' access='read'/>"
    "<property name='ItemIsMenu' type='b' access='read'/><property name='Menu' type='o' access='read'/>"
    "<method name='ContextMenu'><arg type='i' direction='in'/><arg type='i' direction='in'/></method>"
    "<method name='Activate'><arg type='i' direction='in'/><arg type='i' direction='in'/></method>"
    "<method name='SecondaryActivate'><arg type='i' direction='in'/><arg type='i' direction='in'/></method>"
    "<method name='Scroll'><arg type='i' direction='in'/><arg type='s' direction='in'/></method>"
    "<signal name='NewTitle'/><signal name='NewIcon'/><signal name='NewAttentionIcon'/>"
    "<signal name='NewOverlayIcon'/><signal name='NewToolTip'/><signal name='NewStatus'><arg type='s'/></signal>"
    "</interface></node>";

static const char menu_xml[] =
    "<node><interface name='com.canonical.dbusmenu'>"
    "<property name='Version' type='u' access='read'/><property name='TextDirection' type='s' access='read'/>"
    "<property name='Status' type='s' access='read'/><property name='IconThemePath' type='as' access='read'/>"
    "<method name='GetLayout'><arg type='i' direction='in'/><arg type='i' direction='in'/>"
    "<arg type='as' direction='in'/><arg type='u' direction='out'/><arg type='(ia{sv}av)' direction='out'/></method>"
    "<method name='GetGroupProperties'><arg type='ai' direction='in'/><arg type='as' direction='in'/>"
    "<arg type='a(ia{sv})' direction='out'/></method>"
    "<method name='GetProperty'><arg type='i' direction='in'/><arg type='s' direction='in'/>"
    "<arg type='v' direction='out'/></method>"
    "<method name='Event'><arg type='i' direction='in'/><arg type='s' direction='in'/>"
    "<arg type='v' direction='in'/><arg type='u' direction='in'/></method>"
    "<method name='EventGroup'><arg type='a(isvu)' direction='in'/><arg type='ai' direction='out'/></method>"
    "<method name='AboutToShow'><arg type='i' direction='in'/><arg type='b' direction='out'/></method>"
    "<method name='AboutToShowGroup'><arg type='ai' direction='in'/><arg type='ai' direction='out'/>"
    "<arg type='ai' direction='out'/></method>"
    "<signal name='ItemsPropertiesUpdated'><arg type='a(ia{sv})'/><arg type='a(ias)'/></signal>"
    "<signal name='LayoutUpdated'><arg type='u'/><arg type='i'/></signal>"
    "<signal name='ItemActivationRequested'><arg type='i'/><arg type='u'/></signal>"
    "</interface></node>";

static char item_name[64];
static gboolean shown;  // a top bar that shows app icons registered us

static void watcher_appeared(GDBusConnection *c, const char *name, const char *owner, gpointer data) {
    (void)name, (void)owner, (void)data;
    shown = TRUE;
    g_dbus_connection_call(c, "org.kde.StatusNotifierWatcher", "/StatusNotifierWatcher",
                           "org.kde.StatusNotifierWatcher", "RegisterStatusNotifierItem",
                           g_variant_new("(s)", item_name), NULL, G_DBUS_CALL_FLAGS_NONE, -1, NULL, NULL, NULL);
}

/// GNOME without its AppIndicator support has nowhere to show the icon: say so once, instead of nothing.
static gboolean check_shown(gpointer data) {
    (void)data;
    if (!shown)
        notify("Bazuca Battery can't show its icon",
               "Your top bar doesn't show app icons. On GNOME, turn on the AppIndicator extension "
               "(“AppIndicator and KStatusNotifierItem Support”).");
    return G_SOURCE_REMOVE;
}

static void power_changed(GDBusConnection *c, const char *sender, const char *path, const char *iface,
                          const char *signal, GVariant *args, gpointer data) {
    (void)c, (void)sender, (void)path, (void)iface, (void)signal, (void)args, (void)data;
    refresh(FALSE);
}

int main(void) {
    GError *err = NULL;
    bus = g_bus_get_sync(G_BUS_TYPE_SESSION, NULL, &err);
    if (!bus) {
        g_printerr("No session bus: %s\n", err->message);
        return 1;
    }
    // One instance only: opening Bazuca Battery again while it runs does nothing.
    GVariant *r = g_dbus_connection_call_sync(bus, "org.freedesktop.DBus", "/org/freedesktop/DBus",
                                              "org.freedesktop.DBus", "RequestName",
                                              g_variant_new("(su)", "com.bazucasoft.battery", 4 /* DO_NOT_QUEUE */),
                                              G_VARIANT_TYPE("(u)"), G_DBUS_CALL_FLAGS_NONE, -1, NULL, NULL);
    guint32 got = 0;
    if (r) g_variant_get(r, "(u)", &got), g_variant_unref(r);
    if (got != 1) return 0;

    GDBusNodeInfo *mi = g_dbus_node_info_new_for_xml(menu_xml, NULL), *ii = g_dbus_node_info_new_for_xml(item_xml, NULL);
    static const GDBusInterfaceVTable menu_vt = {menu_call, menu_prop, NULL, {0}}, item_vt = {item_call, item_prop, NULL, {0}};
    g_dbus_connection_register_object(bus, MENU_PATH, mi->interfaces[0], &menu_vt, NULL, NULL, NULL);
    g_dbus_connection_register_object(bus, ITEM_PATH, ii->interfaces[0], &item_vt, NULL, NULL, NULL);

    refresh(TRUE);
    snprintf(item_name, sizeof item_name, "org.kde.StatusNotifierItem-%d-1", getpid());
    g_bus_own_name_on_connection(bus, item_name, G_BUS_NAME_OWNER_FLAGS_NONE, NULL, NULL, NULL, NULL);
    g_bus_watch_name_on_connection(bus, "org.kde.StatusNotifierWatcher", G_BUS_NAME_WATCHER_FLAGS_NONE,
                                   watcher_appeared, NULL, NULL, NULL);
    g_timeout_add_seconds(20, check_shown, NULL);
    updater_init(menu_changed, notify, quit);

    // Refresh when the power source or the charge changes (UPower), like the macOS app; no timer.
    GDBusConnection *sys = g_bus_get_sync(G_BUS_TYPE_SYSTEM, NULL, NULL);
    if (sys)
        g_dbus_connection_signal_subscribe(sys, "org.freedesktop.UPower", "org.freedesktop.DBus.Properties",
                                           "PropertiesChanged", NULL, NULL, G_DBUS_SIGNAL_FLAGS_NONE, power_changed,
                                           NULL, NULL);

    loop = g_main_loop_new(NULL, FALSE);
    g_main_loop_run(loop);
    return 0;
}
