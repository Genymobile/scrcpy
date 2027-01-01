#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0601
#endif

#include <windows.h>
#include <commctrl.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#include "picker.h"

#ifndef PATH_MAX
#define PATH_MAX 4096
#endif

static char *wide_to_utf8(const wchar_t *text) {
    int needed = WideCharToMultiByte(CP_UTF8, 0, text, -1, NULL, 0, NULL, NULL);
    if (needed <= 0) {
        return NULL;
    }
    char *out = malloc((size_t)needed);
    if (out != NULL &&
        WideCharToMultiByte(CP_UTF8, 0, text, -1, out, needed, NULL, NULL) <= 0) {
        free(out);
        out = NULL;
    }
    return out;
}

static wchar_t *utf8_to_wide(const char *text) {
    int needed = MultiByteToWideChar(CP_UTF8, 0, text, -1, NULL, 0);
    if (needed <= 0) {
        return NULL;
    }
    wchar_t *out = malloc((size_t)needed * sizeof(*out));
    if (out != NULL &&
        MultiByteToWideChar(CP_UTF8, 0, text, -1, out, needed) <= 0) {
        free(out);
        out = NULL;
    }
    return out;
}

static int module_directory(wchar_t *dir, DWORD size) {
    DWORD len = GetModuleFileNameW(NULL, dir, size);
    if (len == 0 || len >= size) {
        return -1;
    }
    wchar_t *slash = wcsrchr(dir, L'\\');
    if (slash == NULL || slash == dir) {
        return -1;
    }
    if (slash == dir + 2) {
        slash[1] = L'\0';
    } else {
        *slash = L'\0';
    }
    return 0;
}

static int join_wpath(wchar_t *out, size_t size, const wchar_t *dir,
                      const wchar_t *name) {
    int n = _snwprintf(out, size, L"%ls\\%ls", dir, name);
    return n > 0 && (size_t)n < size ? 0 : -1;
}

/* Quote one argument according to the Microsoft C runtime rules. The
 * destination must have room for 2*len+3 characters and a terminator. */
static wchar_t *append_quoted(wchar_t *dst, const wchar_t *src) {
    *dst++ = L'"';
    while (*src != L'\0') {
        size_t backslashes = 0;
        while (*src == L'\\') {
            ++src;
            ++backslashes;
        }
        if (*src == L'\0') {
            for (size_t i = 0; i < backslashes * 2; ++i) {
                *dst++ = L'\\';
            }
            break;
        }
        if (*src == L'"') {
            for (size_t i = 0; i < backslashes * 2 + 1; ++i) {
                *dst++ = L'\\';
            }
            *dst++ = L'"';
        } else {
            for (size_t i = 0; i < backslashes; ++i) {
                *dst++ = L'\\';
            }
            *dst++ = *src;
        }
        ++src;
    }
    *dst++ = L'"';
    *dst = L'\0';
    return dst;
}

static wchar_t *build_command_line(wchar_t *const *args, size_t count) {
    size_t capacity = 4;
    for (size_t i = 0; i < count; ++i) {
        capacity += wcslen(args[i]) * 2 + 4;
    }
    wchar_t *line = malloc(capacity * sizeof(*line));
    if (line == NULL) {
        return NULL;
    }
    wchar_t *p = line;
    for (size_t i = 0; i < count; ++i) {
        if (i != 0) {
            *p++ = L' ';
        }
        p = append_quoted(p, args[i]);
    }
    *p = L'\0';
    return line;
}

