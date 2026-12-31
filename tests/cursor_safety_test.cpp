#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shellapi.h>

#include <cstring>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <string>

static int g_setCalls = 0;
static int g_failSetAt = -1;
static int g_restoreCalls = 0;
static BOOL g_restoreResult = TRUE;
static int g_messageBoxCalls = 0;
static HWND g_lastMessageBoxHwnd = nullptr;
static std::wstring g_lastMessageBoxText;
static int g_postCalls = 0;
static UINT g_lastPostMessage = 0;
static int g_trayAddCalls = 0;
static int g_trayFailuresRemaining = 0;
static int g_sleepCalls = 0;
static int g_destroyWindowCalls = 0;
static int g_hookFailuresRemaining = 0;
static int g_unhookCalls = 0;
static int g_failCreateWindowAt = -1;
static int g_createWindowCalls = 0;
static BOOL g_presentResult = TRUE;
static bool g_fakeDisplay = false;
static UINT g_displayDpi = 192;
static DWORD g_displayHz = 120;
static RECT g_displayRect{0, 0, 1920, 1080};
static int g_displayInfoCalls = 0;
static bool g_failMonitorInfo = false;
static HMONITOR g_monitorOverride = nullptr;
static bool g_failNextWrite = false;
static bool g_failNextMove = false;
static std::wstring g_lastTrayTip;
static void (*g_onMessageBox)() = nullptr;

BOOL WINAPI CatTestSetSystemCursor(HCURSOR cursor, DWORD id) {
    (void)id;
    ++g_setCalls;
    if (g_setCalls - 1 == g_failSetAt) return FALSE;
    if (cursor) DestroyIcon(cursor);
    return TRUE;
}

BOOL WINAPI CatTestSystemParametersInfoW(UINT action, UINT param, PVOID value, UINT flags) {
    (void)param;
    (void)value;
    (void)flags;
    if (action == SPI_SETCURSORS) ++g_restoreCalls;
    return g_restoreResult;
}

int WINAPI CatTestMessageBoxW(HWND hwnd, LPCWSTR text, LPCWSTR title, UINT type) {
    (void)title;
    (void)type;
    ++g_messageBoxCalls;
    if (g_onMessageBox) {
        auto callback = g_onMessageBox;
        g_onMessageBox = nullptr;
        callback();
    }
    g_lastMessageBoxHwnd = hwnd;
    g_lastMessageBoxText = text ? text : L"";
    return IDOK;
}

BOOL WINAPI CatTestPostMessageW(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    (void)hwnd;
    (void)lParam;
    ++g_postCalls;
    g_lastPostMessage = msg;
    (void)wParam;
    return TRUE;
}

BOOL WINAPI CatTestShellNotifyIconW(DWORD action, PNOTIFYICONDATAW data) {
    (void)data;
    if (action == NIM_MODIFY && (data->uFlags & NIF_TIP)) g_lastTrayTip = data->szTip;
    if (action == NIM_ADD) {
        ++g_trayAddCalls;
        if (g_trayFailuresRemaining > 0) {
            --g_trayFailuresRemaining;
            return FALSE;
        }
    }
    return TRUE;
}

VOID WINAPI CatTestSleep(DWORD milliseconds) {
    (void)milliseconds;
    ++g_sleepCalls;
}

BOOL WINAPI CatTestWriteFile(HANDLE file, LPCVOID buffer, DWORD bytes, DWORD* written, LPOVERLAPPED overlapped) {
    if (g_failNextWrite) {
        g_failNextWrite = false;
        SetLastError(ERROR_DISK_FULL);
        return FALSE;
    }
    return WriteFile(file, buffer, bytes, written, overlapped);
}

BOOL WINAPI CatTestMoveFileExW(LPCWSTR existing, LPCWSTR replacement, DWORD flags) {
    if (g_failNextMove) {
        g_failNextMove = false;
        SetLastError(ERROR_ACCESS_DENIED);
        return FALSE;
    }
    return MoveFileExW(existing, replacement, flags);
}

BOOL WINAPI CatTestDestroyWindow(HWND hwnd) {
    if (hwnd == reinterpret_cast<HWND>(1)) {
        ++g_destroyWindowCalls;
        return TRUE;
    }
    return DestroyWindow(hwnd);
}

HHOOK WINAPI CatTestSetWindowsHookExW(int id, HOOKPROC proc, HINSTANCE instance, DWORD thread) {
    (void)id;
    (void)proc;
    (void)instance;
    (void)thread;
    if (g_hookFailuresRemaining > 0) {
        --g_hookFailuresRemaining;
        return nullptr;
    }
    return reinterpret_cast<HHOOK>(1);
}

BOOL WINAPI CatTestUnhookWindowsHookEx(HHOOK hook) {
    (void)hook;
    ++g_unhookCalls;
    return TRUE;
}

HRESULT WINAPI CatTestGetDpiForMonitor(HMONITOR mon, int type, UINT* dx, UINT* dy) {
    if (g_fakeDisplay) {
        *dx = *dy = g_displayDpi;
        return S_OK;
    }
    using RealFn = HRESULT(WINAPI*)(HMONITOR, int, UINT*, UINT*);
    static RealFn real = []() {
        HMODULE module = LoadLibraryW(L"shcore.dll");
        return module ? reinterpret_cast<RealFn>(GetProcAddress(module, "GetDpiForMonitor")) : nullptr;
    }();
    return real ? real(mon, type, dx, dy) : E_FAIL;
}

HMODULE WINAPI CatTestLoadLibraryW(LPCWSTR name) {
    if (g_fakeDisplay && name && wcscmp(name, L"shcore.dll") == 0) return reinterpret_cast<HMODULE>(1);
    return LoadLibraryW(name);
}

FARPROC WINAPI CatTestGetProcAddress(HMODULE module, LPCSTR name) {
    if (module == reinterpret_cast<HMODULE>(1) && name && std::strcmp(name, "GetDpiForMonitor") == 0) {
        return reinterpret_cast<FARPROC>(&CatTestGetDpiForMonitor);
    }
    return GetProcAddress(module, name);
}

HMONITOR WINAPI CatTestMonitorFromPoint(POINT pt, DWORD flags) {
    if (g_fakeDisplay && g_monitorOverride) return g_monitorOverride;
    return MonitorFromPoint(pt, flags);
}

BOOL WINAPI CatTestGetMonitorInfoW(HMONITOR mon, LPMONITORINFO info) {
    if (!g_fakeDisplay) return GetMonitorInfoW(mon, info);
    ++g_displayInfoCalls;
    if (g_failMonitorInfo) {
        SetLastError(ERROR_GEN_FAILURE);
        return FALSE;
    }
    if (info->cbSize != sizeof(MONITORINFO) && info->cbSize != sizeof(MONITORINFOEXW)) return FALSE;
    info->rcMonitor = g_displayRect;
    info->rcWork = g_displayRect;
    info->dwFlags = MONITORINFOF_PRIMARY;
    return TRUE;
}

BOOL WINAPI CatTestEnumDisplaySettingsW(LPCWSTR device, DWORD mode, DEVMODEW* dm) {
    if (!g_fakeDisplay) return EnumDisplaySettingsW(device, mode, dm);
    (void)device; (void)mode;
    if (!dm || dm->dmSize < sizeof(DEVMODEW)) return FALSE;
    dm->dmDisplayFrequency = g_displayHz;
    return TRUE;
}

BOOL WINAPI CatTestUpdateLayeredWindow(HWND hwnd, HDC screen, POINT* dst, SIZE* size,
                                       HDC source, POINT* src, COLORREF key, BLENDFUNCTION* blend, DWORD flags) {
    (void)hwnd; (void)screen; (void)dst; (void)size; (void)source;
    (void)src; (void)key; (void)blend; (void)flags;
    return g_presentResult;
}

HWND WINAPI CatTestCreateWindowExW(DWORD ex, LPCWSTR cls, LPCWSTR title, DWORD style,
                                   int x, int y, int w, int h, HWND parent, HMENU menu,
                                   HINSTANCE instance, LPVOID param) {
    ++g_createWindowCalls;
    if (g_createWindowCalls - 1 == g_failCreateWindowAt) return nullptr;
    return CreateWindowExW(ex, cls, title, style, x, y, w, h, parent, menu, instance, param);
}

#define CreateWindowExW CatTestCreateWindowExW
#define GetProcAddress CatTestGetProcAddress
#define LoadLibraryW CatTestLoadLibraryW
#define EnumDisplaySettingsW CatTestEnumDisplaySettingsW
#define MonitorFromPoint CatTestMonitorFromPoint
#define GetMonitorInfoW CatTestGetMonitorInfoW
#define UpdateLayeredWindow CatTestUpdateLayeredWindow
#define UnhookWindowsHookEx CatTestUnhookWindowsHookEx
#define SetWindowsHookExW CatTestSetWindowsHookExW
#define Shell_NotifyIconW CatTestShellNotifyIconW
#define Sleep CatTestSleep
#define WriteFile CatTestWriteFile
#define MoveFileExW CatTestMoveFileExW
#define DestroyWindow CatTestDestroyWindow
#define SetSystemCursor CatTestSetSystemCursor
#define SystemParametersInfoW CatTestSystemParametersInfoW
#define MessageBoxW CatTestMessageBoxW
#define PostMessageW CatTestPostMessageW
#define wWinMain CatCursorProductionWinMain
#include "../src/main.cpp"
#undef wWinMain
#undef PostMessageW
#undef MessageBoxW
#undef SystemParametersInfoW
#undef SetSystemCursor
#undef DestroyWindow
#undef MoveFileExW
#undef WriteFile
#undef Sleep
#undef Shell_NotifyIconW
#undef SetWindowsHookExW
#undef UnhookWindowsHookEx
#undef CreateWindowExW
#undef UpdateLayeredWindow
#undef GetMonitorInfoW
#undef MonitorFromPoint
#undef EnumDisplaySettingsW
#undef LoadLibraryW
#undef GetProcAddress

