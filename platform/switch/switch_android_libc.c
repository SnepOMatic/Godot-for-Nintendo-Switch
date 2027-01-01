/**************************************************************************/
/*  switch_android_libc.c                                                 */
/**************************************************************************/
/* What Android libraries (switch_android_lib.cpp) expect from Android's  */
/* libc, libm, libdl and liblog, on top of newlib and libnx.              */
/*                                                                        */
/* Most functions are newlib's own. The ones here differ in the layout of */
/* a structure or the value of a constant: pthread objects (Android's are */
/* zero-initialized and used in place, so they're implemented on libnx's  */
/* locks, which are too), clock ids, open() flags, stat, dirent, stdio's  */
/* standard streams, and Linux' futex.                                    */
/**************************************************************************/

#define _GNU_SOURCE

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <limits.h>
#include <locale.h>
#include <malloc.h>
#include <math.h>
#include <pthread.h>
#include <setjmp.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>
#include <wchar.h>
#include <wctype.h>

#include <switch.h>

#include "switch_android_lib.h"

// Android's (Linux') error numbers, where newlib's differ and the value is returned.
#define A_EBUSY 16
#define A_EINVAL 22
#define A_EAGAIN 11
#define A_ENOSYS 38
#define A_ETIMEDOUT 110

/* ---- Log ---------------------------------------------------------------- */

static void _logv(const char *p_tag, const char *p_format, va_list p_args) {
	char text[1024];
	int at = p_tag && p_tag[0] ? snprintf(text, sizeof(text), "%.64s: ", p_tag) : 0;
	vsnprintf(text + at, sizeof(text) - at, p_format, p_args);
	switch_android_log(text);
}

static int a_android_log_print(int p_priority, const char *p_tag, const char *p_format, ...) {
	(void)p_priority;
	va_list args;
	va_start(args, p_format);
	_logv(p_tag, p_format, args);
	va_end(args);
	return 1;
}

static int a_android_log_vprint(int p_priority, const char *p_tag, const char *p_format, va_list p_args) {
	(void)p_priority;
	_logv(p_tag, p_format, p_args);
	return 1;
}

static int a_android_log_write(int p_priority, const char *p_tag, const char *p_text) {
	return a_android_log_print(p_priority, p_tag, "%s", p_text ? p_text : "");
}

static void a_android_log_assert(const char *p_condition, const char *p_tag, const char *p_format, ...) {
	if (p_format) {
		va_list args;
		va_start(args, p_format);
		_logv(p_tag, p_format, args);
		va_end(args);
	} else {
		a_android_log_print(7, p_tag, "Assertion failed: %s", p_condition ? p_condition : "");
	}
	abort();
}

static void a_syslog(int p_priority, const char *p_format, ...) {
	(void)p_priority;
	va_list args;
	va_start(args, p_format);
	_logv("syslog", p_format, args);
	va_end(args);
}

static void a_openlog(const char *p_ident, int p_option, int p_facility) {
	(void)p_ident;
	(void)p_option;
	(void)p_facility;
}

static void a_closelog(void) {}

static void a_set_abort_message(const char *p_text) {
	switch_android_log(p_text ? p_text : "");
}

static void a_abort(void) {
	switch_android_log("the library called abort()");
	abort();
}

static void a_assert2(const char *p_file, int p_line, const char *p_function, const char *p_text) {
	a_android_log_print(7, "assert", "%s:%d: %s: \"%s\" failed", p_file, p_line, p_function, p_text);
	abort();
}

static void a_stack_chk_fail(void) {
	switch_android_log("stack corruption detected in the library");
	abort();
}

int64_t switch_android_missing(const char *p_name) {
	static const char *last = NULL;
	if (last != p_name) { // Not once per call when it's called in a loop.
		last = p_name;
		a_android_log_print(6, NULL, "called %s(), which the Switch doesn't have", p_name);
	}
	errno = A_ENOSYS;
	return -1;
}

/* ---- pthread: mutexes, conditions, read-write locks ----------------------- */

// Android: 40 bytes; the first word holds the type (<< 14) in its static initializers.
typedef struct {
	u32 type;
	Mutex lock;
	u32 owner;
	u32 count;
} AMutex;

typedef struct {
	CondVar cond;
	u32 monotonic;
} ACond;

typedef struct {
	Mutex lock;
	CondVar changed;
	s32 readers; // -1: a writer.
} ARwlock;

#define A_TYPE_MASK 0xc000u
#define A_TYPE_RECURSIVE 0x4000u

static int a_mutexattr_init(int64_t *p_attr) {
	*p_attr = 0;
	return 0;
}

static int a_mutexattr_settype(int64_t *p_attr, int p_type) {
	*p_attr = p_type & 3;
	return 0;
}

static int a_mutexattr_gettype(const int64_t *p_attr, int *r_type) {
	*r_type = (int)(*p_attr & 3);
	return 0;
}

static int a_return_0(void) {
	return 0;
}

static int a_mutex_init(AMutex *p_mutex, const int64_t *p_attr) {
	memset(p_mutex, 0, sizeof(*p_mutex));
	p_mutex->type = p_attr ? (u32)(*p_attr & 3) << 14 : 0;
	return 0;
}

