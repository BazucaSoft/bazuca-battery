// Bazuca Battery helper for Linux: reads and sets how far the battery charges. Runs as root: started by the app
// through pkexec (polkit action com.bazucasoft.battery.helper), and by bazuca-battery.service at startup.
//
//   bazuca-battery-helper read        prints the current limit (%)
//   bazuca-battery-helper write N     sets the limit to N% (20-100) and remembers it
//   bazuca-battery-helper restore     sets the remembered limit again (at startup)
//
// Two ways to set the limit:
//  - Laptops whose kernel driver supports it (ThinkPad, ASUS, Dell, Framework…):
//    /sys/class/power_supply/BAT*/charge_control_end_threshold.
//  - Intel Macs: the SMC key BCLM, written through the SMC's I/O ports (0x300 data, 0x304 command)
//    with the same protocol as the kernel's applesmc driver, which can only read it. Only on Apple
//    hardware, so these ports are never touched on other computers.
#include <errno.h>
#include <glob.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define STATE_DIR "/var/lib/bazuca-battery"
#define STATE_FILE STATE_DIR "/limit"

// ---- SMC (Intel Macs) ----

#if defined(__x86_64__) || defined(__i386__)  // I/O ports only exist on x86, and so do Intel Macs
#include <sys/io.h>

#define SMC_DATA 0x300
#define SMC_CMD 0x304
#define SMC_READ 0x10
#define SMC_WRITE 0x11
#define AWAITING_DATA 0x01
#define IB_CLOSED 0x02
#define BUSY 0x04

static void sleep_us(long us) {
    struct timespec t = {0, us * 1000};
    nanosleep(&t, NULL);
}

static int wait_status(unsigned char val, unsigned char mask) {
    long us = 8;
    for (int i = 0; i < 24; i++) {
        if ((inb(SMC_CMD) & mask) == val) return 0;
        sleep_us(us);
        if (i > 9) us <<= 1;
    }
    return -1;
}

static int send_byte(unsigned char b, unsigned short port) {
    if (wait_status(0, IB_CLOSED) || wait_status(BUSY, BUSY)) return -1;
    outb(b, port);
    return 0;
}

static int send_command(unsigned char cmd) {
    if (wait_status(0, IB_CLOSED)) return -1;
    outb(cmd, SMC_CMD);
    return 0;
}

// If busy is stuck, a read command resets the SMC's state machine.
static int smc_sane(void) {
    if (!wait_status(0, BUSY)) return 0;
    if (send_command(SMC_READ)) return -1;
    return wait_status(0, BUSY);
}

static int send_key(const char *key) {
    for (int i = 0; i < 4; i++)
        if (send_byte(key[i], SMC_DATA)) return -1;
    return 0;
}

static int smc_read(const char *key, unsigned char *buf, int len) {
    if (smc_sane() || send_command(SMC_READ) || send_key(key) || send_byte(len, SMC_DATA)) return -1;
    for (int i = 0; i < len; i++) {
        if (wait_status(AWAITING_DATA | BUSY, AWAITING_DATA | BUSY)) return -1;
        buf[i] = inb(SMC_DATA);
    }
    for (int i = 0; i < 16; i++) {  // drain anything left
        sleep_us(8);
        if (!(inb(SMC_CMD) & AWAITING_DATA)) break;
        inb(SMC_DATA);
    }
    return wait_status(0, BUSY);
}

static int smc_write(const char *key, const unsigned char *buf, int len) {
    if (smc_sane() || send_command(SMC_WRITE) || send_key(key) || send_byte(len, SMC_DATA)) return -1;
    for (int i = 0; i < len; i++)
        if (send_byte(buf[i], SMC_DATA)) return -1;
    return wait_status(0, BUSY);
}

static int is_mac(void) {
    char vendor[64] = "";
    FILE *f = fopen("/sys/class/dmi/id/sys_vendor", "r");
    if (!f) return 0;
    if (!fgets(vendor, sizeof vendor, f)) vendor[0] = 0;
    fclose(f);
    return strncmp(vendor, "Apple", 5) == 0;
}

