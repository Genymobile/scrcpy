#define _POSIX_C_SOURCE 200809L

#include "picker.h"

#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

#ifndef PATH_MAX
#define PATH_MAX 4096
#endif

static int executable_dir(char *buf, size_t size) {
    ssize_t len = readlink("/proc/self/exe", buf, size - 1);
    if (len <= 0 || (size_t)len >= size - 1) {
        return -1;
    }
    buf[len] = '\0';
    char *slash = strrchr(buf, '/');
    if (slash == NULL) {
        return -1;
    }
    if (slash == buf) {
        slash[1] = '\0';
    } else {
        *slash = '\0';
    }
    return 0;
}

static int join_path(char *out, size_t size, const char *dir, const char *name) {
    int n = snprintf(out, size, "%s/%s", dir, name);
    return n > 0 && (size_t)n < size ? 0 : -1;
}

/* Run argv[0] without a shell, capture stdout, and return the raw wait status.
 * The returned buffer is NUL-terminated and must be freed by the caller. */
static int run_capture(char *const argv[], char **output, int *wait_status) {
    *output = NULL;
    int fds[2];
    if (pipe(fds) != 0) {
        perror("picker: pipe");
        return -1;
    }
    pid_t pid = fork();
    if (pid < 0) {
        perror("picker: fork");
        close(fds[0]);
        close(fds[1]);
        return -1;
    }
    if (pid == 0) {
        close(fds[0]);
        if (dup2(fds[1], STDOUT_FILENO) < 0) {
            _exit(125);
        }
        close(fds[1]);
        execvp(argv[0], argv);
        fprintf(stderr, "picker: 无法执行 %s：%s\n", argv[0], strerror(errno));
        _exit(127);
    }
    close(fds[1]);
    size_t capacity = 4096;
    size_t used = 0;
    char *buf = malloc(capacity);
    if (buf == NULL) {
        close(fds[0]);
        waitpid(pid, wait_status, 0);
        return -1;
    }
    for (;;) {
        if (used + 1 == capacity) {
            if (capacity >= 4 * 1024 * 1024) {
                fprintf(stderr, "picker: 子进程输出过长\n");
                free(buf);
                close(fds[0]);
                waitpid(pid, wait_status, 0);
                return -1;
            }
            capacity *= 2;
            char *grown = realloc(buf, capacity);
            if (grown == NULL) {
                free(buf);
                close(fds[0]);
                waitpid(pid, wait_status, 0);
                return -1;
            }
            buf = grown;
        }
        ssize_t n = read(fds[0], buf + used, capacity - used - 1);
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            perror("picker: read");
            free(buf);
            close(fds[0]);
            waitpid(pid, wait_status, 0);
            return -1;
        }
        if (n == 0) {
            break;
        }
        used += (size_t)n;
    }
    close(fds[0]);
    buf[used] = '\0';
    int status;
    while (waitpid(pid, &status, 0) < 0) {
        if (errno != EINTR) {
            free(buf);
            return -1;
        }
    }
    if (wait_status != NULL) {
        *wait_status = status;
    }
    *output = buf;
    return 0;
}

static int linux_list_devices(PickerDeviceList *devices) {
    char dir[PATH_MAX];
    char bundled[PATH_MAX];
    const char *override = getenv("ADB");
    const char *adb = "adb";
    if (override != NULL && override[0] != '\0') {
        adb = override;
    } else if (executable_dir(dir, sizeof(dir)) == 0 &&
               join_path(bundled, sizeof(bundled), dir, "adb") == 0 &&
               access(bundled, X_OK) == 0) {
        adb = bundled;
    }
    char *const argv[] = {(char *)adb, "devices", "-l", NULL};
    char *output = NULL;
    int status;
    if (run_capture(argv, &output, &status) != 0) {
        return -1;
    }
    if (!WIFEXITED(status) || WEXITSTATUS(status) != 0) {
        free(output);
        return -1;
    }
    int rc = picker_parse_adb_devices(output, devices);
    free(output);
    return rc;
}

static int add_arg(char **argv, size_t cap, size_t *used, const char *arg) {
    if (*used + 1 >= cap) {
        return -1;
    }
    argv[(*used)++] = (char *)arg;
    return 0;
}

static char *trimmed_copy(const char *text) {
    while (*text == ' ' || *text == '\t' || *text == '\r' || *text == '\n') {
        ++text;
    }
    size_t len = strlen(text);
    while (len > 0 && (text[len - 1] == ' ' || text[len - 1] == '\t' ||
                       text[len - 1] == '\r' || text[len - 1] == '\n')) {
        --len;
    }
    char *copy = malloc(len + 1);
    if (copy != NULL) {
        memcpy(copy, text, len);
        copy[len] = '\0';
    }
    return copy;
}

