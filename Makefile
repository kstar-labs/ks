# ks standalone build and smoke test.
#
#   make              build libks.a + run fake-host smoke test
#   make lib          build the C library archive only
#   make test         build and run the fake-host smoke test
#   make audit        check include dependencies
#   make single-header  generate dist/ks.h (STB-style release)
#   make check-single-header  compile/link/run the generated single header
#   make test-all     check-single-header + fake-host test + audit
#   make clean
#
# The fake host supplies x86_64 types/trap-frame headers and implements the
# declared host ops. Real hosts replace the host headers and ops, not the
# syscall library sources.

CC ?= gcc
AR ?= ar
BUILD_DIR ?= build
ARCH ?= x86_64
KS_LOG_LEVEL ?= 3
EXTRA_CFLAGS ?=

FAKE_HOST := tests/fake_host
HOST_INCLUDE := $(FAKE_HOST)/include
KTYPES_INCLUDE ?= ../ktypes/include
VENDOR := vendor/avatar-next
LIB_INCLUDE := $(VENDOR)/include
LIB_KERNEL := $(VENDOR)/kernel

ifeq ($(ARCH),x86_64)
ARCH_CFLAGS := -DARCH_X86_64=1 -DARCH_AARCH64=0 -DARCH_RISCV64=0
else
$(error unsupported ARCH=$(ARCH); the fake host currently provides x86_64 headers)
endif

LIB_SOURCES := \
	$(VENDOR)/kernel/linux/syscall.c \
	$(VENDOR)/kernel/linux/syscall_trace.c \
	$(VENDOR)/kernel/linux/ks_host_memory.c \
	$(VENDOR)/kernel/linux/ks_host_system.c \
	$(VENDOR)/kernel/linux/ks_host_task.c \
	$(VENDOR)/kernel/linux/ks_host_core.c \
	$(VENDOR)/kernel/linux/ks_host_log.c \
	$(VENDOR)/kernel/linux/ks_host_fs.c \
	$(VENDOR)/kernel/linux/ks_host_net.c \
	$(VENDOR)/kernel/linux/mm/pmap_compat.c

LIB_OBJS := $(patsubst $(VENDOR)/%.c,$(BUILD_DIR)/lib/%.o,$(LIB_SOURCES))
LIB := $(BUILD_DIR)/libks.a

LIB_CFLAGS := -std=gnu11 -O2 -g -Wall -Wextra -Werror
LIB_CFLAGS += -ffreestanding -fno-builtin -fno-tree-loop-distribute-patterns
LIB_CFLAGS += -fno-stack-protector -fno-common -mno-red-zone
LIB_CFLAGS += -mno-mmx -mno-sse -mno-sse2 -mno-80387
LIB_CFLAGS += -nostdinc -I$(HOST_INCLUDE) -I$(KTYPES_INCLUDE)
LIB_CFLAGS += -I$(LIB_INCLUDE) -I$(LIB_KERNEL)
LIB_CFLAGS += $(ARCH_CFLAGS) -DKS_LOG_LEVEL=$(KS_LOG_LEVEL)
LIB_CFLAGS += $(EXTRA_CFLAGS)
export KTYPES_INCLUDE

TEST_CFLAGS := -std=gnu11 -O2 -g -Wall -Wextra -Werror -MMD -MP $(EXTRA_CFLAGS)

FAKE_HOST_OBJS := \
	$(BUILD_DIR)/$(FAKE_HOST)/fake_host.o \
	$(BUILD_DIR)/$(FAKE_HOST)/platform.o
TEST_BIN := $(BUILD_DIR)/ks-smoke
DEPFILES := $(LIB_OBJS:.o=.d) $(FAKE_HOST_OBJS:.o=.d)

.PHONY: all lib test audit single-header check-single-header test-all clean
.DEFAULT_GOAL := all

all: test

lib: $(LIB)

test: $(TEST_BIN)
	./$(TEST_BIN)

$(LIB): $(LIB_OBJS)
	@mkdir -p $(dir $@)
	$(AR) rcs $@ $^

$(BUILD_DIR)/lib/%.o: $(VENDOR)/%.c Makefile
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
		--host-include $(KTYPES_INCLUDE)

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
