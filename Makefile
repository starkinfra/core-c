# starkcore
#
#   make              static library
#   make shared       shared library with only starkcore_* exported
#   make curl         the optional libcurl transport, static and shared
#   make test         build and run the suite
#   make tsan         the cache race harness under ThreadSanitizer
#   make fuzz         libFuzzer over the two JSON entry points (clang only)
#   make check-exports  every exported symbol of every artifact
#   make install      headers, libraries and starkcore.pc under PREFIX
#
# libstarkcore has no HTTP and no TLS. ECDSA_PREFIX points at an ecdsa-c
# checkout or install; SECP256K1_PREFIX at libsecp256k1; OPENSSL_PREFIX at an
# OpenSSL 3.0 or later install (libcrypto). Defaults cover the
# sibling checkout, Homebrew on either architecture, and /usr/local.

CC ?= cc
AR ?= ar

# One source for the version: the public header. A bumped STARKCORE_VERSION
# moves the archive, the soname and starkcore_version() together.
# cut and awk rather than sed, because make counts parentheses inside a $(shell)
# call and a sed capture group would close it early; and the '#' is escaped,
# because make starts a comment at an unescaped one even inside quotes.
VERSION := $(shell grep '^\#define STARKCORE_VERSION ' include/starkcore.h | cut -d'"' -f2)
ABI_VERSION := $(shell grep '^\#define STARKCORE_ABI_VERSION ' include/starkcore.h | awk '{print $$3}')

PREFIX ?= /usr/local
INCLUDEDIR ?= $(PREFIX)/include
LIBDIR ?= $(PREFIX)/lib
PKGCONFIGDIR ?= $(LIBDIR)/pkgconfig

ECDSA_PREFIX ?= $(shell \
	for p in ../../starkbank/ecdsa-c /usr/local /usr; do \
		if [ -f "$$p/include/starkecdsa.h" ]; then echo $$p; break; fi; \
	done)
SECP256K1_PREFIX ?= $(shell \
	for p in /opt/homebrew/opt/secp256k1 /usr/local/opt/secp256k1 /ucrt64 /usr/local /usr; do \
		if [ -f "$$p/include/secp256k1.h" ]; then echo $$p; break; fi; \
	done)
OPENSSL_PREFIX ?= $(shell \
	for p in /opt/homebrew/opt/openssl@3 /usr/local/opt/openssl@3 /opt/homebrew/opt/openssl /usr/local/opt/openssl \
		/ucrt64 /usr/local /usr; do \
		if [ -f "$$p/include/openssl/evp.h" ]; then echo $$p; break; fi; \
	done)

ECDSA_LIB ?= $(firstword $(wildcard $(ECDSA_PREFIX)/libstarkecdsa.a $(ECDSA_PREFIX)/lib/libstarkecdsa.a))

# Mandatory flags are kept apart from the user-facing CFLAGS: a command-line
# CFLAGS overrides every makefile assignment, and losing -fvisibility=hidden
# would silently widen the exported surface.
#
# -fPIC is unconditional rather than a target-specific addition to `shared`:
# `make shared curl` compiled transport/curl.c without it, so the object could
# not be folded into an ELF shared library at all.
CFLAGS ?= -O2
TEST_CFLAGS ?= -O1 -g
REQUIRED_CFLAGS = -std=c99 -pedantic -Wall -Wextra -Wshadow -Wconversion -Wstrict-prototypes \
          -Wmissing-prototypes -Wpointer-arith -Wwrite-strings -Wcast-qual \
          -fvisibility=hidden -fPIC -MMD -MP