static int linux_choose_device(const PickerDeviceList *devices,
                               size_t *selected_index) {
    const char *display = getenv("DISPLAY");
    const char *wayland = getenv("WAYLAND_DISPLAY");
    if ((display == NULL || display[0] == '\0') &&
        (wayland == NULL || wayland[0] == '\0')) {
        fprintf(stderr,
                "picker: 无法显示设备选择对话框：没有图形桌面会话（DISPLAY/WAYLAND_DISPLAY 未设置）。\n");
        return -1;
    }

    /* At most 64 devices by default; allow extra room for dialog options. */
    size_t cap = 64 + devices->count * 6;
    char **argv = calloc(cap, sizeof(*argv));
    if (argv == NULL) {
        return -1;
    }
    size_t n = 0;
    char text[256];
    char height[32];
    snprintf(text, sizeof(text), "检测到 %zu 台 Android 设备，请选择要连接并投屏的设备：",
             devices->count);
    int rows = devices->count > 8 ? 8 : (int)devices->count;
    snprintf(height, sizeof(height), "%d", 150 + rows * 44);
    int bad = add_arg(argv, cap, &n, "zenity") != 0 ||
              add_arg(argv, cap, &n, "--list") != 0 ||
              add_arg(argv, cap, &n, "--radiolist") != 0 ||
              add_arg(argv, cap, &n, "--title") != 0 ||
              add_arg(argv, cap, &n, "选择 Android 设备") != 0 ||
              add_arg(argv, cap, &n, "--text") != 0 ||
              add_arg(argv, cap, &n, text) != 0 ||
              add_arg(argv, cap, &n, "--column") != 0 ||
              add_arg(argv, cap, &n, "选择") != 0 ||
              add_arg(argv, cap, &n, "--column") != 0 ||
              add_arg(argv, cap, &n, "型号") != 0 ||
              add_arg(argv, cap, &n, "--column") != 0 ||
              add_arg(argv, cap, &n, "序列号") != 0 ||
              add_arg(argv, cap, &n, "--column") != 0 ||
              add_arg(argv, cap, &n, "连接") != 0 ||
              add_arg(argv, cap, &n, "--print-column=3") != 0 ||
              add_arg(argv, cap, &n, "--width=680") != 0 ||
              add_arg(argv, cap, &n, "--height") != 0 ||
              add_arg(argv, cap, &n, height) != 0 ||
              add_arg(argv, cap, &n, "--ok-label=连接") != 0 ||
              add_arg(argv, cap, &n, "--cancel-label=取消") != 0;
    for (size_t i = 0; !bad && i < devices->count; ++i) {
        const PickerDevice *device = &devices->items[i];
        bad = add_arg(argv, cap, &n, "FALSE") != 0 ||
              add_arg(argv, cap, &n, device->model) != 0 ||
              add_arg(argv, cap, &n, device->serial) != 0 ||
              add_arg(argv, cap, &n, device->tcp ? "TCP" : "USB") != 0;
    }
    if (bad) {
        fprintf(stderr, "picker: 无法构建设备选择对话框\n");
        free(argv);
        return -1;
    }
    argv[n] = NULL;

    char *output = NULL;
    int status;
    const int rc = run_capture(argv, &output, &status);
    free(argv);
    if (rc != 0) {
        return -1;
    }

    const int exit_code = WIFEXITED(status) ? WEXITSTATUS(status) : -1;
    if (exit_code == 0) {
        char *choice = trimmed_copy(output);
        free(output);
        if (choice == NULL) {
            return -1;
        }
        for (size_t i = 0; i < devices->count; ++i) {
            if (strcmp(choice, devices->items[i].serial) == 0) {
                *selected_index = i;
                free(choice);
                return 1;
            }
        }
        fprintf(stderr, "picker: 设备选择对话框返回了未知的序列号\n");
        free(choice);
        return -1;
    }
    free(output);
    if (exit_code == 1 || exit_code == 5) {
        return 0; /* dialog closed/cancelled */
    }
    if (exit_code == 127) {
        fprintf(stderr,
                "picker: 无法显示设备选择对话框。Ubuntu 请安装 zenity：sudo apt install zenity\n");
    }
    return -1;
}

static int linux_launch(const PickerDevice *device, int argc, char **argv) {
    const char *serial = device != NULL ? device->serial : NULL;
    char dir[PATH_MAX];
    char backend[PATH_MAX];
    if (executable_dir(dir, sizeof(dir)) != 0 ||
        join_path(backend, sizeof(backend), dir, "scrcpy-bin") != 0) {
        fprintf(stderr, "picker: 无法确定 scrcpy-bin 的路径\n");
        return 127;
    }
    if (access(backend, X_OK) != 0) {
        fprintf(stderr,
                "picker: 找不到可执行的后端 %s。请完整解压，不能只复制启动器。\n",
                backend);
        return 127;
    }
    size_t cap = (size_t)argc + 4;
    char **args = calloc(cap, sizeof(*args));
    if (args == NULL) {
        return 127;
    }
    size_t n = 0;
    args[n++] = backend;
    if (serial != NULL) {
        args[n++] = "-s";
        args[n++] = (char *)serial;
    }
    for (int i = 1; i < argc; ++i) {
        args[n++] = argv[i];
    }
    args[n] = NULL;
    fflush(NULL);
    execv(backend, args);
    fprintf(stderr, "picker: 无法启动 %s：%s\n", backend, strerror(errno));
    free(args);
    return 127;
}

int main(int argc, char **argv) {
    const PickerPlatform platform = {linux_list_devices, linux_choose_device,
                                     linux_launch};
    return picker_run(argc, argv, &platform);
}
