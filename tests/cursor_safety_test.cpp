#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shellapi.h>

#include <iostream>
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

BOOL WINAPI CatTestDestroyWindow(HWND hwnd) {
    (void)hwnd;
    ++g_destroyWindowCalls;
    return TRUE;
}

#define Shell_NotifyIconW CatTestShellNotifyIconW
#define Sleep CatTestSleep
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
#undef Sleep
#undef Shell_NotifyIconW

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

void testPartialFailureRestoresAndLatches() {
    const char* name = "partial-failure-restores-and-latches";
    for (bool hidden : {false, true}) {
        for (int failAt : {0, 6, 13}) {
            AppFixture f;
            f.app.cursorStyle = cat::CursorStyle::CatnipWand;
            g_failSetAt = failAt;

            bool first = f.app.applyCursor(hidden);
            CHECK(name, !first);
            CHECK(name, g_setCalls == failAt + 1); // 失败后不得继续处理其余光标。
            CHECK(name, g_restoreCalls == 1);
            CHECK(name, !eventIsSignaled(f.app));
            CHECK(name, g_postCalls == 1);
            CHECK(name, g_lastPostMessage == WM_APP + 4);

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
    msgWndProc(f.app.msgHwnd, WM_APP + 4, 0, 0);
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

    msgWndProc(f.app.msgHwnd, WM_APP + 4, 0, 0);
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
    msgWndProc(f.app.msgHwnd, WM_APP + 4, 0, 0);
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

    msgWndProc(f.app.msgHwnd, WM_APP + 4, 0, 0);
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
    msgWndProc(f.app.msgHwnd, WM_APP + 4, 0, 0);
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

} // namespace

int main() {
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
    testSelfTestNeverTouchesSystemCursor();
    testNativeStylePropagatesRestoreFailure();
    if (g_failures) {
        std::cerr << g_failures << " assertion(s) failed\n";
        return 1;
    }
    std::cout << "cursor safety tests: all passed\n";
    return 0;
}
