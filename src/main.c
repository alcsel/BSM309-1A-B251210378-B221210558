/**
 * @file main.c
 * @brief BSM 309 Isletim Sistemleri Projesi — Coklu Is Parcacikli Uretici-Tuketici,
 *        Senkronizasyon, Kilitlenme (Deadlock) Tespiti ve Performans Analiz Sistemi.
 *
 * Kullanim:
 *   ./os_proje <yapilandirma_dosyasi> [secenekler]
 *
 * Secenekler:
 *   --log-file <yol>      Tum olaylari belirtilen log dosyasina kaydeder
 *   --log-level <duzey>   Log duzeyi: full (varsayilan), normal, summary
 *   --quiet-stdout        Dosyaya tam log yazarken terminale yalnizca ozet/kilitlenme yazar
 *   --metrics-json <yol>  Performans sonuclarini JSON olarak kaydeder
 *   --deadlock-mode       Aktarici is parcaciklarini yapay kilitlenme modunda calistirir
 *   --no-recovery         Kilitlenme tespitinde otomatik kurban geri almasini kapatir
 *   --duration <sn>       Yapilandirma dosyasindaki t degerini gecersiz kilar
 *   --check-ms <ms>       Kilitlenme detektorunun tarama periyodu (varsayilan: 50 ms)
 */

#include "buffer.h"
#include "config_parser.h"
#include "consumer.h"
#include "deadlock_detector.h"
#include "metrics.h"
#include "producer.h"
#include "utils.h"

#include <pthread.h>
#include <signal.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Global calisma bayragi (SIGINT veya sure bitiminde 0 yapilir) */
static volatile int g_running = 1;

/**
 * @brief Ctrl+C (SIGINT) alindiginda sistemin duzgun sonlanmasini saglar.
 */
static void handle_sigint(int sig) {
    (void)sig;
    g_running = 0;
}

/**
 * @brief Komut satiri kullanim kilavuzunu ekrana yazdirir.
 */
static void print_usage(const char *prog) {
    printf("Kullanim: %s <yapilandirma_dosyasi> [secenekler]\n\n", prog);
    printf("Secenekler:\n");
    printf("  --log-file <yol>      Olay loglarini dosyaya yazar\n");
    printf("  --log-level <duzey>   full (varsayilan) | normal | summary\n");
    printf("  --quiet-stdout        Dosya logu acikken terminal ciktisini ozet tutar\n");
    printf("  --metrics-json <yol>  Performans sonuclarini JSON dosyasina aktarir\n");
    printf("  --deadlock-mode       Yapay kilitlenme modunu etkinlestirir (Deney 3)\n");
    printf("  --no-recovery         Kilitlenme kurtarma (rollback) mekanizmasini kapatir\n");
    printf("  --duration <sn>       Calisma suresini (sn) gecersiz kilar\n");
    printf("  --check-ms <ms>       Deadlock tarama araligi (varsayilan: 50 ms)\n");
    printf("  -h, --help            Bu yardim mesajini gosterir\n");
}