static int a_mutex_lock(AMutex *p_mutex) {
	if ((p_mutex->type & A_TYPE_MASK) != A_TYPE_RECURSIVE) {
		mutexLock(&p_mutex->lock);
		return 0;
	}
	const u32 self = threadGetCurHandle();
	if (__atomic_load_n(&p_mutex->owner, __ATOMIC_RELAXED) != self) {
		mutexLock(&p_mutex->lock);
		__atomic_store_n(&p_mutex->owner, self, __ATOMIC_RELAXED);
	}
	p_mutex->count++;
	return 0;
}

static int a_mutex_trylock(AMutex *p_mutex) {
	if ((p_mutex->type & A_TYPE_MASK) != A_TYPE_RECURSIVE) {
		return mutexTryLock(&p_mutex->lock) ? 0 : A_EBUSY;
	}
	const u32 self = threadGetCurHandle();
	if (__atomic_load_n(&p_mutex->owner, __ATOMIC_RELAXED) != self) {
		if (!mutexTryLock(&p_mutex->lock)) {
			return A_EBUSY;
		}
		__atomic_store_n(&p_mutex->owner, self, __ATOMIC_RELAXED);
	}
	p_mutex->count++;
	return 0;
}

static int a_mutex_unlock(AMutex *p_mutex) {
	if ((p_mutex->type & A_TYPE_MASK) == A_TYPE_RECURSIVE) {
		if (--p_mutex->count > 0) {
			return 0;
		}
		__atomic_store_n(&p_mutex->owner, 0, __ATOMIC_RELAXED);
	}
	mutexUnlock(&p_mutex->lock);
	return 0;
}

static clockid_t _clock(int p_clock) {
	return p_clock == 0 ? CLOCK_REALTIME : CLOCK_MONOTONIC; // Also for the CPU time clocks.
}

static int a_clock_gettime(int p_clock, struct timespec *r_time) {
	return clock_gettime(_clock(p_clock), r_time);
}

static int a_clock_getres(int p_clock, struct timespec *r_time) {
	(void)p_clock;
	if (r_time) {
		r_time->tv_sec = 0;
		r_time->tv_nsec = 53; // The system tick: 19.2 MHz.
	}
	return 0;
}

static long a_clock(void) {
	return (long)(armTicksToNs(armGetSystemTick()) / 1000); // Android: CLOCKS_PER_SEC = 1000000.
}

static int a_condattr_init(int64_t *p_attr) {
	*p_attr = 0;
	return 0;
}

static int a_condattr_setclock(int64_t *p_attr, int p_clock) {
	*p_attr = p_clock;
	return 0;
}

static int a_cond_init(ACond *p_cond, const int64_t *p_attr) {
	p_cond->cond = 0;
	p_cond->monotonic = p_attr && *p_attr != 0;
	return 0;
}

static int _cond_wait(ACond *p_cond, AMutex *p_mutex, u64 p_timeout) {
	const bool recursive = (p_mutex->type & A_TYPE_MASK) == A_TYPE_RECURSIVE;
	const u32 owner = p_mutex->owner, count = p_mutex->count;
	if (recursive) {
		p_mutex->count = 0;
		__atomic_store_n(&p_mutex->owner, 0, __ATOMIC_RELAXED);
	}
	const Result rc = condvarWaitTimeout(&p_cond->cond, &p_mutex->lock, p_timeout); // Locks it again, also after a timeout.
	if (recursive) {
		p_mutex->count = count;
		__atomic_store_n(&p_mutex->owner, owner, __ATOMIC_RELAXED);
	}
	return R_SUCCEEDED(rc) ? 0 : A_ETIMEDOUT;
}

static int a_cond_wait(ACond *p_cond, AMutex *p_mutex) {
	_cond_wait(p_cond, p_mutex, UINT64_MAX);
	return 0;
}

static u64 _ns_until(clockid_t p_clock, const struct timespec *p_time) {
	struct timespec now;
	clock_gettime(p_clock, &now);
	const s64 ns = ((s64)p_time->tv_sec - (s64)now.tv_sec) * 1000000000ll + (p_time->tv_nsec - now.tv_nsec);
	return ns > 0 ? (u64)ns : 0;
}

static int a_cond_timedwait(ACond *p_cond, AMutex *p_mutex, const struct timespec *p_time) {
	return _cond_wait(p_cond, p_mutex, _ns_until(p_cond->monotonic ? CLOCK_MONOTONIC : CLOCK_REALTIME, p_time));
}

static int a_cond_timedwait_monotonic(ACond *p_cond, AMutex *p_mutex, const struct timespec *p_time) {
	return _cond_wait(p_cond, p_mutex, _ns_until(CLOCK_MONOTONIC, p_time));
}

static int a_cond_clockwait(ACond *p_cond, AMutex *p_mutex, int p_clock, const struct timespec *p_time) {
	return _cond_wait(p_cond, p_mutex, _ns_until(_clock(p_clock), p_time));
}

static int a_cond_signal(ACond *p_cond) {
	condvarWakeOne(&p_cond->cond);
	return 0;
}