/* Runs an executable without a shell and captures its stdout. */
static int capture_command(const wchar_t *command_line, char **output,
                           DWORD *exit_code) {
    *output = NULL;
    SECURITY_ATTRIBUTES sa = {0};
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;
    HANDLE read_pipe = NULL;
    HANDLE write_pipe = NULL;
    if (!CreatePipe(&read_pipe, &write_pipe, &sa, 0)) {
        return -1;
    }
    SetHandleInformation(read_pipe, HANDLE_FLAG_INHERIT, 0);
    HANDLE null_handle = CreateFileW(L"NUL", GENERIC_READ | GENERIC_WRITE,
                                     FILE_SHARE_READ | FILE_SHARE_WRITE, &sa,
                                     OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    STARTUPINFOW si;
    ZeroMemory(&si, sizeof(si));
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    si.hStdInput = null_handle;
    si.hStdOutput = write_pipe;
    si.hStdError = null_handle;
    PROCESS_INFORMATION pi;
    ZeroMemory(&pi, sizeof(pi));

    wchar_t *mutable_command = _wcsdup(command_line);
    BOOL created = mutable_command != NULL && null_handle != INVALID_HANDLE_VALUE &&
                   CreateProcessW(NULL, mutable_command, NULL, NULL, TRUE,
                                  CREATE_NO_WINDOW, NULL, NULL, &si, &pi);
    free(mutable_command);
    CloseHandle(write_pipe);
    if (null_handle != INVALID_HANDLE_VALUE) {
        CloseHandle(null_handle);
    }
    if (!created) {
        CloseHandle(read_pipe);
        return -1;
    }

    size_t capacity = 4096;
    size_t used = 0;
    char *buf = malloc(capacity);
    if (buf == NULL) {
        CloseHandle(read_pipe);
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        return -1;
    }
    for (;;) {
        DWORD got = 0;
        if (!ReadFile(read_pipe, buf + used, (DWORD)(capacity - used - 1), &got, NULL)) {
            if (GetLastError() == ERROR_BROKEN_PIPE) {
                break;
            }
            free(buf);
            CloseHandle(read_pipe);
            CloseHandle(pi.hThread);
            CloseHandle(pi.hProcess);
            return -1;
        }
        if (got == 0) {
            break;
        }
        used += got;
        if (used + 1 == capacity) {
            if (capacity >= 4 * 1024 * 1024) {
                free(buf);
                CloseHandle(read_pipe);
                CloseHandle(pi.hThread);
                CloseHandle(pi.hProcess);
                return -1;
            }
            capacity *= 2;
            char *grown = realloc(buf, capacity);
            if (grown == NULL) {
                free(buf);
                CloseHandle(read_pipe);
                CloseHandle(pi.hThread);
                CloseHandle(pi.hProcess);
                return -1;
            }
            buf = grown;
        }
    }
    buf[used] = '\0';
    CloseHandle(read_pipe);
    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD code = 0;
    BOOL got_exit_code = GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    if (!got_exit_code) {
        free(buf);
        return -1;
    }
    *output = buf;
    *exit_code = code;
    return 0;
}

static int windows_list_devices(PickerDeviceList *devices) {
    wchar_t dir[32768];
    wchar_t adb[32768];
    const wchar_t *override = _wgetenv(L"ADB");
    if (override != NULL && override[0] != L'\0') {
        if (wcslen(override) + 1 > sizeof(adb) / sizeof(adb[0])) {
            return -1;
        }
        wcscpy(adb, override);
    } else {
        wchar_t bundled[32768];
        if (module_directory(dir, 32768) == 0 &&
            join_wpath(bundled, 32768, dir, L"adb.exe") == 0 &&
            GetFileAttributesW(bundled) != INVALID_FILE_ATTRIBUTES) {
            if (wcslen(bundled) + 1 > sizeof(adb) / sizeof(adb[0])) {
                return -1;
            }
            wcscpy(adb, bundled);
        } else {
            wcscpy(adb, L"adb.exe");
        }
    }
    wchar_t *const args[] = {adb, L"devices", L"-l"};
    wchar_t *command = build_command_line(args, 3);
    if (command == NULL) {
        return -1;
    }
    char *output = NULL;
    DWORD exit_code = 1;
    int rc = capture_command(command, &output, &exit_code);
    free(command);
    if (rc != 0) {
        return -1;
    }
    if (exit_code != 0) {
        free(output);
        return -1;
    }
    rc = picker_parse_adb_devices(output, devices);
    free(output);
    if (rc == 0) {
        /* adb's model for the Ubuntu board may be a misleading Android name
         * ("Nexus_4"). Positive /etc/os-release evidence gives it a distinct
         * label and selects the Ubuntu mirror transport when launched. */
        for (size_t i = 0; i < devices->count; ++i) {
            PickerDevice *device = &devices->items[i];
            wchar_t *serial = utf8_to_wide(device->serial);
            if (serial == NULL) {
                continue;
            }
            wchar_t *const probe_args[] = {adb, L"-s", serial, L"shell", L"cat",
                                            L"/etc/os-release"};
            wchar_t *probe = build_command_line(probe_args, 6);
            if (probe != NULL) {
                char *probe_output = NULL;
                DWORD probe_code = 1;
                if (capture_command(probe, &probe_output, &probe_code) == 0 &&
                    probe_code == 0 && probe_output != NULL) {
                    picker_mark_ubuntu_from_os_release(device, probe_output);
                }
                free(probe_output);
                free(probe);
            }
            free(serial);
        }
    }
    return rc;
}

static int windows_choose_device(const PickerDeviceList *devices,
                                 size_t *selected_index) {
    const size_t count = devices->count;
    if (count > 10000) {
        fwprintf(stderr, L"picker: 设备数量过多，无法显示对话框。\n");
        return -1;
    }
    TASKDIALOG_BUTTON *buttons = calloc(count, sizeof(*buttons));
    wchar_t **labels = calloc(count, sizeof(*labels));
    if (buttons == NULL || labels == NULL) {
        free(buttons);
        free(labels);
        return -1;
    }
    int failed = 0;
    for (size_t i = 0; i < count; ++i) {
        const PickerDevice *device = &devices->items[i];
        wchar_t *model = utf8_to_wide(device->model);
        wchar_t *serial = utf8_to_wide(device->serial);
        if (model == NULL || serial == NULL) {
            free(model);
            free(serial);
            failed = 1;
            break;
        }
        size_t label_size = wcslen(model) + wcslen(serial) + 48;
        wchar_t *label = malloc(label_size * sizeof(*label));
        if (label == NULL) {
            free(model);
            free(serial);
            failed = 1;
            break;
        }
        _snwprintf(label, label_size, L"%ls\n%ls  |  %ls", model, serial,
                   device->tcp ? L"TCP" : L"USB");
        free(model);
        free(serial);
        labels[i] = label;
        buttons[i].nButtonID = 100 + (int)i;
        buttons[i].pszButtonText = label;
    }
    if (failed) {
        fwprintf(stderr, L"picker: 内存不足，无法显示设备选择对话框。\n");
        for (size_t i = 0; i < count; ++i) {
            free(labels[i]);
        }
        free(labels);
        free(buttons);
        return -1;
    }

    wchar_t instruction[160];
    _snwprintf(instruction, 160, L"检测到 %llu 台 Android 设备",
               (unsigned long long)count);
    TASKDIALOGCONFIG config;
    ZeroMemory(&config, sizeof(config));
    config.cbSize = sizeof(config);
    config.hInstance = GetModuleHandleW(NULL);
    config.dwFlags = TDF_ALLOW_DIALOG_CANCELLATION | TDF_USE_COMMAND_LINKS;
    config.dwCommonButtons = TDCBF_CANCEL_BUTTON;
    config.pszWindowTitle = L"选择 Android 设备";
    config.pszMainIcon = TD_INFORMATION_ICON;
    config.pszMainInstruction = instruction;
    config.pszContent = L"请选择要连接并投屏的设备（只会连接所选设备）：";
    config.cButtons = (UINT)count;
    config.pButtons = buttons;
    config.nDefaultButton = buttons[0].nButtonID;

    int button = 0;
    HRESULT hr = TaskDialogIndirect(&config, &button, NULL, NULL);
    int result = -1;
    if (FAILED(hr)) {
        fwprintf(stderr, L"picker: 设备选择对话框启动失败 (0x%08lx)。\n",
                 (unsigned long)hr);
    } else if (button == IDCANCEL || button == IDOK || button == 0) {
        result = 0;
    } else if (button >= 100 && (size_t)(button - 100) < count) {
        *selected_index = (size_t)(button - 100);
        result = 1;
    } else {
        fwprintf(stderr, L"picker: 设备选择对话框返回了未知的选项。\n");
    }
    for (size_t i = 0; i < count; ++i) {
        free(labels[i]);
    }
    free(labels);
    free(buttons);
    return result;
}

static int run_console_child(const wchar_t *application, wchar_t *command) {
    STARTUPINFOW si;
    ZeroMemory(&si, sizeof(si));
    si.cb = sizeof(si);
    HANDLE std_in = GetStdHandle(STD_INPUT_HANDLE);
    HANDLE std_out = GetStdHandle(STD_OUTPUT_HANDLE);
    HANDLE std_err = GetStdHandle(STD_ERROR_HANDLE);
    if (std_in != NULL && std_in != INVALID_HANDLE_VALUE &&
        std_out != NULL && std_out != INVALID_HANDLE_VALUE &&
        std_err != NULL && std_err != INVALID_HANDLE_VALUE) {
        si.dwFlags = STARTF_USESTDHANDLES;
        si.hStdInput = std_in;
        si.hStdOutput = std_out;
        si.hStdError = std_err;
    }
    PROCESS_INFORMATION pi;
    ZeroMemory(&pi, sizeof(pi));
    BOOL created = CreateProcessW(application, command, NULL, NULL, TRUE, 0, NULL,
                                  NULL, &si, &pi);
    DWORD error = GetLastError();
    free(command);
    if (!created) {
        fwprintf(stderr, L"picker: 无法启动 %ls (Windows 错误 %lu)。\n",
                 application, (unsigned long)error);
        return 127;
    }
    CloseHandle(pi.hThread);
    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD code = 0;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hProcess);
    return (int)code;
}

