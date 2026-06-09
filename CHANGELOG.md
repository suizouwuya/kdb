# Changelog

All notable changes to this project are documented in this file.
The format is based on [Keep a Changelog](https://keepachangelog.com/).

## [0.1.0] - 2026-04-20

### Added
- Initial standalone release of **ksdb**: a self-contained, TLS-secured,
  primary/standby strongly-consistent replicated key-value store.
- Persistent storage engine with redo log and crash recovery (`src/db`).
- Two-phase transactions: `prepare / commit / rollback`, conditional writes.
- Primary/standby consistency state machine and online node join (`src/cluster`).
- TLS-secured inter-node RPC framework (`src/rpc`, `src/network`).
- One-click build via `scripts/build.sh` and self-signed certificate
  generation via `scripts/buildca.sh`.
- Multi-threaded stress-test / demo executable `testcluster` (`tests/cluster`).
- Bilingual documentation (Chinese / English).

### Changed
- Reorganized into a standard open-source layout (`include/` + `src/` +
  `tests/` + `docs/` + `cmake/`).
- Normalized legacy naming to the `kdb*` family, cleaned up include guards, and
  removed vendor-specific markers from sources and documentation.
- Replaced the in-house build system with a self-contained CMake project that
  depends only on STL / Linux / OpenSSL / Boost.

### Removed
- Dead code referencing the removed in-house logging facility.
