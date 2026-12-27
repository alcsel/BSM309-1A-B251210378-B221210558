/**
 * @file buffer.h
 * @brief Paylasilan sinirli tampon (bounded buffer) veri yapisi ve senkronizasyon arayuzu.
 *
 * Senkronizasyon tasarimi (Silberschatz Bolum 7 - Sinirli Tampon Problemi):
 *   - pthread_mutex_t mutex : Kritik bolge karsilikli dislamasi (mutual exclusion)
 *   - sem_t empty_slots     : Bos hucre sayma semaforu (baslangic = kapasite)
 *   - sem_t full_slots      : Dolu hucre sayma semaforu (baslangic = 0)
 *
 * Tum kilit alma/birakma ve semafor bekleme islemleri DeadlockDetector (RAG/WFG)
 * ve MetricsCollector ile entegre edilmistir.
 */

#ifndef BUFFER_H
#define BUFFER_H

#include "deadlock_detector.h"
#include "metrics.h"

#include <pthread.h>
#include <semaphore.h>
#include <stdbool.h>

/* Kilit alma sonucu */
typedef enum {
    LOCK_ACQUIRED = 0,       /* Kilit basariyla alindi */
    LOCK_ABORTED_VICTIM = 1, /* Kilitlenme kurtarmasi nedeniyle kurban olarak iptal edildi */
    LOCK_STOPPED = 2         /* Uygulama kapanis sinyali nedeniyle cikildi */
} LockResult;

/* Dairesel dizi tabanli paylasilan sinirli tampon */
typedef struct {
    int id;                       /* Tampon numarasi (0..buffer_count-1) */
    char name[MAX_NAME_LEN];      /* Tampon adi (orn. "A", "B") */
    int capacity;                 /* Maksimum kapasite */
    int *items;                   /* Dairesel tamsayi dizisi */
    int in;                       /* Bir sonraki yazma indeksi */
    int out;                      /* Bir sonraki okuma indeksi */
    int count;                    /* Anlik oge sayisi */

    /* Senkronizasyon araclari */
    pthread_mutex_t mutex;        /* Kritik bolge karsilikli dislama kilidi */
    sem_t empty_slots;            /* Bos yer sayma semaforu */
    sem_t full_slots;             /* Dolu oge sayma semaforu */

    /* Tampon kullanim istatistikleri (mutex altinda guncellenir) */
    long long total_enqueued;
    long long total_dequeued;
    int max_occupancy;
    long long occupancy_sum;
    long long occupancy_samples;
} BoundedBuffer;

/**
 * @brief Sinirli tamponu bellekten ayirir ve mutex + semaforlarini baslatir.
 */
bool buffer_init(BoundedBuffer *buf, int id, const char *name, int capacity);

/**
 * @brief Sinirli tamponun bellegini ve senkronizasyon kaynaklarini serbest birakir.
 */
void buffer_destroy(BoundedBuffer *buf);

/**
 * @brief Tamponda bos yer acilana kadar bekler (empty_slots semaforu).
 * @return Bos yer alindiysa true, kapanis nedeniyle cikildiysa false.
 */
bool buffer_wait_empty(BoundedBuffer *buf, int tid, DeadlockDetector *dd,
                       MetricsCollector *mc, volatile int *running_flag);

/**
 * @brief Tamponda veri olusana kadar bekler (full_slots semaforu).
 * @return Veri hakki alindiysa true, kapanis nedeniyle cikildiysa false.
 */
bool buffer_wait_full(BoundedBuffer *buf, int tid, DeadlockDetector *dd,
                      MetricsCollector *mc, volatile int *running_flag);

/**
 * @brief Tamponun mutex kilidini RAG/WFG takibi ve kesilebilir zaman asimiyla alir.
 */
LockResult buffer_lock_interruptible(BoundedBuffer *buf, int tid, const char *thread_id,
                                     DeadlockDetector *dd, MetricsCollector *mc,
                                     volatile int *running_flag);

/**
 * @brief Tamponun mutex kilidini RAG kaydini temizleyerek serbest birakir.
 */
void buffer_unlock(BoundedBuffer *buf, int tid, const char *thread_id, DeadlockDetector *dd);

/**
 * @brief Mutex halihazirda tutuluyorken dairesel tampona oge ekler.
 * @return Ekleme sonrasi tampon dolulugu.
 */
int buffer_enqueue_locked(BoundedBuffer *buf, int item);

/**
 * @brief Mutex halihazirda tutuluyorken dairesel tampondan oge cikarir.
 * @param out_item Cikarilan tamsayi degeri.
 * @return Cikarma sonrasi tampon dolulugu.
 */
int buffer_dequeue_locked(BoundedBuffer *buf, int *out_item);

/**
 * @brief Tamponun dolu olup olmadigini dondurur (mutex altinda cagirilir).
 */
bool buffer_is_full_locked(const BoundedBuffer *buf);

/**
 * @brief Tamponun bos olup olmadigini dondurur (mutex altinda cagirilir).
 */
bool buffer_is_empty_locked(const BoundedBuffer *buf);

/**
 * @brief Standart guvenli uretici ekleme islemi (wait(empty) -> lock -> ekle -> unlock -> post(full)).
 */
bool buffer_put_safe(BoundedBuffer *buf, int item, int tid, const char *thread_id,
                     DeadlockDetector *dd, MetricsCollector *mc, volatile int *running_flag);

/**
 * @brief Standart guvenli tuketici cikarma islemi (wait(full) -> lock -> cikar -> unlock -> post(empty)).
 */
bool buffer_get_safe(BoundedBuffer *buf, int *out_item, int tid, const char *thread_id,
                     DeadlockDetector *dd, MetricsCollector *mc, volatile int *running_flag);

/**
 * @brief Tamponun doluluk ve aktarim istatistiklerini ozet yapiya kopyalar.
 */
void buffer_fill_summary(const BoundedBuffer *buf, BufferMetricsSummary *out_summary);

#endif /* BUFFER_H */
