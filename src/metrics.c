/**
 * @file metrics.c
 * @brief Performans metrik toplama, raporlama ve JSON disa aktarma gerceklemesi.
 */

#include "metrics.h"

#include <stdio.h>
#include <string.h>

void metrics_init(MetricsCollector *mc, int thread_count) {
    memset(mc, 0, sizeof(*mc));
    pthread_mutex_init(&mc->lock, NULL);
    mc->thread_count = thread_count;
    mc->start_time_ms = utils_now_ms();
    utils_get_cpu_times(&mc->cpu_start);
}

void metrics_finish(MetricsCollector *mc) {
    mc->end_time_ms = utils_now_ms();
    utils_get_cpu_times(&mc->cpu_end);
}

void metrics_destroy(MetricsCollector *mc) {
    pthread_mutex_destroy(&mc->lock);
}

void metrics_record_produce(MetricsCollector *mc, int tid) {
    if (tid < 0 || tid >= mc->thread_count) {
        return;
    }
    pthread_mutex_lock(&mc->lock);
    mc->threads[tid].produced_count++;
    pthread_mutex_unlock(&mc->lock);
}

void metrics_record_consume(MetricsCollector *mc, int tid) {
    if (tid < 0 || tid >= mc->thread_count) {
        return;
    }
    pthread_mutex_lock(&mc->lock);
    mc->threads[tid].consumed_count++;
    pthread_mutex_unlock(&mc->lock);
}

void metrics_record_lock_wait(MetricsCollector *mc, int tid, double wait_ms) {
    if (tid < 0 || tid >= mc->thread_count) {
        return;
    }
    pthread_mutex_lock(&mc->lock);
    ThreadMetrics *tm = &mc->threads[tid];
    tm->wait_events++;
    tm->lock_wait_ms += wait_ms;
    tm->total_blocked_ms += wait_ms;
    if (wait_ms >= 0.2) {
        tm->block_events++;
    }
    if (wait_ms > tm->max_wait_ms) {
        tm->max_wait_ms = wait_ms;
    }
    pthread_mutex_unlock(&mc->lock);
}

void metrics_record_cond_wait(MetricsCollector *mc, int tid, double wait_ms) {
    if (tid < 0 || tid >= mc->thread_count) {
        return;
    }
    pthread_mutex_lock(&mc->lock);
    ThreadMetrics *tm = &mc->threads[tid];
    tm->wait_events++;
    tm->cond_wait_ms += wait_ms;
    tm->total_blocked_ms += wait_ms;
    if (wait_ms >= 0.2) {
        tm->block_events++;
    }
    if (wait_ms > tm->max_wait_ms) {
        tm->max_wait_ms = wait_ms;
    }
    pthread_mutex_unlock(&mc->lock);
}

void metrics_record_rollback(MetricsCollector *mc, int tid) {
    if (tid < 0 || tid >= mc->thread_count) {
        return;
    }
    pthread_mutex_lock(&mc->lock);
    mc->threads[tid].rollbacks++;
    pthread_mutex_unlock(&mc->lock);
}

