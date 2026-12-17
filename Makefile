CC_HOST ?= gcc
CC_DEV  ?= aarch64-linux-gnu-gcc
LVGL_DIR := third_party/lvgl
LVGL_SRCS := $(shell find $(LVGL_DIR)/src -name '*.c' | sort)
APP_SRCS := $(filter-out src/net.c,$(wildcard src/*.c)) src/net_stub.c
APP_SRCS_DEV := $(filter-out src/net_stub.c,$(wildcard src/*.c))

DEFS := -DLV_CONF_INCLUDE_SIMPLE -DLV_LVGL_H_INCLUDE_SIMPLE
INCS := -I. -I$(LVGL_DIR) -I$(LVGL_DIR)/src -Isrc

CFLAGS_COMMON := -O2 -g0 -w $(DEFS) $(INCS)
CFLAGS_HOST := $(CFLAGS_COMMON) -DHOST_SIM
CFLAGS_DEV := $(CFLAGS_COMMON) -Isrc -Ithird_party/mbedtls/include -Ithird_party/mbedtls/include/mbedtls

OBJ_HOST := $(patsubst %.c,build/host/%.o,$(LVGL_SRCS) $(APP_SRCS))
OBJ_DEV  := $(patsubst %.c,build/dev/%.o,$(LVGL_SRCS) $(APP_SRCS_DEV))

all: host device

host: build/vigil-host

device: build/vigil

build/host/%.o: %.c
	@mkdir -p $(dir $@)
	$(CC_HOST) $(CFLAGS_HOST) -c $< -o $@

build/dev/%.o: %.c
	@mkdir -p $(dir $@)
	$(CC_DEV) $(CFLAGS_DEV) -c $< -o $@

build/vigil-host: $(OBJ_HOST)
	@mkdir -p build
	$(CC_HOST) -o $@ $^ -lm -lpthread

build/vigil: $(OBJ_DEV)
	@mkdir -p build
	$(CC_DEV) -o $@ $^ third_party/mbedtls-build-aarch64/library/libmbedtls.a third_party/mbedtls-build-aarch64/library/libmbedx509.a third_party/mbedtls-build-aarch64/library/libmbedcrypto.a -lm -lpthread

clean:
	rm -rf build
# Host build with the real network stack (mbedTLS x86_64), used for
# end-to-end tests against a mock/real ARTEX backend.
HOSTNET_APP_OBJS := $(filter-out build/host/src/net_stub.o,$(OBJ_HOST)) build/hostnet/src/net.o
build/hostnet/src/net.o: src/net.c
	@mkdir -p $(dir $@)
	$(CC_HOST) $(CFLAGS_HOST) -Ithird_party/mbedtls/include -c $< -o $@
build/vigil-net: $(HOSTNET_APP_OBJS)
	@mkdir -p build
	$(CC_HOST) -o $@ $^ third_party/mbedtls/library/libmbedtls.a third_party/mbedtls/library/libmbedx509.a third_party/mbedtls/library/libmbedcrypto.a -lm -lpthread
