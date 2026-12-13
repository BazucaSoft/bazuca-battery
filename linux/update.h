// Bazuca Battery for Linux — updates from the latest GitHub release (see update.c).
#pragma once
#include <glib.h>

// changed() is called whenever there is something new to show in the menu (an update found, installing, done);
// quit() ends the app after an update, which then starts again.
void updater_init(void (*changed)(void), void (*notify)(const char *title, const char *body), void (*quit)(void));
const char *updater_available(void);  // the newer version, or NULL
gboolean updater_busy(void);          // checking, downloading or installing
void updater_check(gboolean user_initiated);
void updater_install(void);
