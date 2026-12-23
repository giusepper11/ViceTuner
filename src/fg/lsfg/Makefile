# The local pack is read by tests only.
PACK_ROOT ?= ../../../lsfg-private/build
OUT ?= build
FLAGS := -std=c11 -Wall -Wextra -Werror -O2 -I.
GRAPH := graph.c gpu/ng_graph.c gpu/ng_gpu_words.c
SOURCES := agc.c submit.c $(GRAPH)
OBJECTS := $(patsubst %.c,$(OUT)/%.o,$(SOURCES))
HEADERS := $(wildcard *.h gpu/*.h common/*.h ps5platform/*.h)
.PHONY: all check ps5
all: $(OUT)/libvt_lsfg.a
$(OUT)/libvt_lsfg.a: $(OBJECTS)
	$(AR) rcs "$@" $^
$(OUT)/%.o: %.c $(HEADERS) Makefile
	mkdir -p "$(@D)"
	$(CC) $(FLAGS) $(CFLAGS) -c "$<" -o "$@"
ps5:
	test -x "$(PS5_PAYLOAD_SDK)/bin/prospero-clang"
	$(MAKE) OUT=$(OUT)/ps5 CC="$(PS5_PAYLOAD_SDK)/bin/prospero-clang" AR="$(PS5_PAYLOAD_SDK)/bin/prospero-ar" all
check:
	@set -eu; dir=$$(mktemp -d); trap 'rm -f "$$dir/check"; rmdir "$$dir"' EXIT; \
	for suite in graph agc; do sources="$(GRAPH)"; if [ "$$suite" = agc ]; then sources="$(SOURCES)"; fi; \
	$(CC) $(FLAGS) $(CFLAGS) -I../.. -DVT_PRIVATE_PACK -UNDEBUG $$sources ../../tests/test_lsfg_$$suite.c -l:libmd.so.0 -o "$$dir/check"; \
	for flow in 25 33 50; do "$$dir/check" "$$flow" "$(PACK_ROOT)/native-$$flow/lsfg4.ngp"; done; done
