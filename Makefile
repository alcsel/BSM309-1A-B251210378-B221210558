# ==============================================================================
# BSM 309 Isletim Sistemleri Dersi Projesi — Coklu Is Parcacikli Sistem Makefile
# Hem Linux/WSL2 (GNU Make + GCC) hem de Windows MSYS2 (UCRT64/MinGW64 + Make)
# ortamlarinda sifir uyari ile derlenmek uzere yapilandirilmistir.
# ==============================================================================

CC       := gcc
CFLAGS   := -Wall -Wextra -Wpedantic -std=gnu11 -O2 -pthread -Isrc -Isrc/common
LDFLAGS  := -pthread

BUILD_DIR := build

SRCS := src/main.c \
        src/config_parser.c \
        src/buffer.c \
        src/producer.c \
        src/consumer.c \
        src/deadlock_detector.c \
        src/metrics.c \
        src/common/utils.c

OBJS := $(patsubst src/%.c,$(BUILD_DIR)/%.o,$(SRCS))

# Platform tespiti: Windows (MSYS2 / MinGW) vs Linux/WSL2
ifeq ($(OS),Windows_NT)
    TARGET := os_proje.exe
    ifdef MSYSTEM
        MKDIR_P = mkdir -p $(1)
        RM_RF   = rm -rf $(1)
        RM_F    = rm -f $(1)
    else
        MKDIR_P = powershell -NoProfile -Command "New-Item -ItemType Directory -Force -Path '$(1)' | Out-Null"
        RM_RF   = powershell -NoProfile -Command "Remove-Item -Recurse -Force -ErrorAction SilentlyContinue '$(1)'"
        RM_F    = powershell -NoProfile -Command "Remove-Item -Force -ErrorAction SilentlyContinue '$(1)'"
    endif
else
    TARGET  := os_proje
    MKDIR_P  = mkdir -p $(1)
    RM_RF    = rm -rf $(1)
    RM_F     = rm -f $(1)
endif

.PHONY: all clean run-sample run-exp1 run-exp2 run-exp3 run-exp4 run-exp5

all: $(TARGET)

$(TARGET): $(OBJS)
	$(CC) $(OBJS) -o $@ $(LDFLAGS)
	@echo Derleme tamamlandi: $(TARGET)

$(BUILD_DIR)/%.o: src/%.c
	@$(call MKDIR_P,$(dir $@))
	$(CC) $(CFLAGS) -c $< -o $@

clean:
	@$(call RM_RF,$(BUILD_DIR))
	@$(call RM_F,$(TARGET))
	@echo Derleme artıkları temizlendi.

# Hizli calistirma hedefleri
run-sample: $(TARGET)
	./$(TARGET) configs/sample.conf

run-exp1: $(TARGET)
	./$(TARGET) configs/exp1_low_load.conf --log-file outputs/exp1_events.log --quiet-stdout --metrics-json outputs/exp1_metrics.json

run-exp2: $(TARGET)
	./$(TARGET) configs/exp2_high_load.conf --log-file outputs/exp2_events.log --quiet-stdout --metrics-json outputs/exp2_metrics.json

run-exp3: $(TARGET)
	./$(TARGET) configs/exp3_deadlock.conf --log-file outputs/exp3_events.log --quiet-stdout --metrics-json outputs/exp3_metrics.json

run-exp4: $(TARGET)
	./$(TARGET) configs/exp4_bottleneck.conf --log-file outputs/exp4_events.log --quiet-stdout --metrics-json outputs/exp4_metrics.json

run-exp5: $(TARGET)
	./$(TARGET) configs/exp5_circular.conf --log-file outputs/exp5_events.log --quiet-stdout --metrics-json outputs/exp5_metrics.json
