/**
 * @file producer.h
 * @brief Uretici (Producer) is parcacigi arayuzu.
 */

#ifndef PRODUCER_H
#define PRODUCER_H

#include "buffer.h"
#include "config_parser.h"
#include "deadlock_detector.h"
#include "metrics.h"

/* Uretici is parcacigina aktarilan calisma baglami */
typedef struct {
    int tid;                     /* Sistem icindeki is parcacigi indeksi */
    const ThreadConfig *tcfg;    /* Bu is parcaciginin yapilandirmasi */
    BoundedBuffer *out_buf;      /* Uretim yapilacak hedef tampon */
    DeadlockDetector *dd;        /* Kilitlenme izleyici */
    MetricsCollector *mc;        /* Performans metrik toplayicisi */
    volatile int *running_flag;  /* Genel calisma bayragi */
} ProducerArgs;

/**
 * @brief Uretici is parcaciginin ana giris fonksiyonu (pthread_create icin).
 */
void *producer_thread_main(void *arg);

#endif /* PRODUCER_H */
