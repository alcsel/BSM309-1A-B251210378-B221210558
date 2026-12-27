/**
 * @file deadlock_detector.c
 * @brief RAG, WFG (DFS cevrim tespiti), tampon seviyesi dongusel bekleme,
 *        bloke is parcacigi takibi, kaynak cekismesi ve kurban kurtarma gerceklemesi.
 */

#include "deadlock_detector.h"
#include "utils.h"

#include <stdio.h>
#include <string.h>

void dd_init(DeadlockDetector *dd, const SystemConfig *cfg, volatile int *running_flag, int check_interval_ms) {
    memset(dd, 0, sizeof(*dd));
    pthread_mutex_init(&dd->lock, NULL);
    dd->cfg = cfg;
    dd->running_flag = running_flag;
    dd->check_interval_ms = (check_interval_ms > 0) ? check_interval_ms : 50;
    dd->first_deadlock_sec = -1.0;

    for (int b = 0; b < MAX_BUFFERS; b++) {
        dd->lock_owner[b] = -1;
        if (b < cfg->buffer_count) {
            dd->buf_capacity[b] = cfg->buffers[b].capacity;
            dd->buf_occupancy[b] = 0;
        }
    }
    for (int t = 0; t < MAX_THREADS; t++) {
        dd->waiting_lock[t] = -1;
        dd->wait_buf[t] = -1;
        dd->state[t] = STATE_RUNNING;
        dd->state_since_ms[t] = utils_now_ms();
    }
}

void dd_destroy(DeadlockDetector *dd) {
    pthread_mutex_destroy(&dd->lock);
}

void dd_on_lock_request(DeadlockDetector *dd, int tid, int buf_idx) {
    pthread_mutex_lock(&dd->lock);
    dd->lock_acquisitions[buf_idx]++;
    /* Kilit halihazirda baska bir is parcacigindaysa kaynak cekismesi (contention) olusur */
    if (dd->lock_owner[buf_idx] != -1 && dd->lock_owner[buf_idx] != tid) {
        dd->lock_contentions[buf_idx]++;
    }
    dd->waiting_lock[tid] = buf_idx;
    dd->current_waiters[buf_idx]++;
    if (dd->current_waiters[buf_idx] > dd->peak_waiters[buf_idx]) {
        dd->peak_waiters[buf_idx] = dd->current_waiters[buf_idx];
    }
    dd->state[tid] = STATE_WAIT_LOCK;
    dd->wait_buf[tid] = buf_idx;
    dd->state_since_ms[tid] = utils_now_ms();
    pthread_mutex_unlock(&dd->lock);
}

void dd_on_lock_acquired(DeadlockDetector *dd, int tid, int buf_idx, double wait_ms) {
    pthread_mutex_lock(&dd->lock);
    dd->waiting_lock[tid] = -1;
    if (dd->current_waiters[buf_idx] > 0) {
        dd->current_waiters[buf_idx]--;
    }
    dd->lock_owner[buf_idx] = tid;
    dd->held_locks[tid][buf_idx] = 1;
    dd->total_lock_wait_ms[buf_idx] += wait_ms;
    dd->state[tid] = STATE_RUNNING;
    dd->wait_buf[tid] = -1;
    dd->state_since_ms[tid] = utils_now_ms();
    pthread_mutex_unlock(&dd->lock);
}

void dd_on_lock_cancel(DeadlockDetector *dd, int tid, int buf_idx) {
    pthread_mutex_lock(&dd->lock);
    if (dd->waiting_lock[tid] == buf_idx) {
        dd->waiting_lock[tid] = -1;
        if (dd->current_waiters[buf_idx] > 0) {
            dd->current_waiters[buf_idx]--;
        }
    }
    dd->state[tid] = STATE_RUNNING;
    dd->wait_buf[tid] = -1;
    dd->state_since_ms[tid] = utils_now_ms();
    pthread_mutex_unlock(&dd->lock);
}

void dd_on_lock_released(DeadlockDetector *dd, int tid, int buf_idx, int new_occupancy) {
    pthread_mutex_lock(&dd->lock);
    if (dd->lock_owner[buf_idx] == tid) {
        dd->lock_owner[buf_idx] = -1;
    }
    dd->held_locks[tid][buf_idx] = 0;
    if (new_occupancy >= 0) {
        dd->buf_occupancy[buf_idx] = new_occupancy;
    }
    pthread_mutex_unlock(&dd->lock);
}

