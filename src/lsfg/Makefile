# Optional Vulkan library. No game payload or private assets required.
OPENFRAME ?= $(abspath ../../lsfg-private/OpenFramePS5)
VULKAN_INCLUDE ?= /usr/include
OF := $(OPENFRAME)
FLAGS := -std=c99 -Wall -Wextra -Werror -DLAB_FLOW14 -DLAB_INTEGRATED16 \
         -I. -I$(OF)/include -I$(OF)/src/radv -I$(OF)/games/present -I$(VULKAN_INCLUDE)
.PHONY: all check
all: libvt_lsfg.a

libvt_lsfg.a: vt_lsfg.c vt_lsfg.h $(OF)/games/present/ogm/ogm.h $(OF)/games/present/lab34/owner.h
	$(CC) $(CPPFLAGS) $(CFLAGS) $(FLAGS) -c vt_lsfg.c -o vt_lsfg.o
	$(AR) rcs $@ vt_lsfg.o

check:
	@set -eu; out=$$(mktemp -d); trap 'rm -f "$$out/test"; rmdir "$$out"' EXIT; \
	$(CC) $(CPPFLAGS) $(CFLAGS) $(FLAGS) -UNDEBUG vt_lsfg.c ../tests/test_lsfg.c $(LDFLAGS) -o "$$out/test"; \
	"$$out/test"

VULKAN_LIB ?= -l:libvulkan.so.1
.PHONY: check-vulkan check-private
check-private: GRAPH_FLAGS = -DVT_PRIVATE_GRAPH -I"$(GRAPH_DIR)"
check-private: GRAPH_SRC = $(OF)/games/present/ngp.c
check-vulkan check-private:
	@set -eu; if [ "$@" = check-private ]; then test -n "$(GRAPH_DIR)" && test -f "$(GRAPH_DIR)/ngp_private.h" || { echo "Set GRAPH_DIR to private viewer headers"; exit 1; }; fi; \
	out=$$(mktemp -d); trap 'rm -f "$$out/test"; rmdir "$$out"' EXIT; \
	$(CC) $(CPPFLAGS) $(CFLAGS) $(FLAGS) -UNDEBUG -DLAB_HOST $(GRAPH_FLAGS) vt_lsfg.c \
	../tests/test_lsfg_vulkan.c $(OF)/src/radv/pass.c $(GRAPH_SRC) $(LDFLAGS) $(VULKAN_LIB) -o "$$out/test"; \
	"$$out/test"

# Private PS5 archive for linking directly into the homebrew renderer.
GRAPH_DIR ?= $(abspath ../../lsfg-private/build/viewer)
PS5_OUT ?= $(abspath ../../lsfg-private/build/ps5)
PS5_CC = $(PS5_PAYLOAD_SDK)/bin/prospero-clang
PS5_AR = $(PS5_PAYLOAD_SDK)/bin/prospero-ar
.PHONY: ps5
ps5:
	@test -x "$(PS5_CC)" && test -f "$(GRAPH_DIR)/ngp_private.h" || { echo "Set PS5_PAYLOAD_SDK and build the viewer first"; exit 1; }
	mkdir -p "$(PS5_OUT)"
	$(PS5_CC) $(FLAGS) -O2 -c vt_lsfg.c -o "$(PS5_OUT)/vt_lsfg.o"
	$(PS5_CC) $(FLAGS) -O2 -c $(OF)/src/radv/pass.c -o "$(PS5_OUT)/pass.o"
	$(PS5_CC) $(FLAGS) -O2 -I"$(GRAPH_DIR)" -c $(OF)/games/present/ngp.c -o "$(PS5_OUT)/ngp.o"
	$(PS5_AR) rcs "$(PS5_OUT)/libvt_lsfg_owner.a" "$(PS5_OUT)/vt_lsfg.o" "$(PS5_OUT)/pass.o" "$(PS5_OUT)/ngp.o"