static int a_cond_broadcast(ACond *p_cond) {
	condvarWakeAll(&p_cond->cond);
	return 0;
}

static int a_rwlock_init(ARwlock *p_lock, const void *p_attr) {
	(void)p_attr;
	memset(p_lock, 0, sizeof(*p_lock));
	return 0;
}

static int a_rwlock_rdlock(ARwlock *p_lock) {
	mutexLock(&p_lock->lock);
	while (p_lock->readers < 0) { // Like Android's default, readers go before waiting writers.
		condvarWait(&p_lock->changed, &p_lock->lock);
	}
	p_lock->readers++;
	mutexUnlock(&p_lock->lock);
	return 0;
}

static int a_rwlock_wrlock(ARwlock *p_lock) {
	mutexLock(&p_lock->lock);
	while (p_lock->readers != 0) {
		condvarWait(&p_lock->changed, &p_lock->lock);
	}
	p_lock->readers = -1;
	mutexUnlock(&p_lock->lock);
	return 0;
}

static int a_rwlock_tryrdlock(ARwlock *p_lock) {
	mutexLock(&p_lock->lock);
	const bool ok = p_lock->readers >= 0;
	if (ok) {
		p_lock->readers++;
	}
	mutexUnlock(&p_lock->lock);
	return ok ? 0 : A_EBUSY;
}

static int a_rwlock_trywrlock(ARwlock *p_lock) {
	mutexLock(&p_lock->lock);
	const bool ok = p_lock->readers == 0;
	if (ok) {
		p_lock->readers = -1;
	}
	mutexUnlock(&p_lock->lock);
	return ok ? 0 : A_EBUSY;
}

static int a_rwlock_unlock(ARwlock *p_lock) {
	mutexLock(&p_lock->lock);
	p_lock->readers = p_lock->readers < 0 ? 0 : p_lock->readers - 1;
	if (p_lock->readers == 0) {
		condvarWakeAll(&p_lock->changed);
	}
	mutexUnlock(&p_lock->lock);
	return 0;
}

static int a_once(u32 *p_once, void (*p_function)(void)) {
	for (;;) {
		u32 state = 0;
		if (__atomic_compare_exchange_n(p_once, &state, 1, false, __ATOMIC_ACQUIRE, __ATOMIC_ACQUIRE)) {
			p_function();
			__atomic_store_n(p_once, 2, __ATOMIC_RELEASE);
			return 0;
		}
		if (state == 2) {
			return 0;
		}
		svcSleepThread(100000);
	}
}

/* ---- pthread: threads ------------------------------------------------------ */

// Android: 56 bytes.
typedef struct {
	u32 flags;
	u64 stack_size;
} AAttr;

static int a_attr_init(AAttr *p_attr) {
	p_attr->flags = 0;
	p_attr->stack_size = 1024 * 1024;
	return 0;
}

static int a_attr_setdetachstate(AAttr *p_attr, int p_state) {
	p_attr->flags = p_state;
	return 0;
}

static int a_attr_setstacksize(AAttr *p_attr, size_t p_size) {
	p_attr->stack_size = p_size;
	return 0;
}

static int a_attr_getstacksize(const AAttr *p_attr, size_t *r_size) {
	*r_size = p_attr->stack_size;
	return 0;
}

static int a_thread_create(uintptr_t *r_thread, const AAttr *p_attr, void *(*p_function)(void *), void *p_arg) {
	pthread_attr_t attr;
	pthread_attr_init(&attr);
	pthread_attr_setstacksize(&attr, ((p_attr ? p_attr->stack_size : 1024 * 1024) + 0xfff) & ~(size_t)0xfff);
	pthread_t thread;
	const int err = pthread_create(&thread, &attr, p_function, p_arg);
	pthread_attr_destroy(&attr);
	if (err != 0) {
		return A_EAGAIN;
	}
	*r_thread = (uintptr_t)thread;
	return 0;
}

static int a_thread_join(uintptr_t p_thread, void **r_result) {
	return pthread_join((pthread_t)p_thread, r_result);
}

static uintptr_t a_thread_self(void) {
	return (uintptr_t)pthread_self();
}

static int a_thread_equal(uintptr_t p_a, uintptr_t p_b) {
	return p_a == p_b;
}

static int a_gettid(void) {
	return (int)threadGetCurHandle();
}

static int a_sched_yield(void) {
	svcSleepThread(0);
	return 0;
}

// Destructors of thread_local objects: last registered first, at the thread's end.
typedef struct TlsDtor {
	struct TlsDtor *next;
	void (*function)(void *);
	void *object;
} TlsDtor;

static pthread_key_t dtors_key;
static u32 dtors_once = 0;

static void _run_dtors(void *p_list) {
	TlsDtor *dtor = p_list;
	while (dtor) {
		TlsDtor *next = dtor->next;
		dtor->function(dtor->object);
		free(dtor);
		dtor = next;
	}
}

static void _make_dtors_key(void) {
	pthread_key_create(&dtors_key, _run_dtors);
}

