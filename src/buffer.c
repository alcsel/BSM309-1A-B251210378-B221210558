/**
 * @file buffer.c
 * @brief Paylasilan sinirli tampon ve POSIX mutex/semafor senkronizasyon gerceklemesi.
 */

#define _GNU_SOURCE
#include "buffer.h"
#include "utils.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>

/* Kapanis ve kurban kontrollerine hizli tepki icin zaman asimi dilimi (ms) */
#define WAIT_SLICE_MS 40

bool buffer_init(BoundedBuffer *buf, int id, const char *name, int capacity) {
    if (!buf || capacity <= 0) {
        return false;
    }
    memset(buf, 0, sizeof(*buf));
    buf->id = id;
    snprintf(buf->name, sizeof(buf->name), "%s", name);
    buf->capacity = capacity;
    buf->items = (int *)calloc((size_t)capacity, sizeof(int));
    if (!buf->items) {
        fprintf(stderr, "Hata: Tampon '%s' icin bellek ayrilamadi.\n", name);
        return false;
    }

    if (pthread_mutex_init(&buf->mutex, NULL) != 0) {
        free(buf->items);
        buf->items = NULL;
        return false;
    }
    if (sem_init(&buf->empty_slots, 0, (unsigned int)capacity) != 0) {
        pthread_mutex_destroy(&buf->mutex);
        free(buf->items);
        buf->items = NULL;
        return false;
    }
    if (sem_init(&buf->full_slots, 0, 0) != 0) {
        sem_destroy(&buf->empty_slots);
        pthread_mutex_destroy(&buf->mutex);
        free(buf->items);
        buf->items = NULL;
        return false;
    }
    return true;
}

void buffer_destroy(BoundedBuffer *buf) {
    if (!buf) {
        return;
    }
    sem_destroy(&buf->full_slots);
    sem_destroy(&buf->empty_slots);
    pthread_mutex_destroy(&buf->mutex);
    free(buf->items);
    buf->items = NULL;
}

bool buffer_wait_empty(BoundedBuffer *buf, int tid, DeadlockDetector *dd,
                       MetricsCollector *mc, volatile int *running_flag) {
    /* Hizli yol: tamponda halihazirda bos yer varsa bloke olmadan devam et */
    if (sem_trywait(&buf->empty_slots) == 0) {
        metrics_record_cond_wait(mc, tid, 0.0);
        return true;
    }

    double t0 = utils_now_ms();
    dd_set_thread_state(dd, tid, STATE_WAIT_NOT_FULL, buf->id);

    while (*running_flag) {
        struct timespec ts;
        utils_make_abs_timeout(&ts, WAIT_SLICE_MS);
        int rc = sem_timedwait(&buf->empty_slots, &ts);
        if (rc == 0) {
            double waited = utils_now_ms() - t0;
            dd_set_thread_state(dd, tid, STATE_RUNNING, -1);
            metrics_record_cond_wait(mc, tid, waited);
            return true;
        }
        if (errno != ETIMEDOUT && errno != EINTR) {
            break;
        }
    }

    /* Kapanis anina kadar gecen gercek bloke suresini kaydet */
    metrics_record_cond_wait(mc, tid, utils_now_ms() - t0);
    dd_set_thread_state(dd, tid, STATE_TERMINATED, -1);
    return false;
}

bool buffer_wait_full(BoundedBuffer *buf, int tid, DeadlockDetector *dd,
                      MetricsCollector *mc, volatile int *running_flag) {
    /* Hizli yol: tamponda halihazirda veri varsa bloke olmadan devam et */
    if (sem_trywait(&buf->full_slots) == 0) {
        metrics_record_cond_wait(mc, tid, 0.0);
        return true;
    }

    double t0 = utils_now_ms();
    dd_set_thread_state(dd, tid, STATE_WAIT_NOT_EMPTY, buf->id);

    while (*running_flag) {
        struct timespec ts;
        utils_make_abs_timeout(&ts, WAIT_SLICE_MS);
        int rc = sem_timedwait(&buf->full_slots, &ts);
        if (rc == 0) {
            double waited = utils_now_ms() - t0;
            dd_set_thread_state(dd, tid, STATE_RUNNING, -1);
            metrics_record_cond_wait(mc, tid, waited);
            return true;
        }
        if (errno != ETIMEDOUT && errno != EINTR) {
            break;
        }
    }

    metrics_record_cond_wait(mc, tid, utils_now_ms() - t0);
    dd_set_thread_state(dd, tid, STATE_TERMINATED, -1);
    return false;
}

LockResult buffer_lock_interruptible(BoundedBuffer *buf, int tid, const char *thread_id,
                                     DeadlockDetector *dd, MetricsCollector *mc,
                                     volatile int *running_flag) {
    double t0 = utils_now_ms();

    /* RAG'a istek kenari ekle: tid -> buf_MUTEX */
    dd_on_lock_request(dd, tid, buf->id);

    while (*running_flag) {
        /* Kilitlenme detektoru bu is parcacigini kurban sectiyse kilidi istemekten vazgec */
        if (dd_is_victim(dd, tid)) {
            double waited = utils_now_ms() - t0;
            dd_on_lock_cancel(dd, tid, buf->id);
            metrics_record_lock_wait(mc, tid, waited);
            return LOCK_ABORTED_VICTIM;
        }

        struct timespec ts;
        utils_make_abs_timeout(&ts, WAIT_SLICE_MS);
        int rc = pthread_mutex_timedlock(&buf->mutex, &ts);
        if (rc == 0) {
            double waited = utils_now_ms() - t0;
            /* RAG'da istek kenarini tahsis kenarina cevir: buf_MUTEX -> tid */
            dd_on_lock_acquired(dd, tid, buf->id, waited);
            metrics_record_lock_wait(mc, tid, waited);
            log_event(LOG_CAT_SYNC, "Is parcacigi %s, %s_MUTEX kilidini aldi", thread_id, buf->name);
            return LOCK_ACQUIRED;
        }
        if (rc != ETIMEDOUT) {
            break;
        }
    }

    double waited = utils_now_ms() - t0;
    dd_on_lock_cancel(dd, tid, buf->id);
    metrics_record_lock_wait(mc, tid, waited);
    return LOCK_STOPPED;
}

