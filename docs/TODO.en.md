# TODO / Known Issues

English | [简体中文](TODO.md)

This file records issues found during the migration that were **not fixed in
this pass** (mostly high-risk items or ones requiring a design decision).

## High priority / needs a design decision

- **Endianness portability**: `src/base/kdbCoding.h` currently passes bytes
  through in host byte order in `EncodeFixed*/DecodeFixed*` (encode/decode are
  self-consistent). Communication between same-architecture nodes and local
  persistence are correct, but **interop across architectures with different
  byte order** (e.g. an x86 node and a big-endian node in one cluster) requires
  explicit byte-order conversion at the encode/decode boundary.

- **OpenSSL version**: the network layer uses `TLSv1_2_*_method` (provided by
  OpenSSL 1.0.1+/1.1.x). It still builds and runs on OpenSSL 3.0 but emits
  deprecation warnings; migrating to `TLS_method` plus
  `SSL_CTX_set_min/max_proto_version` is recommended.

## Platform / build

- **Linux only**: depends on `epoll`, `SYS_gettid`, etc.; Windows / macOS are
  not supported yet. Cross-platform support would require abstracting the event
  loop and platform-specific syscalls.

## Code quality (low priority)

- The storage engine header `src/db/kdbStore.h` carries a TODO: validate
  key + value integrity with combined md5 + sha when forming a cluster.
- Some historical comments still contain performance-tuning notes; these can be
  gradually distilled into proper docs.
- Aggressive naming normalization unified file names, class names and include
  guards; a few internal local-variable styles (legacy abbreviations) could be
  further unified, but they do not affect functionality.

## Verification

- Because the core depends on Linux interfaces, post-migration build and run
  verification must be done on Linux via `scripts/build.sh` (a Windows dev
  machine cannot compile/verify locally).