namespace {

int g_failures = 0;

void check(bool condition, const char* test, const char* expression, int line) {
    if (condition) return;
    ++g_failures;
    std::cerr << "FAIL " << test << ":" << line << " expected " << expression << '\n';
}

#define CHECK(test, expr) check((expr), test, #expr, __LINE__)

void resetFakes() {
    g_setCalls = 0;
    g_failSetAt = -1;
    g_restoreCalls = 0;
    g_restoreResult = TRUE;
    g_messageBoxCalls = 0;
    g_lastMessageBoxHwnd = nullptr;
    g_lastMessageBoxText.clear();
    g_postCalls = 0;
    g_lastPostMessage = 0;
    g_trayAddCalls = 0;
    g_trayFailuresRemaining = 0;
    g_sleepCalls = 0;
    g_destroyWindowCalls = 0;
    g_hookFailuresRemaining = 0;
    g_unhookCalls = 0;
    g_failCreateWindowAt = -1;
    g_createWindowCalls = 0;
    g_presentResult = TRUE;
    g_fakeDisplay = false;
    g_displayDpi = 192;
    g_displayHz = 120;
    g_displayRect = RECT{0, 0, 1920, 1080};
    g_displayInfoCalls = 0;
    g_failMonitorInfo = false;
    g_monitorOverride = nullptr;
    g_failNextWrite = false;
    g_failNextMove = false;
    g_lastTrayTip.clear();
    g_onMessageBox = nullptr;
}

struct AppFixture {
    App app;

    AppFixture() {
        resetFakes();
        app.selfTest = false;
        app.drawn = true;
        app.hInst = GetModuleHandleW(nullptr);
        app.msgHwnd = reinterpret_cast<HWND>(1);
        app.guardProc = GetCurrentProcess();
        app.activeEvent = CreateEventW(nullptr, TRUE, TRUE, nullptr);
        WNDCLASSW sc{};
        sc.lpfnWndProc = DefWindowProcW;
        sc.hInstance = app.hInst;
        sc.lpszClassName = L"CatCursorSafetyTestSprite";
        RegisterClassW(&sc);
        app.catWin.create(app.hInst, sc.lpszClassName);
        app.catWin.canvas().setScratch(&app.sharedScratch);
        app.catWin.ensureSize(64, 64);
        g_app = &app;
    }

    ~AppFixture() {
        app.uninstallMouseHook();
        g_restoreResult = TRUE;
        app.restoreCursor();
        if (app.activeEvent) CloseHandle(app.activeEvent);
        g_app = nullptr;
    }
};

bool eventIsSignaled(App& app) {
    return WaitForSingleObject(app.activeEvent, 0) == WAIT_OBJECT_0;
}

struct PrefsFileBackup {
    std::wstring path;
    std::wstring tempPath;
    bool existed = false;
    std::string bytes;

    PrefsFileBackup() {
        App probe;
        path = probe.prefsPath();
        tempPath = path + L".tmp";
        DWORD attrs = GetFileAttributesW(path.c_str());
        if (attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY)) {
            throw std::runtime_error("preferences.txt is a directory; refusing to replace it");
        }
        std::ifstream in(path, std::ios::binary);
        if (in) {
            existed = true;
            bytes.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
        }
        DeleteFileW(path.c_str());
        DeleteFileW(tempPath.c_str());
    }

    ~PrefsFileBackup() {
        DeleteFileW(tempPath.c_str());
        RemoveDirectoryW(tempPath.c_str());
        DeleteFileW(path.c_str());
        RemoveDirectoryW(path.c_str());
        if (existed) {
            std::ofstream out(path, std::ios::binary | std::ios::trunc);
            out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
        }
    }
};

void prepareRender(App& app) {
    app.drawn = false;
    ResetEvent(app.activeEvent); // 正常运行时尚未替换光标。
    app.trayAdded = true;
    app.updateMonitorFor(POINT{100, 100});
    app.ensureController(100, 100, 1000.0);
}

void testPartialFailureRestoresAndLatches() {
    const char* name = "partial-failure-restores-and-latches";
    for (bool hidden : {false, true}) {
        for (int failAt : {0, 6}) {
            AppFixture f;
            f.app.cursorStyle = cat::CursorStyle::CatnipWand;
            g_failSetAt = failAt;

            bool first = f.app.applyCursor(hidden);
            CHECK(name, !first);
            CHECK(name, g_setCalls == failAt + 1); // 失败后不得继续处理其余光标。
            CHECK(name, g_restoreCalls == 1);
            CHECK(name, !eventIsSignaled(f.app));
            CHECK(name, g_postCalls == 1);
            CHECK(name, g_lastPostMessage == WM_APP_CURSOR_ERROR);

            int callsAfterFailure = g_setCalls;
            bool second = f.app.applyCursor(hidden);
            CHECK(name, !second);
            CHECK(name, g_setCalls == callsAfterFailure);
        }
    }
}

void testRestoreFailureKeepsGuardEventAndWarns() {
    const char* name = "restore-failure-keeps-guard-event-and-warns";
    AppFixture f;
    f.app.cursorStyle = cat::CursorStyle::CatnipWand;
    g_failSetAt = 0;
    g_restoreResult = FALSE;

    CHECK(name, !f.app.applyCursor(false));
    CHECK(name, eventIsSignaled(f.app));
    CHECK(name, g_postCalls == 1); // 失败入口与暂停清理不能各弹一次错误。
    msgWndProc(f.app.msgHwnd, WM_APP_CURSOR_ERROR, 0, 0);
    CHECK(name, f.app.userPaused);
    CHECK(name, f.app.suspended);
    CHECK(name, g_postCalls == 1);
    CHECK(name, g_messageBoxCalls == 1);
    CHECK(name, g_lastMessageBoxText.find(L"恢复系统指针.bat") != std::wstring::npos);
    CHECK(name, eventIsSignaled(f.app)); // 守护进程仍需知道崩溃后要恢复。
}

void testPauseRestoreFailureWarnsAndKeepsGuardEvent() {
    const char* name = "pause-restore-failure-warns-and-keeps-guard-event";
    AppFixture f;
    g_restoreResult = FALSE;

    f.app.togglePause();
    CHECK(name, f.app.userPaused);
    CHECK(name, f.app.suspended);
    CHECK(name, eventIsSignaled(f.app));
    CHECK(name, g_postCalls == 1);

    msgWndProc(f.app.msgHwnd, WM_APP_CURSOR_ERROR, 0, 0);
    CHECK(name, g_messageBoxCalls == 1);
    CHECK(name, g_lastMessageBoxText.find(L"main.cpl") != std::wstring::npos);
    CHECK(name, eventIsSignaled(f.app));

    g_restoreResult = TRUE;
    f.app.togglePause(); // 恢复 SPI 后手动继续，也必须先重试恢复并重新应用光标。
    CHECK(name, g_restoreCalls >= 2);
    CHECK(name, !f.app.suspended);
    CHECK(name, eventIsSignaled(f.app));
}

void testManualResumeRetriesAfterRecoveredFailure() {
    const char* name = "manual-resume-retries-after-recovered-failure";
    AppFixture f;
    g_failSetAt = 0;
    CHECK(name, !f.app.applyCursor(false));
    msgWndProc(f.app.msgHwnd, WM_APP_CURSOR_ERROR, 0, 0);
    CHECK(name, f.app.suspended);
    CHECK(name, g_messageBoxCalls == 0);

    g_failSetAt = -1;
    f.app.togglePause(); // 从暂停恢复。
    CHECK(name, !f.app.cursorFaulted);
    CHECK(name, !f.app.suspended);
    CHECK(name, eventIsSignaled(f.app));
    CHECK(name, g_setCalls > 1);
}

void testNativeMenuUsesSameFailurePath() {
    const char* name = "native-menu-uses-same-failure-path";
    AppFixture f;
    f.app.cursorStyle = cat::CursorStyle::CatnipWand;
    SetEvent(f.app.activeEvent);
    g_restoreResult = FALSE;

    msgWndProc(f.app.msgHwnd, WM_COMMAND, IDM_CUR_NATIVE, 0);
    CHECK(name, f.app.cursorStyle == cat::CursorStyle::SystemNative);
    CHECK(name, f.app.cursorFaulted);
    CHECK(name, g_restoreCalls == 1);
    CHECK(name, g_postCalls == 1);

    msgWndProc(f.app.msgHwnd, WM_APP_CURSOR_ERROR, 0, 0);
    CHECK(name, f.app.userPaused);
    CHECK(name, f.app.suspended);
    CHECK(name, g_messageBoxCalls == 1);
}

void testManualResumeRetriesFailedRestoreWhileEventRemains() {
    const char* name = "manual-resume-retries-failed-restore-while-event-remains";
    AppFixture f;
    g_failSetAt = 0;
    g_restoreResult = FALSE;
    CHECK(name, !f.app.applyCursor(false));
    msgWndProc(f.app.msgHwnd, WM_APP_CURSOR_ERROR, 0, 0);
    CHECK(name, f.app.suspended);

    f.app.togglePause();
    CHECK(name, f.app.suspended);
    CHECK(name, f.app.userPaused); // 重试失败仍保持“已暂停”，下次双击才是再次恢复。
    g_restoreResult = TRUE;
    g_failSetAt = -1;
    f.app.togglePause(); // 从暂停恢复，应先重试此前失败的 SPI_SETCURSORS。
    CHECK(name, g_restoreCalls >= 2);
    CHECK(name, !f.app.suspended);
    CHECK(name, g_setCalls > 1);
    CHECK(name, eventIsSignaled(f.app)); // 重新应用自定义光标后继续交由守护进程保护。
}

