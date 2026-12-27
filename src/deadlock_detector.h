/**
 * @file deadlock_detector.h
 * @brief Kilitlenme (Deadlock) tespit, kaynak tahsis grafi (RAG), bekleme grafi (WFG),
 *        bloke is parcacigi izleme, kaynak cekismesi analizi ve kurtarma modulu.
 *
 * Bu modul asagidaki analizleri gercek zamanli olarak yurutur:
 *   1. Kaynak Tahsis Grafi (RAG): Is parcacigi -> Kaynak (istek) ve Kaynak -> Is parcacigi (tahsis)
 *   2. Bekleme Grafi (WFG): RAG'in is parcacigi -> is parcacigi indirgenmesi ve DFS cevrim tespiti
 *   3. Tampon Seviyesi Dongusel Bekleme: Dolu tamponlar arasinda ilerleme olmadan karsilikli bekleme
 *   4. Bloke Is Parcacigi ve Kaynak Cekismesi (Resource Contention) takibi
 *   5. Kurban Secimi (Victim Selection) ile acliktan koruyan geri alma (Rollback) kurtarmasi
 */

#ifndef DEADLOCK_DETECTOR_H
#define DEADLOCK_DETECTOR_H

#include "config_parser.h"
#include "metrics.h"

#include <pthread.h>
#include <stdbool.h>

/* Is parcaciginin anlik calisma/bekleme durumu */
typedef enum {
    STATE_RUNNING = 0,
    STATE_SLEEPING,
    STATE_WAIT_LOCK,      /* Bir tamponun mutex kilidini bekliyor */
    STATE_WAIT_NOT_FULL,  /* Dolu bir tamponda bos yer (empty_slots) bekliyor */
    STATE_WAIT_NOT_EMPTY, /* Bos bir tamponda veri (full_slots) bekliyor */
    STATE_RECOVERING,     /* Kurban secildi, kilitlerini geri birakiyor */
    STATE_TERMINATED
} ThreadExecState;

/* Kilitlenme tespit yoneticisi veri yapisi */
typedef struct {
    pthread_mutex_t lock; /* Yaprak kilit (leaf lock): icinde baska kilit alinmaz */

    const SystemConfig *cfg;
    volatile int *running_flag;

    /* RAG (Resource Allocation Graph) durumu */
    int lock_owner[MAX_BUFFERS];               /* Kaynak r'yi tutan thread indeksi (-1: serbest) */
    int waiting_lock[MAX_THREADS];             /* Thread t'nin bekledigi kaynak (-1: beklemiyor) */
    int held_locks[MAX_THREADS][MAX_BUFFERS];  /* Thread t, kaynak r'yi tutuyor mu? (0/1) */

    /* Is parcacigi anlik blokaj ve bekleme takibi */
    ThreadExecState state[MAX_THREADS];
    int wait_buf[MAX_THREADS];                 /* Semafor/kilit beklenen tampon indeksi */
    double state_since_ms[MAX_THREADS];        /* Mevcut duruma giris zamani (ms) */

    /* Tampon doluluk anlik goruntusu (tampon seviyesi cevrim analizi icin) */
    int buf_occupancy[MAX_BUFFERS];
    int buf_capacity[MAX_BUFFERS];

    /* Kaynak cekismesi (Resource Contention) istatistikleri */
    long long lock_acquisitions[MAX_BUFFERS];
    long long lock_contentions[MAX_BUFFERS];
    int current_waiters[MAX_BUFFERS];
    int peak_waiters[MAX_BUFFERS];
    double total_lock_wait_ms[MAX_BUFFERS];

    /* Kurtarma (Recovery) ve kurban secimi (acliki onlemek icin sayacli) */
    volatile int victim_abort[MAX_THREADS];
    int victim_count[MAX_THREADS];

    /* Kilitlenme ve izleme sayaclari */
    long long mutex_deadlocks;
    long long buffer_circular_waits;
    long long total_recoveries;
    double first_deadlock_sec;
    int peak_blocked_threads;
    bool static_deadlock_reported; /* Kurtarma kapaliyken ayni cevrimi tekrar saymamak icin */

    int check_interval_ms; /* Tespit tarama periyodu (ms) */
    pthread_t monitor_thread;
    bool monitor_started;
} DeadlockDetector;

/**
 * @brief Kilitlenme tespit modulunu baslatir.
 */
void dd_init(DeadlockDetector *dd, const SystemConfig *cfg, volatile int *running_flag, int check_interval_ms);

/**
 * @brief Arka plandaki periyodik kilitlenme izleme is parcacigini baslatir.
 */
bool dd_start(DeadlockDetector *dd);

/**
 * @brief Izleme is parcacigini durdurur ve birlestirir (join).
 */
void dd_stop(DeadlockDetector *dd);

/**
 * @brief Kilitlenme tespit modulu kaynaklarini temizler.
 */
void dd_destroy(DeadlockDetector *dd);

/* --- RAG / WFG ve Durum Bildirim Kancalari --- */

/** @brief Bir is parcacigi buf_idx kilidini talep etmeden hemen once cagirilir (istek kenari). */
void dd_on_lock_request(DeadlockDetector *dd, int tid, int buf_idx);

/** @brief Is parcacigi buf_idx kilidini basariyla aldiginda cagirilir (tahsis kenari). */
void dd_on_lock_acquired(DeadlockDetector *dd, int tid, int buf_idx, double wait_ms);

/** @brief Is parcacigi kilit talebinden vazgectiginde (kurban veya kapanis) cagirilir. */
void dd_on_lock_cancel(DeadlockDetector *dd, int tid, int buf_idx);

/** @brief Is parcacigi buf_idx kilidini birakmadan HEMEN ONCE cagirilir (tahsis kenarini siler). */
void dd_on_lock_released(DeadlockDetector *dd, int tid, int buf_idx, int new_occupancy);

/** @brief Is parcaciginin calisma/semafor-bekleme durumunu gunceller. */
void dd_set_thread_state(DeadlockDetector *dd, int tid, ThreadExecState st, int buf_idx);

/** @brief Is parcaciginin kurban secilip secilmedigini dondurur. */
bool dd_is_victim(DeadlockDetector *dd, int tid);

/** @brief Kurban is parcacigi geri almayi (rollback) tamamladiginda bayragini temizler. */
void dd_clear_victim(DeadlockDetector *dd, int tid);

/** @brief Ozet kilitlenme ve kaynak cekismesi metriklerini disari aktarir. */
void dd_get_summary(DeadlockDetector *dd,
                    DeadlockMetricsSummary *out_dl,
                    BufferMetricsSummary *out_buf_contention);

#endif /* DEADLOCK_DETECTOR_H */