void metrics_print_report(const MetricsCollector *mc,
                          const SystemConfig *cfg,
                          const BufferMetricsSummary *buf_stats,
                          const DeadlockMetricsSummary *dl_stats) {
    double elapsed_ms = mc->end_time_ms - mc->start_time_ms;
    if (elapsed_ms < 1.0) {
        elapsed_ms = 1.0;
    }
    double elapsed_sec = elapsed_ms / 1000.0;

    long long total_prod = 0;
    long long total_cons = 0;
    long long total_wait_events = 0;
    long long total_block_events = 0;
    long long total_rollbacks = 0;
    double sum_lock_wait = 0.0;
    double sum_cond_wait = 0.0;
    double sum_blocked = 0.0;
    double global_max_wait = 0.0;

    for (int i = 0; i < mc->thread_count; i++) {
        const ThreadMetrics *tm = &mc->threads[i];
        total_prod += tm->produced_count;
        total_cons += tm->consumed_count;
        total_wait_events += tm->wait_events;
        total_block_events += tm->block_events;
        total_rollbacks += tm->rollbacks;
        sum_lock_wait += tm->lock_wait_ms;
        sum_cond_wait += tm->cond_wait_ms;
        sum_blocked += tm->total_blocked_ms;
        if (tm->max_wait_ms > global_max_wait) {
            global_max_wait = tm->max_wait_ms;
        }
    }

    long long total_ops = total_prod + total_cons;
    double prod_throughput = (double)total_prod / elapsed_sec;
    double cons_throughput = (double)total_cons / elapsed_sec;
    double total_throughput = (double)total_ops / elapsed_sec;

    double avg_wait_per_event = (total_wait_events > 0) ? (sum_blocked / (double)total_wait_events) : 0.0;
    double avg_wait_per_op = (total_ops > 0) ? (sum_blocked / (double)total_ops) : 0.0;
    double avg_blocked_per_thread = (mc->thread_count > 0) ? (sum_blocked / (double)mc->thread_count) : 0.0;
    double avg_blocked_pct = (avg_blocked_per_thread / elapsed_ms) * 100.0;

    double cpu_user = mc->cpu_end.user_ms - mc->cpu_start.user_ms;
    double cpu_sys = mc->cpu_end.system_ms - mc->cpu_start.system_ms;
    double cpu_total = cpu_user + cpu_sys;
    if (cpu_total < 0.0) {
        cpu_total = 0.0;
    }
    int cores = utils_get_cpu_cores();
    double cpu_pct_single = (cpu_total / elapsed_ms) * 100.0;
    double cpu_pct_system = cpu_pct_single / (double)cores;

    long long total_deadlocks = dl_stats->mutex_deadlocks + dl_stats->buffer_circular_waits;
    double dl_per_sec = (double)total_deadlocks / elapsed_sec;
    double dl_per_min = dl_per_sec * 60.0;

    long long total_contentions = 0;
    long long total_acquisitions = 0;
    for (int b = 0; b < cfg->buffer_count; b++) {
        total_contentions += buf_stats[b].lock_contentions;
        total_acquisitions += buf_stats[b].lock_acquisitions;
    }
    double contention_rate = (total_acquisitions > 0)
                                 ? (100.0 * (double)total_contentions / (double)total_acquisitions)
                                 : 0.0;

    printf("\n========================================================================\n");
    printf("                     PERFORMANS VE KILITLENME RAPORU\n");
    printf("========================================================================\n");
    printf("  Gecen Gercek Sure          : %.3f sn\n", elapsed_sec);
    printf("  Toplam Uretilen Oge        : %lld\n", total_prod);
    printf("  Toplam Tuketilen Oge       : %lld\n", total_cons);
    printf("  Uretim Verimi (Throughput) : %.2f oge/sn\n", prod_throughput);
    printf("  Tuketim Verimi (Throughput): %.2f oge/sn\n", cons_throughput);
    printf("  Toplam Islem Verimi        : %.2f islem/sn\n", total_throughput);
    printf("------------------------------------------------------------------------\n");
    printf("  Ort. Bekleme (olay basina) : %.3f ms\n", avg_wait_per_event);
    printf("  Ort. Bekleme (islem basina): %.3f ms\n", avg_wait_per_op);
    printf("  En Uzun Tekil Bekleme      : %.3f ms\n", global_max_wait);
    printf("  Ort. Bloke Suresi / Thread : %.2f ms (%%%.2f)\n", avg_blocked_per_thread, avg_blocked_pct);
    printf("  Toplam Kilit Bekleme       : %.2f ms | Toplam Tampon Bekleme: %.2f ms\n",
           sum_lock_wait, sum_cond_wait);
    printf("  Bloke Olay Sayisi (>0.2ms) : %lld\n", total_block_events);
    printf("------------------------------------------------------------------------\n");
    printf("  CPU Kullanimi (User/Sys)   : %.2f ms / %.2f ms (Toplam: %.2f ms)\n",
           cpu_user, cpu_sys, cpu_total);
    printf("  CPU Yuzdesi                : %%%.2f (tek cekirdek) | %%%.2f (%d cekirdek geneli)\n",
           cpu_pct_single, cpu_pct_system, cores);
    printf("------------------------------------------------------------------------\n");
    printf("  Kilitlenme (Mutex RAG/WFG) : %lld\n", dl_stats->mutex_deadlocks);
    printf("  Tampon Dongusel Bekleme    : %lld\n", dl_stats->buffer_circular_waits);
    printf("  Toplam Kilitlenme Sayisi   : %lld (%.3f /sn | %.2f /dk)\n",
           total_deadlocks, dl_per_sec, dl_per_min);
    if (total_deadlocks > 0) {
        printf("  Ilk Kilitlenme Ani         : %.3f sn\n", dl_stats->first_deadlock_sec);
    }
    printf("  Kurtarma / Rollback Sayisi : %lld (is parcacigi geri alma: %lld)\n",
           dl_stats->total_recoveries, total_rollbacks);
    printf("  Tepe Bloke Thread Sayisi   : %d / %d\n",
           dl_stats->peak_blocked_threads, cfg->thread_count);
    printf("  Kaynak Cekismesi (Mutex)   : %lld / %lld (%%%.2f)\n",
           total_contentions, total_acquisitions, contention_rate);
    printf("------------------------------------------------------------------------\n");
    printf("  TAMPON ISTATISTIKLERI:\n");
    printf("  %-6s %-6s %-10s %-10s %-10s %-10s %-10s\n",
           "Tampon", "Kap.", "Eklenen", "Cikarilan", "Ort.Dolu", "Cekisme", "TepeBekl");
    for (int b = 0; b < cfg->buffer_count; b++) {
        printf("  %-6s %-6d %-10lld %-10lld %-10.2f %-10lld %-10d\n",
               cfg->buffers[b].name, cfg->buffers[b].capacity,
               buf_stats[b].enqueued, buf_stats[b].dequeued,
               buf_stats[b].avg_occupancy, buf_stats[b].lock_contentions,
               buf_stats[b].peak_waiters);
    }
    printf("------------------------------------------------------------------------\n");
    printf("  IS PARCACIGI BAZLI DETAYLAR:\n");
    printf("  %-6s %-9s %-8s %-8s %-10s %-10s %-8s %-6s\n",
           "Kimlik", "Rol", "Uretim", "Tuketim", "Kilit(ms)", "Tamp(ms)", "Bloke%", "GeriAl");
    for (int i = 0; i < cfg->thread_count; i++) {
        const ThreadConfig *tc = &cfg->threads[i];
        const ThreadMetrics *tm = &mc->threads[i];
        const char *role_str = (tc->role == THREAD_PRODUCER)
                                   ? "URETICI"
                                   : (tc->role == THREAD_CONSUMER ? "TUKETICI" : "AKTARICI");
        double pct = (tm->total_blocked_ms / elapsed_ms) * 100.0;
        printf("  %-6s %-9s %-8lld %-8lld %-10.2f %-10.2f %6.2f%%  %-6lld\n",
               tc->id, role_str, tm->produced_count, tm->consumed_count,
               tm->lock_wait_ms, tm->cond_wait_ms, pct, tm->rollbacks);
    }
    printf("========================================================================\n\n");
    fflush(stdout);
}

