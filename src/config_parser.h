/**
 * @file config_parser.h
 * @brief Yapilandirma dosyasi veri yapilari ve ayristirma arayuzu.
 *
 * Desteklenen yapilandirma sozdizimi (proje yonergesiyle birebir uyumlu):
 *   A[22]          // Paylasilan A tamponunun boyutu
 *   B[12]          // Paylasilan B tamponunun boyutu
 *   t:20           // Calisma suresi (saniye)
 *   P1>A           // P1 ureticisi A tamponuna uretir
 *   A>C1           // C1 tuketicisi A tamponundan tuketir
 *   B>C3>A         // C3 aktaricisi B'den tuketir ve A'ya uretir
 *   P1:2           // P1 her 2 ms'de bir uretir
 *   C1:2           // C1 her 2 ms'de bir tuketir
 *
 * Opsiyonel deney yonergeleri:
 *   mode:deadlock  // Yapay kilitlenme modu (Deney 3: zit sirada kilit alma)
 *   recovery:1     // Kilitlenme tespitinde kurban secimi ve geri alma (varsayilan: 1)
 */

#ifndef CONFIG_PARSER_H
#define CONFIG_PARSER_H

#include <stdbool.h>

#define MAX_BUFFERS     16
#define MAX_THREADS     64
#define MAX_NAME_LEN    16
#define MIN_THREAD_COUNT 3

/* Is parcacigi rolu */
typedef enum {
    THREAD_PRODUCER = 0, /* Yalnizca uretim yapan is parcacigi (orn. P1>A) */
    THREAD_CONSUMER = 1, /* Yalnizca tuketim yapan is parcacigi (orn. A>C1) */
    THREAD_RELAY    = 2  /* Hem tuketip hem ureten boru hatti is parcacigi (orn. B>C3>A) */
} ThreadRole;

/* Tampon yapilandirma tanimi */
typedef struct {
    char name[MAX_NAME_LEN];
    int capacity;
} BufferConfig;

/* Is parcacigi yapilandirma tanimi */
typedef struct {
    char id[MAX_NAME_LEN];
    ThreadRole role;
    int in_buf_idx;     /* Tuketilen tampon indeksi (uretici icin -1) */
    int out_buf_idx;    /* Uretilen tampon indeksi (saf tuketici icin -1) */
    int interval_ms;    /* Uretim araligi veya tuketim/isleme suresi (ms) */
    bool has_interval;  /* Zamanlama degerinin tanimlanip tanimlanmadigi */
} ThreadConfig;

/* Tum sistem yapilandirmasi */
typedef struct {
    char source_path[256];
    BufferConfig buffers[MAX_BUFFERS];
    int buffer_count;

    ThreadConfig threads[MAX_THREADS];
    int thread_count;

    int duration_sec;   /* Toplam calisma suresi (saniye) */
    bool deadlock_mode; /* true ise aktaricilar iki tampon kilidini eszamanli/zit sirada alir */
    bool recovery_mode; /* true ise tespit edilen kilitlenmeler kurban geri almasiyla cozulur */
} SystemConfig;

/**
 * @brief Yapilandirma dosyasini okur, ayristirir ve dogrular.
 * @param filepath Yapilandirma dosyasinin yolu.
 * @param cfg Doldurulacak SystemConfig yapisi.
 * @return Basariliysa true, sozdizimi/dogrulama hatasi varsa false.
 */
bool config_load(const char *filepath, SystemConfig *cfg);

/**
 * @brief Tampon adina gore yapilandirmadaki indeksi bulur.
 * @param cfg Sistem yapilandirmasi.
 * @param name Tampon adi.
 * @return Bulunursa [0, buffer_count-1], bulunamazsa -1.
 */
int config_find_buffer(const SystemConfig *cfg, const char *name);

/**
 * @brief Is parcacigi kimligine gore yapilandirmadaki indeksi bulur.
 * @param cfg Sistem yapilandirmasi.
 * @param id Is parcacigi kimligi.
 * @return Bulunursa [0, thread_count-1], bulunamazsa -1.
 */
int config_find_thread(const SystemConfig *cfg, const char *id);

/**
 * @brief Yuklenen yapilandirmanin ozetini ekrana/loga yazdirir.
 * @param cfg Sistem yapilandirmasi.
 */
void config_print_summary(const SystemConfig *cfg);

#endif /* CONFIG_PARSER_H */
