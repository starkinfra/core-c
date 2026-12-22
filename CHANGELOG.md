# Changelog

All notable changes to this project will be documented in this file.

The format is based on [Keep a Changelog](https://keepachangelog.com/en/1.0.0/)
and this project adheres to the following versioning pattern:

Given a version number MAJOR.MINOR.PATCH, increment:

- MAJOR version when **breaking changes** are introduced;
- MINOR version when **backwards compatible changes** are introduced;
- PATCH version when backwards compatible bug **fixes** are implemented.


## [Unreleased]
### Added
- ApiClient user

## [0.2.0] - 2026-12-17
### Added
- prime256v1 and secp384r1 private keys, through ecdsa-c 0.2.0. The SDK loads
  such keys and signs requests with them (SHA-256 on prime256v1, SHA-384 on
  secp384r1); whether the Stark API accepts a request signed with them is
  decided by the API.
### Changed
- `starkcore_auth_verify` and webhook verification accept a Stark public key on
  prime256v1 or secp384r1 (SHA-256 / SHA-384), so verification keeps working if
  the API's key moves to one of those curves.
- **Breaking:** requires ecdsa-c 0.2.0 and OpenSSL libcrypto 3.0 or later for
  every user, secp256k1-only ones included; link with `-lcrypto`. Debian 11,
  RHEL 8 and Amazon Linux 2 ship OpenSSL 1.1.1 and are no longer supported
  without a separate OpenSSL 3 install (OPENSSL_PREFIX).
- `starkcore.pc` lists `-lstarkecdsa -lsecp256k1 -lcrypto` in `Libs.private`.
- macOS shared libraries are linked with `-headerpad_max_install_names`.
- The private key error message says only SEC1 "BEGIN EC PRIVATE KEY" is
  accepted; `openssl genpkey` writes PKCS#8, which is rejected.
- A prime256v1 or secp384r1 key is no longer rejected by
  `starkcore_check_private_key` or when the user is constructed; if the API
  does not accept it, the failure appears on the first request instead.
  core-python's `check_private_key` still demands secp256k1, so the C SDK
  leads here.
### Fixed
- Webhook verification accepts a signature from any key `/public-key` lists, not only the newest, so
  events signed with the old key still verify during a Stark key rotation. A key that is no longer
  listed stops being trusted, and a response without `publicKeys` is an error instead of an invalid signature.

## [0.1.1] - 2026-09-18
### Fixed
- The vendored cJSON no longer exports its 78 renamed functions from a Windows
  DLL that links libstarkcore.a: cJSON.h defaults to `__declspec(dllexport)`
  there, and an explicit export directive in an archive member survives the
  linker's `--exclude-libs`, so `CJSON_HIDE_SYMBOLS` is defined for every
  translation unit through `vendor/cjson_prefix.h`

## [0.1.0] - 2026-09-15
### Added
- Request signing, URL and header assembly, User-Agent, Accept-Language
- Project, Organization, MarketplaceApp and public users
- Transport callback interface; optional libcurl transport
- REST shapes with envelope unwrapping, cursor pagination, status mapping
- Inbound signature verification with the sorted-keys fallback and public-key cache
- camelCase/snake_case/kebab-case, API cast, query-string encoding, wire date forms
- Opaque JSON handle over vendored, symbol-prefixed cJSON 1.7.18
- `STARKCORE_VERSION` in the public header; `starkcore_version()` and the ELF
  soname both derive from it
- Threading contract in the header and README
- `install` / `uninstall` targets and a generated `starkcore.pc`
- Shared libcurl transport (`libstarkcore_curl.dylib` / `.so.1`) so a host that
  loads shared libraries can reach `starkcore_transport_curl`
- `tests/tools/generateExpected.py`, which regenerates the golden fixture from
  core-python and stamps the versions that produced it; CI regenerates and diffs
- Golden fixture coverage for the 1e15 / 2^53 boundary, control bytes
  U+007F-U+009F, NUL-bearing and duplicate keys, and pagination transcripts
  recorded from core-python's own `get_stream`
- `make tsan`, `make fuzz`, `make fuzz-replay` and `make test-curl`; the vendored
  parser now receives `CFLAGS`, so CI sanitizers reach it
- Header dependency tracking (`-MMD -MP`)
- `THIRD-PARTY-NOTICES` and `SECURITY.md`
- Tests for the 27 public entry points that had none

### Fixed
- Public-key cache is locked across the read-copy and the free-replace, so an
  inbound webhook can no longer drive a use-after-free or a double free on the
  verification path
- Strict UTF-8 validation in the signature-fallback normalizer: malformed,
  overlong or out-of-range sequences are rejected instead of normalizing onto a
  different string that a genuine signature covers
- JSON layer is locale-independent: cJSON is built with `ENABLE_LOCALES` and the
  float token is no longer re-parsed with `strtod`, so a comma-decimal
  `LC_NUMERIC` can no longer corrupt the signed request body or break webhook
  re-verification
- An empty `cursor` ends a stream, as it does in python, instead of re-fetching
  the same page forever
- `starkcore_url_encode` rejects a non-object query instead of dereferencing NULL
- `starkcoreJsonPythonDumpsSorted` matches python for keys containing U+0000,
  duplicate keys (last wins) and U+007F
- `starkcore_api_uncast` collapses duplicate snake keys, last wins
- Integers up to 2^53 encode as integers in a query string, not as `1e+18` or a
  trailing `.0`
- `starkcore_json_append` releases the value on its failure paths, as documented
  and as `starkcore_json_set_json` already did
- The libcurl transport no longer drops every header, and reports a failure,
  when `curl_slist_append` cannot allocate
- Private key material is scrubbed through a volatile pointer, which no
  optimizer may elide
- ELF links add `-pthread`, which `libstarkecdsa` needs on glibc below 2.34
