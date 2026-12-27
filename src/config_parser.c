/**
 * @file config_parser.c
 * @brief Yapilandirma dosyasi ayristiricisi ve dogrulayicisi gerceklemesi.
 *
 * Iki gecisli (two-pass) ayristirma kullanir:
 *   1. Gecis: Tampon tanimlari (A[22]), calisma suresi (t:60) ve opsiyonel mod ayarlari.
 *   2. Gecis: Topoloji baglantilari (P1>A, A>C1, B>C3>A) ve zamanlamalar (P1:10, C1:10).
 * Bu sayede yapilandirma dosyasindaki satir sirasindan bagimsiz olarak guvenli ayristirma yapilir.
 */

#include "config_parser.h"
#include "utils.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_LINE_LEN 512
#define MAX_LINES    256

int config_find_buffer(const SystemConfig *cfg, const char *name) {
    for (int i = 0; i < cfg->buffer_count; i++) {
        if (strcmp(cfg->buffers[i].name, name) == 0) {
            return i;
        }
    }
    return -1;
}

int config_find_thread(const SystemConfig *cfg, const char *id) {
    for (int i = 0; i < cfg->thread_count; i++) {
        if (strcmp(cfg->threads[i].id, id) == 0) {
            return i;
        }
    }
    return -1;
}

/**
 * @brief Satirdaki '//' ile baslayan yorum kismini keser ve bosluklari temizler.
 */
static char *strip_comment_and_trim(char *line) {
    char *comment = strstr(line, "//");
    if (comment != NULL) {
        *comment = '\0';
    }
    /* '#'-tabanli yorumlari da destekle */
    char *hash = strchr(line, '#');
    if (hash != NULL) {
        *hash = '\0';
    }
    return utils_trim(line);
}

/**
 * @brief Pozitif tamsayi donusumu yapar; gecersizse false dondurur.
 */
static bool parse_nonneg_int(const char *s, int *out_val) {
    if (!s || s[0] == '\0') {
        return false;
    }
    char *end = NULL;
    long val = strtol(s, &end, 10);
    if (end == s || *end != '\0' || val < 0 || val > 10000000) {
        return false;
    }
    *out_val = (int)val;
    return true;
}

/**
 * @brief 1. gecis: Tampon boyutlarini ve genel parametreleri ayristirir.
 */
static bool parse_pass1_line(SystemConfig *cfg, const char *line, int line_no) {
    /* Tampon tanimi: NAME[SIZE] */
    const char *lb = strchr(line, '[');
    const char *rb = strchr(line, ']');
    if (lb != NULL && rb != NULL && rb > lb) {
        if (cfg->buffer_count >= MAX_BUFFERS) {
            fprintf(stderr, "Hata (satir %d): Maksimum tampon sayisi (%d) asildi.\n",
                    line_no, MAX_BUFFERS);
            return false;
        }
        char name_buf[MAX_NAME_LEN];
        char size_buf[32];
        size_t nlen = (size_t)(lb - line);
        size_t slen = (size_t)(rb - lb - 1);
        if (nlen == 0 || nlen >= sizeof(name_buf) || slen == 0 || slen >= sizeof(size_buf)) {
            fprintf(stderr, "Hata (satir %d): Gecersiz tampon tanimi: '%s'\n", line_no, line);
            return false;
        }
        memcpy(name_buf, line, nlen);
        name_buf[nlen] = '\0';
        memcpy(size_buf, lb + 1, slen);
        size_buf[slen] = '\0';

        char *tname = utils_trim(name_buf);
        char *tsize = utils_trim(size_buf);
        int cap = 0;
        if (!parse_nonneg_int(tsize, &cap) || cap <= 0) {
            fprintf(stderr, "Hata (satir %d): Tampon boyutu pozitif tamsayi olmalidir: '%s'\n",
                    line_no, line);
            return false;
        }
        if (config_find_buffer(cfg, tname) != -1) {
            fprintf(stderr, "Hata (satir %d): Tampon '%s' birden fazla kez tanimlanmis.\n",
                    line_no, tname);
            return false;
        }

        BufferConfig *bc = &cfg->buffers[cfg->buffer_count++];
        snprintf(bc->name, sizeof(bc->name), "%s", tname);
        bc->capacity = cap;
        return true;
    }

    /* Genel anahtar:deger satirlari (t:60, mode:deadlock, recovery:1) */
    const char *colon = strchr(line, ':');
    if (colon != NULL && strchr(line, '>') == NULL) {
        char key[32], val[64];
        size_t klen = (size_t)(colon - line);
        if (klen > 0 && klen < sizeof(key)) {
            memcpy(key, line, klen);
            key[klen] = '\0';
            snprintf(val, sizeof(val), "%s", colon + 1);
            char *tkey = utils_trim(key);
            char *tval = utils_trim(val);

            if (strcmp(tkey, "t") == 0) {
                int sec = 0;
                if (!parse_nonneg_int(tval, &sec) || sec <= 0) {
                    fprintf(stderr, "Hata (satir %d): Gecersiz sure degeri: '%s'\n", line_no, line);
                    return false;
                }
                cfg->duration_sec = sec;
                return true;
            }
            if (strcmp(tkey, "mode") == 0) {
                if (strcmp(tval, "deadlock") == 0) {
                    cfg->deadlock_mode = true;
                } else if (strcmp(tval, "normal") == 0 || strcmp(tval, "safe") == 0) {
                    cfg->deadlock_mode = false;
                } else {
                    fprintf(stderr, "Hata (satir %d): Bilinmeyen mod: '%s'\n", line_no, tval);
                    return false;
                }
                return true;
            }
            if (strcmp(tkey, "deadlock") == 0 || strcmp(tkey, "deadlock_mode") == 0) {
                cfg->deadlock_mode = (strcmp(tval, "1") == 0 || strcmp(tval, "true") == 0);
                return true;
            }
            if (strcmp(tkey, "recovery") == 0) {
                cfg->recovery_mode = (strcmp(tval, "1") == 0 || strcmp(tval, "true") == 0);
                return true;
            }
        }
    }

    return true;
}

