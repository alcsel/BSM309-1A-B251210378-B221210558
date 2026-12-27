/**
 * @file utils.c
 * @brief Platformlar arasi zamanlama, uyku, CPU olcumu ve thread-safe loglama gerceklemesi.
 */

#define _GNU_SOURCE
#include "utils.h"

#include <ctype.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <windows.h>
#ifndef CREATE_WAITABLE_TIMER_HIGH_RESOLUTION
#define CREATE_WAITABLE_TIMER_HIGH_RESOLUTION 0x00000002
#endif
#else
#include <sys/resource.h>
#include <unistd.h>
#endif

/* Baslangic monotonik zamani (ms) */
static double g_start_time_ms = 0.0;

/* Loglama alt sistemi durumu */
static pthread_mutex_t g_log_mutex = PTHREAD_MUTEX_INITIALIZER;
static FILE *g_log_file = NULL;
static LogLevel g_log_level = LOG_LEVEL_FULL;
static bool g_echo_stdout = true;

void utils_init(void) {
#ifdef _WIN32
    /* Windows konsolunda Turkce UTF-8 karakterlerin duzgun gorunmesini sagla */
    SetConsoleOutputCP(CP_UTF8);
    SetConsoleCP(CP_UTF8);
#endif
    g_start_time_ms = utils_now_ms();
}

double utils_now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec * 1000.0 + (double)ts.tv_nsec / 1000000.0;
}

double utils_elapsed_sec(void) {
    double diff = utils_now_ms() - g_start_time_ms;
    return (diff > 0.0) ? (diff / 1000.0) : 0.0;
}

void utils_make_abs_timeout(struct timespec *out_ts, int timeout_ms) {
    clock_gettime(CLOCK_REALTIME, out_ts);
    long add_sec = timeout_ms / 1000;
    long add_nsec = (long)(timeout_ms % 1000) * 1000000L;
    out_ts->tv_sec += add_sec;
    out_ts->tv_nsec += add_nsec;
    if (out_ts->tv_nsec >= 1000000000L) {
        out_ts->tv_sec += 1;
        out_ts->tv_nsec -= 1000000000L;
    }
}