// The kernel's applesmc driver can talk to the SMC at the same moment, so retry a few times.
static int mac_read(void) {
    if (ioperm(SMC_DATA, 0x20, 1)) return -1;
    unsigned char v;
    for (int i = 0; i < 3; i++)
        if (!smc_read("BCLM", &v, 1)) return v;
    return -1;
}

static int mac_write(int limit) {
    if (ioperm(SMC_DATA, 0x20, 1)) return -1;
    unsigned char v = limit;
    for (int i = 0; i < 3; i++)
        if (!smc_write("BCLM", &v, 1) && mac_read() == limit) return 0;
    return -1;
}
#else
static int is_mac(void) { return 0; }
static int mac_read(void) { return -1; }
static int mac_write(int limit) { (void)limit; return -1; }
#endif

// ---- Standard kernel interface ----

static char *threshold_file(void) {
    static char path[256];
    glob_t g;
    if (glob("/sys/class/power_supply/BAT*/charge_control_end_threshold", 0, NULL, &g)) return NULL;
    snprintf(path, sizeof path, "%s", g.gl_pathv[0]);
    globfree(&g);
    return path;
}

static int sysfs_read(const char *path) {
    int v = -1;
    FILE *f = fopen(path, "r");
    if (!f) return -1;
    if (fscanf(f, "%d", &v) != 1) v = -1;
    fclose(f);
    return v;
}

static int sysfs_write(const char *path, int limit) {
    FILE *f = fopen(path, "w");
    if (!f) return -1;
    int ok = fprintf(f, "%d\n", limit) > 0;
    if (fclose(f) || !ok) return -1;
    return sysfs_read(path) == limit ? 0 : -1;
}

// ---- Commands ----

static int read_limit(void) {
    char *p = threshold_file();
    if (p) return sysfs_read(p);
    if (is_mac()) return mac_read();
    errno = ENOTSUP;
    return -1;
}

static int write_limit(int limit) {
    char *p = threshold_file();
    if (p) return sysfs_write(p, limit);
    if (is_mac()) return mac_write(limit);
    errno = ENOTSUP;
    return -1;
}

static void remember(int limit) {
    char tmp[] = STATE_FILE ".XXXXXX";
    mkdir(STATE_DIR, 0755);
    int fd = mkstemp(tmp);
    if (fd < 0) return;
    dprintf(fd, "%d\n", limit);
    fsync(fd);
    close(fd);
    chmod(tmp, 0644);
    rename(tmp, STATE_FILE);
}

static int usage(void) {
    fprintf(stderr, "usage: bazuca-battery-helper read | write <20-100> | restore\n");
    return 2;
}

int main(int argc, char **argv) {
    if (argc < 2) return usage();
    if (geteuid() != 0) {
        fprintf(stderr, "bazuca-battery-helper needs root (the app runs it through pkexec)\n");
        return 1;
    }
    if (!strcmp(argv[1], "read")) {
        int v = read_limit();
        if (v < 0) {
            fprintf(stderr, errno == ENOTSUP ? "not supported on this computer\n" : "could not read the limit\n");
            return 1;
        }
        printf("%d\n", v);
        return 0;
    }
    int limit;
    if (!strcmp(argv[1], "write") && argc == 3) {
        char *end;
        limit = strtol(argv[2], &end, 10);
        if (*end || limit < 20 || limit > 100) return usage();
    } else if (!strcmp(argv[1], "restore")) {
        FILE *f = fopen(STATE_FILE, "r");
        if (!f) return 0;  // nothing chosen yet
        int ok = fscanf(f, "%d", &limit) == 1;
        fclose(f);
        if (!ok || limit < 20 || limit > 100) return 1;
    } else {
        return usage();
    }
    if (write_limit(limit)) {
        fprintf(stderr, errno == ENOTSUP ? "not supported on this computer\n" : "could not set the limit\n");
        return 1;
    }
    if (!strcmp(argv[1], "write")) remember(limit);
    printf("%d\n", limit);
    return 0;
}
