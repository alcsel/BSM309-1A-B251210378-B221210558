/**
 * @file utils.h
 * @brief Platformlar arasi zamanlama, yuksek cozunurluklu uyku, CPU olcumu ve
 *        is parcacigi guvenli (thread-safe) loglama araclari.
 *
 * Bu modul hem Linux/POSIX (WSL2 dahil) hem de Windows (MSYS2/MinGW64)
 * ortamlarinda ayni arayuzle derlenip calisacak sekilde tasarlanmistir.
 */

#ifndef UTILS_H
#define UTILS_H

#include <stdio.h>
#include <stdbool.h>
#include <time.h>

/* Log ayrinti duzeyleri */
typedef enum {
    LOG_LEVEL_SUMMARY = 0, /* Yalnizca sistem, kilitlenme ve kurtarma olaylari */
    LOG_LEVEL_NORMAL  = 1, /* Uretim, tuketim, kilitlenme ve kurtarma olaylari */
    LOG_LEVEL_FULL    = 2  /* Tum olaylar (kilit alma/birakma senkronizasyon dahil) */
} LogLevel;

/* Log olay kategorileri */
typedef enum {
    LOG_CAT_SYSTEM = 0,
    LOG_CAT_PRODUCE,
    LOG_CAT_CONSUME,
    LOG_CAT_SYNC,
    LOG_CAT_DEADLOCK,
    LOG_CAT_RECOVERY,
    LOG_CAT_MONITOR
} LogCategory;

/* CPU kullanim olcum yapisi */
typedef struct {
    double user_ms;   /* Kullanici modu CPU suresi (ms) */
    double system_ms; /* Cekirdek modu CPU suresi (ms) */
    double total_ms;  /* Toplam CPU suresi (ms) */
} CpuTimes;

/**
 * @brief Konsol UTF-8 kodlamasini ayarlar (Windows icin) ve baslangic zamanini kaydeder.
 */
void utils_init(void);

/**
 * @brief Monotonik saatten gecen sureyi milisaniye cinsinden dondurur.
 * @return Yuksek cozunurluklu monotonik zaman (ms).
 */
double utils_now_ms(void);

/**
 * @brief Programin baslamasindan bu yana gecen sureyi saniye cinsinden dondurur.
 * @return Gecen sure (saniye).
 */
double utils_elapsed_sec(void);

/**
 * @brief Verilen milisaniye kadar ileriye donuk mutlak CLOCK_REALTIME zaman damgasi uretir.
 *        pthread_mutex_timedlock ve sem_timedwait cagrilari icin kullanilir.
 * @param out_ts Cikti timespec yapisi.
 * @param timeout_ms Eklenecek zaman asimi suresi (ms).
 */
void utils_make_abs_timeout(struct timespec *out_ts, int timeout_ms);

/**
 * @brief Is parcacigini belirtilen milisaniye suresince uyutur.
 *        Windows'ta yuksek cozunurluklu bekleyebilir zamanlayici (CreateWaitableTimerEx),
 *        Linux/POSIX ortaminda ise nanosleep() kullanir.
 * @param ms Uyku suresi (milisaniye).
 */
void utils_sleep_ms(int ms);

/**
 * @brief Surecin o ana kadar tukettigi kullanici ve cekirdek CPU surelerini okur.
 * @param out_cpu Cikti CpuTimes yapisi.
 * @return Basariliysa true, degilse false.
 */
bool utils_get_cpu_times(CpuTimes *out_cpu);

/**
 * @brief Sistemdeki mantiksal islemci (cekirdek) sayisini dondurur.
 * @return Cekirdek sayisi (>= 1).
 */
int utils_get_cpu_cores(void);

/**
 * @brief Thread-safe loglama alt sistemini baslatir.
 * @param log_file_path Opsiyonel log dosyasi yolu (NULL ise yalnizca stdout).
 * @param level Log ayrinti duzeyi.
 * @param echo_stdout Dosyaya yazilirken terminale de yazilip yazilmayacagi.
 * @return Basariliysa true, dosya acilamazsa false.
 */
bool logger_init(const char *log_file_path, LogLevel level, bool echo_stdout);

/**
 * @brief Loglama alt sistemini kapatir ve tamponlari diske yazar.
 */
void logger_close(void);

/**
 * @brief Zaman damgali ve kategori etiketli thread-safe log kaydi yazar.
 * @param cat Olay kategorisi.
 * @param fmt printf bicimli mesaj.
 */
void log_event(LogCategory cat, const char *fmt, ...);

/**
 * @brief Metnin basindaki ve sonundaki bosluk/satir sonu karakterlerini temizler.
 * @param str Yerinde temizlenecek karakter dizisi.
 * @return Temizlenmis karakter dizisi isaretcisi.
 */
char *utils_trim(char *str);

#endif /* UTILS_H */