void dd_set_thread_state(DeadlockDetector *dd, int tid, ThreadExecState st, int buf_idx) {
    pthread_mutex_lock(&dd->lock);
    dd->state[tid] = st;
    dd->wait_buf[tid] = buf_idx;
    dd->state_since_ms[tid] = utils_now_ms();
    pthread_mutex_unlock(&dd->lock);
}

bool dd_is_victim(DeadlockDetector *dd, int tid) {
    pthread_mutex_lock(&dd->lock);
    bool v = (dd->victim_abort[tid] != 0);
    pthread_mutex_unlock(&dd->lock);
    return v;
}

void dd_clear_victim(DeadlockDetector *dd, int tid) {
    pthread_mutex_lock(&dd->lock);
    dd->victim_abort[tid] = 0;
    dd->state[tid] = STATE_RUNNING;
    dd->wait_buf[tid] = -1;
    dd->state_since_ms[tid] = utils_now_ms();
    pthread_mutex_unlock(&dd->lock);
}

/**
 * @brief WFG (Wait-For Graph) uzerinde DFS ile cevrim (dongusel bekleme) arar.
 *
 * WFG olusturma kurali:
 *   Thread u, R_r kaynagini bekliyorsa (waiting_lock[u] == r) VE
 *   R_r kaynagi Thread v tarafindan tutuluyorsa (lock_owner[r] == v, v != u):
 *     WFG kenari: u -> v (kaynak: R_r)
 *
 * @param dd Kilitlenme detektoru (dd->lock tutulurken cagirilir).
 * @param cycle_nodes Bulunan cevrimdeki is parcacigi indeksleri.
 * @param cycle_len Cevrim uzunlugu.
 * @return Cevrim bulunduysa true.
 */
static bool detect_wfg_cycle_locked(DeadlockDetector *dd, int *cycle_nodes, int *cycle_len) {
    int n = dd->cfg->thread_count;
    int wfg_next[MAX_THREADS];

    /* Adim 1: RAG'den WFG komsuluk listesini cikar */
    for (int u = 0; u < n; u++) {
        wfg_next[u] = -1;
        int r = dd->waiting_lock[u];
        if (r >= 0 && r < dd->cfg->buffer_count) {
            int owner = dd->lock_owner[r];
            if (owner >= 0 && owner != u) {
                wfg_next[u] = owner;
            }
        }
    }

    /* Adim 2: 3-renkli DFS (0=ziyaret edilmedi, 1=aktif yiginda, 2=tamamlandi) */
    int color[MAX_THREADS];
    int path[MAX_THREADS];
    memset(color, 0, sizeof(color));

    for (int start = 0; start < n; start++) {
        if (color[start] != 0 || wfg_next[start] == -1) {
            continue;
        }
        int depth = 0;
        int curr = start;

        while (curr != -1) {
            if (color[curr] == 2) {
                break;
            }
            if (color[curr] == 1) {
                /* Geri kenar (back-edge) bulundu -> kesin dongusel bekleme! */
                int idx = 0;
                while (idx < depth && path[idx] != curr) {
                    idx++;
                }
                int clen = depth - idx;
                for (int k = 0; k < clen; k++) {
                    cycle_nodes[k] = path[idx + k];
                }
                *cycle_len = clen;
                return true;
            }
            color[curr] = 1;
            path[depth++] = curr;
            curr = wfg_next[curr];
        }

        for (int k = 0; k < depth; k++) {
            color[path[k]] = 2;
        }
    }

    return false;
}

/**
 * @brief Tampon seviyesi dongusel bekleme (tum tamponlar dolu, boru hatti kilitli) analizi.
 *
 * Eger B_i tamponu doluysa, B_i'nin hicbir saf tuketicisi yoksa ve B_i'den tuketen tum
 * aktarici is parcaciklari baska bir B_j tamponunda yer acilmasini uzun suredir (>300 ms)
 * bekliyorsa tamponlar arasi B_i -> B_j bagimlilik kenari kurulur ve cevrim aranir.
 */