static int a_cxa_thread_atexit(void (*p_function)(void *), void *p_object, void *p_dso) {
	(void)p_dso;
	a_once(&dtors_once, _make_dtors_key);
	TlsDtor *dtor = malloc(sizeof(TlsDtor));
	if (!dtor) {
		return -1;
	}
	dtor->next = pthread_getspecific(dtors_key);
	dtor->function = p_function;
	dtor->object = p_object;
	pthread_setspecific(dtors_key, dtor);
	return 0;
}

/* ---- Semaphores ------------------------------------------------------------- */

_Static_assert(sizeof(Semaphore) <= 16, "Android's sem_t is 16 bytes");

static int a_sem_init(Semaphore *p_sem, int p_shared, unsigned p_value) {
	(void)p_shared;
	semaphoreInit(p_sem, p_value);
	return 0;
}

static int a_sem_post(Semaphore *p_sem) {
	semaphoreSignal(p_sem);
	return 0;
}

static int a_sem_wait(Semaphore *p_sem) {
	semaphoreWait(p_sem);
	return 0;
}

static int a_sem_trywait(Semaphore *p_sem) {
	if (semaphoreTryWait(p_sem)) {
		return 0;
	}
	errno = A_EAGAIN;
	return -1;
}

/* ---- Linux ------------------------------------------------------------------- */

static long a_syscall(long p_number, ...) {
	va_list args;
	va_start(args, p_number);
	long a[4];
	for (int i = 0; i < 4; i++) {
		a[i] = va_arg(args, long);
	}
	va_end(args);
	switch (p_number) {
		case 98: { // futex
			void *address = (void *)a[0];
			const int op = (int)a[1] & 0x7f;
			if (op == 0) { // FUTEX_WAIT, with a relative timeout.
				const struct timespec *timeout = (const struct timespec *)a[3];
				const s64 ns = timeout ? (s64)timeout->tv_sec * 1000000000ll + timeout->tv_nsec : -1;
				const Result rc = svcWaitForAddress(address, ArbitrationType_WaitIfEqual, (u32)a[2], ns);
				if (R_SUCCEEDED(rc)) {
					return 0;
				}
				errno = R_VALUE(rc) == KERNELRESULT(TimedOut) ? A_ETIMEDOUT : A_EAGAIN;
				return -1;
			}
			if (op == 1) { // FUTEX_WAKE
				svcSignalToAddress(address, SignalType_Signal, 0, (s32)a[2]);
				return 0;
			}
		} break;
		case 113: // clock_gettime
			return a_clock_gettime((int)a[0], (struct timespec *)a[1]);
		case 124: // sched_yield
			return a_sched_yield();
		case 172: // getpid
			return 1;
		case 178: // gettid
			return a_gettid();
		case 278: // getrandom
			randomGet((void *)a[0], (size_t)a[1]);
			return a[1];
	}
	a_android_log_print(6, NULL, "Linux system call %ld isn't supported", p_number);
	errno = A_ENOSYS;
	return -1;
}

static long a_sysconf(int p_name) {
	switch (p_name) {
		case 0x06: // _SC_CLK_TCK
			return 100;
		case 0x27: // _SC_PAGESIZE
		case 0x28: // _SC_PAGE_SIZE
			return 4096;
		case 0x60: // _SC_NPROCESSORS_CONF
		case 0x61: // _SC_NPROCESSORS_ONLN
			return 3;
		case 0x62: // _SC_PHYS_PAGES
			return 3l * 1024 * 1024 * 1024 / 4096;
	}
	errno = A_EINVAL;
	return -1;
}

static unsigned long a_getauxval(unsigned long p_type) {
	switch (p_type) {
		case 6: // AT_PAGESZ
			return 4096;
		case 16: // AT_HWCAP of the Cortex-A57: fp, asimd, aes, pmull, sha1, sha2, crc32.
			return 0xfb;
	}
	return 0;
}

static int a_system_property_get(const char *p_name, char *r_value) {
	strcpy(r_value, strcmp(p_name, "ro.build.version.sdk") == 0 ? "30" : "");
	return (int)strlen(r_value);
}

static int a_getpid(void) {
	return 1;
}

static u32 a_arc4random(void) {
	return (u32)randomGet64();
}

static void a_arc4random_buf(void *r_buffer, size_t p_size) {
	randomGet(r_buffer, p_size);
}

static int a_getentropy(void *r_buffer, size_t p_size) {
	randomGet(r_buffer, p_size);
	return 0;
}

static int *a_errno(void) {
	return &errno;
}

int __xpg_strerror_r(int p_error, char *r_text, size_t p_size);

/* ---- libdl --------------------------------------------------------------------- */

static void *a_dlopen(const char *p_name, int p_flags) {
	(void)p_flags;
	a_android_log_print(6, "dlopen", "%s isn't available", p_name ? p_name : "(self)");
	return NULL;
}

static void *a_dlsym(void *p_handle, const char *p_name) {
	(void)p_handle;
	return switch_android_libc_symbol(p_name);
}

static const char *a_dlerror(void) {
	return "not available on the Switch";
}

/* ---- stdio ----------------------------------------------------------------------- */

// Old libraries take stdin, stdout and stderr from this array of Android FILEs (152 bytes each).
static u8 a_sF[3][152] __attribute__((aligned(16)));