ALL_CFLAGS = $(REQUIRED_CFLAGS) $(CFLAGS)
CPPFLAGS += -Iinclude -Istarkcore -Ivendor -I$(ECDSA_PREFIX)/include -I$(SECP256K1_PREFIX)/include
# OpenSSL first: a libcrypto beside libsecp256k1 (a plain /usr/local keeps them
# together) must not shadow the one OPENSSL_PREFIX names.
# clean and uninstall build nothing, so they must work without OpenSSL.
ifneq ($(filter-out clean uninstall,$(or $(MAKECMDGOALS),all)),)
ifeq ($(strip $(OPENSSL_PREFIX)),)
$(error OPENSSL_PREFIX is empty: openssl/evp.h was not found under any default prefix; install OpenSSL 3.0 or later or set OPENSSL_PREFIX)
endif
endif
LDFLAGS += -L$(OPENSSL_PREFIX)/lib -L$(SECP256K1_PREFIX)/lib
LDLIBS += $(ECDSA_LIB) -lsecp256k1 -lcrypto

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
	starkcore/utils/lock.c \
	starkcore/utils/number.c \
	starkcore/utils/parse.c \
	starkcore/utils/request.c \
	starkcore/utils/rest.c \
	starkcore/utils/stream.c \
	starkcore/utils/url.c

# cJSON is compiled with every public symbol renamed to starkcore_cJSON_*; the
# -Wconversion family is upstream's business, not ours. Everything else the
# caller asked for DOES reach it: $(CFLAGS) carries the CI sanitizers and a
# packager's hardening flags, and cJSON is the only code here that parses
# untrusted bytes, so excluding it instrumented nothing that mattered.
#
# ENABLE_LOCALES is not optional. Without it cJSON hardcodes '.' as the decimal
# point while its printer still goes through sprintf("%1.15g") and its parser
# through strtod, both of which honour LC_NUMERIC - so under a comma-decimal
# locale starkcore_json_print emitted {"amount":1,5} as the body it then signed.
VENDOR_SOURCES = vendor/cJSON.c
VENDOR_CFLAGS = -std=c89 -include vendor/cjson_prefix.h -fvisibility=hidden -fPIC \
          -DCJSON_NESTING_LIMIT=64 -DENABLE_LOCALES $(CFLAGS)

OBJECTS = $(SOURCES:.c=.o)
VENDOR_OBJECTS = $(VENDOR_SOURCES:.c=.o)
# The shared and curl-shared links compile straight from source, so -MMD drops
# a .d beside the output rather than beside an object.
DEPENDS = $(OBJECTS:.o=.d) $(VENDOR_OBJECTS:.o=.d) transport/curl.d \
          libstarkcore.d libstarkcore_curl.d

UNAME := $(shell uname -s)
# The export list is enforced at link time, not only by -fvisibility=hidden:
# a statically linked dependency would otherwise be re-exported wholesale.
ifeq ($(UNAME),Darwin)
  SHARED_NAME = libstarkcore.dylib
  CURL_SHARED_NAME = libstarkcore_curl.dylib
  SHARED_FLAGS = -dynamiclib -install_name @rpath/$(SHARED_NAME) \
                 -current_version $(VERSION) -compatibility_version $(ABI_VERSION) \
                 -Wl,-exported_symbols_list,exports.txt -Wl,-headerpad_max_install_names
  CURL_SHARED_FLAGS = -dynamiclib -install_name @rpath/$(CURL_SHARED_NAME) \
                 -current_version $(VERSION) -compatibility_version $(ABI_VERSION) \
                 -Wl,-exported_symbols_list,exports.curl.txt -Wl,-headerpad_max_install_names
else
  SHARED_NAME = libstarkcore.so.$(ABI_VERSION)
  CURL_SHARED_NAME = libstarkcore_curl.so.$(ABI_VERSION)
  SHARED_FLAGS = -shared -Wl,-soname,$(SHARED_NAME) -Wl,--version-script,exports.map -Wl,--exclude-libs,ALL
  CURL_SHARED_FLAGS = -shared -Wl,-soname,$(CURL_SHARED_NAME) -Wl,--version-script,exports.curl.map -Wl,--exclude-libs,ALL
  # libstarkecdsa's curve.o references pthread_once, which lived only in
  # libpthread.so.0 before glibc 2.34; without this the link fails on older
  # glibc. Those distributions (Debian 11, RHEL 8, Amazon Linux 2) also ship
  # OpenSSL 1.1.1, which core-c no longer supports: they need an OpenSSL 3.0
  # install pointed at by OPENSSL_PREFIX.
  LDLIBS += -pthread