void buffer_unlock(BoundedBuffer *buf, int tid, const char *thread_id, DeadlockDetector *dd) {
    int occ = buf->count;
    /*
     * Onemli sira: RAG tahsis kaydi mutex birakilmadan HEMEN ONCE temizlenir.
     * Boylece baska bir is parcacigi mutex'i alip yeni sahip olarak yazdiginda
     * eski sahibin kaydi ezmesi (race condition) imkansiz hale gelir.
     */
    dd_on_lock_released(dd, tid, buf->id, occ);
    pthread_mutex_unlock(&buf->mutex);
    log_event(LOG_CAT_SYNC, "Is parcacigi %s, %s_MUTEX kilidini birakti", thread_id, buf->name);
}

bool buffer_is_full_locked(const BoundedBuffer *buf) {
    return (buf->count >= buf->capacity);
}

bool buffer_is_empty_locked(const BoundedBuffer *buf) {
    return (buf->count <= 0);
}

int buffer_enqueue_locked(BoundedBuffer *buf, int item) {
    buf->items[buf->in] = item;
    buf->in = (buf->in + 1) % buf->capacity;
    buf->count++;
    buf->total_enqueued++;
    if (buf->count > buf->max_occupancy) {
        buf->max_occupancy = buf->count;
    }
    buf->occupancy_sum += buf->count;
    buf->occupancy_samples++;
    return buf->count;
}

int buffer_dequeue_locked(BoundedBuffer *buf, int *out_item) {
    int val = buf->items[buf->out];
    buf->items[buf->out] = 0; /* Silinen veriyi sifirla */
    buf->out = (buf->out + 1) % buf->capacity;
    buf->count--;
    buf->total_dequeued++;
    buf->occupancy_sum += buf->count;
    buf->occupancy_samples++;
    if (out_item) {
        *out_item = val;
    }
    return buf->count;
}

bool buffer_put_safe(BoundedBuffer *buf, int item, int tid, const char *thread_id,
                     DeadlockDetector *dd, MetricsCollector *mc, volatile int *running_flag) {
    /*
     * Semafor sirasi kritiktir (BSM 309 Slayt 78):
     * Once wait(empty_slots), sonra lock(mutex) alinir.
     * Tersi yapilirsa tampon doluyken mutex tutulur ve kilitlenme olusur.
     */
    if (!buffer_wait_empty(buf, tid, dd, mc, running_flag)) {
        return false;
    }

    LockResult lr = buffer_lock_interruptible(buf, tid, thread_id, dd, mc, running_flag);
    if (lr != LOCK_ACQUIRED) {
        sem_post(&buf->empty_slots);
        return false;
    }

    int occ = buffer_enqueue_locked(buf, item);
    log_event(LOG_CAT_PRODUCE,
              "Is parcacigi %s, %s tamponuna oge #%d ekledi (doluluk: %d/%d)",
              thread_id, buf->name, item, occ, buf->capacity);

    buffer_unlock(buf, tid, thread_id, dd);
    sem_post(&buf->full_slots);
    metrics_record_produce(mc, tid);
    return true;
}

bool buffer_get_safe(BoundedBuffer *buf, int *out_item, int tid, const char *thread_id,
                     DeadlockDetector *dd, MetricsCollector *mc, volatile int *running_flag) {
    if (!buffer_wait_full(buf, tid, dd, mc, running_flag)) {
        return false;
    }

    LockResult lr = buffer_lock_interruptible(buf, tid, thread_id, dd, mc, running_flag);
    if (lr != LOCK_ACQUIRED) {
        sem_post(&buf->full_slots);
        return false;
    }

    int item = 0;
    int occ = buffer_dequeue_locked(buf, &item);
    log_event(LOG_CAT_CONSUME,
              "Is parcacigi %s, %s tamponundan oge #%d tuketti (doluluk: %d/%d)",
              thread_id, buf->name, item, occ, buf->capacity);

    buffer_unlock(buf, tid, thread_id, dd);
    sem_post(&buf->empty_slots);
    metrics_record_consume(mc, tid);
    if (out_item) {
        *out_item = item;
    }
    return true;
}

void buffer_fill_summary(const BoundedBuffer *buf, BufferMetricsSummary *out_summary) {
    if (!buf || !out_summary) {
        return;
    }
    out_summary->enqueued = buf->total_enqueued;
    out_summary->dequeued = buf->total_dequeued;
    out_summary->max_occupancy = buf->max_occupancy;
    out_summary->avg_occupancy = (buf->occupancy_samples > 0)
                                     ? ((double)buf->occupancy_sum / (double)buf->occupancy_samples)
                                     : 0.0;
}