void utils_sleep_ms(int ms) {
    if (ms <= 0) {
        return;
    }
#ifdef _WIN32
    /*
     * Windows'ta standart Sleep()/nanosleep() varsayilan olarak ~15.6 ms
     * sistem saati kesmesine yuvarlanir. 2 ms ve 10 ms gibi deney surelerini
     * dogru olcebilmek icin yuksek cozunurluklu WaitableTimer kullanilir.
     */
    HANDLE timer = CreateWaitableTimerExW(
        NULL, NULL, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
    if (timer != NULL) {
        LARGE_INTEGER due_time;
        /* Negatif deger goreli zamani 100 nanosaniye biriminde ifade eder */
        due_time.QuadPart = -(LONGLONG)ms * 10000LL;
        if (SetWaitableTimer(timer, &due_time, 0, NULL, NULL, FALSE)) {
            WaitForSingleObject(timer, INFINITE);
        } else {
            Sleep((DWORD)ms);
        }
        CloseHandle(timer);
    } else {
        Sleep((DWORD)ms);
    }
#else
    struct timespec req;
    struct timespec rem;
    req.tv_sec = ms / 1000;
    req.tv_nsec = (long)(ms % 1000) * 1000000L;
    while (nanosleep(&req, &rem) == -1) {
        req = rem;
    }
#endif
}

bool utils_get_cpu_times(CpuTimes *out_cpu) {
    if (!out_cpu) {
        return false;
    }
    out_cpu->user_ms = 0.0;
    out_cpu->system_ms = 0.0;
    out_cpu->total_ms = 0.0;

#ifdef _WIN32
    FILETIME ft_create, ft_exit, ft_kernel, ft_user;
    if (!GetProcessTimes(GetCurrentProcess(), &ft_create, &ft_exit, &ft_kernel, &ft_user)) {
        return false;
    }
    ULARGE_INTEGER k, u;
    k.LowPart = ft_kernel.dwLowDateTime;
    k.HighPart = ft_kernel.dwHighDateTime;
    u.LowPart = ft_user.dwLowDateTime;
    u.HighPart = ft_user.dwHighDateTime;
    /* 100 ns -> ms donusumu (1 ms = 10,000 * 100 ns) */
    out_cpu->system_ms = (double)k.QuadPart / 10000.0;
    out_cpu->user_ms = (double)u.QuadPart / 10000.0;
    out_cpu->total_ms = out_cpu->user_ms + out_cpu->system_ms;
    return true;
#else
    struct rusage ru;
    if (getrusage(RUSAGE_SELF, &ru) != 0) {
        return false;
    }
    out_cpu->user_ms = (double)ru.ru_utime.tv_sec * 1000.0 + (double)ru.ru_utime.tv_usec / 1000.0;
    out_cpu->system_ms = (double)ru.ru_stime.tv_sec * 1000.0 + (double)ru.ru_stime.tv_usec / 1000.0;
    out_cpu->total_ms = out_cpu->user_ms + out_cpu->system_ms;
    return true;
#endif
}

int utils_get_cpu_cores(void) {
#ifdef _WIN32
    SYSTEM_INFO sysinfo;
    GetSystemInfo(&sysinfo);
    return (sysinfo.dwNumberOfProcessors > 0) ? (int)sysinfo.dwNumberOfProcessors : 1;
#else
    long n = sysconf(_SC_NPROCESSORS_ONLN);
    return (n > 0) ? (int)n : 1;
#endif
}

bool logger_init(const char *log_file_path, LogLevel level, bool echo_stdout) {
    pthread_mutex_lock(&g_log_mutex);
    g_log_level = level;
    g_echo_stdout = echo_stdout;

    if (g_log_file != NULL) {
        fclose(g_log_file);
        g_log_file = NULL;
    }

    if (log_file_path != NULL && log_file_path[0] != '\0') {
        g_log_file = fopen(log_file_path, "w");
        if (g_log_file == NULL) {
            pthread_mutex_unlock(&g_log_mutex);
            return false;
        }
        /* Yuksek yuklu deneylerde disk G/C gecikmesini azaltmak icin 64 KB tampon */
        setvbuf(g_log_file, NULL, _IOFBF, 65536);
    }
    pthread_mutex_unlock(&g_log_mutex);
    return true;
}

void logger_close(void) {
    pthread_mutex_lock(&g_log_mutex);
    if (g_log_file != NULL) {
        fflush(g_log_file);
        fclose(g_log_file);
        g_log_file = NULL;
    }
    pthread_mutex_unlock(&g_log_mutex);
}

static const char *category_tag(LogCategory cat) {
    switch (cat) {
        case LOG_CAT_SYSTEM:   return "SISTEM";
        case LOG_CAT_PRODUCE:  return "URETIM";
        case LOG_CAT_CONSUME:  return "TUKETIM";
        case LOG_CAT_SYNC:     return "SENK";
        case LOG_CAT_DEADLOCK: return "KILITLENME";
        case LOG_CAT_RECOVERY: return "KURTARMA";
        case LOG_CAT_MONITOR:  return "IZLEME";
        default:               return "BILGI";
    }
}

static bool should_log_category(LogCategory cat, LogLevel level) {
    if (cat == LOG_CAT_SYSTEM || cat == LOG_CAT_DEADLOCK ||
        cat == LOG_CAT_RECOVERY || cat == LOG_CAT_MONITOR) {
        return true;
    }
    if (level == LOG_LEVEL_SUMMARY) {
        return false;
    }
    if (cat == LOG_CAT_SYNC) {
        return (level == LOG_LEVEL_FULL);
    }
    return true; /* URETIM ve TUKETIM NORMAL ve FULL duzeyinde yazilir */
}

void log_event(LogCategory cat, const char *fmt, ...) {
    /* Hizli yol: kategori mevcut duzeyde loglanmayacaksa kilit almadan cik */
    if (!should_log_category(cat, g_log_level)) {
        return;
    }

    char message[512];
    va_list args;
    va_start(args, fmt);
    vsnprintf(message, sizeof(message), fmt, args);
    va_end(args);

    double elapsed = utils_elapsed_sec();
    const char *tag = category_tag(cat);

    pthread_mutex_lock(&g_log_mutex);
    if (g_log_file != NULL) {
        fprintf(g_log_file, "[%07.3fs] [%-10s] %s\n", elapsed, tag, message);
    }
    /*
     * Dosya logu aciksa ve echo_stdout kapaliysa yalnizca kritik sistem/kilitlenme
     * olaylarini terminale yazarak terminal tasmasi onlenir; echo_stdout aciksa
     * tum filtrelenmis olaylar terminale de yansitilir.
     */
    if (g_echo_stdout || cat == LOG_CAT_SYSTEM || cat == LOG_CAT_DEADLOCK ||
        cat == LOG_CAT_RECOVERY || cat == LOG_CAT_MONITOR) {
        fprintf(stdout, "[%07.3fs] [%-10s] %s\n", elapsed, tag, message);
        if (cat == LOG_CAT_DEADLOCK || cat == LOG_CAT_RECOVERY || cat == LOG_CAT_SYSTEM) {
            fflush(stdout);
        }
    }
    pthread_mutex_unlock(&g_log_mutex);
}

char *utils_trim(char *str) {
    if (!str) {
        return str;
    }
    while (*str && isspace((unsigned char)*str)) {
        str++;
    }
    size_t len = strlen(str);
    while (len > 0 && isspace((unsigned char)str[len - 1])) {
        str[--len] = '\0';
    }
    return str;
}