/**
 * @brief 2. gecis: Topoloji satirlari (P1>A, A>C1, B>C3>A) ve zamanlamalari (P1:2) isler.
 */
static bool parse_pass2_topology(SystemConfig *cfg, const char *line, int line_no) {
    if (strchr(line, '>') == NULL) {
        return true;
    }

    char copy[MAX_LINE_LEN];
    strncpy(copy, line, sizeof(copy) - 1);
    copy[sizeof(copy) - 1] = '\0';

    char *parts[4] = {NULL, NULL, NULL, NULL};
    int part_count = 0;
    char *tok = strtok(copy, ">");
    while (tok != NULL && part_count < 4) {
        parts[part_count++] = utils_trim(tok);
        tok = strtok(NULL, ">");
    }

    if (part_count != 2 && part_count != 3) {
        fprintf(stderr, "Hata (satir %d): Gecersiz topoloji satiri: '%s'\n", line_no, line);
        return false;
    }

    if (cfg->thread_count >= MAX_THREADS) {
        fprintf(stderr, "Hata (satir %d): Maksimum is parcacigi sayisi (%d) asildi.\n",
                line_no, MAX_THREADS);
        return false;
    }

    ThreadConfig tc;
    memset(&tc, 0, sizeof(tc));
    tc.in_buf_idx = -1;
    tc.out_buf_idx = -1;
    tc.interval_ms = 0;
    tc.has_interval = false;

    if (part_count == 3) {
        /* Aktarici (boru hatti) tuketici: BUF_IN > THREAD_ID > BUF_OUT */
        int in_idx = config_find_buffer(cfg, parts[0]);
        int out_idx = config_find_buffer(cfg, parts[2]);
        if (in_idx < 0 || out_idx < 0) {
            fprintf(stderr, "Hata (satir %d): Tanimsiz tampon referansi: '%s'\n", line_no, line);
            return false;
        }
        tc.role = THREAD_RELAY;
        snprintf(tc.id, sizeof(tc.id), "%s", parts[1]);
        tc.in_buf_idx = in_idx;
        tc.out_buf_idx = out_idx;
    } else {
        /* 2 parca: ya URETICI>TAMPON ya da TAMPON>TUKETICI */
        int left_buf = config_find_buffer(cfg, parts[0]);
        int right_buf = config_find_buffer(cfg, parts[1]);

        if (left_buf >= 0 && right_buf < 0) {
            /* TAMPON > TUKETICI (orn. A>C1) */
            tc.role = THREAD_CONSUMER;
            snprintf(tc.id, sizeof(tc.id), "%s", parts[1]);
            tc.in_buf_idx = left_buf;
        } else if (right_buf >= 0 && left_buf < 0) {
            /* URETICI > TAMPON (orn. P1>A) */
            tc.role = THREAD_PRODUCER;
            snprintf(tc.id, sizeof(tc.id), "%s", parts[0]);
            tc.out_buf_idx = right_buf;
        } else {
            fprintf(stderr, "Hata (satir %d): Belirsiz veya tanimsiz tampon/is parcacigi baglantisi: '%s'\n",
                    line_no, line);
            return false;
        }
    }

    if (tc.id[0] == '\0') {
        fprintf(stderr, "Hata (satir %d): Bos is parcacigi kimligi.\n", line_no);
        return false;
    }
    if (config_find_thread(cfg, tc.id) != -1) {
        fprintf(stderr, "Hata (satir %d): Is parcacigi '%s' birden fazla kez tanimlanmis.\n",
                line_no, tc.id);
        return false;
    }

    cfg->threads[cfg->thread_count++] = tc;
    return true;
}

