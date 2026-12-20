# ks standalone build and smoke test.
#
#   make              build libks.a + run fake-host smoke test
#   make lib          build the C library archive only
#   make lib-aarch64  compile the library archive for AArch64 (compile-only)
#   make test         build and run the fake-host smoke test
#   make audit        check include dependencies
#   make single-header  generate build/single-header/ks.h (STB-style release)
#   make check-single-header  compile/link/run the generated single header
#   make test-all     check-single-header + fake-host test + audit
#   make clean
#
# The fake host supplies x86_64/AArch64 types/trap-frame headers and implements
# the declared host ops. Real hosts replace the host headers and ops, not the
# syscall library sources. The smoke binary itself is x86_64-only.

CC ?= gcc
AR ?= ar
AARCH64_CC ?= aarch64-linux-gnu-gcc
BUILD_DIR ?= build
ARCH ?= x86_64
KS_LOG_LEVEL ?= 3
EXTRA_CFLAGS ?=

FAKE_HOST := tests/fake_host
HOST_INCLUDE := $(FAKE_HOST)/include
KTYPES_INCLUDE ?= ../ktypes/include
KPROC_INCLUDE ?= ../kproc/include
LIB_INCLUDE := include
LIB_SRC := src

ifeq ($(ARCH),x86_64)
ARCH_CFLAGS := -DARCH_X86_64=1 -DARCH_AARCH64=0 -DARCH_RISCV64=0
ARCH_TARGET_CFLAGS := -mno-red-zone -mno-mmx -mno-sse -mno-sse2 -mno-80387
else ifeq ($(ARCH),aarch64)
ARCH_CFLAGS := -DARCH_X86_64=0 -DARCH_AARCH64=1 -DARCH_RISCV64=0
ARCH_TARGET_CFLAGS :=
else
$(error unsupported ARCH=$(ARCH); the fake host provides x86_64 and AArch64 headers)
endif

LIB_SOURCES := \
	$(LIB_SRC)/syscall.c \
	$(LIB_SRC)/syscall_trace.c \
	$(LIB_SRC)/ks_host_memory.c \
	$(LIB_SRC)/ks_host_system.c \
	$(LIB_SRC)/ks_host_task.c \
	$(LIB_SRC)/ks_host_core.c \
	$(LIB_SRC)/ks_host_log.c \
	$(LIB_SRC)/ks_host_fs.c \
	$(LIB_SRC)/ks_host_net.c \
	$(LIB_SRC)/pmap_compat.c

LIB_OBJS := $(patsubst $(LIB_SRC)/%.c,$(BUILD_DIR)/lib/%.o,$(LIB_SOURCES))
LIB := $(BUILD_DIR)/libks.a

LIB_CFLAGS := -std=gnu11 -O2 -g -Wall -Wextra -Werror
LIB_CFLAGS += -ffreestanding -fno-builtin -fno-tree-loop-distribute-patterns
LIB_CFLAGS += -fno-stack-protector -fno-common
LIB_CFLAGS += $(ARCH_TARGET_CFLAGS)
LIB_CFLAGS += -nostdinc -I$(HOST_INCLUDE) -I$(KTYPES_INCLUDE) -I$(KPROC_INCLUDE)
LIB_CFLAGS += -I$(LIB_INCLUDE) -I$(LIB_SRC)
LIB_CFLAGS += $(ARCH_CFLAGS) -DKS_LOG_LEVEL=$(KS_LOG_LEVEL)
LIB_CFLAGS += $(EXTRA_CFLAGS)
export KTYPES_INCLUDE
export KPROC_INCLUDE

TEST_CFLAGS := -std=gnu11 -O2 -g -Wall -Wextra -Werror -MMD -MP $(EXTRA_CFLAGS)

FAKE_HOST_OBJS := \
	$(BUILD_DIR)/$(FAKE_HOST)/fake_host.o \
	$(BUILD_DIR)/$(FAKE_HOST)/platform.o
TEST_BIN := $(BUILD_DIR)/ks-smoke
DEPFILES := $(LIB_OBJS:.o=.d) $(FAKE_HOST_OBJS:.o=.d)

.PHONY: all lib lib-aarch64 test audit single-header check-single-header test-all clean
.DEFAULT_GOAL := all

all: test

lib: $(LIB)

# Compile the modular library for AArch64 with the fake host's AArch64
# trap-frame headers. This is compile-only: the x86_64 fake-host smoke binary
# is not built or run for this target.
lib-aarch64:
	$(MAKE) --no-print-directory ARCH=aarch64 CC=$(AARCH64_CC) \
		BUILD_DIR=$(BUILD_DIR)/aarch64 lib

test: $(TEST_BIN)
	./$(TEST_BIN)

$(LIB): $(LIB_OBJS)
	@mkdir -p $(dir $@)
	$(AR) rcs $@ $^

$(BUILD_DIR)/lib/%.o: $(LIB_SRC)/%.c Makefile
	@mkdir -p $(dir $@)
	$(CC) $(LIB_CFLAGS) -c $< -o $@

$(BUILD_DIR)/$(FAKE_HOST)/fake_host.o: $(FAKE_HOST)/fake_host.c Makefile
	@mkdir -p $(dir $@)
	$(CC) $(LIB_CFLAGS) -c $< -o $@

$(BUILD_DIR)/$(FAKE_HOST)/platform.o: $(FAKE_HOST)/platform.c Makefile
	@mkdir -p $(dir $@)
	$(CC) $(TEST_CFLAGS) -c $< -o $@

$(TEST_BIN): $(FAKE_HOST_OBJS) $(LIB)
	@mkdir -p $(dir $@)
	$(CC) -o $@ $(FAKE_HOST_OBJS) -Wl,--whole-archive $(LIB) -Wl,--no-whole-archive

audit:
	./tools/check_missing.py --arch $(ARCH) --host-include $(HOST_INCLUDE) \
		--host-include $(KTYPES_INCLUDE) --host-include $(KPROC_INCLUDE)

single-header:
	CC="$(CC)" python3 tools/amalgamate.py

check-single-header: single-header
	CC="$(CC)" python3 tests/check_single_header.py

test-all: check-single-header
	$(MAKE) --no-print-directory test
	$(MAKE) --no-print-directory audit

clean:
	rm -rf $(BUILD_DIR)

-include $(DEPFILES)