static int _std_stream(const FILE *p_file) {
	const uintptr_t at = (uintptr_t)p_file - (uintptr_t)a_sF;
	if (at < sizeof(a_sF)) {
		return (int)(at / sizeof(a_sF[0]));
	}
	return p_file == stdin ? 0 : (p_file == stdout ? 1 : (p_file == stderr ? 2 : -1));
}

static FILE *_file(FILE *p_file) {
	switch (_std_stream(p_file)) {
		case 0:
			return stdin;
		case 1:
			return stdout;
		case 2:
			return stderr;
	}
	return p_file;
}

static int a_vfprintf(FILE *p_file, const char *p_format, va_list p_args) {
	if (_std_stream(p_file) == 2) { // Errors belong in the engine's log.
		_logv(NULL, p_format, p_args);
		return 1;
	}
	return vfprintf(_file(p_file), p_format, p_args);
}

static int a_fprintf(FILE *p_file, const char *p_format, ...) {
	va_list args;
	va_start(args, p_format);
	const int written = a_vfprintf(p_file, p_format, args);
	va_end(args);
	return written;
}

static int a_fputs(const char *p_text, FILE *p_file) {
	if (_std_stream(p_file) == 2) {
		switch_android_log(p_text);
		return 1;
	}
	return fputs(p_text, _file(p_file));
}

static int a_fputc(int p_char, FILE *p_file) {
	return fputc(p_char, _file(p_file));
}

static size_t a_fwrite(const void *p_data, size_t p_size, size_t p_count, FILE *p_file) {
	return fwrite(p_data, p_size, p_count, _file(p_file));
}

static int a_fflush(FILE *p_file) {
	return fflush(_file(p_file));
}

static int a_fclose(FILE *p_file) {
	return _std_stream(p_file) >= 0 ? 0 : fclose(p_file);
}

static int a_fileno(FILE *p_file) {
	const int stream = _std_stream(p_file);
	return stream >= 0 ? stream : fileno(p_file);
}

static int a_getc(FILE *p_file) {
	return fgetc(_file(p_file));
}

static int a_ungetc(int p_char, FILE *p_file) {
	return ungetc(p_char, _file(p_file));
}

static int a_ferror(FILE *p_file) {
	return ferror(_file(p_file));
}

static int a_feof(FILE *p_file) {
	return feof(_file(p_file));
}

/* ---- Files ------------------------------------------------------------------------- */

static int a_open(const char *p_path, int p_flags, ...) {
	int flags = p_flags & 3;
	flags |= (p_flags & 0100) ? O_CREAT : 0;
	flags |= (p_flags & 0200) ? O_EXCL : 0;
	flags |= (p_flags & 01000) ? O_TRUNC : 0;
	flags |= (p_flags & 02000) ? O_APPEND : 0;
	return open(p_path, flags, 0666);
}

typedef struct {
	u64 dev, ino;
	u32 mode, nlink, uid, gid;
	u64 rdev, pad1;
	s64 size;
	s32 blksize, pad2;
	s64 blocks;
	s64 atime, atime_ns, mtime, mtime_ns, ctime, ctime_ns;
	u32 unused[2];
} AStat;

static int _stat(int p_result, const struct stat *p_from, AStat *r_to) {
	if (p_result != 0) {
		return p_result;
	}
	memset(r_to, 0, sizeof(*r_to));
	r_to->dev = p_from->st_dev;
	r_to->ino = p_from->st_ino;
	r_to->mode = p_from->st_mode; // Same bits.
	r_to->nlink = p_from->st_nlink;
	r_to->size = p_from->st_size;
	r_to->blksize = 4096;
	r_to->blocks = (p_from->st_size + 511) / 512;
	r_to->atime = p_from->st_atime;
	r_to->mtime = p_from->st_mtime;
	r_to->ctime = p_from->st_ctime;
	return 0;
}

static int a_stat(const char *p_path, AStat *r_stat) {
	struct stat st;
	return _stat(stat(p_path, &st), &st, r_stat);
}

static int a_fstat(int p_fd, AStat *r_stat) {
	struct stat st;
	return _stat(fstat(p_fd, &st), &st, r_stat);
}

typedef struct {
	u64 ino;
	s64 off;
	u16 reclen;
	u8 type;
	char name[256];
} ADirent;

static ADirent *a_readdir(DIR *p_dir) {
	static __thread ADirent entry;
	const struct dirent *from = readdir(p_dir);
	if (!from) {
		return NULL;
	}
	memset(&entry, 0, sizeof(entry));
	entry.ino = from->d_ino;
	entry.reclen = sizeof(entry);
	entry.type = from->d_type == DT_DIR ? 4 : (from->d_type == DT_REG ? 8 : 0);
	snprintf(entry.name, sizeof(entry.name), "%s", from->d_name);
	return &entry;
}

/* ---- Locales: always C ---------------------------------------------------------------- */

static locale_t a_newlocale(int p_mask, const char *p_name, locale_t p_base) {
	(void)p_mask; // The categories have other numbers on Android.
	(void)p_name;
	(void)p_base;
	return newlocale(LC_ALL_MASK, "C", (locale_t)0);
}