void testFailedExitRestoreWarnsOnlyWithoutGuard() {
    const char* name = "failed-exit-restore-warns-only-without-guard";
    {
        AppFixture f;
        g_restoreResult = FALSE;
        HANDLE deadGuard = CreateEventW(nullptr, TRUE, TRUE, nullptr);
        f.app.guardProc = deadGuard;
        f.app.restoreCursorForExit();
        CHECK(name, g_messageBoxCalls == 1);
        CHECK(name, g_lastMessageBoxHwnd == nullptr);
        CloseHandle(deadGuard);
        f.app.guardProc = GetCurrentProcess();
    }
    {
        AppFixture f;
        g_restoreResult = FALSE;
        f.app.guardProc = GetCurrentProcess();
        f.app.restoreCursorForExit();
        CHECK(name, g_messageBoxCalls == 0); // 守护进程仍会在主进程退出后尝试恢复。
    }
}

void testTrayRegistrationRetriesTransientFailure() {
    const char* name = "tray-registration-retries-transient-failure";
    AppFixture f;
    g_trayFailuresRemaining = 2;

    CHECK(name, f.app.addTrayIconWithRetry());
    CHECK(name, g_trayAddCalls == 3);
    CHECK(name, g_sleepCalls == 2);
    CHECK(name, f.app.trayAdded);
    CHECK(name, !f.app.closing);
}

void testTrayFailureRestoresAndCloses() {
    const char* name = "tray-failure-restores-and-closes";
    AppFixture f;
    SetEvent(f.app.activeEvent);
    g_restoreResult = TRUE;

    f.app.handleTrayUnavailable();
    CHECK(name, !eventIsSignaled(f.app));
    CHECK(name, f.app.closing);
    CHECK(name, g_messageBoxCalls == 1);
    CHECK(name, g_destroyWindowCalls == 1);
    CHECK(name, g_lastMessageBoxText.find(L"托盘") != std::wstring::npos);
}

void testTaskbarRestartFailureUsesSameExitPath() {
    const char* name = "taskbar-restart-failure-uses-same-exit-path";
    AppFixture f;
    f.app.taskbarCreatedMsg = RegisterWindowMessageW(L"CatCursorTestTaskbarCreated");
    g_trayFailuresRemaining = 3;

    msgWndProc(f.app.msgHwnd, f.app.taskbarCreatedMsg, 0, 0);
    CHECK(name, g_trayAddCalls == 3);
    CHECK(name, f.app.closing);
    CHECK(name, g_destroyWindowCalls == 1);
}

void testGuardDeathIsHandledByUiTimer() {
    const char* name = "guard-death-is-handled-by-ui-timer";
    AppFixture f;
    HANDLE deadGuard = CreateEventW(nullptr, TRUE, TRUE, nullptr);
    f.app.guardProc = deadGuard;
    SetEvent(f.app.activeEvent);

    msgWndProc(f.app.msgHwnd, WM_TIMER, IDT_FULLSCREEN_CHECK, 0);
    CHECK(name, g_restoreCalls == 1);
    CHECK(name, !eventIsSignaled(f.app));
    CHECK(name, g_destroyWindowCalls == 1);

    CloseHandle(deadGuard);
    f.app.guardProc = GetCurrentProcess();
}

void testGuardExitFailureDoesNotRenewWarning() {
    const char* name = "guard-exit-failure-does-not-renew-warning";
    AppFixture f;
    HANDLE deadGuard = CreateEventW(nullptr, TRUE, TRUE, nullptr);
    f.app.guardProc = deadGuard;
    g_restoreResult = FALSE;
    g_onMessageBox = []() {
        msgWndProc(g_app->msgHwnd, WM_TIMER, IDT_FULLSCREEN_CHECK, 0);
    };

    msgWndProc(f.app.msgHwnd, WM_TIMER, IDT_FULLSCREEN_CHECK, 0);
    CHECK(name, g_messageBoxCalls == 1);
    CHECK(name, g_destroyWindowCalls == 1);

    f.app.restoreCursorForExit(); // 模拟主循环结束后的统一清理。
    CHECK(name, g_messageBoxCalls == 1);

    CloseHandle(deadGuard);
    f.app.guardProc = GetCurrentProcess();
}

void testAliveOrClosingGuardDoesNotDestroyWindow() {
    const char* name = "alive-or-closing-guard-does-not-destroy-window";
    {
        AppFixture f;
        msgWndProc(f.app.msgHwnd, WM_TIMER, IDT_FULLSCREEN_CHECK, 0);
        CHECK(name, g_destroyWindowCalls == 0);
    }
    {
        AppFixture f;
        HANDLE deadGuard = CreateEventW(nullptr, TRUE, TRUE, nullptr);
        f.app.guardProc = deadGuard;
        f.app.closing = true;
        msgWndProc(f.app.msgHwnd, WM_TIMER, IDT_FULLSCREEN_CHECK, 0);
        CHECK(name, g_destroyWindowCalls == 0);
        CloseHandle(deadGuard);
        f.app.guardProc = GetCurrentProcess();
    }
}

void testResumeHookFailureStaysPausedWithRetry() {
    const char* name = "resume-hook-failure-stays-paused-with-retry";
    AppFixture f;
    f.app.trayAdded = true;
    f.app.togglePause(); // 先进入暂停，避免首次安装钩子。
    CHECK(name, f.app.suspended);
    g_hookFailuresRemaining = 1;
    int setsBeforeResume = g_setCalls;

    f.app.togglePause();
    CHECK(name, f.app.userPaused);
    CHECK(name, f.app.suspended);
    CHECK(name, f.app.hookThread == nullptr);
    CHECK(name, g_setCalls == setsBeforeResume);
    CHECK(name, g_lastTrayTip.find(L"钩子") != std::wstring::npos);

    f.app.togglePause();
    CHECK(name, !f.app.userPaused);
    CHECK(name, !f.app.suspended);
    CHECK(name, f.app.hookThread != nullptr);
}

std::wstring selfTestLogPath() {
    return getExeDir() + L"\\test.log";
}