endif

.PHONY: all shared curl curl-shared test test-curl tsan fuzz fuzz-replay check-exports install uninstall clean

all: libstarkcore.a

libstarkcore.a: $(OBJECTS) $(VENDOR_OBJECTS)
	$(AR) rcs $@ $(OBJECTS) $(VENDOR_OBJECTS)

shared: ALL_CFLAGS += -DSTARKCORE_BUILD_SHARED
shared: $(SOURCES) $(VENDOR_SOURCES) exports.txt exports.map
	$(CC) $(VENDOR_CFLAGS) $(CPPFLAGS) -c vendor/cJSON.c -o vendor/cJSON.shared.o
	$(CC) $(ALL_CFLAGS) $(CPPFLAGS) $(SHARED_FLAGS) -o $(SHARED_NAME) $(SOURCES) vendor/cJSON.shared.o $(LDFLAGS) $(LDLIBS)

# Derived from the public header, so the exported set cannot drift from it.
exports.txt: include/starkcore.h
	grep -oE 'starkcore_[a-z_0-9]+\(' include/starkcore.h | sed 's/($$//' | sort -u | grep -v '^starkcore_transport_curl$$' | sed 's/^/_/' > $@

exports.map: include/starkcore.h
	printf 'STARKCORE_1 {\n  global: starkcore_*;\n  local: *;\n};\n' > $@

# The transport's own export list: one symbol, so a shared consumer that loads
# this library gets the transport and nothing else.
exports.curl.txt:
	printf '_starkcore_transport_curl\n' > $@

exports.curl.map:
	printf 'STARKCORE_CURL_1 {\n  global: starkcore_transport_curl;\n  local: *;\n};\n' > $@

# Opt-in transport. Linking it is the host's choice, so it is its own archive -
# and its own shared library, because a .NET, Delphi, ctypes or cgo host has no
# way to reach a symbol that only exists inside a static archive.
curl: libstarkcore_curl.a curl-shared

libstarkcore_curl.a: transport/curl.o
	$(AR) rcs $@ transport/curl.o

curl-shared: transport/curl.c exports.curl.txt exports.curl.map libstarkcore.a
	$(CC) $(ALL_CFLAGS) -DSTARKCORE_BUILD_SHARED -DSTARKCORE_WITH_CURL $(CPPFLAGS) \
		$(CURL_SHARED_FLAGS) -o $(CURL_SHARED_NAME) transport/curl.c \
		libstarkcore.a $(LDFLAGS) $(LDLIBS) -lcurl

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

# The bundled transport, linked and run against a loopback listener. CI only
# ever compiled transport/curl.c, which is how its dropped-header bug survived.
test-curl: libstarkcore.a libstarkcore_curl.a
	$(CC) -std=c99 $(TEST_CFLAGS) -Wall -Wextra $(CPPFLAGS) -o tests/curl \
		tests/curl.c libstarkcore_curl.a libstarkcore.a $(LDFLAGS) $(LDLIBS) -lcurl -pthread
	./tests/curl

# The public-key cache race is a data race, not a memory error, so only tsan
# sees it. Its own target because tsan cannot be combined with asan.
tsan: $(SOURCES) $(VENDOR_SOURCES)
	$(CC) $(VENDOR_CFLAGS) -fsanitize=thread $(CPPFLAGS) -c vendor/cJSON.c -o vendor/cJSON.tsan.o
	$(CC) -std=c99 -O1 -g -fsanitize=thread -Wall -Wextra $(CPPFLAGS) \
		-DTEST_FIXTURE_DIR='"tests/fixtures"' -o tests/thread \
		tests/thread.c $(SOURCES) vendor/cJSON.tsan.o $(LDFLAGS) $(LDLIBS) -pthread
	TSAN_OPTIONS="suppressions=tests/thread.supp halt_on_error=1" ./tests/thread