bool metrics_export_json(const char *json_path,
                         const MetricsCollector *mc,
                         const SystemConfig *cfg,
                         const BufferMetricsSummary *buf_stats,
                         const DeadlockMetricsSummary *dl_stats) {
    if (!json_path || json_path[0] == '\0') {
        return true;
    }

    FILE *fp = fopen(json_path, "w");
    if (!fp) {
        fprintf(stderr, "Hata: JSON metrik dosyasi acilamadi: '%s'\n", json_path);
        return false;
    }

    double elapsed_ms = mc->end_time_ms - mc->start_time_ms;
    if (elapsed_ms < 1.0) {
        elapsed_ms = 1.0;
    }
    double elapsed_sec = elapsed_ms / 1000.0;

    long long total_prod = 0, total_cons = 0, total_wait_events = 0;
    long long total_block_events = 0, total_rollbacks = 0;
    double sum_lock_wait = 0.0, sum_cond_wait = 0.0, sum_blocked = 0.0, global_max_wait = 0.0;

    for (int i = 0; i < mc->thread_count; i++) {
        const ThreadMetrics *tm = &mc->threads[i];
        total_prod += tm->produced_count;
        total_cons += tm->consumed_count;
        total_wait_events += tm->wait_events;
        total_block_events += tm->block_events;
        total_rollbacks += tm->rollbacks;
        sum_lock_wait += tm->lock_wait_ms;
        sum_cond_wait += tm->cond_wait_ms;
        sum_blocked += tm->total_blocked_ms;
        if (tm->max_wait_ms > global_max_wait) {
            global_max_wait = tm->max_wait_ms;
        }
    }

    long long total_ops = total_prod + total_cons;
    double cpu_user = mc->cpu_end.user_ms - mc->cpu_start.user_ms;
    double cpu_sys = mc->cpu_end.system_ms - mc->cpu_start.system_ms;
    double cpu_total = (cpu_user + cpu_sys > 0.0) ? (cpu_user + cpu_sys) : 0.0;
    int cores = utils_get_cpu_cores();
    long long total_deadlocks = dl_stats->mutex_deadlocks + dl_stats->buffer_circular_waits;

    long long total_contentions = 0, total_acquisitions = 0;
    for (int b = 0; b < cfg->buffer_count; b++) {
        total_contentions += buf_stats[b].lock_contentions;
        total_acquisitions += buf_stats[b].lock_acquisitions;
    }

    fprintf(fp, "{\n");
    fprintf(fp, "  \"config_path\": \"");
    for (const char *p = cfg->source_path; *p != '\0'; p++) {
        if (*p == '\\' || *p == '"') {
            fputc('\\', fp);
        }
        fputc(*p, fp);
    }
    fprintf(fp, "\",\n");
    fprintf(fp, "  \"duration_configured_sec\": %d,\n", cfg->duration_sec);
    fprintf(fp, "  \"elapsed_sec\": %.4f,\n", elapsed_sec);
    fprintf(fp, "  \"deadlock_mode\": %s,\n", cfg->deadlock_mode ? "true" : "false");
    fprintf(fp, "  \"recovery_mode\": %s,\n", cfg->recovery_mode ? "true" : "false");
    fprintf(fp, "  \"total_produced\": %lld,\n", total_prod);
    fprintf(fp, "  \"total_consumed\": %lld,\n", total_cons);
    fprintf(fp, "  \"total_ops\": %lld,\n", total_ops);
    fprintf(fp, "  \"produce_throughput_per_sec\": %.4f,\n", (double)total_prod / elapsed_sec);
    fprintf(fp, "  \"consume_throughput_per_sec\": %.4f,\n", (double)total_cons / elapsed_sec);
    fprintf(fp, "  \"total_throughput_per_sec\": %.4f,\n", (double)total_ops / elapsed_sec);
    fprintf(fp, "  \"avg_wait_per_event_ms\": %.4f,\n",
            (total_wait_events > 0) ? (sum_blocked / (double)total_wait_events) : 0.0);
    fprintf(fp, "  \"avg_wait_per_op_ms\": %.4f,\n",
            (total_ops > 0) ? (sum_blocked / (double)total_ops) : 0.0);
    fprintf(fp, "  \"max_wait_ms\": %.4f,\n", global_max_wait);
    fprintf(fp, "  \"avg_blocked_per_thread_ms\": %.4f,\n",
            (mc->thread_count > 0) ? (sum_blocked / (double)mc->thread_count) : 0.0);
    fprintf(fp, "  \"avg_blocked_pct\": %.4f,\n",
            (mc->thread_count > 0) ? ((sum_blocked / (double)mc->thread_count) / elapsed_ms * 100.0) : 0.0);
    fprintf(fp, "  \"total_lock_wait_ms\": %.4f,\n", sum_lock_wait);
    fprintf(fp, "  \"total_cond_wait_ms\": %.4f,\n", sum_cond_wait);
    fprintf(fp, "  \"total_block_events\": %lld,\n", total_block_events);
    fprintf(fp, "  \"cpu_user_ms\": %.4f,\n", cpu_user);
    fprintf(fp, "  \"cpu_system_ms\": %.4f,\n", cpu_sys);
    fprintf(fp, "  \"cpu_total_ms\": %.4f,\n", cpu_total);
    fprintf(fp, "  \"cpu_pct_single_core\": %.4f,\n", (cpu_total / elapsed_ms) * 100.0);
    fprintf(fp, "  \"cpu_pct_system\": %.4f,\n", ((cpu_total / elapsed_ms) * 100.0) / (double)cores);
    fprintf(fp, "  \"cpu_cores\": %d,\n", cores);
    fprintf(fp, "  \"mutex_deadlocks\": %lld,\n", dl_stats->mutex_deadlocks);
    fprintf(fp, "  \"buffer_circular_waits\": %lld,\n", dl_stats->buffer_circular_waits);
    fprintf(fp, "  \"total_deadlocks\": %lld,\n", total_deadlocks);
    fprintf(fp, "  \"deadlocks_per_sec\": %.4f,\n", (double)total_deadlocks / elapsed_sec);
    fprintf(fp, "  \"deadlocks_per_min\": %.4f,\n", ((double)total_deadlocks / elapsed_sec) * 60.0);
    fprintf(fp, "  \"first_deadlock_sec\": %.4f,\n", dl_stats->first_deadlock_sec);
    fprintf(fp, "  \"total_recoveries\": %lld,\n", dl_stats->total_recoveries);
    fprintf(fp, "  \"total_rollbacks\": %lld,\n", total_rollbacks);
    fprintf(fp, "  \"peak_blocked_threads\": %d,\n", dl_stats->peak_blocked_threads);
    fprintf(fp, "  \"total_lock_acquisitions\": %lld,\n", total_acquisitions);
    fprintf(fp, "  \"total_lock_contentions\": %lld,\n", total_contentions);
    fprintf(fp, "  \"contention_rate_pct\": %.4f,\n",
            (total_acquisitions > 0) ? (100.0 * (double)total_contentions / (double)total_acquisitions) : 0.0);

    fprintf(fp, "  \"buffers\": [\n");
    for (int b = 0; b < cfg->buffer_count; b++) {
        fprintf(fp, "    {\"name\": \"%s\", \"capacity\": %d, \"enqueued\": %lld, \"dequeued\": %lld, "
                    "\"avg_occupancy\": %.4f, \"max_occupancy\": %d, \"lock_acquisitions\": %lld, "
                    "\"lock_contentions\": %lld, \"peak_waiters\": %d}%s\n",
                cfg->buffers[b].name, cfg->buffers[b].capacity,
                buf_stats[b].enqueued, buf_stats[b].dequeued,
                buf_stats[b].avg_occupancy, buf_stats[b].max_occupancy,
                buf_stats[b].lock_acquisitions, buf_stats[b].lock_contentions,
                buf_stats[b].peak_waiters,
                (b + 1 < cfg->buffer_count) ? "," : "");
    }
    fprintf(fp, "  ],\n");

    fprintf(fp, "  \"threads\": [\n");
    for (int i = 0; i < cfg->thread_count; i++) {
        const ThreadConfig *tc = &cfg->threads[i];
        const ThreadMetrics *tm = &mc->threads[i];
        const char *role_str = (tc->role == THREAD_PRODUCER)
                                   ? "PRODUCER"
                                   : (tc->role == THREAD_CONSUMER ? "CONSUMER" : "RELAY");
        fprintf(fp, "    {\"id\": \"%s\", \"role\": \"%s\", \"interval_ms\": %d, "
                    "\"produced\": %lld, \"consumed\": %lld, \"lock_wait_ms\": %.4f, "
                    "\"cond_wait_ms\": %.4f, \"total_blocked_ms\": %.4f, "
                    "\"blocked_pct\": %.4f, \"max_wait_ms\": %.4f, \"rollbacks\": %lld}%s\n",
                tc->id, role_str, tc->interval_ms,
                tm->produced_count, tm->consumed_count,
                tm->lock_wait_ms, tm->cond_wait_ms, tm->total_blocked_ms,
                (tm->total_blocked_ms / elapsed_ms) * 100.0,
                tm->max_wait_ms, tm->rollbacks,
                (i + 1 < cfg->thread_count) ? "," : "");
    }
    fprintf(fp, "  ]\n");
    fprintf(fp, "}\n");

    fclose(fp);
    return true;
}
