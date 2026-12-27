# BSM 309 İşletim Sistemleri Dersi Projesi

**Sakarya Üniversitesi — Bilgisayar Mühendisliği Bölümü (2026–2027 Güz — Şube 1A)**  
**GitHub Deposu:** https://github.com/alcsel/BSM309-1A-B251210378-B221210558

### Grup Üyeleri

| # | Adı Soyadı | Şube | Öğrenci No | Rol / Durum |
| --- | --- | --- | --- | --- |
| 1 | **Selim Çalıcı** | 1A | `B251210378` | Grup Temsilcisi — Mimari, Senkronizasyon & Deneyler |
| 2 | **Radmehr Bayat Zadeh** | 1A | `B221210558` | Kilitlenme Analizi (RAG/WFG), Test & Değerlendirme |

### Grup Üyesi Katkı ve Doğrulama Notları
- **Selim Çalıcı (`B251210378`):** Çekirdek C modülleri, MSYS2/Linux `Makefile`, 5×60 sn deney ölçümleri ve teknik rapor oluşturuldu.
- **Radmehr Bayat Zadeh (`B221210558`):** *(Radmehr: Bu satırı veya `CONTRIBUTORS.md` dosyasını kendi notunla güncelleyip commit atabilirsin.)*

---

Çoklu iş parçacıklı (multithreaded) **Üretici–Tüketici**, **Paylaşılan Sınırlı Tampon (Bounded Buffer)**, **POSIX Senkronizasyon (Mutex + Semafor)**, **Gerçek Zamanlı Kilitlenme (Deadlock) Tespiti (RAG + WFG)** ve **Performans Analizi** uygulaması.

---

## 1. Dizin Yapısı

```text
os_proje/
├── Makefile                          # Windows (MSYS2/MinGW) ve Linux/WSL2 uyumlu derleme dosyası
├── README.md                         # Proje dokümantasyonu ve kullanım kılavuzu
├── configs/                          # Yapılandırma dosyaları (örnek + 5 zorunlu deney)
│   ├── sample.conf                   # Ödev yönergesi sayfa 3 örnek yapılandırması (t:20)
│   ├── exp1_low_load.conf            # Deney 1: Düşük Yük (t:60)
│   ├── exp2_high_load.conf           # Deney 2: Yüksek Yük (t:60)
│   ├── exp3_deadlock.conf            # Deney 3: Kilitlenme — zıt kilit sırası (t:60)
│   ├── exp4_bottleneck.conf          # Deney 4: Darboğaz (t:60)
│   └── exp5_circular.conf            # Deney 5: Döngüsel Bağımlılık (t:60)
├── src/                              # C kaynak kodları (Türkçe kapsamlı açıklamalı)
│   ├── main.c                        # Giriş noktası, CLI ayrıştırma ve simülasyon yaşam döngüsü
│   ├── config_parser.h / .c          # İki/üç geçişli yapılandırma dosyası ayrıştırıcı ve doğrulayıcı
│   ├── buffer.h / .c                 # Dairesel sınırlı tampon, mutex + empty/full semafor yönetimi
│   ├── producer.h / .c               # Üretici iş parçacığı gerçeklemesi
│   ├── consumer.h / .c               # Saf tüketici, güvenli aktarıcı ve yapay kilitlenme aktarıcısı
│   ├── deadlock_detector.h / .c      # RAG, WFG (DFS çevrim tespiti), blokaj, çekişme ve kurtarma
│   ├── metrics.h / .c                # Verim, bekleme, bloke olma, CPU ve kilitlenme metrikleri
│   └── common/
│       ├── utils.h / .c              # Platformlar arası yüksek çözünürlüklü uyku, CPU ölçümü, loglayıcı
├── outputs/                          # Çalıştırılmış 60 sn deneylerin terminal çıktıları, log özetleri ve JSON metrikleri
└── docs/
    ├── REPORT.pdf                    # 6–10 sayfalık kaynak kodu içermeyen Teknik Rapor
    ├── charts/                       # Gerçek deney ölçümlerinden üretilmiş grafikler
    └── report_generator/             # Kapak bilgilerini güncelleyip REPORT.pdf yeniden üretme aracı
```

---

## 2. Derleme Talimatları

Proje, `-Wall -Wextra -Wpedantic -std=gnu11 -O2 -pthread` bayraklarıyla **sıfır uyarı** verecek şekilde hem **Windows (MSYS2 / MinGW64 / UCRT64)** hem de **Linux / WSL2** için tasarlanmıştır.

