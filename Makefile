# starkcore
#
#   make            static library
#   make shared     shared library with only starkcore_* exported
#   make curl       the optional libcurl transport as a separate archive
#   make test       build and run the suite
#
# libstarkcore has no HTTP and no TLS. ECDSA_PREFIX points at an ecdsa-c
# checkout or install; SECP256K1_PREFIX at libsecp256k1. Defaults cover the
# sibling checkout, Homebrew on either architecture, and /usr/local.

CC ?= cc
AR ?= ar

ECDSA_PREFIX ?= $(shell \
	for p in ../../starkbank/ecdsa-c /usr/local /usr; do \
		if [ -f "$$p/include/starkecdsa.h" ]; then echo $$p; break; fi; \
	done)
SECP256K1_PREFIX ?= $(shell \
	for p in /opt/homebrew/opt/secp256k1 /usr/local/opt/secp256k1 /usr/local /usr; do \
		if [ -f "$$p/include/secp256k1.h" ]; then echo $$p; break; fi; \
	done)

ECDSA_LIB ?= $(firstword $(wildcard $(ECDSA_PREFIX)/libstarkecdsa.a $(ECDSA_PREFIX)/lib/libstarkecdsa.a))

# Mandatory flags are kept apart from the user-facing CFLAGS: a command-line
# CFLAGS overrides every makefile assignment, and losing -fvisibility=hidden
# or -fPIC would silently widen the exported surface.
CFLAGS ?= -O2
TEST_CFLAGS ?= -O1 -g
REQUIRED_CFLAGS = -std=c99 -pedantic -Wall -Wextra -Wshadow -Wconversion -Wstrict-prototypes \
          -Wmissing-prototypes -Wpointer-arith -Wwrite-strings -Wcast-qual \
          -fvisibility=hidden
ALL_CFLAGS = $(REQUIRED_CFLAGS) $(CFLAGS)
CPPFLAGS += -Iinclude -Istarkcore -Ivendor -I$(ECDSA_PREFIX)/include -I$(SECP256K1_PREFIX)/include
LDFLAGS += -L$(SECP256K1_PREFIX)/lib
LDLIBS += $(ECDSA_LIB) -lsecp256k1

SOURCES = \
	starkcore/environment.c \
	starkcore/error.c \
	starkcore/user/user.c \
	starkcore/utils/api.c \
	starkcore/utils/auth.c \
	starkcore/utils/cache.c \
	starkcore/utils/case.c \
	starkcore/utils/checks.c \
	starkcore/utils/headers.c \
	starkcore/utils/host.c \
	starkcore/utils/json.c \
	starkcore/utils/number.c \
	starkcore/utils/parse.c \
	starkcore/utils/request.c \
	starkcore/utils/rest.c \
	starkcore/utils/stream.c \
	starkcore/utils/url.c

# cJSON is compiled with every public symbol renamed to starkcore_cJSON_*; the
# -Wconversion family is upstream's business, not ours.
VENDOR_SOURCES = vendor/cJSON.c
VENDOR_CFLAGS = -std=c89 -O2 -include vendor/cjson_prefix.h -fvisibility=hidden -DCJSON_NESTING_LIMIT=64

OBJECTS = $(SOURCES:.c=.o)
VENDOR_OBJECTS = $(VENDOR_SOURCES:.c=.o)

UNAME := $(shell uname -s)
# The export list is enforced at link time, not only by -fvisibility=hidden:
# a statically linked dependency would otherwise be re-exported wholesale.
ifeq ($(UNAME),Darwin)
  SHARED_NAME = libstarkcore.dylib
  SHARED_FLAGS = -dynamiclib -install_name @rpath/$(SHARED_NAME) -Wl,-exported_symbols_list,exports.txt
else
  SHARED_NAME = libstarkcore.so.1
  SHARED_FLAGS = -shared -Wl,-soname,$(SHARED_NAME) -Wl,--version-script,exports.map -Wl,--exclude-libs,ALL
endif

.PHONY: all shared curl test check-exports clean

all: libstarkcore.a

libstarkcore.a: $(OBJECTS) $(VENDOR_OBJECTS)
	$(AR) rcs $@ $(OBJECTS) $(VENDOR_OBJECTS)

shared: ALL_CFLAGS += -fPIC -DSTARKCORE_BUILD_SHARED
shared: VENDOR_CFLAGS += -fPIC
shared: $(SOURCES) $(VENDOR_SOURCES) exports.txt exports.map
	$(CC) $(VENDOR_CFLAGS) $(CPPFLAGS) -c vendor/cJSON.c -o vendor/cJSON.shared.o
	$(CC) $(ALL_CFLAGS) $(CPPFLAGS) $(SHARED_FLAGS) -o $(SHARED_NAME) $(SOURCES) vendor/cJSON.shared.o $(LDFLAGS) $(LDLIBS)

# Derived from the public header, so the exported set cannot drift from it.
exports.txt: include/starkcore.h
	grep -oE 'starkcore_[a-z_0-9]+\(' include/starkcore.h | sed 's/($$//' | sort -u | grep -v '^starkcore_transport_curl$$' | sed 's/^/_/' > $@

exports.map: include/starkcore.h
	printf 'STARKCORE_1 {\n  global: starkcore_*;\n  local: *;\n};\n' > $@

# Opt-in transport. Linking it is the host's choice, so it is its own archive.
curl: transport/curl.o
	$(AR) rcs libstarkcore_curl.a transport/curl.o

transport/curl.o: transport/curl.c
	$(CC) $(ALL_CFLAGS) $(CPPFLAGS) -DSTARKCORE_WITH_CURL -c $< -o $@

vendor/cJSON.o: vendor/cJSON.c vendor/cjson_prefix.h
	$(CC) $(VENDOR_CFLAGS) $(CPPFLAGS) -c $< -o $@

%.o: %.c
	$(CC) $(ALL_CFLAGS) $(CPPFLAGS) -c $< -o $@

test: libstarkcore.a
	$(CC) -std=c99 $(TEST_CFLAGS) -Wall -Wextra $(CPPFLAGS) -DTEST_FIXTURE_DIR='"tests/fixtures"' \
		-o tests/run tests/test.c libstarkcore.a $(LDFLAGS) $(LDLIBS)
	./tests/run

clean:
	rm -f $(OBJECTS) $(VENDOR_OBJECTS) vendor/cJSON.shared.o transport/curl.o
	rm -f libstarkcore.a libstarkcore_curl.a libstarkcore.dylib libstarkcore.so.1 tests/run exports.txt exports.map
	rm -rf tests/run.dSYM

# The exported set must be exactly the public header: a re-exported cJSON or
# libstarkecdsa symbol would collide with a host's own copy.
check-exports: shared
	@if [ "$(UNAME)" = "Darwin" ]; then nm -gU $(SHARED_NAME) | awk '{print $$3}' | sed 's/^_//'; \
	else nm -D --defined-only $(SHARED_NAME) | awk '$$2 != "A" {print $$3}' | sed 's/@@.*//'; fi \
	| grep -v '^starkcore_' > exports.unexpected || true
	@if [ -s exports.unexpected ]; then echo "unexpected exported symbols:"; cat exports.unexpected; exit 1; fi
	@echo "exports: $$(if [ "$(UNAME)" = "Darwin" ]; then nm -gU $(SHARED_NAME); else nm -D --defined-only $(SHARED_NAME); fi | grep -c 'starkcore_') symbols, all starkcore_*"
