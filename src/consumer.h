/**
 * @file consumer.h
 * @brief Tuketici (Consumer) ve Aktarici/Boru Hatti (Relay) is parcacigi arayuzu.
 */

#ifndef CONSUMER_H
#define CONSUMER_H

#include "buffer.h"
#include "config_parser.h"
#include "deadlock_detector.h"
#include "metrics.h"

/* Tuketici veya aktarici is parcacigina aktarilan calisma baglami */
typedef struct {
    int tid;                     /* Sistem icindeki is parcacigi indeksi */
    const ThreadConfig *tcfg;    /* Bu is parcaciginin yapilandirmasi */
    BoundedBuffer *in_buf;       /* Verinin tuketilecegi kaynak tampon */
    BoundedBuffer *out_buf;      /* Aktarici ise hedef tampon (saf tuketicide NULL) */
    bool deadlock_mode;          /* true: Deney 3 icin kilitleri eszamanli/zit sirada tut */
    DeadlockDetector *dd;        /* Kilitlenme izleyici */
    MetricsCollector *mc;        /* Performans metrik toplayicisi */
    volatile int *running_flag;  /* Genel calisma bayragi */
} ConsumerArgs;

/**
 * @brief Tuketici / Aktarici is parcaciginin ana giris fonksiyonu (pthread_create icin).
 */
void *consumer_thread_main(void *arg);

#endif /* CONSUMER_H */