static int windows_launch_ubuntu(const PickerDevice *device) {
    wchar_t dir[32768];
    wchar_t script[32768];
    if (module_directory(dir, 32768) != 0 ||
        join_wpath(script, 32768, dir, L"ubuntu-mirror.ps1") != 0 ||
        GetFileAttributesW(script) == INVALID_FILE_ATTRIBUTES) {
        fwprintf(stderr,
                 L"picker: 缺少 Ubuntu 设备镜像脚本 ubuntu-mirror.ps1，请完整解压多设备版。\n");
        return 127;
    }
    wchar_t *serial = utf8_to_wide(device->serial);
    if (serial == NULL) {
        fwprintf(stderr, L"picker: 无法编码 Ubuntu 设备序列号。\n");
        return 127;
    }
    wchar_t sysroot[1024];
    wchar_t powershell[4096];
    DWORD env_len = GetEnvironmentVariableW(L"SystemRoot", sysroot, 1024);
    if (env_len == 0 || env_len >= 1024) {
        wcscpy(sysroot, L"C:\\Windows");
    }
    _snwprintf(powershell, 4096,
               L"%ls\\System32\\WindowsPowerShell\\v1.0\\powershell.exe",
               sysroot);
    const wchar_t *application = powershell;
    if (GetFileAttributesW(powershell) == INVALID_FILE_ATTRIBUTES) {
        application = L"powershell.exe";
    }
    wchar_t *const args[] = {
        (wchar_t *)application, L"-NoProfile", L"-ExecutionPolicy", L"Bypass",
        L"-File", script, L"-Serial", serial,
    };
    wchar_t *command = build_command_line(args, sizeof(args) / sizeof(args[0]));
    free(serial);
    if (command == NULL) {
        fwprintf(stderr, L"picker: 无法分配 Ubuntu 镜像启动命令行。\n");
        return 127;
    }
    fwprintf(stderr,
             L"picker: 识别到 Ubuntu 设备，使用 GNOME VNC 镜像（不是 Android scrcpy-server）。\n");
    return run_console_child(application, command);
}

