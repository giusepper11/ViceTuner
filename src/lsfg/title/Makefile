CC := clang-18
ROOT := $(abspath ../../..)
TITLE := src/lsfg/title
SOURCES := $(addprefix $(TITLE)/,final_color.c frame_generation.c present_routing.c frame_capture.c observe.c)
INCLUDES := -Isrc/fg/lsfg -Isrc -I$(TITLE) \
            -Ilsfg-private/OpenFramePS5/games/present/native_graph \
            -Ilsfg-private/ps5-fgng/gpu -Ilsfg-private/ps5-fgng/common
GLUE := $(TITLE)/glue.c $(TITLE)/discovery.c
COMMON := -std=c99 -Wall -Wextra -Werror
CFLAGS := $(COMMON) -D_POSIX_C_SOURCE=200809L -DVT_TITLE_HOST -DHOST_TEST \
          -Os -fsanitize=address,undefined -fno-omit-frame-pointer

.PHONY: host syntax-ps5
host:
	cd $(ROOT) && $(CC) $(CFLAGS) $(INCLUDES) src/tests/test_drill.c \
	    $(TITLE)/drill.c -o /tmp/test_drill && /tmp/test_drill
	cd $(ROOT) && $(CC) $(CFLAGS) $(INCLUDES) src/tests/test_frame_generation.c \
	    $(SOURCES) -lm -o /tmp/test_frame_generation && /tmp/test_frame_generation
	cd $(ROOT) && $(CC) $(CFLAGS) $(INCLUDES) src/tests/test_fgt_obs.c \
	    $(SOURCES) $(GLUE) -lm -o /tmp/test_fgt_obs && /tmp/test_fgt_obs
	cd $(ROOT) && $(CC) $(CFLAGS) $(INCLUDES) src/tests/test_fgt_glue.c \
	    $(GLUE) -o /tmp/test_fgt_glue && /tmp/test_fgt_glue
	cd $(ROOT) && $(CC) $(CFLAGS) $(INCLUDES) src/tests/test_fgt_glue.c \
	    $(GLUE) $(TITLE)/observe.c -o /tmp/test_fgt_glue_obs && /tmp/test_fgt_glue_obs

syntax-ps5:
	cd $(ROOT) && $(CC) -fsyntax-only $(COMMON) $(INCLUDES) \
	    -I/tmp/PS5_PayloadSDK/platform/include $(SOURCES)
