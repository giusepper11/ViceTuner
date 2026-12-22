# Standalone OpenFrame native graph adapter. Only the owner loads a pack.
FGNG_SOURCE ?= $(abspath ../../../lsfg-private/ps5-fgng)
OPENFRAME ?= $(abspath ../../../lsfg-private/OpenFramePS5)
NATIVE := $(OPENFRAME)/games/present/native_graph
GPU := $(FGNG_SOURCE)/gpu
PLATFORM_INCLUDE ?= $(PS5_PAYLOAD_SDK)/target/include
FLAGS := -std=c99 -O2 -Wall -Wextra -Werror -I. -I$(GPU) -I$(NATIVE) -idirafter $(PLATFORM_INCLUDE)
OUT ?= build
FLOW ?= 33
NGP_PACK ?= ../../../lsfg-private/build/native-$(FLOW)/lsfg4.ngp
SOURCES := agc.c submit.c present.c video_ps5.c $(NATIVE)/recorder.c $(GPU)/ng_graph.c $(GPU)/ng_gpu_words.c
HEADERS := agc.h submit.h present.h video_ps5.h direct_ps5.h ../fg_sched.h $(NATIVE)/recorder.h $(GPU)/ng_graph.h $(GPU)/ng_gpu.h \
           $(FGNG_SOURCE)/common/ng_pack.h $(FGNG_SOURCE)/common/ng_shader_file.h
.PHONY: all check check-core check-video ps5 probe-ps5
all: $(OUT)/libvt_lsfg_agc.a

$(OUT)/libvt_lsfg_agc.a: $(SOURCES) $(HEADERS) Makefile
	mkdir -p "$(OUT)"
	$(CC) $(FLAGS) $(CFLAGS) -c agc.c -o "$(OUT)/agc.o"
	$(CC) $(FLAGS) $(CFLAGS) -c present.c -o "$(OUT)/present.o"
	$(CC) $(FLAGS) $(CFLAGS) -c video_ps5.c -o "$(OUT)/video_ps5.o"
	$(CC) $(FLAGS) $(CFLAGS) -c submit.c -o "$(OUT)/submit.o"
	$(CC) $(FLAGS) $(CFLAGS) -c $(NATIVE)/recorder.c -o "$(OUT)/recorder.o"
	$(CC) $(FLAGS) $(CFLAGS) -c $(GPU)/ng_graph.c -o "$(OUT)/ng_graph.o"
	$(CC) $(FLAGS) $(CFLAGS) -c $(GPU)/ng_gpu_words.c -o "$(OUT)/ng_gpu_words.o"
	$(AR) rcs "$@" "$(OUT)/agc.o" "$(OUT)/present.o" "$(OUT)/video_ps5.o" "$(OUT)/submit.o" "$(OUT)/recorder.o" "$(OUT)/ng_graph.o" "$(OUT)/ng_gpu_words.o"

check: check-core check-video
check-core: TEST := ../../tests/test_lsfg_agc.c
TITLE := ../../lsfg/title
check-video: TEST := ../../tests/test_lsfg_video.c -DVT_TITLE_HOST -I../.. -I$(TITLE) \
    $(addprefix $(TITLE)/,frame_generation.c final_color.c frame_capture.c present_routing.c)
check-core check-video:
	@test -f "$(NGP_PACK)" || { echo 'Set NGP_PACK to your local 4K pack'; exit 1; }
	@set -eu; out=$$(mktemp -d); trap 'rm -f "$$out/test"; rmdir "$$out"' EXIT; \
	$(CC) $(FLAGS) $(CFLAGS) -D_POSIX_C_SOURCE=200809L -UNDEBUG -DVT_MOCK_VIDEO $(if $(filter check-video,$@),$(SOURCES),$(filter-out video_ps5.c,$(SOURCES))) $(TEST) \
	    $(LDFLAGS) -l:libmd.so.0 -o "$$out/test"; \
	"$$out/test" "$(FLOW)" "$(NGP_PACK)"

ps5 probe-ps5:
	@test -x "$(PS5_PAYLOAD_SDK)/bin/prospero-clang"
	$(MAKE) OUT="$(OUT)/ps5" CC="$(PS5_PAYLOAD_SDK)/bin/prospero-clang" \
	    AR="$(PS5_PAYLOAD_SDK)/bin/prospero-ar" $(if $(filter ps5,$@),all,$(OUT)/ps5/lsfg-agc-ps5.elf)

$(OUT)/lsfg-agc-ps5.elf: $(OUT)/libvt_lsfg_agc.a ../../tests/test_lsfg_agc_ps5.c \
                         $(PS5_FP_SOURCE) $(PS5_PIE_SCRIPT) $(PS5_APP_CRT)
	@test -f "$(PS5_FP_SOURCE)" -a -f "$(PS5_PIE_SCRIPT)" -a -f "$(PS5_APP_CRT)"
	@test -f "$(PS5_SHA_INCLUDE)/libavutil/sha.h" -a -f "$(PS5_SHA_LIB)" \
	    -a -f "$(PS5_AGC_LIB_DIR)/libSceAgcDriver.so"
	$(CC) $(FLAGS) $(CFLAGS) -Wno-unused-command-line-argument -nostartfiles -I"$(PS5_SHA_INCLUDE)" \
	    ../../tests/test_lsfg_agc_ps5.c $(OUT)/libvt_lsfg_agc.a \
	    "$(PS5_FP_SOURCE)" "$(PS5_APP_CRT)" -Wl,-T,"$(PS5_PIE_SCRIPT)" \
	    "$(PS5_SHA_LIB)" -L"$(PS5_AGC_LIB_DIR)" $(LDFLAGS) \
	    -lSceAgc -lSceAgcDriver -lSceVideoOut -lSceSystemService -lkernel -o "$@"