/**
 * @brief 3. gecis: Is parcacigi zamanlama satirlarini (P1:10, C1:10) atar.
 */
static bool parse_pass3_timings(SystemConfig *cfg, const char *line, int line_no) {
    if (strchr(line, '[') != NULL || strchr(line, '>') != NULL) {
        return true;
    }

    const char *colon = strchr(line, ':');
    if (colon == NULL) {
        fprintf(stderr, "Hata (satir %d): Taninmayan yapilandirma satiri: '%s'\n", line_no, line);
        return false;
    }

    char key[32], val[64];
    size_t klen = (size_t)(colon - line);
    if (klen == 0 || klen >= sizeof(key)) {
        fprintf(stderr, "Hata (satir %d): Gecersiz anahtar: '%s'\n", line_no, line);
        return false;
    }
    memcpy(key, line, klen);
    key[klen] = '\0';
    snprintf(val, sizeof(val), "%s", colon + 1);

    char *tkey = utils_trim(key);
    char *tval = utils_trim(val);

    /* 1. geciste islenen genel anahtarlari atla */
    if (strcmp(tkey, "t") == 0 || strcmp(tkey, "mode") == 0 ||
        strcmp(tkey, "deadlock") == 0 || strcmp(tkey, "deadlock_mode") == 0 ||
        strcmp(tkey, "recovery") == 0) {
        return true;
    }

    int tid = config_find_thread(cfg, tkey);
    if (tid < 0) {
        fprintf(stderr, "Hata (satir %d): Zamanlamasi verilen '%s' is parcacigi topolojide tanimli degil.\n",
                line_no, tkey);
        return false;
    }

    int ms = 0;
    if (!parse_nonneg_int(tval, &ms)) {
        fprintf(stderr, "Hata (satir %d): Gecersiz milisaniye degeri: '%s'\n", line_no, line);
        return false;
    }

    cfg->threads[tid].interval_ms = ms;
    cfg->threads[tid].has_interval = true;
    return true;
}

