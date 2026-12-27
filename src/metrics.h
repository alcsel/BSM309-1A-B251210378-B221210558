/**
 * @file metrics.h
 * @brief Sistem performans metriklerinin toplanmasi, raporlanmasi ve JSON olarak
 *        disa aktarilmasi icin veri yapilari ve fonksiyon arayuzleri.
 *
 * Olculen temel metrikler (proje yonergesi Bolum 2.c):
 *   - Verim (Throughput: uretilen/tuketilen/toplam oge/sn)
 *   - Ortalama bekleme sureleri (islem basina ve olay basina ms)
 *   - CPU kullanimi (kullanici + cekirdek CPU suresi ve yuzdesi)
 *   - Is parcacigi bloke olma sureleri (toplam ms ve calisma suresine orani %)
 *   - Kilitlenme sikligi (toplam kilitlenme, kilitlenme/dk, kaynak cekismesi)
 */

#ifndef METRICS_H
#define METRICS_H

#include "config_parser.h"
#include "utils.h"

#include <pthread.h>
#include <stdbool.h>

/* Tek bir is parcacigina ait performans sayaclari */
typedef struct {
    long long produced_count;    /* Urettigi toplam oge sayisi */
    long long consumed_count;    /* Tukettigi toplam oge sayisi */
    long long wait_events;       /* Kilit/tampon bekleme olayi sayisi */
    long long block_events;      /* Gercek bloke olma (>0.2 ms bekleme) sayisi */
    long long rollbacks;         /* Kilitlenme kurtarma nedeniyle geri alinan islem sayisi */
    double lock_wait_ms;         /* Yalnizca mutex kilidi beklerken gecen sure (ms) */
    double cond_wait_ms;         /* Tampon bos/dolu semaforu beklerken gecen sure (ms) */
    double total_blocked_ms;     /* Toplam bloke olma suresi (lock + cond, ms) */
    double max_wait_ms;          /* Tek seferdeki en uzun bekleme suresi (ms) */
} ThreadMetrics;

/* Tampon bazli istatistikler */
typedef struct {
    long long enqueued;
    long long dequeued;
    long long lock_acquisitions;
    long long lock_contentions;
    int peak_waiters;
    int max_occupancy;
    double avg_occupancy;
} BufferMetricsSummary;

/* Kilitlenme ozet istatistikleri */
typedef struct {
    long long mutex_deadlocks;
    long long buffer_circular_waits;
    long long total_recoveries;
    double first_deadlock_sec;
    int peak_blocked_threads;
} DeadlockMetricsSummary;

/* Tum sistemin metrik yoneticisi */
typedef struct {
    pthread_mutex_t lock;
    ThreadMetrics threads[MAX_THREADS];
    int thread_count;

    double start_time_ms;
    double end_time_ms;
    CpuTimes cpu_start;
    CpuTimes cpu_end;
} MetricsCollector;

/**
 * @brief Metrik toplayiciyi baslatir ve baslangic zaman/CPU degerlerini kaydeder.
 */
void metrics_init(MetricsCollector *mc, int thread_count);

/**
 * @brief Bitis zamanini ve son CPU surelerini kaydeder.
 */
void metrics_finish(MetricsCollector *mc);

/**
 * @brief Metrik toplayici kaynaklarini serbest birakir.
 */
void metrics_destroy(MetricsCollector *mc);

/**
 * @brief Uretim olayini kaydeder.
 */
void metrics_record_produce(MetricsCollector *mc, int tid);

/**
 * @brief Tuketim olayini kaydeder.
 */
void metrics_record_consume(MetricsCollector *mc, int tid);

/**
 * @brief Kilit (mutex) bekleme suresini kaydeder.
 */
void metrics_record_lock_wait(MetricsCollector *mc, int tid, double wait_ms);

/**
 * @brief Tampon kosul (empty/full semafor) bekleme suresini kaydeder.
 */
void metrics_record_cond_wait(MetricsCollector *mc, int tid, double wait_ms);

/**
 * @brief Kilitlenme kurtarma geri alma (rollback) olayini kaydeder.
 */
void metrics_record_rollback(MetricsCollector *mc, int tid);

/**
 * @brief Tum deney sonuclarini Turkce ozet tablo olarak terminale yazdirir.
 */
void metrics_print_report(const MetricsCollector *mc,
                          const SystemConfig *cfg,
                          const BufferMetricsSummary *buf_stats,
                          const DeadlockMetricsSummary *dl_stats);

/**
 * @brief Deney metriklerini grafik uretimi ve analiz icin JSON dosyasina yazar.
 */
bool metrics_export_json(const char *json_path,
                         const MetricsCollector *mc,
                         const SystemConfig *cfg,
                         const BufferMetricsSummary *buf_stats,
                         const DeadlockMetricsSummary *dl_stats);

#endif /* METRICS_H */