# starkcoreJsonPythonDumpsSorted runs on webhook bytes before any signature has
# been accepted, behind some 400 hand-written lines. clang only: libFuzzer is
# not in gcc. FUZZ_SECONDS bounds a CI run; 0 runs until stopped.
FUZZ_SECONDS ?= 60
fuzz: $(SOURCES) $(VENDOR_SOURCES)
	$(CC) $(VENDOR_CFLAGS) -fsanitize=fuzzer-no-link,address,undefined $(CPPFLAGS) \
		-c vendor/cJSON.c -o vendor/cJSON.fuzz.o
	$(CC) -std=c99 -O1 -g -fsanitize=fuzzer,address,undefined -Wall -Wextra $(CPPFLAGS) \
		-o tests/fuzz/run tests/fuzz/json.c $(SOURCES) vendor/cJSON.fuzz.o $(LDFLAGS) $(LDLIBS)
	./tests/fuzz/run tests/fuzz/corpus -max_total_time=$(FUZZ_SECONDS) -max_len=4096

# The same harness and corpus without libFuzzer, so the assertions are checked
# on a stock mac too - Apple's Command Line Tools ship no libFuzzer runtime.
fuzz-replay: $(SOURCES) $(VENDOR_SOURCES)
	$(CC) $(VENDOR_CFLAGS) -fsanitize=address,undefined $(CPPFLAGS) -c vendor/cJSON.c -o vendor/cJSON.fuzz.o
	$(CC) -std=c99 -O1 -g -fsanitize=address,undefined -Wall -Wextra $(CPPFLAGS) \
		-o tests/fuzz/replay tests/fuzz/replay.c tests/fuzz/json.c $(SOURCES) \
		vendor/cJSON.fuzz.o $(LDFLAGS) $(LDLIBS)
	./tests/fuzz/replay tests/fuzz/corpus

starkcore.pc: include/starkcore.h Makefile
	printf 'prefix=%s\nexec_prefix=$${prefix}\nlibdir=%s\nincludedir=%s\n\nName: starkcore\nDescription: Request signing, REST and webhook verification for the Stark APIs\nVersion: %s\nLibs: -L$${libdir} -lstarkcore\nLibs.private: -lstarkecdsa -lsecp256k1 -lcrypto\nCflags: -I$${includedir}\n' \
		"$(PREFIX)" "$(LIBDIR)" "$(INCLUDEDIR)" "$(VERSION)" > $@

# The unversioned name is what DllImport("starkcore"), ctypes.util.find_library
# and cgo -lstarkcore all probe for, so both symlinks are part of the install.
install: libstarkcore.a shared starkcore.pc
	mkdir -p $(DESTDIR)$(INCLUDEDIR) $(DESTDIR)$(LIBDIR) $(DESTDIR)$(PKGCONFIGDIR)
	cp include/starkcore.h $(DESTDIR)$(INCLUDEDIR)/
	cp libstarkcore.a $(DESTDIR)$(LIBDIR)/
	cp $(SHARED_NAME) $(DESTDIR)$(LIBDIR)/
	cp starkcore.pc $(DESTDIR)$(PKGCONFIGDIR)/
	@if [ "$(UNAME)" != "Darwin" ]; then \
		ln -sf $(SHARED_NAME) $(DESTDIR)$(LIBDIR)/libstarkcore.so.$(VERSION); \
		ln -sf $(SHARED_NAME) $(DESTDIR)$(LIBDIR)/libstarkcore.so; \
	fi