static char *a_setlocale(int p_category, const char *p_name) {
	(void)p_category;
	(void)p_name;
	return (char *)"C";
}

static size_t a_mb_cur_max(void) {
	return MB_CUR_MAX;
}

/* ---- _FORTIFY_SOURCE ---------------------------------------------------------------------- */

static void _check(size_t p_size, size_t p_room, const char *p_name) {
	if (p_size > p_room) {
		a_android_log_print(7, "FORTIFY", "%s: buffer overflow prevented", p_name);
		abort();
	}
}

static void *a_memcpy_chk(void *r_to, const void *p_from, size_t p_size, size_t p_room) {
	_check(p_size, p_room, "memcpy");
	return memcpy(r_to, p_from, p_size);
}

static void *a_memmove_chk(void *r_to, const void *p_from, size_t p_size, size_t p_room) {
	_check(p_size, p_room, "memmove");
	return memmove(r_to, p_from, p_size);
}

static void *a_memset_chk(void *r_to, int p_value, size_t p_size, size_t p_room) {
	_check(p_size, p_room, "memset");
	return memset(r_to, p_value, p_size);
}

static size_t a_strlen_chk(const char *p_text, size_t p_room) {
	const size_t length = strlen(p_text);
	_check(length + 1, p_room, "strlen");
	return length;
}

static char *a_strcpy_chk(char *r_to, const char *p_from, size_t p_room) {
	_check(strlen(p_from) + 1, p_room, "strcpy");
	return strcpy(r_to, p_from);
}

static char *a_strcat_chk(char *r_to, const char *p_from, size_t p_room) {
	_check(strlen(r_to) + strlen(p_from) + 1, p_room, "strcat");
	return strcat(r_to, p_from);
}

static char *a_strncpy_chk(char *r_to, const char *p_from, size_t p_size, size_t p_room) {
	_check(p_size, p_room, "strncpy");
	return strncpy(r_to, p_from, p_size);
}

static char *a_strchr_chk(const char *p_text, int p_char, size_t p_room) {
	(void)p_room;
	return strchr(p_text, p_char);
}

static char *a_strrchr_chk(const char *p_text, int p_char, size_t p_room) {
	(void)p_room;
	return strrchr(p_text, p_char);
}

static int a_vsnprintf_chk(char *r_to, size_t p_size, int p_flags, size_t p_room, const char *p_format, va_list p_args) {
	(void)p_flags;
	_check(p_size, p_room, "vsnprintf");
	return vsnprintf(r_to, p_size, p_format, p_args);
}

static int a_vsprintf_chk(char *r_to, int p_flags, size_t p_room, const char *p_format, va_list p_args) {
	(void)p_flags;
	const int written = vsnprintf(r_to, p_room, p_format, p_args);
	_check((size_t)written + 1, p_room, "vsprintf");
	return written;
}

static int a_snprintf_chk(char *r_to, size_t p_size, int p_flags, size_t p_room, const char *p_format, ...) {
	va_list args;
	va_start(args, p_format);
	const int written = a_vsnprintf_chk(r_to, p_size, p_flags, p_room, p_format, args);
	va_end(args);
	return written;
}

static int a_sprintf_chk(char *r_to, int p_flags, size_t p_room, const char *p_format, ...) {
	va_list args;
	va_start(args, p_format);
	const int written = a_vsprintf_chk(r_to, p_flags, p_room, p_format, args);
	va_end(args);
	return written;
}

/* ---- The table --------------------------------------------------------------------------------- */

static FILE *a_stdin, *a_stdout, *a_stderr;
static const u64 a_stack_chk_guard = 0x5a17c0de9e377900ull;

typedef struct {
	const char *name;
	void *address;
} Symbol;

#define S(m_name) { #m_name, (void *)(uintptr_t)&m_name }
#define A(m_name, m_function) { #m_name, (void *)(uintptr_t)&m_function }

