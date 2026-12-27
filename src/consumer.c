/**
 * @file consumer.c
 * @brief Tuketici (Consumer) ve Aktarici (Relay) is parcacigi gerceklemesi.
 *
 * Uc calisma senaryosunu destekler:
 *   1. Saf Tuketici (A>C1): Kaynak tampondan veri alir, isleme suresini sleep ile
 *      simule eder ve veriyi tampondan siler.
 *   2. Guvenli Aktarici (B>C3>A, normal mod): Once kaynak tampon kilidini alip veriyi
 *      cikarir ve kilidi BIRAKIR; veriyi isler (sleep), sonra hedef tampona ekler.
 *      Iki kilit ayni anda tutulmadigindan kilit duzeyinde kilitlenme olusmaz.
 *   3. Yapay Kilitlenme Modu (Deney 3, deadlock_mode=true): Aktarici is parcaciklari
 *      kaynak tampon kilidini TUTARKEN islem yapip hedef tampon kilidini ister.
 *      A>C1>B (once A sonra B) ve B>C3>A (once B sonra A) zit kilit sirasiyla gercek
 *      dongusel bekleme (deadlock) olusturur; DeadlockDetector tarafindan tespit
 *      edilir ve kurtarma aciksa kurban geri almasi (rollback) ile cozulur.
 */

#include "consumer.h"
#include "utils.h"

#include <errno.h>

/**
 * @brief Saf tuketici dongusu: tampondan veri alir ve sleep ile islemeyi simule eder.
 */
static void run_pure_consumer(ConsumerArgs *ca) {
    const ThreadConfig *tc = ca->tcfg;
    log_event(LOG_CAT_SYSTEM, "Tuketici %s baslatildi <- %s (sure: %d ms)",
              tc->id, ca->in_buf->name, tc->interval_ms);

    while (*ca->running_flag) {
        int item = 0;
        if (!buffer_get_safe(ca->in_buf, &item, ca->tid, tc->id,
                             ca->dd, ca->mc, ca->running_flag)) {
            break;
        }
        /* Alinan verinin islenmesini/hesaplanmasini simule et */
        dd_set_thread_state(ca->dd, ca->tid, STATE_SLEEPING, -1);
        utils_sleep_ms(tc->interval_ms);
    }
}

/**
 * @brief Guvenli aktarici (boru hatti) dongusu: kilitleri ardisik olarak alip birakir.
 */
static void run_safe_relay(ConsumerArgs *ca) {
    const ThreadConfig *tc = ca->tcfg;
    log_event(LOG_CAT_SYSTEM, "Aktarici %s baslatildi: %s -> %s -> %s (sure: %d ms, guvenli mod)",
              tc->id, ca->in_buf->name, tc->id, ca->out_buf->name, tc->interval_ms);

    while (*ca->running_flag) {
        int item = 0;
        if (!buffer_get_safe(ca->in_buf, &item, ca->tid, tc->id,
                             ca->dd, ca->mc, ca->running_flag)) {
            break;
        }

        /* Tuketilen veriyi isleme simule edilir (kilit tutulmaz) */
        dd_set_thread_state(ca->dd, ca->tid, STATE_SLEEPING, -1);
        utils_sleep_ms(tc->interval_ms);
        if (!*ca->running_flag) {
            break;
        }

        /* Islenen veriyi donusturup hedef tampona ekle */
        int transformed = item + 1000;
        if (!buffer_put_safe(ca->out_buf, transformed, ca->tid, tc->id,
                             ca->dd, ca->mc, ca->running_flag)) {
            break;
        }
    }
}

/**
 * @brief Yapay kilitlenme modunda aktarici dongusu (Deney 3).
 *
 * A>C1>B: once A_MUTEX kilidini alir, tutarken B_MUTEX kilidini ister.
 * B>C3>A: once B_MUTEX kilidini alir, tutarken A_MUTEX kilidini ister.
 *
 * Veri tutarliligi garantisi: Kaynak tampondan oge yalnizca her iki kilit de
 * basariyla alindiginda ve hedef tamponda bos yer bulundugunda cikarilir.
 * Kurban secilip geri alma (rollback) yapildiginda hicbir veri kaybolmaz.
 */