int main(int argc, char **argv) {
    utils_init();
    signal(SIGINT, handle_sigint);

    if (argc < 2) {
        print_usage(argv[0]);
        return EXIT_FAILURE;
    }

    const char *config_path = NULL;
    const char *log_file_path = NULL;
    const char *metrics_json_path = NULL;
    LogLevel log_level = LOG_LEVEL_FULL;
    bool echo_stdout = true;
    bool force_deadlock_mode = false;
    bool force_no_recovery = false;
    int override_duration = 0;
    int check_interval_ms = 50;

    /* Komut satiri argumanlarini ayristir */
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-h") == 0 || strcmp(argv[i], "--help") == 0) {
            print_usage(argv[0]);
            return EXIT_SUCCESS;
        } else if (strcmp(argv[i], "--log-file") == 0 && i + 1 < argc) {
            log_file_path = argv[++i];
        } else if (strcmp(argv[i], "--metrics-json") == 0 && i + 1 < argc) {
            metrics_json_path = argv[++i];
        } else if (strcmp(argv[i], "--log-level") == 0 && i + 1 < argc) {
            const char *lvl = argv[++i];
            if (strcmp(lvl, "full") == 0) {
                log_level = LOG_LEVEL_FULL;
            } else if (strcmp(lvl, "normal") == 0) {
                log_level = LOG_LEVEL_NORMAL;
            } else if (strcmp(lvl, "summary") == 0) {
                log_level = LOG_LEVEL_SUMMARY;
            } else {
                fprintf(stderr, "Hata: Gecersiz log duzeyi '%s' (full|normal|summary).\n", lvl);
                return EXIT_FAILURE;
            }
        } else if (strcmp(argv[i], "--quiet-stdout") == 0) {
            echo_stdout = false;
        } else if (strcmp(argv[i], "--deadlock-mode") == 0) {
            force_deadlock_mode = true;
        } else if (strcmp(argv[i], "--no-recovery") == 0) {
            force_no_recovery = true;
        } else if (strcmp(argv[i], "--duration") == 0 && i + 1 < argc) {
            override_duration = atoi(argv[++i]);
        } else if (strcmp(argv[i], "--check-ms") == 0 && i + 1 < argc) {
            check_interval_ms = atoi(argv[++i]);
        } else if (argv[i][0] == '-') {
            fprintf(stderr, "Hata: Bilinmeyen secenek '%s'\n", argv[i]);
            print_usage(argv[0]);
            return EXIT_FAILURE;
        } else {
            config_path = argv[i];
        }
    }

    if (!config_path) {
        fprintf(stderr, "Hata: Yapilandirma dosyasi belirtilmedi.\n");
        print_usage(argv[0]);
        return EXIT_FAILURE;
    }

    /* 1. Yapilandirma dosyasini yukle ve dogrula */
    SystemConfig cfg;
    if (!config_load(config_path, &cfg)) {
        return EXIT_FAILURE;
    }
    if (force_deadlock_mode) {
        cfg.deadlock_mode = true;
    }
    if (force_no_recovery) {
        cfg.recovery_mode = false;
    }
    if (override_duration > 0) {
        cfg.duration_sec = override_duration;
    }

    config_print_summary(&cfg);

    /* 2. Loglayiciyi baslat */
    if (!logger_init(log_file_path, log_level, echo_stdout)) {
        fprintf(stderr, "Hata: Log dosyasi olusturulamadi: '%s'\n", log_file_path);
        return EXIT_FAILURE;
    }

    /* 3. Paylasilan sinirli tamponlari olustur */
    BoundedBuffer buffers[MAX_BUFFERS];
    for (int b = 0; b < cfg.buffer_count; b++) {
        if (!buffer_init(&buffers[b], b, cfg.buffers[b].name, cfg.buffers[b].capacity)) {
            for (int k = 0; k < b; k++) {
                buffer_destroy(&buffers[k]);
            }
            logger_close();
            return EXIT_FAILURE;
        }
    }

    /* 4. Metrik toplayiciyi ve kilitlenme tespit modulunu baslat */
    MetricsCollector metrics;
    metrics_init(&metrics, cfg.thread_count);

    DeadlockDetector detector;
    dd_init(&detector, &cfg, &g_running, check_interval_ms);
    if (!dd_start(&detector)) {
        for (int b = 0; b < cfg.buffer_count; b++) {
            buffer_destroy(&buffers[b]);
        }
        dd_destroy(&detector);
        metrics_destroy(&metrics);
        logger_close();
        return EXIT_FAILURE;
    }

    /* 5. Uretici, tuketici ve aktarici is parcaciklarini olustur */
    pthread_t workers[MAX_THREADS];
    bool worker_started[MAX_THREADS];
    ProducerArgs pargs[MAX_THREADS];
    ConsumerArgs cargs[MAX_THREADS];
    memset(worker_started, 0, sizeof(worker_started));

    log_event(LOG_CAT_SYSTEM, "Simulasyon baslatiliyor (%d is parcacigi, %d sn)...",
              cfg.thread_count, cfg.duration_sec);

    for (int i = 0; i < cfg.thread_count; i++) {
        const ThreadConfig *tc = &cfg.threads[i];
        int rc = 0;
        if (tc->role == THREAD_PRODUCER) {
            pargs[i].tid = i;
            pargs[i].tcfg = tc;
            pargs[i].out_buf = &buffers[tc->out_buf_idx];
            pargs[i].dd = &detector;
            pargs[i].mc = &metrics;
            pargs[i].running_flag = &g_running;
            rc = pthread_create(&workers[i], NULL, producer_thread_main, &pargs[i]);
        } else {
            cargs[i].tid = i;
            cargs[i].tcfg = tc;
            cargs[i].in_buf = &buffers[tc->in_buf_idx];
            cargs[i].out_buf = (tc->out_buf_idx >= 0) ? &buffers[tc->out_buf_idx] : NULL;
            cargs[i].deadlock_mode = cfg.deadlock_mode;
            cargs[i].dd = &detector;
            cargs[i].mc = &metrics;
            cargs[i].running_flag = &g_running;
            rc = pthread_create(&workers[i], NULL, consumer_thread_main, &cargs[i]);
        }

        if (rc != 0) {
            fprintf(stderr, "Hata: Is parcacigi '%s' baslatilamadi (kod: %d).\n", tc->id, rc);
            g_running = 0;
            break;
        }
        worker_started[i] = true;
    }

    /* 6. Yapilandirilmis sure boyunca ana is parcaciginda bekle (100 ms adimlarla) */
    double end_target_ms = utils_now_ms() + (double)cfg.duration_sec * 1000.0;
    while (g_running && utils_now_ms() < end_target_ms) {
        double rem = end_target_ms - utils_now_ms();
        int step_ms = (rem > 100.0) ? 100 : (int)rem;
        if (step_ms > 0) {
            utils_sleep_ms(step_ms);
        }
    }

    /* 7. Temiz kapanis: bayragi indir, tum is parcaciklarini birlestir (join) */
    g_running = 0;
    log_event(LOG_CAT_SYSTEM, "Calisma suresi tamamlandi; is parcaciklari sonlandiriliyor...");

    for (int i = 0; i < cfg.thread_count; i++) {
        if (worker_started[i]) {
            pthread_join(workers[i], NULL);
        }
    }
    dd_stop(&detector);
    metrics_finish(&metrics);

    /* 8. Performans ve kilitlenme ozetlerini topla, yazdir ve JSON'a aktar */
    DeadlockMetricsSummary dl_summary;
    BufferMetricsSummary buf_summaries[MAX_BUFFERS];
    memset(&dl_summary, 0, sizeof(dl_summary));
    memset(buf_summaries, 0, sizeof(buf_summaries));

    dd_get_summary(&detector, &dl_summary, buf_summaries);
    for (int b = 0; b < cfg.buffer_count; b++) {
        buffer_fill_summary(&buffers[b], &buf_summaries[b]);
    }

    metrics_print_report(&metrics, &cfg, buf_summaries, &dl_summary);
    if (metrics_json_path != NULL) {
        if (metrics_export_json(metrics_json_path, &metrics, &cfg, buf_summaries, &dl_summary)) {
            printf("Metrikler JSON dosyasina kaydedildi: %s\n", metrics_json_path);
        }
    }

    /* 9. Tum kaynaklari serbest birak */
    for (int b = 0; b < cfg.buffer_count; b++) {
        buffer_destroy(&buffers[b]);
    }
    dd_destroy(&detector);
    metrics_destroy(&metrics);
    logger_close();

    return EXIT_SUCCESS;
}