static bool detect_buffer_cycle_locked(DeadlockDetector *dd, double now_ms, char *desc_buf, size_t desc_size) {
    int nb = dd->cfg->buffer_count;
    int nt = dd->cfg->thread_count;
    if (nb < 2) {
        return false;
    }

    bool adj[MAX_BUFFERS][MAX_BUFFERS];
    memset(adj, 0, sizeof(adj));

    for (int b = 0; b < nb; b++) {
        if (dd->buf_occupancy[b] < dd->buf_capacity[b]) {
            continue; /* Tampon dolu degilse tampon-doluluk kilitlenmesi olusmaz */
        }
        /* Bu tamponu bosaltabilecek serbest bir saf tuketici var mi? */
        bool has_pure_sink = false;
        bool has_relay = false;
        bool all_relays_blocked_on_full = true;

        for (int t = 0; t < nt; t++) {
            const ThreadConfig *tc = &dd->cfg->threads[t];
            if (tc->in_buf_idx != b) {
                continue;
            }
            if (tc->role == THREAD_CONSUMER) {
                has_pure_sink = true;
            } else if (tc->role == THREAD_RELAY) {
                has_relay = true;
                double waited = now_ms - dd->state_since_ms[t];
                if (dd->state[t] != STATE_WAIT_NOT_FULL || waited < 300.0) {
                    all_relays_blocked_on_full = false;
                }
            }
        }

        if (!has_pure_sink && has_relay && all_relays_blocked_on_full) {
            for (int t = 0; t < nt; t++) {
                const ThreadConfig *tc = &dd->cfg->threads[t];
                if (tc->role == THREAD_RELAY && tc->in_buf_idx == b && tc->out_buf_idx >= 0) {
                    adj[b][tc->out_buf_idx] = true;
                }
            }
        }
    }

    /* Tampon grafi uzerinde DFS cevrim aramasi */
    int color[MAX_BUFFERS];
    int parent[MAX_BUFFERS];
    memset(color, 0, sizeof(color));
    for (int i = 0; i < nb; i++) {
        parent[i] = -1;
    }

    for (int start = 0; start < nb; start++) {
        /* Basit yiginli DFS (nb <= 16) */
        int stack[MAX_BUFFERS];
        int next_nbr[MAX_BUFFERS];
        int top = 0;
        if (color[start] != 0) {
            continue;
        }
        stack[top] = start;
        next_nbr[top] = 0;
        color[start] = 1;

        while (top >= 0) {
            int u = stack[top];
            int v = next_nbr[top];
            bool pushed = false;
            while (v < nb) {
                if (adj[u][v]) {
                    if (color[v] == 1) {
                        snprintf(desc_buf, desc_size, "Tampon %s <-> Tampon %s (dolu tampon cevrimi)",
                                 dd->cfg->buffers[u].name, dd->cfg->buffers[v].name);
                        return true;
                    }
                    if (color[v] == 0) {
                        next_nbr[top] = v + 1;
                        top++;
                        stack[top] = v;
                        next_nbr[top] = 0;
                        color[v] = 1;
                        parent[v] = u;
                        pushed = true;
                        break;
                    }
                }
                v++;
            }
            if (!pushed) {
                color[u] = 2;
                top--;
            }
        }
    }

    (void)parent;
    return false;
}

/**
 * @brief Tek bir periyodik kilitlenme ve blokaj denetimi gerceklestirir.
 */
