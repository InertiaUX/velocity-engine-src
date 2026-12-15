/* Home-screen launch stub for PPSA11011.
 *
 * This file is Velocity-owned. It is built without the SDK payload runtime,
 * without libc, and without arguments from a payload loader. Opening the
 * title should reach _start, write a line to /data/velocity/launch.log, and
 * exit. It does not start the manager.
 *
 * Syscall numbers and open flags follow the FreeBSD ABI used by the console.
 */

#define SYS_EXIT 1
#define SYS_WRITE 4
#define SYS_OPEN 5
#define SYS_CLOSE 6
#define SYS_MKDIR 136

#define O_WRONLY 0x0001
#define O_APPEND 0x0008
#define O_CREAT 0x0200

/* Kernel log syscall used on this console family. A failed call is ignored. */
#define SYS_KLOG 0x259

static long v_syscall3(long n, long a1, long a2, long a3) {
    unsigned long ret;
    unsigned char err;
    __asm__ volatile(
        "syscall"
        : "=a"(ret), "=@ccc"(err)
        : "a"(n), "D"(a1), "S"(a2), "d"(a3)
        : "rcx", "r11", "memory");
    if (err) {
        return -(long)ret;
    }
    return (long)ret;
}

static unsigned long v_len(const char *s) {
    unsigned long n = 0;
    if (!s) {
        return 0;
    }
    while (s[n]) {
        n++;
    }
    return n;
}

static void v_klog(const char *s) {
    (void)v_syscall3(SYS_KLOG, 7, (long)s, 0);
}

static int v_mkdir(const char *path, long mode) {
    return v_syscall3(SYS_MKDIR, (long)path, mode, 0) == 0 ? 0 : -1;
}

static long v_open_append(const char *path) {
    return v_syscall3(SYS_OPEN, (long)path, O_WRONLY | O_CREAT | O_APPEND, 0644);
}

static void v_write_all(long fd, const char *s) {
    unsigned long left = v_len(s);
    const char *p = s;
    while (left > 0) {
        long n = v_syscall3(SYS_WRITE, fd, (long)p, (long)left);
        if (n <= 0) {
            return;
        }
        p += n;
        left -= (unsigned long)n;
    }
}

static void v_launch(void) {
    static const char dir[] = "/data/velocity";
    static const char log_path[] = "/data/velocity/launch.log";
    static const char line[] = "velocity home-screen launch\n";
    long fd;

    (void)v_mkdir(dir, 0700);
    fd = v_open_append(log_path);
    if (fd >= 0) {
        v_write_all(fd, line);
        (void)v_syscall3(SYS_CLOSE, fd, 0, 0);
    }
    v_klog(line);
}

void _start(void) {
    v_launch();
    (void)v_syscall3(SYS_EXIT, 0, 0, 0);
    for (;;) {
    }
}