static int windows_launch(const PickerDevice *device, int argc, char **argv) {
    if (device != NULL && device->kind == PICKER_KIND_UBUNTU) {
        return windows_launch_ubuntu(device);
    }
    const char *serial = device != NULL ? device->serial : NULL;
    wchar_t dir[32768];
    wchar_t backend[32768];
    if (module_directory(dir, 32768) != 0 ||
        join_wpath(backend, 32768, dir, L"scrcpy-bin.exe") != 0) {
        fwprintf(stderr, L"picker: 无法确定 scrcpy-bin.exe 的路径。\n");
        return 127;
    }
    if (GetFileAttributesW(backend) == INVALID_FILE_ATTRIBUTES) {
        fwprintf(stderr,
                 L"picker: 找不到同目录下的 scrcpy-bin.exe，请完整解压新版安装包。\n");
        return 127;
    }

    size_t n = 0;
    wchar_t **wide_args = calloc((size_t)argc + 4, sizeof(*wide_args));
    if (wide_args == NULL) {
        return 127;
    }
    wide_args[n++] = backend;
    if (serial != NULL) {
        wide_args[n++] = utf8_to_wide("-s");
        if (wide_args[n - 1] == NULL) {
            fwprintf(stderr, L"picker: 内存不足。\n");
            free(wide_args[1]);
            free(wide_args);
            return 127;
        }
        wide_args[n++] = utf8_to_wide(serial);
        if (wide_args[n - 1] == NULL) {
            fwprintf(stderr, L"picker: 无法编码设备序列号。\n");
            free(wide_args[1]);
            free(wide_args);
            return 127;
        }
    }
    int conversion_failed = 0;
    for (int i = 1; i < argc; ++i) {
        wide_args[n] = utf8_to_wide(argv[i]);
        if (wide_args[n] == NULL) {
            conversion_failed = 1;
            break;
        }
        ++n;
    }
    if (conversion_failed) {
        fwprintf(stderr, L"picker: 无法编码命令行参数。\n");
        for (size_t i = 1; i < n; ++i) {
            free(wide_args[i]);
        }
        free(wide_args);
        return 127;
    }
    wchar_t *command = build_command_line(wide_args, n);
    if (command == NULL) {
        fwprintf(stderr, L"picker: 无法分配命令行缓冲区。\n");
        for (size_t i = 1; i < n; ++i) {
            free(wide_args[i]);
        }
        free(wide_args);
        return 127;
    }

    STARTUPINFOW si;
    ZeroMemory(&si, sizeof(si));
    si.cb = sizeof(si);
    HANDLE std_in = GetStdHandle(STD_INPUT_HANDLE);
    HANDLE std_out = GetStdHandle(STD_OUTPUT_HANDLE);
    HANDLE std_err = GetStdHandle(STD_ERROR_HANDLE);
    if (std_in != NULL && std_in != INVALID_HANDLE_VALUE &&
        std_out != NULL && std_out != INVALID_HANDLE_VALUE &&
        std_err != NULL && std_err != INVALID_HANDLE_VALUE) {
        si.dwFlags = STARTF_USESTDHANDLES;
        si.hStdInput = std_in;
        si.hStdOutput = std_out;
        si.hStdError = std_err;
    }
    PROCESS_INFORMATION pi;
    ZeroMemory(&pi, sizeof(pi));
    BOOL created = CreateProcessW(backend, command, NULL, NULL, TRUE, 0, NULL,
                                  NULL, &si, &pi);
    DWORD error = GetLastError();
    free(command);
    for (size_t i = 1; i < n; ++i) {
        free(wide_args[i]);
    }
    free(wide_args);
    if (!created) {
        fwprintf(stderr, L"picker: 无法启动 scrcpy-bin.exe (Windows 错误 %lu)。\n",
                 (unsigned long)error);
        return 127;
    }
    CloseHandle(pi.hThread);
    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD code = 0;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hProcess);
    return (int)code;
}

int wmain(int argc, wchar_t **wargv) {
    if (argc <= 0) {
        return 1;
    }
    char **argv = calloc((size_t)argc + 1, sizeof(*argv));
    if (argv == NULL) {
        fwprintf(stderr, L"picker: 内存不足。\n");
        return 1;
    }
    int failed = 0;
    for (int i = 0; i < argc; ++i) {
        argv[i] = wide_to_utf8(wargv[i]);
        if (argv[i] == NULL) {
            failed = 1;
            break;
        }
    }
    int result = 1;
    if (!failed) {
        const PickerPlatform platform = {windows_list_devices,
                                         windows_choose_device, windows_launch};
        result = picker_run(argc, argv, &platform);
    } else {
        fwprintf(stderr, L"picker: 无法编码命令行参数。\n");
    }
    for (int i = 0; i < argc; ++i) {
        free(argv[i]);
    }
    free(argv);
    return result;
}