uninstall:
	rm -f $(DESTDIR)$(INCLUDEDIR)/starkcore.h
	rm -f $(DESTDIR)$(LIBDIR)/libstarkcore.a $(DESTDIR)$(LIBDIR)/libstarkcore_curl.a
	rm -f $(DESTDIR)$(LIBDIR)/libstarkcore.dylib $(DESTDIR)$(LIBDIR)/libstarkcore_curl.dylib
	rm -f $(DESTDIR)$(LIBDIR)/libstarkcore.so* $(DESTDIR)$(LIBDIR)/libstarkcore_curl.so*
	rm -f $(DESTDIR)$(PKGCONFIGDIR)/starkcore.pc

clean:
	rm -f $(OBJECTS) $(VENDOR_OBJECTS) $(DEPENDS) transport/curl.o
	rm -f vendor/cJSON.shared.o vendor/cJSON.tsan.o vendor/cJSON.fuzz.o
	rm -f libstarkcore.a libstarkcore_curl.a
	rm -f libstarkcore.dylib libstarkcore_curl.dylib libstarkcore.so.* libstarkcore_curl.so.*
	rm -f tests/run tests/curl tests/thread tests/fuzz/run tests/fuzz/replay starkcore.pc
	rm -f exports.txt exports.map exports.curl.txt exports.curl.map exports.unexpected
	rm -rf tests/run.dSYM tests/curl.dSYM tests/thread.dSYM tests/fuzz/run.dSYM tests/fuzz/replay.dSYM

# The exported set must be exactly the public header: a re-exported cJSON or
# libstarkecdsa symbol would collide with a host's own copy.
#
# The archives are checked too. They are what `make` produces by default and
# what a C or Go-cgo host links, -fvisibility=hidden has no effect on an archive
# member, and the cJSON renaming exists precisely so a host's own cJSON cannot
# collide with ours there. Checking only the shared library left that unguarded.
#
# The archive test is the whole "starkcore" namespace, not "starkcore_": an
# archive member has to give external linkage to every cross-file helper, so
# starkcoreStrdup and friends are legitimately there and are equally
# collision-proof. What must never appear is a bare cJSON_* or any other name a
# host could already own.
check-exports: shared curl
	@if [ "$(UNAME)" = "Darwin" ]; then nm -gU $(SHARED_NAME) | awk '{print $$3}' | sed 's/^_//'; \
	else nm -D --defined-only $(SHARED_NAME) | awk '$$2 != "A" {print $$3}' | sed 's/@@.*//'; fi \
	| grep -v '^starkcore_' > exports.unexpected || true
	@if [ -s exports.unexpected ]; then echo "unexpected exports in $(SHARED_NAME):"; cat exports.unexpected; exit 1; fi
	@if [ "$(UNAME)" = "Darwin" ]; then nm -gU $(CURL_SHARED_NAME) | awk '{print $$3}' | sed 's/^_//'; \
	else nm -D --defined-only $(CURL_SHARED_NAME) | awk '$$2 != "A" {print $$3}' | sed 's/@@.*//'; fi \
	| grep -v '^starkcore_transport_curl$$' > exports.unexpected || true
	@if [ -s exports.unexpected ]; then echo "unexpected exports in $(CURL_SHARED_NAME):"; cat exports.unexpected; exit 1; fi
	@for archive in libstarkcore.a libstarkcore_curl.a; do \
		nm -g $$archive 2>/dev/null | awk '$$2 ~ /^[A-TV-Z]$$/ {print $$3}' | sed 's/^_//' \
		| grep -v '^starkcore' | sort -u > exports.unexpected || true; \
		if [ -s exports.unexpected ]; then echo "unexpected external symbols in $$archive:"; cat exports.unexpected; exit 1; fi; \
	done
	@rm -f exports.unexpected
	@echo "exports: $$(if [ "$(UNAME)" = "Darwin" ]; then nm -gU $(SHARED_NAME); else nm -D --defined-only $(SHARED_NAME); fi | grep -c 'starkcore_') symbols in $(SHARED_NAME), 1 in $(CURL_SHARED_NAME), archives clean"

-include $(DEPENDS)