std::string readSelfTestLog() {
    std::ifstream file(selfTestLogPath(), std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
}

void testSelfTestWindowFailureLogsFailure() {
    const char* name = "self-test-window-failure-logs-failure";
    resetFakes();
    DeleteFileW(selfTestLogPath().c_str());
    g_failCreateWindowAt = 0;

    int result = runSelfTest(GetModuleHandleW(nullptr));
    std::string log = readSelfTestLog();
    CHECK(name, result != 0);
    CHECK(name, log.find("status=fail") != std::string::npos);
}

void testSelfTestFullscreenWindowFailureIsNotSuccess() {
    const char* name = "self-test-fullscreen-window-failure-is-not-success";
    resetFakes();
    DeleteFileW(selfTestLogPath().c_str());
    g_failCreateWindowAt = 3; // 猫和毛线球之后的全屏测试窗口。

    int result = runSelfTest(GetModuleHandleW(nullptr));
    std::string log = readSelfTestLog();
    CHECK(name, result == 3);
    CHECK(name, log.find("status=fail") != std::string::npos);
    CHECK(name, log.find("fs_detect=false") != std::string::npos);
}

void testFirstPresentFailureDoesNotTakeOverCursor() {
    const char* name = "first-present-failure-does-not-take-over-cursor";
    AppFixture f;
    prepareRender(f.app);
    g_presentResult = FALSE;

    f.app.renderFrame(1016.0);
    CHECK(name, !f.app.drawn);
    CHECK(name, g_setCalls == 0);
    CHECK(name, !f.app.suspended);

    g_presentResult = TRUE;
    f.app.renderFrame(1032.0);
    CHECK(name, f.app.drawn);
    CHECK(name, g_setCalls > 0);
}

void testRuntimePresentFailureRestoresAndPauses() {
    const char* name = "runtime-present-failure-restores-and-pauses";
    AppFixture f;
    prepareRender(f.app);
    f.app.renderFrame(1016.0);
    CHECK(name, f.app.drawn);
    int setsBeforeFailure = g_setCalls;
    g_presentResult = FALSE;

    f.app.renderFrame(1032.0);
    CHECK(name, f.app.userPaused);
    CHECK(name, f.app.suspended);
    CHECK(name, g_restoreCalls == 1);
    CHECK(name, g_setCalls == setsBeforeFailure);
    CHECK(name, g_lastTrayTip.find(L"呈现") != std::wstring::npos);
}

void testResumePresentFailureDoesNotReapplyCursor() {
    const char* name = "resume-present-failure-does-not-reapply-cursor";
    AppFixture f;
    prepareRender(f.app);
    f.app.renderFrame(1016.0);
    f.app.togglePause();
    CHECK(name, f.app.suspended);
    int setsBeforeResume = g_setCalls;
    g_presentResult = FALSE;

    f.app.togglePause();
    CHECK(name, f.app.userPaused);
    CHECK(name, f.app.suspended);
    CHECK(name, g_setCalls == setsBeforeResume);
    CHECK(name, g_lastTrayTip.find(L"呈现") != std::wstring::npos);
}

void testPrefsSaveLoadAndLegacyFormat() {
    const char* name = "prefs-save-load-and-legacy-format";
    PrefsFileBackup backup;
    {
        AppFixture f;
        f.app.coat = cat::CatCoat::Black;
        f.app.sizeVal = 116;
        f.app.fpsCap = 30;
        f.app.cursorStyle = cat::CursorStyle::SystemNative;
        f.app.autoPauseFullscreen = false;
        CHECK(name, f.app.savePrefs());

        auto loaded = std::make_unique<App>();
        loaded->loadPrefs();
        CHECK(name, loaded->coat == cat::CatCoat::Black);
        CHECK(name, loaded->sizeVal == 116);
        CHECK(name, loaded->fpsCap == 30);
        CHECK(name, loaded->cursorStyle == cat::CursorStyle::SystemNative);
        CHECK(name, !loaded->autoPauseFullscreen);
    }
    {
        std::ofstream out(backup.path, std::ios::trunc);
        out << "orange\n55\n";
        out.close();
        auto legacy = std::make_unique<App>();
        legacy->loadPrefs();
        CHECK(name, legacy->coat == cat::CatCoat::Orange);
        CHECK(name, legacy->sizeVal == 55);
        CHECK(name, legacy->fpsCap == 0);
        CHECK(name, legacy->cursorStyle == cat::CursorStyle::CatnipWand);
        CHECK(name, legacy->autoPauseFullscreen);
    }
}

void testPrefsFailureKeepsOriginalAndWarns() {
    const char* name = "prefs-failure-keeps-original-and-warns";
    PrefsFileBackup backup;
    const std::string original = "orange\n55\n";
    {
        std::ofstream out(backup.path, std::ios::trunc);
        out << original;
        out.close();
    }
    if (!CreateDirectoryW(backup.tempPath.c_str(), nullptr)) {
        throw std::runtime_error("could not create temporary-path directory");
    }
    {
        AppFixture f;
        f.app.coat = cat::CatCoat::Black;
        f.app.savePrefsWithError();
        CHECK(name, g_messageBoxCalls == 1);
    }
    std::ifstream in(backup.path);
    std::string contents((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    CHECK(name, contents == original);
    RemoveDirectoryW(backup.tempPath.c_str());
}

void testPrefsWriteFailureKeepsOriginalAndWarns() {
    const char* name = "prefs-write-failure-keeps-original-and-warns";
    PrefsFileBackup backup;
    const std::string original = "calico\n78\n";
    {
        std::ofstream out(backup.path, std::ios::trunc);
        out << original;
    }
    AppFixture f;
    f.app.coat = cat::CatCoat::Black;
    g_failNextWrite = true;
    f.app.savePrefsWithError();
    CHECK(name, g_messageBoxCalls == 1);
    std::ifstream in(backup.path);
    std::string contents((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    CHECK(name, contents == original);
    CHECK(name, GetFileAttributesW(backup.tempPath.c_str()) == INVALID_FILE_ATTRIBUTES);
}

void testPrefsReplaceFailureKeepsOriginalAndWarns() {
    const char* name = "prefs-replace-failure-keeps-original-and-warns";
    PrefsFileBackup backup;
    const std::string original = "orange\n55\n";
    {
        std::ofstream out(backup.path, std::ios::trunc);
        out << original;
    }
    AppFixture f;
    f.app.coat = cat::CatCoat::Black;
    g_failNextMove = true;
    f.app.savePrefsWithError();
    CHECK(name, g_messageBoxCalls == 1);
    std::ifstream in(backup.path);
    std::string contents((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    CHECK(name, contents == original);
    CHECK(name, GetFileAttributesW(backup.tempPath.c_str()) == INVALID_FILE_ATTRIBUTES);
}

void testLaserCursorBendOnlyUpdatesHighFrequencySlots() {
    const char* name = "laser-cursor-bend-only-updates-high-frequency-slots";
    g_setCalls = 0;
    bool ok = cat::LaserCursor::apply(false, cat::CursorStyle::CatnipWand, 1, 1); // 顺带建立模板缓存。
    CHECK(name, ok);
    CHECK(name, g_setCalls == 14); // 显式应用覆盖全部系统角色。

    g_setCalls = 0;
    ok = cat::LaserCursor::apply(false, cat::CursorStyle::CatnipWand, 2, 1, false);
    CHECK(name, ok);
    CHECK(name, g_setCalls == 3); // 弯曲动画只替换箭头、I 形和手形三个高频角色。

    g_setCalls = 0;
    ok = cat::LaserCursor::apply(true, cat::CursorStyle::CatnipWand, 0, 0, false);
    CHECK(name, ok);
    CHECK(name, g_setCalls == 9); // 拖动隐藏替换 9 个普通角色；缩放箭头保持可见。
}

void testWandBendCoalescesCursorSwaps() {
    const char* name = "wand-bend-coalesces-cursor-swaps";
    AppFixture f;
    f.app.cursorStyle = cat::CursorStyle::CatnipWand;
    f.app.wandInited = false;
    double t = 1000.0;

    f.app.updateWandBend(100.0, 100.0, 0.016, t);
    CHECK(name, g_setCalls == 0); // 初始化只记录位置，不替换光标。

    for (int i = 0; i < 5; ++i) {
        t += 10.0;
        f.app.updateWandBend(600.0, 100.0, 0.016, t);
    }
    int duringMotion = g_setCalls;
    CHECK(name, duringMotion > 0);
    CHECK(name, duringMotion <= 5 * 3); // 每次弯曲最多 3 个高频角色，且 36 ms 内不重复。

    for (int i = 0; i < 2; ++i) {
        t += 1.0;
        f.app.updateWandBend(600.0, 100.0, 0.016, t);
    }
    CHECK(name, g_setCalls == duringMotion); // 36 ms 内的重复弯曲不重复替换。

    for (int i = 0; i < 80; ++i) {
        t += 5.0;
        f.app.updateWandBend(600.0, 100.0, 0.016, t);
    }
    int settled = g_setCalls;
    for (int i = 0; i < 20; ++i) {
        t += 5.0;
        f.app.updateWandBend(600.0, 100.0, 0.016, t);
    }
    CHECK(name, g_setCalls == settled); // 静止后量化状态不再触发替换。

    for (int i = 0; i < 5; ++i) {
        t += 10.0;
        f.app.updateWandBend(100.0, 600.0, 0.016, t);
    }
    CHECK(name, g_setCalls > settled); // 明显移动仍会更新。
}

void testSleepRefreshRateSelection() {
    const char* name = "sleep-refresh-rate-selection";
    CHECK(name, App::targetHzForTier(2, 0, 120) == 15);
    CHECK(name, App::targetHzForTier(2, 0, 60) == 15);
    CHECK(name, App::targetHzForTier(1, 0, 120) == 60);
    CHECK(name, App::targetHzForTier(0, 0, 120) == 120);
    CHECK(name, App::targetHzForTier(0, 0, 50) == 50);
    CHECK(name, App::targetHzForTier(2, 30, 120) == 30);
    CHECK(name, App::targetHzForTier(2, 60, 120) == 30);
}

void testCanvasBoundsAndClipPixels() {
    const char* name = "canvas-bounds-and-clip-pixels";
    cat::RasterScratch scratch;
    cat::Canvas2D canvas;
    canvas.setScratch(&scratch);
    canvas.resize(71, 53);
    const uint64_t expected[3] = {
        15399453926286480250ull, 4850644059170152258ull, 15292610034711178036ull
    };

    for (int frame = 0; frame < 3; ++frame) {
        canvas.clear();
        canvas.resetState();
        canvas.save();
        canvas.translate(frame * 3.0 - 4.0, frame * 2.0 - 2.0);
        canvas.scale(1.0, 1.0);
        canvas.setFillStyle(cat::RGBA::fromHex(0xE9B53A, 170));
        canvas.beginPath();
        canvas.moveTo(-12.0f, 7.0f);
        canvas.lineTo(34.0f, 5.0f);
        canvas.lineTo(31.0f, 29.0f);
        canvas.lineTo(-8.0f, 25.0f);
        canvas.closePath();
        canvas.moveTo(22.0f, 11.0f);
        canvas.lineTo(61.0f, 14.0f);
        canvas.lineTo(57.0f, 35.0f);
        canvas.lineTo(25.0f, 31.0f);
        canvas.closePath();
        canvas.fill();

        canvas.beginPath();
        canvas.moveTo(4.0f, 3.0f);
        canvas.lineTo(67.0f, 4.0f);
        canvas.lineTo(64.0f, 43.0f);
        canvas.lineTo(7.0f, 40.0f);
        canvas.closePath();
        canvas.save();
        canvas.clip();
        canvas.setFillStyle(cat::RGBA::fromHex(0x3366CC, 150));
        canvas.beginPath();
        canvas.moveTo(45.0f, -8.0f);
        canvas.lineTo(82.0f, 20.0f);
        canvas.lineTo(39.0f, 51.0f);
        canvas.closePath();
        canvas.fill();
        canvas.restore();

        canvas.setStrokeStyle(cat::RGBA::fromHex(0x222222, 220));
        canvas.setLineWidth(0.6);
        canvas.beginPath();
        canvas.moveTo(-6.0f, 47.0f);
        canvas.lineTo(76.0f, 12.0f);
        canvas.stroke();
        canvas.restore();

        uint64_t hash = 1469598103934665603ull;
        for (int i = 0; i < 71 * 53; ++i) {
            hash ^= canvas.pixels()[i];
            hash *= 1099511628211ull;
        }
        if (hash != expected[frame]) {
            std::cerr << name << " frame=" << frame << " hash=" << hash << "\n";
        }
        CHECK(name, hash == expected[frame]);
    }
}

void testRenderPerfFrameAggregation() {
    const char* name = "render-perf-frame-aggregation";
    cat::RenderPerf perf;
    perf.reset(3);
    perf.beginFrame();
    perf.add(cat::PerfStage::Rig, 1.0);
    perf.add(cat::PerfStage::Rig, 2.0);
    perf.endFrame();
    perf.beginFrame();
    perf.add(cat::PerfStage::Rig, 4.0);
    perf.endFrame();
    perf.beginFrame();
    perf.add(cat::PerfStage::Rig, 8.0);
    perf.endFrame();
    auto stats = perf.summary(cat::PerfStage::Rig);
    CHECK(name, stats.calls == 4);
    CHECK(name, stats.avgMs == 3.75);
    CHECK(name, stats.p95Ms == 8.0);
    CHECK(name, stats.maxMs == 8.0);
}

void testDisplaySettingsRefreshWithoutMonitorChange() {
    const char* name = "display-settings-refresh-without-monitor-change";
    AppFixture f;
    f.app.autoPauseFullscreen = false;
    g_fakeDisplay = true;
    f.app.updateMonitorFor(POINT{100, 100});
    CHECK(name, f.app.dpiScale == 2.0);
    CHECK(name, f.app.monHz == 120);

    g_displayHz = 144;
    f.app.checkFullscreen();
    CHECK(name, f.app.monHz == 144);

    g_displayRect = RECT{0, 0, 2560, 1440};
    f.app.checkFullscreen();
    CHECK(name, f.app.monRect.right == 2560);
    CHECK(name, f.app.viewW == 1280.0);
    CHECK(name, f.app.viewH == 720.0);

    g_displayDpi = 144;
    f.app.checkFullscreen();
    CHECK(name, f.app.dpiScale == 1.5);
    CHECK(name, f.app.viewW == 2560.0 / 1.5);
    CHECK(name, f.app.viewH == 1440.0 / 1.5);

    uint32_t* bitsBefore = f.app.catWin.bits();
    f.app.checkFullscreen();
    CHECK(name, f.app.catWin.bits() == bitsBefore); // 设置未变时不重建 DIB。
    g_fakeDisplay = false;
}

void testDisplaySwitchAndMonitorInfoFailure() {
    const char* name = "display-switch-and-monitor-info-failure";
    AppFixture f;
    g_fakeDisplay = true;
    g_monitorOverride = reinterpret_cast<HMONITOR>(101);
    f.app.updateMonitorFor(POINT{100, 100});
    int firstWidth = f.app.catWin.width();
    CHECK(name, firstWidth == 480);

    g_monitorOverride = reinterpret_cast<HMONITOR>(202);
    g_displayRect = RECT{-2560, 0, 0, 1440};
    g_displayDpi = 120;
    g_displayHz = 144;
    f.app.updateMonitorFor(POINT{100, 100});
    CHECK(name, f.app.curMon == reinterpret_cast<HMONITOR>(202));
    CHECK(name, f.app.monRect.left == -2560);
    CHECK(name, f.app.viewW == 2048.0);
    CHECK(name, f.app.viewH == 1152.0);
    CHECK(name, f.app.dpiScale == 1.25);
    CHECK(name, f.app.monHz == 144);
    CHECK(name, f.app.catWin.width() == 300);
    CHECK(name, f.app.catWin.height() == 300);

    g_failMonitorInfo = true;
    f.app.updateMonitorFor(POINT{100, 100}, true);
    CHECK(name, f.app.monRect.right == GetSystemMetrics(SM_CXSCREEN));
    CHECK(name, f.app.monRect.bottom == GetSystemMetrics(SM_CYSCREEN));
    CHECK(name, f.app.monHz == 60);
    CHECK(name, f.app.dpiScale == 1.25);

    g_failMonitorInfo = false;
    f.app.updateMonitorFor(POINT{100, 100}, true);
    CHECK(name, f.app.monRect.left == -2560);
    CHECK(name, f.app.monHz == 144);
    g_fakeDisplay = false;
}

void testSelfTestNeverTouchesSystemCursor() {
    const char* name = "self-test-never-touches-system-cursor";
    AppFixture f;
    f.app.selfTest = true;
    f.app.cursorFaulted = true;

    CHECK(name, f.app.applyCursor(false));
    CHECK(name, g_setCalls == 0);
    CHECK(name, g_restoreCalls == 0);
    CHECK(name, g_postCalls == 0);
}

void testNativeStylePropagatesRestoreFailure() {
    const char* name = "native-style-propagates-restore-failure";
    AppFixture f;
    f.app.cursorStyle = cat::CursorStyle::SystemNative;
    g_restoreResult = FALSE;

    bool ok = f.app.applyCursor(false);
    CHECK(name, !ok);
    CHECK(name, g_restoreCalls == 1);
    CHECK(name, eventIsSignaled(f.app));
}

void testMoodVariablesStayInRange() {
    const char* name = "mood-variables-range";
    cat::MoodEngine m;
    cat::MoodInputs busy;
    busy.cursorSpeedDipPerSec = 4000.0;
    busy.catDistDip = 10.0;
    busy.localHour = 14; // 白天全速用：精力该涨到接近满值（夜里另有 -0.006/s 的衰减）
    for (int i = 0; i < 600; ++i) m.tick(busy, 1.0);
    CHECK(name, m.state().energy <= 1.0 && m.state().energy >= 0.0);
    CHECK(name, m.state().sleepiness <= 1.0 && m.state().sleepiness >= 0.0);
    CHECK(name, m.state().curiosity <= 1.0 && m.state().curiosity >= 0.0);
    CHECK(name, m.state().affection <= 1.0 && m.state().affection >= 0.0);
    CHECK(name, m.state().energy > 0.9);

    cat::MoodInputs idle;
    idle.idleSeconds = 3600.0;
    idle.inputIdleSeconds = 3600.0; // 键盘也没动 = 人真的走了
    idle.localHour = 3;
    for (int i = 0; i < 600; ++i) m.tick(idle, 1.0);
    CHECK(name, m.state().sleepiness <= 1.0 && m.state().sleepiness > 0.9);
    // 久睡不再把体力耗到 0：留 0.30 保底，醒来才有劲（睡觉闸门仍靠 energy < 0.35）。
    CHECK(name, m.state().energy >= 0.29 && m.state().energy <= 0.31);
}

void testMoodPresetInitialEnergy() {
    const char* name = "mood-preset-initial-energy";
    cat::MoodEngine lazy, normal, lively;
    lazy.setPreset(cat::MoodPreset::Lazy);
    normal.setPreset(cat::MoodPreset::Normal);
    lively.setPreset(cat::MoodPreset::Lively);
    CHECK(name, lazy.state().energy == 0.35);
    CHECK(name, normal.state().energy == 0.60);
    CHECK(name, lively.state().energy == 0.80);
}

void testMoodNapNeedsSleepinessNotTiredness() {
    const char* name = "mood-nap-needs-sleepiness";
    // 精神好但还不困 → 不趴下
    cat::MoodEngine m;
    cat::MoodEngine::forceStateForTest(m, 0.90, 0.50, 0.5, 0.5);
    uint32_t rng = 12345;
    for (int i = 0; i < 200; ++i) {
        CHECK(name, m.decide(1000.0 + i * 30.0, rng) != cat::ClipId::LieDown);
    }
    // 精力还很足但确实困了 → 该趴就趴（精力不再当睡觉闸门）
    cat::MoodEngine alert;
    cat::MoodEngine::forceStateForTest(alert, 0.90, 0.95, 0.5, 0.5);
    CHECK(name, alert.decide(500.0, rng) == cat::ClipId::LieDown);
}

void testMoodSleepsWhenTiredAndDrained() {
    const char* name = "mood-sleep-when-tired";
    cat::MoodEngine m;
    cat::MoodEngine::forceStateForTest(m, 0.10, 0.95, 0.5, 0.5);
    uint32_t rng = 1;
    CHECK(name, m.decide(500.0, rng) == cat::ClipId::LieDown);
}

void testMoodCooldownBlocksRepeat() {
    const char* name = "mood-cooldown-blocks-repeat";
    cat::MoodEngine m;
    cat::MoodEngine::forceStateForTest(m, 0.9, 0.1, 1.0, 0.5);
    uint32_t rng = 7;
    const cat::ClipId first = m.decide(100.0, rng);
    CHECK(name, first != cat::ClipId::Count);
    int actions = 0;
    for (int i = 0; i < 10; ++i) {
        if (m.decide(100.5 + i * 0.2, rng) != cat::ClipId::Count) ++actions;
    }
    CHECK(name, actions == 0); // 6s 全局间隔内不再出动作
}

void testMoodPresetActionGap() {
    const char* name = "mood-preset-action-gap";
    cat::MoodEngine lazy, lively;
    lazy.setPreset(cat::MoodPreset::Lazy);
    lively.setPreset(cat::MoodPreset::Lively);
    CHECK(name, lively.minActionGapSeconds() < lazy.minActionGapSeconds());
    CHECK(name, lively.minActionGapSeconds() > 0.0);
}

void testMoodHourActivityFeedback() {
    const char* name = "mood-hour-activity-feedback";
    cat::MoodEngine quiet, busy;
    cat::MoodInputs q;
    q.localHour = 14;
    q.hourActivity = 0.0;
    q.idleSeconds = 30.0;
    cat::MoodInputs b = q;
    b.hourActivity = 1.0;
    for (int i = 0; i < 60; ++i) {
        quiet.tick(q, 1.0);
        busy.tick(b, 1.0);
    }
    CHECK(name, busy.state().energy > quiet.state().energy);

    cat::MoodEngine away;
    cat::MoodInputs a = q;
    a.idleEwmaSeconds = 60.0;
    a.idleSeconds = 600.0; // 远超典型闲置 3 倍 → 判定离开
    a.inputIdleSeconds = 600.0;
    away.tick(a, 1.0);
    CHECK(name, away.state().curiosity < cat::MoodEngine{}.state().curiosity);

    // 安静时段（这个小时你从不在）比忙碌时段更容易困。
    cat::MoodEngine sleepQuiet, sleepBusy;
    for (int i = 0; i < 60; ++i) {
        sleepQuiet.tick(q, 1.0);
        sleepBusy.tick(b, 1.0);
    }
    CHECK(name, sleepQuiet.state().sleepiness > sleepBusy.state().sleepiness);
}

void testMoodSpeedSmoothing() {
    const char* name = "mood-speed-smoothing";
    cat::MoodSpeedSmoother fresh;
    CHECK(name, fresh.push(3000.0) == 1200.0); // 启动时无历史，按当前值钳制
    cat::MoodSpeedSmoother s;
    double v = 0.0;
    // 稳态 100 DIP/s 后一次 5000 DIP/s 的甩手：钳到 1200，也只占窗口的 1/5
    for (int i = 0; i < 10; ++i) v = s.push(100.0);
    CHECK(name, std::fabs(v - 100.0) < 0.5);
    v = s.push(5000.0);
    CHECK(name, v > 100.0 && v < 400.0);
    // 绝对上限：整窗都是尖峰也只有 1200
    for (int i = 0; i < 5; ++i) v = s.push(5000.0);
    CHECK(name, v <= 1200.0);
    // 突然停手：5 秒内还有残余，之后归零（相位抖动不该瞬间断电）
    for (int i = 0; i < 5; ++i) v = s.push(100.0);
    v = s.push(0.0);
    CHECK(name, v > 50.0 && v < 100.0);
    for (int i = 0; i < 5; ++i) v = s.push(0.0);
    CHECK(name, v == 0.0);
}

void testMoodStatsPersistsMoodState() {
    const char* name = "mood-stats-persist-mood";
    cat::MoodStats s;
    s.moodState = cat::MoodState{0.31, 0.77, 0.12, 0.44};
    s.hasMoodState = true;
    const cat::MoodStats r = cat::MoodStats::parse(s.serialize());
    CHECK(name, r.hasMoodState);
    CHECK(name, std::fabs(r.moodState.energy - 0.31) < 0.01);
    CHECK(name, std::fabs(r.moodState.sleepiness - 0.77) < 0.01);
    CHECK(name, std::fabs(r.moodState.curiosity - 0.12) < 0.01);
    CHECK(name, std::fabs(r.moodState.affection - 0.44) < 0.01);

    // 旧版 4 行文件：不报错，也不拿默认值覆盖引擎。
    const cat::MoodStats old = cat::MoodStats::parse("0.1 0.2\n12.0\n300.0\n20261230\n");
    CHECK(name, !old.hasMoodState);
    CHECK(name, old.day == 20261230);

    // 写坏的第五行同样退回「无存档」
    CHECK(name, !cat::MoodStats::parse("0\n0\n0\n0\nnan nan\n").hasMoodState);

    cat::MoodEngine e;
    e.restoreState(cat::MoodState{0.9, 0.1, 0.8, 0.7});
    CHECK(name, std::fabs(e.state().curiosity - 0.8) < 1e-9);
    CHECK(name, std::fabs(e.state().sleepiness - 0.1) < 1e-9);
}

void testMoodStatsRoundTrip() {
    const char* name = "mood-stats-roundtrip";
    cat::MoodStats s;
    s.hour[9] = 0.75;
    s.idleEwmaSeconds = 252.0;
    s.activeSecondsToday = 11280.0;
    s.day = 20261229;
    const cat::MoodStats r = cat::MoodStats::parse(s.serialize());
    CHECK(name, std::fabs(r.hour[9] - 0.75) < 1e-3);
    CHECK(name, std::fabs(r.idleEwmaSeconds - 252.0) < 1e-6);
    CHECK(name, std::fabs(r.activeSecondsToday - 11280.0) < 1e-6);
    CHECK(name, r.day == 20261229);
}

void testMoodStatsCorruptInputIsSilent() {
    const char* name = "mood-stats-corrupt-tolerated";
    const cat::MoodStats r = cat::MoodStats::parse("garbage\n\nnan nan\n");
    CHECK(name, r.hour[0] == 0.0);
    CHECK(name, r.idleEwmaSeconds == 0.0);
    CHECK(name, r.activeSecondsToday == 0.0);
    // 手改/写坏成天文数字也不能让整型格式化溢出。
    const cat::MoodStats huge = cat::MoodStats::parse("0.5\n1e308\n1e308\n1e308\n");
    CHECK(name, huge.idleEwmaSeconds <= 86400.0);
    CHECK(name, huge.activeSecondsToday <= 86400.0);
    CHECK(name, huge.day <= 99999999);
    CHECK(name, !cat::formatDurationZh(huge.activeSecondsToday).empty());
}

void testMoodStatsCountsRealActiveSeconds() {
    const char* name = "mood-stats-real-active-seconds";
    cat::MoodStats s;
    s.addMinute(14, 0.6, 30.0, 20261230);
    CHECK(name, std::fabs(s.activeSecondsToday - 30.0) < 1e-6); // 不是固定加 60 秒
    CHECK(name, std::fabs(s.hour[14] - 0.09) < 1e-6);          // 整分钟平均值进 EWMA
    s.addMinute(14, 0.0, 0.0, 20261230);
    CHECK(name, std::fabs(s.activeSecondsToday - 30.0) < 1e-6); // 空转的分钟不再计入
}

void testMoodStatsDayRollsOverImmediately() {
    const char* name = "mood-stats-rollover";
    cat::MoodStats s;
    s.addMinute(23, 0.5, 60.0, 20261229);
    CHECK(name, s.activeSecondsToday > 59.0);
    s.rollover(20261230); // 午夜刚过，不用等下一分钟采样
    CHECK(name, s.activeSecondsToday == 0.0);
    CHECK(name, s.day == 20261230);
    s.rollover(20261230); // 同一天不得重复清零
    CHECK(name, s.day == 20261230);
}

void testMoodAffectionNotPinnedAtFull() {
    const char* name = "mood-affection-not-pinned";
    cat::MoodInputs active;
    active.cursorSpeedDipPerSec = 500.0;
    active.idleSeconds = 0.0;
    active.catDistDip = 40.0;
    cat::MoodInputs still = active;
    still.cursorSpeedDipPerSec = 0.0;
    still.idleSeconds = 2.0;

    // 一直在玩 → 涨到满
    cat::MoodEngine play;
    for (int i = 0; i < 90; ++i) play.tick(active, 1.0);
    CHECK(name, play.state().affection > 0.95);

    // 间歇使用（动 1 秒、停 9 秒）→ 必须掉下来，不能像以前被钉在 100%
    cat::MoodEngine mix;
    for (int i = 0; i < 120; ++i) {
        mix.tick(active, 1.0);
        for (int k = 0; k < 9; ++k) mix.tick(still, 1.0);
    }
    CHECK(name, mix.state().affection < 0.6);

    // 人走开（久不动 + 远离）→ 掉到底
    cat::MoodEngine awayE;
    cat::MoodEngine::forceStateForTest(awayE, 0.5, 0.5, 0.5, 1.0);
    cat::MoodInputs gone = still;
    gone.idleSeconds = 600.0;
    gone.inputIdleSeconds = 600.0;
    gone.catDistDip = 1e9;
    gone.idleEwmaSeconds = 30.0;
    for (int i = 0; i < 200; ++i) awayE.tick(gone, 1.0);
    CHECK(name, awayE.state().affection < 0.05);
}

void testMoodStaysAliveDuringIntermittentUse() {
    const char* name = "mood-alive-during-use";
    // 典型的办公节奏：动 3 秒、停 7 秒，连续 10 分钟。旧参数（阈值 60、涨 0.012/跌 0.008、
    // 好奇要求 >200）在这条曲线下会把精力和好奇压成 0，翻滚/追尾权重全归零。
    cat::MoodEngine e;
    cat::MoodInputs moving;
    moving.cursorSpeedDipPerSec = 150.0;
    moving.catDistDip = 60.0;
    moving.idleSeconds = 0.0;
    moving.localHour = 14;
    cat::MoodInputs typing = moving; // 手停但人还在（键盘活动），不算离开
    typing.cursorSpeedDipPerSec = 0.0;
    typing.idleSeconds = 0.5;
    typing.inputIdleSeconds = 0.5;
    for (int i = 0; i < 60; ++i) {
        for (int k = 0; k < 3; ++k) e.tick(moving, 1.0);
        for (int k = 0; k < 7; ++k) e.tick(typing, 1.0);
    }
    CHECK(name, e.state().energy > 0.6);
    CHECK(name, e.state().curiosity > 0.3);
    // 反过来：真的走开，10 分钟内必须掉到睡觉闸门以下
    cat::MoodInputs gone = typing;
    gone.idleSeconds = 600.0;
    gone.inputIdleSeconds = 600.0;
    gone.catDistDip = 1e9;
    for (int i = 0; i < 600; ++i) e.tick(gone, 1.0);
    CHECK(name, e.state().energy <= 0.31);
    CHECK(name, e.state().sleepiness > 0.8);
}

void testMoodIdleEwmaTracksRealPauses() {
    const char* name = "mood-idle-ewma-sample";
    cat::MoodStats s;
    // 常态：停 4 秒就动
    for (int i = 0; i < 20; ++i) s.sampleIdle(4.0);
    CHECK(name, std::fabs(s.idleEwmaSeconds - 4.0) < 0.2);
    // 一次很长的离开不能把「平均闲置」拉到几分钟
    s.sampleIdle(7200.0);
    CHECK(name, std::fabs(s.idleEwmaSeconds - 4.0) < 0.2);
    // 一次正常的较长停顿会把它抬起来，但不会失控
    s.sampleIdle(60.0);
    CHECK(name, s.idleEwmaSeconds > 8.0 && s.idleEwmaSeconds < 40.0);
    // 0.3 秒的抖动不算一次打盹
    const double before = s.idleEwmaSeconds;
    s.sampleIdle(0.3);
    CHECK(name, s.idleEwmaSeconds == before);
}

void testMoodSleepKeepsSomeEnergy() {
    const char* name = "mood-sleep-keeps-energy";
    cat::MoodEngine e;
    cat::MoodEngine::forceStateForTest(e, 0.0, 1.0, 0.5, 0.5);
    cat::MoodInputs in;
    in.cursorSpeedDipPerSec = 0.0;
    in.idleSeconds = 600.0; // 人已经走了十分钟
    in.inputIdleSeconds = 600.0;
    in.localHour = 3;
    for (int i = 0; i < 300; ++i) e.tick(in, 1.0);
    // 挂一夜也不会把体力耗成 0（否则醒来头半分钟抽不到动作）
    CHECK(name, e.state().energy >= 0.29 && e.state().energy <= 0.31);
    // 人不在时仍然强制趴下睡：闸门只看困倦，这里困倦本来就满了
    uint32_t rng = 0x12345678u;
    CHECK(name, e.decide(1000.0, rng) == cat::ClipId::LieDown);
}

void testMoodDeskWorkSettlesBelowMax() {
    const char* name = "mood-desk-settles-below-max";
    // 动 3 秒、停 7 秒的办公节奏跑半小时：精力、好奇都应停在中高区间，不能钉在 1.0。
    // 钉住时 minActionGap 缩到 6 秒，89 分钟换了 371 次姿势，看着一直在抖。
    cat::MoodEngine e;
    cat::MoodInputs moving;
    moving.cursorSpeedDipPerSec = 150.0;
    moving.catDistDip = 60.0;
    moving.idleEwmaSeconds = 20.0;
    moving.localHour = 15;
    cat::MoodInputs still = moving;
    still.cursorSpeedDipPerSec = 0.0;
    still.idleSeconds = 7.0;
    still.inputIdleSeconds = 7.0;
    for (int i = 0; i < 30; ++i) {
        for (int k = 0; k < 3; ++k) e.tick(moving, 1.0);
        for (int k = 0; k < 7; ++k) e.tick(still, 1.0);
    }
    CHECK(name, e.state().energy > 0.5);
    CHECK(name, e.state().energy < 0.95);
    CHECK(name, e.state().curiosity < 0.95);
    CHECK(name, e.minActionGapSeconds() >= 7.0); // 不再 6 秒一个动作
}

void testMoodAwayNeedsRealInputPause() {
    const char* name = "mood-away-needs-input-pause";
    // 打字 5 分钟：鼠标没动（idle 300 秒），但键盘一直在，不算走开 → 困得慢。
    cat::MoodEngine typingE;
    cat::MoodEngine::forceStateForTest(typingE, 0.80, 0.50, 0.5, 0.5);
    cat::MoodInputs typing;
    typing.idleSeconds = 300.0;
    typing.inputIdleSeconds = 0.5;
    typing.idleEwmaSeconds = 3.0; // 平均停顿只有几秒，3× 远小于 180 秒
    for (int i = 0; i < 10; ++i) typingE.tick(typing, 1.0);
    // 同样困，但键盘鼠标都停了 5 分钟 → 直接趴下。
    cat::MoodEngine goneE;
    cat::MoodEngine::forceStateForTest(goneE, 0.80, 0.50, 0.5, 0.5);
    cat::MoodInputs gone = typing;
    gone.inputIdleSeconds = 300.0;
    for (int i = 0; i < 10; ++i) goneE.tick(gone, 1.0);
    CHECK(name, goneE.state().sleepiness > typingE.state().sleepiness + 0.25);
}

void testMoodAwayWindsDownWithinAMinute() {
    const char* name = "mood-away-winds-down";
    // 判定离开（键鼠停 3 分钟以上）后二十来秒就困到闸门，而不是按时间慢慢玩几分钟。
    cat::MoodEngine e;
    cat::MoodInputs gone;
    gone.idleSeconds = 300.0;
    gone.inputIdleSeconds = 300.0;
    gone.idleEwmaSeconds = 3.0;
    gone.localHour = 15;
    for (int i = 0; i < 45; ++i) e.tick(gone, 1.0);
    CHECK(name, e.state().sleepiness > 0.8);
    uint32_t rng = 3;
    CHECK(name, e.decide(500.0, rng) == cat::ClipId::LieDown);

    // 空桌待很久也不会把精力抽到 0（回来时能立刻有劲）。
    for (int i = 0; i < 300; ++i) e.tick(gone, 1.0);
    CHECK(name, e.state().energy >= 0.29 && e.state().energy <= 0.31);
}

void testMoodStatsNewDayResetsToday() {
    const char* name = "mood-stats-day-reset";
    cat::MoodStats s;
    s.day = 20261228;
    s.activeSecondsToday = 999.0;
    s.addMinute(10, 0.5, 60.0, 20261229);
    CHECK(name, s.activeSecondsToday < 999.0);
    CHECK(name, s.day == 20261229);
}

void testMoodStatsEwmaBounds() {
    const char* name = "mood-stats-ewma-bounds";
    cat::MoodStats s;
    for (int i = 0; i < 200; ++i) s.addMinute(14, 1.0, 60.0, 20261229);
    CHECK(name, s.hour[14] <= 1.0 && s.hour[14] > 0.9);
    for (int i = 0; i < 400; ++i) s.addMinute(14, 0.0, 0.0, 20261229);
    CHECK(name, s.hour[14] >= 0.0 && s.hour[14] < 0.1);
}

void testMoodDurationFormatting() {
    const char* name = "mood-menu-summary-text";
    CHECK(name, cat::formatDurationZh(252.0) == L"4 分 12 秒");
    CHECK(name, cat::formatDurationZh(11280.0) == L"3 小时 08 分");
    CHECK(name, cat::formatDurationZh(42.0) == L"42 秒");
}

void testIdleYarnSweep() {
    const char* name = "idle-yarn-sweep";
    // 从中间出发，1/8 周期到最右，3/8 到最左，整周期回中间（拨两个来回）
    CHECK(name, std::fabs(cat::idleYarnSweep(0.0)) < 1e-9);
    CHECK(name, std::fabs(cat::idleYarnSweep(cat::kIdleYarnMs / 8.0) - 1.0) < 1e-6);
    CHECK(name, std::fabs(cat::idleYarnSweep(cat::kIdleYarnMs / 4.0)) < 1e-6);
    CHECK(name, std::fabs(cat::idleYarnSweep(cat::kIdleYarnMs * 0.375) + 1.0) < 1e-6);
    CHECK(name, std::fabs(cat::idleYarnSweep(cat::kIdleYarnMs)) < 1e-6);
    bool bounded = true;
    for (int i = 0; i <= 200; ++i) {
        const double v = cat::idleYarnSweep(cat::kIdleYarnMs * i / 200.0);
        if (v < -1.0 || v > 1.0) bounded = false;
    }
    CHECK(name, bounded);
}

void testControllerYarnGripFollowsBall() {
    const char* name = "idle-yarn-grip-follows-ball";
    cat::CatController c(600.0, 500.0, 1.0);
    double t = 0.0;
    c.pointerMove(600.0, 500.0, 0.0);
    cat::CatController::FrameOut out;
    for (int i = 0; i < 90; ++i) { t += 16.0; out = c.update(0.016, t); }
    c.grab(25.0, 8.0); // 复用拖动的磁性吸附：抓球动画
    c.setYarnAim(true, 600.0 - 45.0, 500.0 + 20.0);
    for (int i = 0; i < 90; ++i) { t += 16.0; out = c.update(0.016, t); }
    const auto leftGrip = out.grip;
    CHECK(name, leftGrip.valid && leftGrip.g > 0.5);
    c.setYarnAim(true, 600.0 + 45.0, 500.0 + 20.0);
    for (int i = 0; i < 90; ++i) { t += 16.0; out = c.update(0.016, t); }
    // 爪子跟着球走，不是跟着指针
    CHECK(name, out.grip.valid && out.grip.x > leftGrip.x + 10.0);
}

void testControllerRejectsIdleActionWhileBusy() {
    const char* name = "idle-action-requires-idle-clip";
    cat::CatController ctrl;
    CHECK(name, !ctrl.requestIdleAction(cat::ClipId::Count, 0.22));
    CHECK(name, ctrl.requestIdleAction(cat::ClipId::GroomPaw, 0.22));
    // 一次性动作播放中不得被打断
    CHECK(name, !ctrl.requestIdleAction(cat::ClipId::HeadShake, 0.22));
}

void testControllerMeowRequestDoesNotFreeze() {
    const char* name = "idle-meow-does-not-freeze";
    // Meow 没有推进 pA_.t 的分支，被当 clip 切进去会让猫永久定住，
    // 之后每个待机动作（包括趴下睡觉）都被拒。
    cat::CatController c;
    CHECK(name, c.requestIdleAction(cat::ClipId::Meow, 0.22));
    double t = 0.0;
    bool accepted = false;
    for (int i = 0; i < 200 && !accepted; ++i) {
        t += 16.0;
        accepted = c.requestIdleAction(cat::ClipId::Sit, 0.22);
        c.update(0.016, t);
    }
    CHECK(name, accepted); // 卡在 Meow 时会一直 false
}

void testMoodOwnActionsAddSleepiness() {
    const char* name = "mood-own-actions-add-sleepiness";
    cat::MoodInputs active;
    active.cursorSpeedDipPerSec = 200.0; // 鼠标在动：只靠时间累积，涨得很慢
    active.localHour = 14;
    cat::MoodEngine busyCat, idleCat;
    for (int i = 0; i < 60; ++i) {
        busyCat.tick(active, 1.0);
        busyCat.onOwnAction();
        idleCat.tick(active, 1.0);
    }
    CHECK(name, busyCat.state().sleepiness > 0.5);  // 60 个动作 ×0.01 → 早就困透了
    CHECK(name, idleCat.state().sleepiness < 0.3);  // 只有自然累积（起始 0.2），涨得慢得多
}

void testControllerIdlePurrPlaysFull() {
    const char* name = "idle-purr360-plays-full";
    // 待机触发的呼噜没有 pendingTrick_ 帮忙初始化旋转中心，会落回 (0,0)，
    // 0.14 秒后判定「玩家走远」把自己掐掉。
    cat::CatController c(600.0, 500.0, 1.0);
    double t = 0.0;
    // 时间戳给得很早：指针已经停了 5 秒（猫还停在 Idle，不会自己走开或坐下）
    c.pointerMove(600.0, 500.0, -5000.0);
    for (int i = 0; i < 10; ++i) { t += 16.0; c.update(0.016, t); }
    CHECK(name, c.requestIdleAction(cat::ClipId::Purr360, 0.22));
    // 待机的常态：玩家把光标挪到别处继续干活
    c.pointerMove(1200.0, 300.0, t);
    for (int i = 0; i < 20; ++i) { t += 16.0; c.update(0.016, t); }
    CHECK(name, std::strcmp(c.update(0.016, t).state, "purr360") == 0); // 0.32 秒后还在转
}

void testMoodRejectDoesNotBurnCooldown() {
    const char* name = "mood-reject-does-not-burn-cooldown";
    cat::MoodEngine m;
    cat::MoodEngine::forceStateForTest(m, 0.9, 0.1, 0.8, 0.5);
    uint32_t rng = 7;
    const cat::ClipId picked = m.decide(100.0, rng);
    CHECK(name, picked != cat::ClipId::Count);
    CHECK(name, !m.inCooldown(picked, 100.0)); // 控制器可能拒掉它 → 不许烧冷却
    m.commitAction(picked, 100.0);
    CHECK(name, m.inCooldown(picked, 101.0));
}

void testMoodSleepRestoresEnergy() {
    const char* name = "mood-sleep-restores-energy";
    cat::MoodEngine e;
    cat::MoodEngine::forceStateForTest(e, 0.10, 0.50, 0.5, 0.5);
    cat::MoodInputs in;
    in.idleSeconds = 120.0;
    in.inputIdleSeconds = 5.0; // 只看睡觉回血，别撞上「停手 30 秒」的 0.30 保底
    in.catAsleep = true;
    in.localHour = 14;
    for (int i = 0; i < 60; ++i) e.tick(in, 1.0);
    CHECK(name, e.state().energy > 0.7); // 睡一觉起来才有劲，不是永远靠鼠标速度续命
}

void testMoodIdleGapVaries() {
    const char* name = "mood-idle-gap-varies";
    // 到点不一定动：6 秒固定间隔变成 6–15.6 秒随机，猫才有发呆的时候。
    cat::MoodEngine a, b;
    cat::MoodEngine::forceStateForTest(a, 1.0, 0.1, 0.5, 0.5);
    cat::MoodEngine::forceStateForTest(b, 1.0, 0.1, 0.5, 0.5);
    uint32_t r1 = 1, r2 = 99;
    int acted1 = 0, acted2 = 0;
    for (int i = 1; i <= 60; ++i) {
        if (a.decide(100.0 + i, r1) != cat::ClipId::Count) ++acted1;
        if (b.decide(100.0 + i, r2) != cat::ClipId::Count) ++acted2;
    }
    CHECK(name, acted1 >= 3 && acted1 <= 8); // 固定间隔会正好 10 次
    CHECK(name, acted2 >= 3 && acted2 <= 8);
}

void testPrefsRoundTripKeepsMoodPreset() {
    const char* name = "prefs-mood-preset-line";
    PrefsFileBackup backup;
    {
        AppFixture f;
        f.app.moodPreset = 3;
        f.app.cursorDistDip = 96;
        CHECK(name, f.app.savePrefs());
        auto loaded = std::make_unique<App>();
        loaded->loadPrefs();
        CHECK(name, loaded->moodPreset == 3);
        CHECK(name, loaded->cursorDistDip == 96);
    }
    {
        std::ofstream out(backup.path, std::ios::trunc);
        out << "orange\n55\n";
        out.close();
        auto legacy = std::make_unique<App>();
        legacy->loadPrefs();
        CHECK(name, legacy->moodPreset == 2); // 旧文件缺少该行 → 普通档
        CHECK(name, legacy->cursorDistDip == 0); // 旧文件缺少该行 → 默认距离
    }
}

void testIdleActionRejectedWhileWalking() {
    const char* name = "idle-action-rejected-while-walking";
    cat::CatController c(500.0, 400.0, 0.78, false);
    c.setBounds(2560.0, 1440.0);
    double t = 5000.0;
    for (int i = 0; i < 20; ++i) { t += 16.0; c.update(0.016, t); }
    bool sawWalk = false;
    for (int i = 1; i <= 40; ++i) {
        t += 16.0;
        c.pointerMove(500.0 + i * 6.0, 400.0, t);
        if (std::strcmp(c.update(0.016, t).state, "walk") == 0) sawWalk = true;
    }
    CHECK(name, sawWalk); // 前提：猫确实在走路，否则断言没有意义
    CHECK(name, !c.requestIdleAction(cat::ClipId::GroomPaw, 0.22));
}

void testCursorGapPushesCatAway() {
    const char* name = "cursor-gap-pushes-cat-away";
    cat::CatController plain(500.0, 400.0, 0.78, false);
    cat::CatController gapped(500.0, 400.0, 0.78, false);
    plain.setBounds(2560.0, 1440.0);
    gapped.setBounds(2560.0, 1440.0);
    gapped.setCursorGapDip(120.0);
    double t = 6000.0;
    double plainX = 0.0, plainY = 0.0;
    double gappedX = 0.0, gappedY = 0.0;
    for (int i = 0; i < 120; ++i) {
        t += 16.0;
        plain.pointerMove(800.0, 500.0, t);
        gapped.pointerMove(800.0, 500.0, t);
        auto a = plain.update(0.016, t);
        auto b = gapped.update(0.016, t);
        plainX = a.x; plainY = a.y;
        gappedX = b.x; gappedY = b.y;
    }
    // 大号系统指针：字形向右下铺开，所以猫改到指针的右上方让位。
    CHECK(name, gappedX > plainX + 40.0);
    CHECK(name, gappedY < plainY - 40.0);
}

void testCursorDistanceSettingPushesCatAway() {
    const char* name = "cursor-distance-setting";
    cat::CatController nearC(500.0, 400.0, 0.78, false);
    cat::CatController farC(500.0, 400.0, 0.78, false);
    nearC.setBounds(2560.0, 1440.0);
    farC.setBounds(2560.0, 1440.0);
    farC.setCursorDistanceDip(120.0);
    double t = 6000.0;
    double nearD = 0.0;
    double farD = 0.0;
    for (int i = 0; i < 200; ++i) {
        t += 16.0;
        nearC.pointerMove(800.0, 500.0, t);
        farC.pointerMove(800.0, 500.0, t);
        auto a = nearC.update(0.016, t);
        auto b = farC.update(0.016, t);
        nearD = std::hypot(a.x - 800.0, a.y - 500.0);
        farD = std::hypot(b.x - 800.0, b.y - 500.0);
    }
    CHECK(name, farD > nearD + 30.0);
    // 关掉设置要能回到原样
    farC.setCursorDistanceDip(0.0);
    for (int i = 0; i < 200; ++i) {
        t += 16.0;
        farC.pointerMove(800.0, 500.0, t);
        auto b = farC.update(0.016, t);
        farD = std::hypot(b.x - 800.0, b.y - 500.0);
    }
    CHECK(name, std::fabs(farD - nearD) < 20.0);
}

} // namespace

int main() {
    // 首次解析 shcore 时安装 DPI 替身；之后该替身会转发到真实实现。
    testLaserCursorBendOnlyUpdatesHighFrequencySlots();
    testWandBendCoalescesCursorSwaps();
    testSleepRefreshRateSelection();
    testCanvasBoundsAndClipPixels();
    testRenderPerfFrameAggregation();
    testDisplaySettingsRefreshWithoutMonitorChange();
    testDisplaySwitchAndMonitorInfoFailure();
    testPrefsSaveLoadAndLegacyFormat();
    testPrefsFailureKeepsOriginalAndWarns();
    testPrefsWriteFailureKeepsOriginalAndWarns();
    testPrefsReplaceFailureKeepsOriginalAndWarns();
    testPartialFailureRestoresAndLatches();
    testRestoreFailureKeepsGuardEventAndWarns();
    testPauseRestoreFailureWarnsAndKeepsGuardEvent();
    testManualResumeRetriesAfterRecoveredFailure();
    testNativeMenuUsesSameFailurePath();
    testManualResumeRetriesFailedRestoreWhileEventRemains();
    testFailedExitRestoreWarnsOnlyWithoutGuard();
    testTrayRegistrationRetriesTransientFailure();
    testTrayFailureRestoresAndCloses();
    testTaskbarRestartFailureUsesSameExitPath();
    testGuardDeathIsHandledByUiTimer();
    testGuardExitFailureDoesNotRenewWarning();
    testAliveOrClosingGuardDoesNotDestroyWindow();
    testResumeHookFailureStaysPausedWithRetry();
    testSelfTestWindowFailureLogsFailure();
    testSelfTestFullscreenWindowFailureIsNotSuccess();
    testFirstPresentFailureDoesNotTakeOverCursor();
    testRuntimePresentFailureRestoresAndPauses();
    testResumePresentFailureDoesNotReapplyCursor();
    testSelfTestNeverTouchesSystemCursor();
    testNativeStylePropagatesRestoreFailure();
    testMoodVariablesStayInRange();
    testMoodPresetInitialEnergy();
    testMoodNapNeedsSleepinessNotTiredness();
    testMoodSleepsWhenTiredAndDrained();
    testMoodCooldownBlocksRepeat();
    testMoodPresetActionGap();
    testMoodHourActivityFeedback();
    testMoodSpeedSmoothing();
    testMoodStatsPersistsMoodState();
    testMoodStatsRoundTrip();
    testMoodStatsCorruptInputIsSilent();
    testMoodStatsCountsRealActiveSeconds();
    testMoodStatsDayRollsOverImmediately();
    testMoodSleepKeepsSomeEnergy();
    testMoodDeskWorkSettlesBelowMax();
    testMoodAwayNeedsRealInputPause();
    testMoodAwayWindsDownWithinAMinute();
    testMoodStaysAliveDuringIntermittentUse();
    testMoodIdleEwmaTracksRealPauses();
    testMoodAffectionNotPinnedAtFull();
    testMoodStatsNewDayResetsToday();
    testMoodStatsEwmaBounds();
    testMoodDurationFormatting();
    testIdleYarnSweep();
    testControllerYarnGripFollowsBall();
    testControllerRejectsIdleActionWhileBusy();
    testControllerMeowRequestDoesNotFreeze();
    testMoodOwnActionsAddSleepiness();
    testControllerIdlePurrPlaysFull();
    testMoodRejectDoesNotBurnCooldown();
    testMoodSleepRestoresEnergy();
    testMoodIdleGapVaries();
    testIdleActionRejectedWhileWalking();
    testCursorGapPushesCatAway();
    testCursorDistanceSettingPushesCatAway();
    testPrefsRoundTripKeepsMoodPreset();
    if (g_failures) {
        std::cerr << g_failures << " assertion(s) failed\n";
        return 1;
    }
    std::cout << "cursor safety tests: all passed\n";
    return 0;
}