static void run_deadlock_relay(ConsumerArgs *ca) {
    const ThreadConfig *tc = ca->tcfg;
    BoundedBuffer *in_buf = ca->in_buf;
    BoundedBuffer *out_buf = ca->out_buf;
    int step = 0;

    log_event(LOG_CAT_SYSTEM,
              "Aktarici %s baslatildi: %s -> %s -> %s (sure: %d ms, YAPAY KILITLENME MODU: once %s_MUTEX sonra %s_MUTEX)",
              tc->id, in_buf->name, tc->id, out_buf->name, tc->interval_ms,
              in_buf->name, out_buf->name);

    int hold_ms = tc->interval_ms / 2;
    if (hold_ms < 3) {
        hold_ms = 3;
    }
    int rest_ms = tc->interval_ms - hold_ms;
    if (rest_ms < 1) {
        rest_ms = 1;
    }

    while (*ca->running_flag) {
        step++;

        /* 1. Kaynak tamponda veri olmasini bekle */
        if (!buffer_wait_full(in_buf, ca->tid, ca->dd, ca->mc, ca->running_flag)) {
            break;
        }

        /* 2. Ilk kilidi al (in_buf->mutex) */
        LockResult lr1 = buffer_lock_interruptible(in_buf, ca->tid, tc->id,
                                                   ca->dd, ca->mc, ca->running_flag);
        if (lr1 != LOCK_ACQUIRED) {
            sem_post(&in_buf->full_slots);
            if (lr1 == LOCK_ABORTED_VICTIM) {
                dd_clear_victim(ca->dd, ca->tid);
                metrics_record_rollback(ca->mc, ca->tid);
                utils_sleep_ms(6 + ((ca->tid * 5 + step * 3) % 10));
                continue;
            }
            break;
        }

        /*
         * 3. Ilk kilidi TUTARKEN kisa sure bekle (isleme asamasi):
         *    Zit yondaki aktarici (orn. B->A) kendi ilk kilidini (B_MUTEX) bu pencerede
         *    alarak gercek bir "Tut ve Bekle + Dongusel Bekleme" durumu olusturur.
         */
        utils_sleep_ms(hold_ms);

        if (!*ca->running_flag) {
            buffer_unlock(in_buf, ca->tid, tc->id, ca->dd);
            sem_post(&in_buf->full_slots);
            break;
        }

        /* 4. Ilk kilidi birakmadan ikinci kilidi (out_buf->mutex) talep et! */
        LockResult lr2 = buffer_lock_interruptible(out_buf, ca->tid, tc->id,
                                                   ca->dd, ca->mc, ca->running_flag);
        if (lr2 == LOCK_ABORTED_VICTIM) {
            /* Kilitlenme detektoru bu is parcacigini kurban secti -> temiz geri alma (rollback) */
            log_event(LOG_CAT_RECOVERY,
                      "Is parcacigi %s geri alma (rollback) uyguluyor: %s_MUTEX kilidi birakildi, %s_MUTEX talebi iptal edildi",
                      tc->id, in_buf->name, out_buf->name);
            buffer_unlock(in_buf, ca->tid, tc->id, ca->dd);
            sem_post(&in_buf->full_slots);
            dd_clear_victim(ca->dd, ca->tid);
            metrics_record_rollback(ca->mc, ca->tid);

            /* Diger is parcaciginin kilidi alip ilerlemesi icin kisa geri cekilme (backoff) */
            dd_set_thread_state(ca->dd, ca->tid, STATE_SLEEPING, -1);
            utils_sleep_ms(8 + ((ca->tid * 7 + step * 5) % 12));
            continue;
        }

        if (lr2 != LOCK_ACQUIRED) {
            buffer_unlock(in_buf, ca->tid, tc->id, ca->dd);
            sem_post(&in_buf->full_slots);
            break;
        }

        /* 5. Her iki kilit de alindi: hedef tamponda bos yer varsa atomik aktarim yap */
        if (sem_trywait(&out_buf->empty_slots) == 0) {
            int item = 0;
            int in_occ = buffer_dequeue_locked(in_buf, &item);
            log_event(LOG_CAT_CONSUME,
                      "Is parcacigi %s, %s tamponundan oge #%d tuketti (doluluk: %d/%d)",
                      tc->id, in_buf->name, item, in_occ, in_buf->capacity);

            int transformed = item + 1000;
            int out_occ = buffer_enqueue_locked(out_buf, transformed);
            log_event(LOG_CAT_PRODUCE,
                      "Is parcacigi %s, %s tamponuna oge #%d ekledi (doluluk: %d/%d)",
                      tc->id, out_buf->name, transformed, out_occ, out_buf->capacity);

            buffer_unlock(out_buf, ca->tid, tc->id, ca->dd);
            buffer_unlock(in_buf, ca->tid, tc->id, ca->dd);

            sem_post(&in_buf->empty_slots);
            sem_post(&out_buf->full_slots);

            metrics_record_consume(ca->mc, ca->tid);
            metrics_record_produce(ca->mc, ca->tid);

            dd_set_thread_state(ca->dd, ca->tid, STATE_SLEEPING, -1);
            utils_sleep_ms(rest_ms);
        } else {
            /* Hedef tampon anlik doluysa kilitleri birak, ogeyi geri koy ve kisa bekle */
            buffer_unlock(out_buf, ca->tid, tc->id, ca->dd);
            buffer_unlock(in_buf, ca->tid, tc->id, ca->dd);
            sem_post(&in_buf->full_slots);

            dd_set_thread_state(ca->dd, ca->tid, STATE_WAIT_NOT_FULL, out_buf->id);
            utils_sleep_ms(3);
            metrics_record_cond_wait(ca->mc, ca->tid, 3.0);
        }
    }
}

void *consumer_thread_main(void *arg) {
    ConsumerArgs *ca = (ConsumerArgs *)arg;
    const ThreadConfig *tc = ca->tcfg;

    if (tc->role == THREAD_CONSUMER || ca->out_buf == NULL) {
        run_pure_consumer(ca);
    } else if (ca->deadlock_mode && ca->in_buf != ca->out_buf) {
        run_deadlock_relay(ca);
    } else {
        run_safe_relay(ca);
    }

    dd_set_thread_state(ca->dd, ca->tid, STATE_TERMINATED, -1);
    return NULL;
}