### Windows — MSYS2 UCRT64 / MinGW64 Terminali

```bash
make clean
make
```

Çıktı dosyası: `os_proje.exe`

### Windows — PowerShell / CMD (`mingw32-make` ile)

`C:\msys64\ucrt64\bin` dizini `PATH` içinde ise:

```powershell
mingw32-make clean
mingw32-make
```

### Linux / WSL2 Ubuntu

```bash
make clean
make
```

Çıktı dosyası: `os_proje`

---

## 3. Çalıştırma ve Komut Satırı Seçenekleri

Temel kullanım:

```bash
./os_proje.exe configs/sample.conf
```

*(Linux/WSL2 üzerinde `./os_proje configs/sample.conf`)*

### Desteklenen Seçenekler

| Seçenek | Açıklama |
| --- | --- |
| `--log-file <yol>` | Tüm olayları (`URETIM`, `TUKETIM`, `SENK`, `KILITLENME`, `KURTARMA`) belirtilen dosyaya kaydeder. |
| `--log-level <duzey>` | Log ayrıntı düzeyi: `full` (varsayılan — kilit alma/bırakma dahil), `normal`, `summary`. |
| `--quiet-stdout` | Dosyaya tam log yazılırken terminal çıktısını sistem/kilitlenme/özet ile temiz tutar. |
| `--metrics-json <yol>` | Deney performans ve kilitlenme metriklerini JSON biçiminde kaydeder. |
| `--deadlock-mode` | Aktarıcı iş parçacıklarını zıt kilit sırasıyla yapay kilitlenme modunda çalıştırır. |
| `--no-recovery` | Tespit edilen kilitlenmelerde otomatik kurban geri almasını (rollback) devre dışı bırakır. |
| `--duration <sn>` | Yapılandırma dosyasındaki `t:<sn>` süresini geçersiz kılar. |
| `--check-ms <ms>` | Kilitlenme dedektörünün RAG/WFG tarama periyodunu ayarlar (varsayılan: `50 ms`). |

### Hazır `make` Hedefleri

```bash
make run-sample   # Yönergedeki örnek yapılandırma (20 sn)
make run-exp1     # Deney 1: Düşük Yük (60 sn)
make run-exp2     # Deney 2: Yüksek Yük (60 sn)
make run-exp3     # Deney 3: Kilitlenme (60 sn)
make run-exp4     # Deney 4: Darboğaz (60 sn)
make run-exp5     # Deney 5: Döngüsel Bağımlılık (60 sn)
```

---

## 4. Yapılandırma Dosyası Biçimi

Örnek (`configs/sample.conf`):

```text
A[22]          // Paylaşılan A tamponunun boyutu
B[12]          // Paylaşılan B tamponunun boyutu
t:20           // Çalışma süresi (saniye)

P1>A           // P1 üreticisi A tamponuna veri üretir
P2>A
P3>B           // P3 üreticisi B tamponuna veri üretir
A>C1           // C1 tüketicisi A tamponundan veri tüketir
B>C2
B>C3>A         // C3 aktarıcısı B'den tüketir ve A'ya üretir

P1:2           // P1 her 2 ms'de bir üretir
P2:3
P3:2
C1:2           // C1 her 2 ms'de bir tüketir
C2:3
C3:2
```

Opsiyonel deney yönergeleri: `mode:deadlock` (Deney 3 yapay kilitlenme modu) ve `recovery:1` / `recovery:0` (kurban kurtarma kontrolü).

---

## 5. Teknik Rapor Kapak Bilgilerini Güncelleme

`docs/REPORT.pdf` dosyası başlangıçta yer tutucu grup üyesi bilgileriyle üretilmiştir. Gerçek grup adı ve 3 grup üyesinin ad/öğrenci numaralarını eklemek için `docs/report_generator/generate_report.py` dosyasının üst kısmındaki `GROUP_NAME` ve `GROUP_MEMBERS` alanlarını düzenleyip şu komutu çalıştırmanız yeterlidir:

```powershell
python docs/report_generator/generate_report.py
```

Komut, `outputs/` altındaki gerçek 60 saniyelik deney verilerini okuyarak `docs/REPORT.pdf` dosyasını güncel kapakla yeniden oluşturur.