bool config_load(const char *filepath, SystemConfig *cfg) {
    if (!filepath || !cfg) {
        return false;
    }

    memset(cfg, 0, sizeof(*cfg));
    snprintf(cfg->source_path, sizeof(cfg->source_path), "%s", filepath);
    cfg->duration_sec = 0;
    cfg->deadlock_mode = false;
    cfg->recovery_mode = true; /* Varsayilan olarak tespit edilen kilitlenme kurtarilir */

    FILE *fp = fopen(filepath, "r");
    if (!fp) {
        fprintf(stderr, "Hata: Yapilandirma dosyasi acilamadi: '%s'\n", filepath);
        return false;
    }

    char lines[MAX_LINES][MAX_LINE_LEN];
    int line_nums[MAX_LINES];
    int count = 0;

    char raw[MAX_LINE_LEN];
    int current_line_no = 0;
    while (fgets(raw, sizeof(raw), fp) != NULL) {
        current_line_no++;
        char *clean = strip_comment_and_trim(raw);
        if (clean[0] == '\0') {
            continue;
        }
        if (count >= MAX_LINES) {
            fprintf(stderr, "Hata: Yapilandirma dosyasi maksimum satir sinirini (%d) asti.\n",
                    MAX_LINES);
            fclose(fp);
            return false;
        }
        snprintf(lines[count], sizeof(lines[count]), "%s", clean);
        line_nums[count] = current_line_no;
        count++;
    }
    fclose(fp);

    /* 1. Gecis: tamponlar ve genel sure/mod ayarlari */
    for (int i = 0; i < count; i++) {
        if (!parse_pass1_line(cfg, lines[i], line_nums[i])) {
            return false;
        }
    }

    /* 2. Gecis: uretici/tuketici/aktarici topolojisi */
    for (int i = 0; i < count; i++) {
        if (!parse_pass2_topology(cfg, lines[i], line_nums[i])) {
            return false;
        }
    }

    /* 3. Gecis: is parcacigi zamanlamalari */
    for (int i = 0; i < count; i++) {
        if (!parse_pass3_timings(cfg, lines[i], line_nums[i])) {
            return false;
        }
    }

    /* Son dogrulama kontrolleri */
    if (cfg->buffer_count <= 0) {
        fprintf(stderr, "Hata: En az bir paylasilan tampon tanimlanmalidir.\n");
        return false;
    }
    if (cfg->duration_sec <= 0) {
        fprintf(stderr, "Hata: Calisma suresi (t:<saniye>) pozitif bir deger olmalidir.\n");
        return false;
    }
    if (cfg->thread_count < MIN_THREAD_COUNT) {
        fprintf(stderr, "Hata: Yapilandirmada en az %d is parcacigi bulunmalidir (bulunan: %d).\n",
                MIN_THREAD_COUNT, cfg->thread_count);
        return false;
    }
    for (int i = 0; i < cfg->thread_count; i++) {
        if (!cfg->threads[i].has_interval) {
            fprintf(stderr, "Hata: '%s' is parcacigi icin zamanlama degeri tanimlanmamis.\n",
                    cfg->threads[i].id);
            return false;
        }
    }

    return true;
}

void config_print_summary(const SystemConfig *cfg) {
    printf("========================================================================\n");
    printf("  YAPILANDIRMA OZETI: %s\n", cfg->source_path);
    printf("========================================================================\n");
    printf("  Calisma Suresi   : %d saniye\n", cfg->duration_sec);
    printf("  Calisma Modu     : %s\n",
           cfg->deadlock_mode ? "YAPAY KILITLENME MODU (zit sirada kilit alma)" : "NORMAL SENKRONIZASYON");
    printf("  Kurtarma (Rollb.): %s\n", cfg->recovery_mode ? "ACIK (kurban secimi)" : "KAPALI");
    printf("  Tamponlar (%d)    : ", cfg->buffer_count);
    for (int i = 0; i < cfg->buffer_count; i++) {
        printf("%s[%d]%s", cfg->buffers[i].name, cfg->buffers[i].capacity,
               (i + 1 < cfg->buffer_count) ? ", " : "\n");
    }
    printf("  Is Parcaciklari  : %d adet\n", cfg->thread_count);
    for (int i = 0; i < cfg->thread_count; i++) {
        const ThreadConfig *tc = &cfg->threads[i];
        if (tc->role == THREAD_PRODUCER) {
            printf("    - %-4s [URETICI  ] -> %-3s  (aralik: %d ms)\n",
                   tc->id, cfg->buffers[tc->out_buf_idx].name, tc->interval_ms);
        } else if (tc->role == THREAD_CONSUMER) {
            printf("    - %-4s [TUKETICI ] <- %-3s  (sure  : %d ms)\n",
                   tc->id, cfg->buffers[tc->in_buf_idx].name, tc->interval_ms);
        } else {
            printf("    - %-4s [AKTARICI ] %s -> %s -> %s (sure: %d ms)\n",
                   tc->id, cfg->buffers[tc->in_buf_idx].name, tc->id,
                   cfg->buffers[tc->out_buf_idx].name, tc->interval_ms);
        }
    }
    printf("========================================================================\n");
    fflush(stdout);
}
