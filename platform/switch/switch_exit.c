/**************************************************************************/
/*  switch_exit.c                                                         */
/**************************************************************************/
/* Switch port: HOME -> "Close software".                                 */
/*                                                                        */
/* Without appletLockExit() Horizon terminates the process the moment the */
/* user closes the game, mid-frame: GPU work in flight, the swapchain     */
/* still attached, audio and render threads running. With deko3d/nvidia   */
/* that can hard-lock the console. So we lock exit at startup: the close  */
/* then arrives as an exit request (appletMainLoop() returns false), the  */
/* engine shuts down normally (GPU idled, device destroyed), and          */
/* switch_exit_finish() unlocks, which lets Horizon close the app.        */
/*                                                                        */
/* Watchdog: if the clean shutdown hangs, the game could never be closed. */
/* After SWITCH_EXIT_TIMEOUT_NS the watchdog pauses every engine thread   */
/* (main included) so nothing new reaches the GPU, gives in-flight work a */
/* moment to drain, and unlocks anyway.                                    */
/**************************************************************************/

#include <stdatomic.h>
#include <stdio.h>
#include <sys/stat.h>
#include <switch.h>

#define SWITCH_EXIT_TIMEOUT_NS (8000000000ULL)

int godot_switch_pause_stray_threads(void); // switch_thread_wrap.c
void godot_switch_exit_trace(const char *p_msg); // switch_thread_wrap.c
void godot_switch_hang_dump_threads(void); // switch_thread_wrap.c
void godot_switch_hang_dump_begin(void); // switch_crash_handler.c
void godot_switch_hang_dump_thread(const char *p_name, Handle p_thread);
void godot_switch_hang_dump_end(void);

static AppletHookCookie exit_hook_cookie;
static atomic_bool exit_locked = false;
static atomic_bool exit_requested = false;
static atomic_bool exit_done = false;
static Thread watchdog_thread;
static Handle main_thread = INVALID_HANDLE;

// Exit-request file (development): a remote tool can't press HOME, so creating
// this file (e.g. over FTP) asks the game to quit like HOME -> Close. Checked
// about once a second from the main loop (switch_exit_file_requested), removed
// when seen; a stale one is removed at the first check. As no system close
// request ends the process then, switch_exit_finish ends it (back to HOME).
#define SWITCH_EXIT_FILE "sdmc:/switch/exit_request"
static atomic_bool exit_by_file = false;
static u64 exit_file_next_tick = 0;

static void _switch_exit_watchdog(void *p_arg) {
	(void)p_arg;
	for (u64 waited = 0; waited < SWITCH_EXIT_TIMEOUT_NS; waited += 100000000ULL) {
		if (atomic_load(&exit_done)) {
			return;
		}
		svcSleepThread(100000000ULL);
	}
	if (atomic_load(&exit_done)) {
		return;
	}
	godot_switch_exit_trace("exit watchdog: clean shutdown took too long, forcing the close");
	godot_switch_hang_dump_begin();
	if (main_thread != INVALID_HANDLE) {
		godot_switch_hang_dump_thread("main", main_thread);
	}
	godot_switch_hang_dump_threads();
	godot_switch_hang_dump_end();
	// Stop everything that could still submit GPU work, then let it drain.
	if (main_thread != INVALID_HANDLE) {
		svcSetThreadActivity(main_thread, ThreadActivity_Paused);
	}
	char msg[96];
	snprintf(msg, sizeof msg, "exit watchdog: paused main + %d engine thread(s)", godot_switch_pause_stray_threads());
	godot_switch_exit_trace(msg);
	svcSleepThread(250000000ULL);
	atomic_store(&exit_done, true);
	appletUnlockExit(); // HOME -> Close: Horizon closes us here.
	if (atomic_load(&exit_by_file)) {
		svcExitProcess(); // No system exit request to finish the close.
	}
	for (;;) {
		svcSleepThread(1000000000ULL);
	}
}

static void _switch_exit_hook(AppletHookType p_hook, void *p_param) {
	(void)p_param;
	if (p_hook != AppletHookType_OnExitRequest || atomic_exchange(&exit_requested, true)) {
		return;
	}
	godot_switch_exit_trace("HOME close requested: shutting down cleanly");
	// Own libnx thread (not pthread): not in the engine's thread list, so the
	// watchdog never pauses itself. Small stack, any core.
	if (R_SUCCEEDED(threadCreate(&watchdog_thread, _switch_exit_watchdog, NULL, NULL, 0x4000, 0x2C, -2))) {
		threadStart(&watchdog_thread);
	}
}

// Call once at startup, in application mode only.
void switch_exit_begin(void) {
	if (R_FAILED(appletLockExit())) {
		return;
	}
	atomic_store(&exit_locked, true);
	main_thread = threadGetCurHandle();
	appletHook(&exit_hook_cookie, _switch_exit_hook, NULL);
}

// Main loop: true once the exit-request file has appeared (then also
// switch_exit_requested()).
bool switch_exit_file_requested(void) {
	if (atomic_load(&exit_by_file)) {
		return true;
	}
	const u64 now = armGetSystemTick();
	const u64 next = exit_file_next_tick;
	if (next != 0 && now < next) {
		return false;
	}
	exit_file_next_tick = now + armNsToTicks(1000000000ULL);
	struct stat st;
	if (stat(SWITCH_EXIT_FILE, &st) != 0) {
		return false;
	}
	remove(SWITCH_EXIT_FILE);
	if (next == 0) {
		return false; // Stale, from an earlier run.
	}
	atomic_store(&exit_by_file, true);
	if (!atomic_exchange(&exit_requested, true)) {
		godot_switch_exit_trace("exit_request file found: shutting down cleanly");
		if (atomic_load(&exit_locked) && R_SUCCEEDED(threadCreate(&watchdog_thread, _switch_exit_watchdog, NULL, NULL, 0x4000, 0x2C, -2))) {
			threadStart(&watchdog_thread);
		}
	}
	return true;
}

// True once HOME -> Close was chosen.
bool switch_exit_requested(void) {
	return atomic_load(&exit_requested);
}

// Call after the engine has shut down. If the user closed the game from HOME,
// this ends the process (instead of returning to hbmenu).
void switch_exit_finish(void) {
	if (!atomic_load(&exit_locked) || atomic_exchange(&exit_done, true)) {
		return; // Applet mode: main returns to hbmenu as usual.
	}
	appletUnhook(&exit_hook_cookie);
	if (atomic_load(&exit_requested)) {
		godot_switch_exit_trace("clean shutdown done, closing");
	}
	appletUnlockExit();
	if (atomic_load(&exit_by_file)) {
		svcExitProcess(); // exit_request file: no system close request ends us.
	}
}