static void dd_scan_once(DeadlockDetector *dd, int scan_tick) {
    char wfg_str[256] = {0};
    char rag_str[384] = {0};
    char blocked_str[256] = {0};
    char recovery_str[256] = {0};
    char buf_cycle_str[128] = {0};

    bool found_mutex_deadlock = false;
    bool did_recovery = false;
    bool found_buf_cycle = false;
    int blocked_count = 0;
    double now = utils_now_ms();

    pthread_mutex_lock(&dd->lock);

    /* 1. Anlik bloke is parcacigi sayisini ve listesini cikar */
    int bpos = 0;
    for (int t = 0; t < dd->cfg->thread_count; t++) {
        ThreadExecState st = dd->state[t];
        if (st == STATE_WAIT_LOCK || st == STATE_WAIT_NOT_FULL || st == STATE_WAIT_NOT_EMPTY) {
            blocked_count++;
            if (bpos < (int)sizeof(blocked_str) - 32) {
                const char *reason = (st == STATE_WAIT_LOCK)
                                         ? "KILIT"
                                         : (st == STATE_WAIT_NOT_FULL ? "DOLU" : "BOS");
                int bidx = dd->wait_buf[t];
                const char *bname = (bidx >= 0 && bidx < dd->cfg->buffer_count)
                                        ? dd->cfg->buffers[bidx].name
                                        : "?";
                bpos += snprintf(blocked_str + bpos, sizeof(blocked_str) - (size_t)bpos,
                                 "%s%s(%s:%s)", (blocked_count > 1 ? ", " : ""),
                                 dd->cfg->threads[t].id, reason, bname);
            }
        }
    }
    if (blocked_count > dd->peak_blocked_threads) {
        dd->peak_blocked_threads = blocked_count;
    }

    /* 2. RAG -> WFG Mutex Kilitlenme Cevrim Analizi */
    int cycle[MAX_THREADS];
    int clen = 0;
    if (detect_wfg_cycle_locked(dd, cycle, &clen) && clen >= 2) {
        /* Cevrimdeki herhangi bir thread zaten kurtarma asamasindaysa tekrar sayma */
        bool already_recovering = false;
        for (int i = 0; i < clen; i++) {
            if (dd->victim_abort[cycle[i]] != 0) {
                already_recovering = true;
                break;
            }
        }

        if (!already_recovering && (dd->cfg->recovery_mode || !dd->static_deadlock_reported)) {
            found_mutex_deadlock = true;
            dd->mutex_deadlocks++;
            if (dd->first_deadlock_sec < 0.0) {
                dd->first_deadlock_sec = utils_elapsed_sec();
            }
            if (!dd->cfg->recovery_mode) {
                dd->static_deadlock_reported = true;
            }

            /* WFG cevrim metni: C1 -> C3 -> C1 */
            int wpos = 0;
            for (int i = 0; i < clen; i++) {
                wpos += snprintf(wfg_str + wpos, sizeof(wfg_str) - (size_t)wpos,
                                 "%s -> ", dd->cfg->threads[cycle[i]].id);
            }
            snprintf(wfg_str + wpos, sizeof(wfg_str) - (size_t)wpos, "%s",
                     dd->cfg->threads[cycle[0]].id);

            /* RAG cevrim metni: C1 -> B_MUTEX -> C3 -> A_MUTEX -> C1 */
            int rpos = 0;
            for (int i = 0; i < clen; i++) {
                int u = cycle[i];
                int r = dd->waiting_lock[u];
                const char *rname = (r >= 0 && r < dd->cfg->buffer_count)
                                        ? dd->cfg->buffers[r].name
                                        : "?";
                rpos += snprintf(rag_str + rpos, sizeof(rag_str) - (size_t)rpos,
                                 "%s -(%s_MUTEX)-> ", dd->cfg->threads[u].id, rname);
            }
            snprintf(rag_str + rpos, sizeof(rag_str) - (size_t)rpos, "%s",
                     dd->cfg->threads[cycle[0]].id);

            /* Kurtarma etkinse acliktan koruyan kurban secimi (en az kurban olan thread) */
            if (dd->cfg->recovery_mode) {
                int victim = cycle[0];
                for (int i = 1; i < clen; i++) {
                    if (dd->victim_count[cycle[i]] < dd->victim_count[victim]) {
                        victim = cycle[i];
                    }
                }
                dd->victim_abort[victim] = 1;
                dd->victim_count[victim]++;
                dd->state[victim] = STATE_RECOVERING;
                dd->total_recoveries++;
                did_recovery = true;
                snprintf(recovery_str, sizeof(recovery_str),
                         "Kurban secilen is parcacigi: %s (toplam secilme: %d) -> kilit geri alma (rollback) tetiklendi",
                         dd->cfg->threads[victim].id, dd->victim_count[victim]);
            }
        }
    }

    /* 3. Tampon Seviyesi Dongusel Bekleme Analizi */
    if (!found_mutex_deadlock) {
        if (detect_buffer_cycle_locked(dd, now, buf_cycle_str, sizeof(buf_cycle_str))) {
            found_buf_cycle = true;
            dd->buffer_circular_waits++;
            if (dd->first_deadlock_sec < 0.0) {
                dd->first_deadlock_sec = utils_elapsed_sec();
            }
        }
    }

    /* 4. Periyodik kaynak cekismesi ozeti (her ~10 saniyede bir) */
    char monitor_str[256] = {0};
    bool emit_monitor = (scan_tick > 0 && (scan_tick * dd->check_interval_ms) % 10000 < dd->check_interval_ms);
    if (emit_monitor) {
        int mpos = snprintf(monitor_str, sizeof(monitor_str),
                            "Bloke: %d/%d", blocked_count, dd->cfg->thread_count);
        for (int b = 0; b < dd->cfg->buffer_count; b++) {
            mpos += snprintf(monitor_str + mpos, sizeof(monitor_str) - (size_t)mpos,
                             " | %s[%d/%d] cekisme=%lld",
                             dd->cfg->buffers[b].name, dd->buf_occupancy[b], dd->buf_capacity[b],
                             dd->lock_contentions[b]);
        }
    }

    pthread_mutex_unlock(&dd->lock);

    /* Log yazimlarini dd->lock DISINDA gerceklestir (kilit tutma suresini sifira indir) */
    if (found_mutex_deadlock) {
        log_event(LOG_CAT_DEADLOCK,
                  "DEADLOCK TESPIT EDILDI (#%lld)! WFG Cevrimi: [%s] | RAG: [%s] | Bloke (%d): %s",
                  dd->mutex_deadlocks, wfg_str, rag_str, blocked_count,
                  (blocked_count > 0 ? blocked_str : "yok"));
        if (did_recovery) {
            log_event(LOG_CAT_RECOVERY, "%s", recovery_str);
        }
    }
    if (found_buf_cycle) {
        log_event(LOG_CAT_DEADLOCK,
                  "TAMPON DONGUSEL BEKLEME TESPIT EDILDI! %s | Bloke (%d): %s",
                  buf_cycle_str, blocked_count, (blocked_count > 0 ? blocked_str : "yok"));
    }
    if (emit_monitor) {
        log_event(LOG_CAT_MONITOR, "Anlik Durum -> %s", monitor_str);
    }
}

