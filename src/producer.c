/**
 * @file producer.c
 * @brief Uretici (Producer) is parcacigi gerceklemesi.
 *
 * Her uretici is parcacigi, yapilandirmada belirtilen milisaniye araligiyla
 * benzersiz tamsayi degerleri uretir ve hedef sinirli tampona senkronize
 * bicimde ekler. Tampon doluysa bos yer acilana kadar bloke olur.
 */

#include "producer.h"
#include "utils.h"

void *producer_thread_main(void *arg) {
    ProducerArgs *pa = (ProducerArgs *)arg;
    const ThreadConfig *tc = pa->tcfg;
    int seq = 1;

    log_event(LOG_CAT_SYSTEM, "Uretici %s baslatildi -> %s (aralik: %d ms)",
              tc->id, pa->out_buf->name, tc->interval_ms);

    while (*pa->running_flag) {
        /* Uretim suresini simule et (sleep) */
        dd_set_thread_state(pa->dd, pa->tid, STATE_SLEEPING, -1);
        utils_sleep_ms(tc->interval_ms);
        if (!*pa->running_flag) {
            break;
        }

        /* Benzersiz tamsayi oge olustur: (uretici_no * 100000) + sira_no */
        int item = (pa->tid + 1) * 100000 + seq;

        /* Paylasilan tampona guvenli ekleme yap */
        if (!buffer_put_safe(pa->out_buf, item, pa->tid, tc->id,
                             pa->dd, pa->mc, pa->running_flag)) {
            break;
        }
        seq++;
    }

    dd_set_thread_state(pa->dd, pa->tid, STATE_TERMINATED, -1);
    return NULL;
}