static const Symbol symbols[] = {
	A(__android_log_print, a_android_log_print), A(__android_log_vprint, a_android_log_vprint), A(__android_log_write, a_android_log_write),
	A(__android_log_assert, a_android_log_assert), A(syslog, a_syslog), A(openlog, a_openlog), A(closelog, a_closelog),
	A(android_set_abort_message, a_set_abort_message), A(abort, a_abort), A(__assert2, a_assert2), A(__stack_chk_fail, a_stack_chk_fail),
	A(__stack_chk_guard, a_stack_chk_guard),

	A(pthread_mutexattr_init, a_mutexattr_init), A(pthread_mutexattr_destroy, a_return_0), A(pthread_mutexattr_settype, a_mutexattr_settype),
	A(pthread_mutexattr_gettype, a_mutexattr_gettype), A(pthread_mutex_init, a_mutex_init), A(pthread_mutex_destroy, a_return_0),
	A(pthread_mutex_lock, a_mutex_lock), A(pthread_mutex_trylock, a_mutex_trylock), A(pthread_mutex_unlock, a_mutex_unlock),
	A(pthread_condattr_init, a_condattr_init), A(pthread_condattr_destroy, a_return_0), A(pthread_condattr_setclock, a_condattr_setclock),
	A(pthread_cond_init, a_cond_init), A(pthread_cond_destroy, a_return_0), A(pthread_cond_wait, a_cond_wait),
	A(pthread_cond_timedwait, a_cond_timedwait), A(pthread_cond_timedwait_monotonic_np, a_cond_timedwait_monotonic),
	A(pthread_cond_clockwait, a_cond_clockwait), A(pthread_cond_signal, a_cond_signal), A(pthread_cond_broadcast, a_cond_broadcast),
	A(pthread_rwlock_init, a_rwlock_init), A(pthread_rwlock_destroy, a_return_0), A(pthread_rwlock_rdlock, a_rwlock_rdlock),
	A(pthread_rwlock_wrlock, a_rwlock_wrlock), A(pthread_rwlock_tryrdlock, a_rwlock_tryrdlock), A(pthread_rwlock_trywrlock, a_rwlock_trywrlock),
	A(pthread_rwlock_unlock, a_rwlock_unlock), A(pthread_once, a_once),
	A(pthread_attr_init, a_attr_init), A(pthread_attr_destroy, a_return_0), A(pthread_attr_setdetachstate, a_attr_setdetachstate),
	A(pthread_attr_setstacksize, a_attr_setstacksize), A(pthread_attr_getstacksize, a_attr_getstacksize),
	A(pthread_create, a_thread_create), A(pthread_join, a_thread_join), A(pthread_detach, a_return_0), A(pthread_self, a_thread_self),
	A(pthread_equal, a_thread_equal), A(pthread_setname_np, a_return_0), A(pthread_sigmask, a_return_0), A(pthread_atfork, a_return_0),
	S(pthread_key_create), S(pthread_key_delete), S(pthread_getspecific), S(pthread_setspecific),
	A(__register_atfork, a_return_0), A(__cxa_thread_atexit_impl, a_cxa_thread_atexit), A(gettid, a_gettid), A(sched_yield, a_sched_yield),
	A(sem_init, a_sem_init), A(sem_destroy, a_return_0), A(sem_post, a_sem_post), A(sem_wait, a_sem_wait), A(sem_trywait, a_sem_trywait),

	// Never run: a library stays loaded until the engine's own exit, when its threads are paused.
	A(__cxa_atexit, a_return_0), A(__cxa_finalize, a_return_0), A(atexit, a_return_0),

	A(syscall, a_syscall), A(sysconf, a_sysconf), A(getauxval, a_getauxval), A(__system_property_get, a_system_property_get), A(getpid, a_getpid),
	A(arc4random, a_arc4random), A(arc4random_buf, a_arc4random_buf), A(getentropy, a_getentropy), A(__errno, a_errno),
	A(strerror_r, __xpg_strerror_r), S(strerror), A(dl_iterate_phdr, switch_android_iterate_phdr),
	A(dlopen, a_dlopen), A(dlsym, a_dlsym), A(dlclose, a_return_0), A(dlerror, a_dlerror), A(dladdr, a_return_0),
	A(clock_gettime, a_clock_gettime), A(clock_getres, a_clock_getres), A(clock, a_clock), S(nanosleep), S(usleep), S(sleep), S(gettimeofday),
	S(time), S(difftime), S(mktime), S(gmtime), S(gmtime_r), S(localtime), S(localtime_r), S(strftime),

	A(__sF, a_sF), A(stdin, a_stdin), A(stdout, a_stdout), A(stderr, a_stderr),
	A(vfprintf, a_vfprintf), A(fprintf, a_fprintf), A(fputs, a_fputs), A(fputc, a_fputc), A(putc, a_fputc), A(fwrite, a_fwrite), A(fflush, a_fflush),
	A(fclose, a_fclose), A(fileno, a_fileno), A(getc, a_getc), A(fgetc, a_getc), A(ungetc, a_ungetc), A(ferror, a_ferror), A(feof, a_feof),
	S(fopen), S(fread), S(fseek), S(fseeko), S(ftell), S(ftello), S(fgets), S(rewind), S(printf), S(vprintf), S(puts), S(putchar),
	S(snprintf), S(vsnprintf), S(sprintf), S(vsprintf), S(vasprintf), S(asprintf), S(sscanf), S(vsscanf), S(setvbuf), S(perror),
	A(open, a_open), S(close), S(read), S(write), S(lseek), A(stat, a_stat), A(lstat, a_stat), A(fstat, a_fstat), S(opendir), S(closedir),
	A(readdir, a_readdir), S(remove), S(rename), S(mkdir), S(rmdir), S(unlink), S(access), S(getcwd), S(chdir), S(getenv), S(setenv), S(isatty),

	S(malloc), S(calloc), S(realloc), S(free), S(memalign), S(posix_memalign), S(aligned_alloc), S(malloc_usable_size),
	S(memcpy), S(memmove), S(memset), S(memcmp), S(memchr), S(memrchr), S(memmem), S(strlen), S(strnlen), S(strcmp), S(strncmp), S(strcasecmp),
	S(strncasecmp), S(strcpy), S(strncpy), S(stpcpy), S(strcat), S(strncat), S(strchr), S(strrchr), S(strstr), S(strspn), S(strcspn), S(strpbrk),
	S(strtok), S(strtok_r), S(strsep), S(strdup), S(strndup), S(strlcpy), S(strlcat), S(strcoll), S(strxfrm),
	S(strtol), S(strtoul), S(strtoll), S(strtoull), S(strtof), S(strtod), S(strtold), S(strtoimax), S(strtoumax), S(atoi), S(atol), S(atoll), S(atof),
	S(isalpha), S(isdigit), S(isalnum), S(isspace), S(isupper), S(islower), S(isxdigit), S(ispunct), S(isprint), S(isgraph), S(iscntrl), S(isblank),
	S(toupper), S(tolower), S(qsort), S(bsearch), S(rand), S(srand), S(random), S(srandom), S(rand_r), S(drand48), S(lrand48), S(srand48),
	S(abs), S(labs), S(div), S(ldiv), S(exit), S(longjmp),

	A(newlocale, a_newlocale), S(freelocale), S(uselocale), A(setlocale, a_setlocale), S(localeconv), A(__ctype_get_mb_cur_max, a_mb_cur_max),
	S(iswalpha_l), S(iswblank_l), S(iswcntrl_l), S(iswdigit_l), S(iswlower_l), S(iswprint_l), S(iswpunct_l), S(iswspace_l), S(iswupper_l),
	S(iswxdigit_l), S(towlower_l), S(towupper_l), S(strcoll_l), S(strxfrm_l), S(wcscoll_l), S(wcsxfrm_l), S(strftime_l), S(strtold_l), S(strtoll_l),
	S(strtoull_l), S(strtod_l), S(strtof_l), S(btowc), S(wctob), S(mbrlen), S(mbrtowc), S(mbtowc), S(wcrtomb), S(mbsrtowcs), S(mbsnrtowcs),
	S(wcsnrtombs), S(wcslen), S(wcscmp), S(wcscpy), S(wcsncpy), S(wcschr), S(wcstol), S(wcstoul), S(wcstoll), S(wcstoull), S(wcstof), S(wcstod),
	S(wcstold), S(wmemcpy), S(wmemmove), S(wmemset), S(wmemcmp), S(wmemchr), S(swprintf), S(vswprintf), S(towlower), S(towupper), S(iswalpha),
	S(iswdigit), S(iswspace),

	A(__memcpy_chk, a_memcpy_chk), A(__memmove_chk, a_memmove_chk), A(__memset_chk, a_memset_chk), A(__strlen_chk, a_strlen_chk),
	A(__strcpy_chk, a_strcpy_chk), A(__strcat_chk, a_strcat_chk), A(__strncpy_chk, a_strncpy_chk), A(__strchr_chk, a_strchr_chk),
	A(__strrchr_chk, a_strrchr_chk), A(__vsnprintf_chk, a_vsnprintf_chk), A(__vsprintf_chk, a_vsprintf_chk), A(__snprintf_chk, a_snprintf_chk),
	A(__sprintf_chk, a_sprintf_chk),

	S(acos), S(acosf), S(acosh), S(acoshf), S(asin), S(asinf), S(asinh), S(asinhf), S(atan), S(atanf), S(atan2), S(atan2f), S(atanh), S(atanhf),
	S(cbrt), S(cbrtf), S(ceil), S(ceilf), S(copysign), S(copysignf), S(cos), S(cosf), S(cosh), S(coshf), S(erf), S(erff), S(erfc), S(erfcf), S(exp),
	S(expf), S(exp2), S(exp2f), S(expm1), S(expm1f), S(fabs), S(fabsf), S(fdim), S(fdimf), S(floor), S(floorf), S(fma), S(fmaf), S(fmax), S(fmaxf),
	S(fmin), S(fminf), S(fmod), S(fmodf), S(frexp), S(frexpf), S(hypot), S(hypotf), S(ilogb), S(ilogbf), S(ldexp), S(ldexpf), S(lgamma), S(lgammaf),
	S(llrint), S(llrintf), S(llround), S(llroundf), S(log), S(logf), S(log10), S(log10f), S(log1p), S(log1pf), S(log2), S(log2f), S(logb), S(logbf),
	S(lrint), S(lrintf), S(lround), S(lroundf), S(modf), S(modff), S(nan), S(nanf), S(nearbyint), S(nearbyintf), S(nextafter), S(nextafterf), S(pow),
	S(powf), S(remainder), S(remainderf), S(remquo), S(remquof), S(rint), S(rintf), S(round), S(roundf), S(scalbn), S(scalbnf), S(sin), S(sinf),
	S(sincos), S(sincosf), S(sinh), S(sinhf), S(sqrt), S(sqrtf), S(tan), S(tanf), S(tanh), S(tanhf), S(tgamma), S(tgammaf), S(trunc), S(truncf),
};

void *switch_android_libc_symbol(const char *p_name) {
	a_stdin = stdin;
	a_stdout = stdout;
	a_stderr = stderr;
	for (size_t i = 0; i < sizeof(symbols) / sizeof(symbols[0]); i++) {
		if (strcmp(symbols[i].name, p_name) == 0) {
			return symbols[i].address;
		}
	}
	return NULL;
}