static void *monitor_thread_main(void *arg) {
    DeadlockDetector *dd = (DeadlockDetector *)arg;
    int tick = 0;

    log_event(LOG_CAT_SYSTEM,
              "Kilitlenme tespit modulu baslatildi (RAG/WFG tarama periyodu: %d ms)",
              dd->check_interval_ms);

    while (*dd->running_flag) {
        utils_sleep_ms(dd->check_interval_ms);
        if (!*dd->running_flag) {
            break;
        }
        tick++;
        dd_scan_once(dd, tick);
    }

    log_event(LOG_CAT_SYSTEM, "Kilitlenme tespit modulu sonlandirildi.");
    return NULL;
}

bool dd_start(DeadlockDetector *dd) {
    if (pthread_create(&dd->monitor_thread, NULL, monitor_thread_main, dd) != 0) {
        fprintf(stderr, "Hata: Kilitlenme izleme is parcacigi olusturulamadi.\n");
        return false;
    }
    dd->monitor_started = true;
    return true;
}

void dd_stop(DeadlockDetector *dd) {
    if (dd->monitor_started) {
        pthread_join(dd->monitor_thread, NULL);
        dd->monitor_started = false;
    }
}

void dd_get_summary(DeadlockDetector *dd,
                    DeadlockMetricsSummary *out_dl,
                    BufferMetricsSummary *out_buf_contention) {
    pthread_mutex_lock(&dd->lock);
    if (out_dl) {
        out_dl->mutex_deadlocks = dd->mutex_deadlocks;
        out_dl->buffer_circular_waits = dd->buffer_circular_waits;
        out_dl->total_recoveries = dd->total_recoveries;
        out_dl->first_deadlock_sec = (dd->first_deadlock_sec >= 0.0) ? dd->first_deadlock_sec : 0.0;
        out_dl->peak_blocked_threads = dd->peak_blocked_threads;
    }
    if (out_buf_contention) {
        for (int b = 0; b < dd->cfg->buffer_count; b++) {
            out_buf_contention[b].lock_acquisitions = dd->lock_acquisitions[b];
            out_buf_contention[b].lock_contentions = dd->lock_contentions[b];
            out_buf_contention[b].peak_waiters = dd->peak_waiters[b];
        }
    }
    pthread_mutex_unlock(&dd->lock);
}
