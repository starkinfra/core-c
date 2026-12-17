# Security policy

## Reporting a vulnerability

Report privately through GitHub: **Security → Report a vulnerability** on this
repository. Please do not open a public issue for anything that could affect a
signature, a key, or the acceptance of a webhook. Every report is acknowledged,
and a confirmed issue is fixed in the next release with credit to the reporter
unless they prefer none.

## Scope

In scope, because this library decides them:

- **Request signing** — the `Access-Id` / `Access-Time` / `Access-Signature`
  triple, and the exact bytes the signature covers. A body that differs from
  what was signed is a vulnerability, including when a locale, an encoding or a
  number format is what changed it.
- **Inbound verification** — `starkcore_parse_verify` and
  `starkcore_parse_and_verify`, the sorted-keys normalization they fall back on,
  and the public-key cache. Anything that makes a verifier return
  `STARKCORE_OK` for bytes that were not signed is the most serious class of
  report this project can receive.
- **Parsing untrusted input** — webhook content and API responses, including
  memory safety in the JSON layer and any denial of service reachable from a
  response body.
- **Symbol hygiene** — a non-`starkcore_*` exported symbol, or an unrenamed
  vendored symbol in an artifact, since either can silently rebind a host's own
  library.

Out of scope here, but please do report them upstream:

- libsecp256k1 — https://github.com/bitcoin-core/secp256k1/security
- cJSON — https://github.com/DaveGamble/cJSON/security
- OpenSSL — https://openssl-library.org/policies/general/security-policy/
- libcurl — https://curl.se/docs/security.html
- `ecdsa-c` itself — https://github.com/starkbank/ecdsa-c

Also out of scope: a host's own TLS stack, certificate validation and proxy
configuration. This library carries no HTTP and no TLS, by design — see the
Transport section of the README.

## What this library does and does not defend against

It does:

- sign exactly the bytes the caller supplied, with no reformatting, and print
  every number on the wire locale-independently;
- reject a webhook whose signature does not match, including when the content is
  not well-formed UTF-8, rather than normalizing it onto something that verifies;
- keep the Stark public-key cache per client, behind a lock, so a concurrent
  webhook handler cannot corrupt it;
- zero private key material before releasing it.

It does not:

- validate TLS, pin certificates, or retry — all three belong to the host's
  transport;
- bound peak memory while a response is being received. `starkcore_client_set_max_response_size`
  rejects an oversized body once it has arrived; a streaming bound belongs in the
  host's `starkcore_transport_fn`;
- protect a private key at rest. The PEM is the caller's to store safely;
- offer any protection against a host that shares a single non-client handle
  across threads. See the threading contract in `include/starkcore.h`.

## Supported versions

Only the latest release receives security fixes.
