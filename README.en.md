# ksdb

English | [简体中文](README.md)

**ksdb** (Key Sync Database; code and configuration consistently use the `kdb` prefix) is a self-contained, TLS-secured, strongly-consistent primary/standby
replicated **key-value (KV) database** library (C++11) that can be embedded
directly as a KV store. It bundles a redo-log transactional storage engine, a
two-node consistency state machine, online scale-out, and tamper detection,
depending only on the STL / Linux / OpenSSL / Boost.

Design rationale -- why per-write 2PC instead of Raft, why the earlier
raft + leveldb approach was abandoned, and the ms-to-us optimization journey --
is documented in [docs/design.md](docs/design.md) (Chinese only for now).

> Depends on Linux-only interfaces (epoll, etc.); build and run on **Linux**. Install the [dependencies](#dependencies) before the first build.

## Performance & reliability

- **RPO = 0**: strongly-consistent replication; zero loss of committed data on failover (the peer has `prepare`d and `fsync`ed before the primary commits).
- **Read RTO = 0**: the standby always holds a ready-to-serve read replica; reads bypass the replication path with zero rebuild and can take read traffic instantly (standby reads may briefly lag the primary, see below).
- **Write throughput**: ~86k ops/s single-node, ~34k ops/s primary/standby (NVMe).
- **Read throughput**: ~860k ops/s (NVMe).

Full methodology, environment comparison and raw logs: [docs/benchmark.md](docs/benchmark.md).

## Features

- **Strongly-consistent primary/standby replication**: per-write two-phase (`prepare → commit/rollback`); both sides stay identical.
- **Read replicas**: any node that has joined (`joined`+), including the standby, can serve reads directly from the in-memory KV view; note that standby reads may briefly lag the primary (stale reads possible) -- see the [Roadmap](#roadmap) for the planned fix.
- **Crash-recoverable**: data files + redo log (WAL), sharded by seqID with automatic rotation.
- **Transactions**: two-phase `prepare / commit / rollback`, with conditional writes (`setIf` / `updateIf`).
- **Online scale-out**: add a standby at runtime; the primary stops writes, degrades, catches up, then resumes writable.
- **Tamper detection**: SHA-based fingerprints of data / redo, checked at startup and at runtime.
- **Hierarchical prefix lookup**: `findKeys` searches keys by prefix, with or without child levels.
- **Runtime ops RPC**: tool RPCs to switch primary/standby roles online, query cluster state, and remove nodes.
- **TLS everywhere**: inter-node traffic always uses mutual authentication.
- **No proprietary dependencies**: only STL / Linux / OpenSSL / Boost; statically linked so no extra `.so` at runtime.

## Quick start

One-click build and single-node stress test (certs auto-generated; Boost/OpenSSL statically linked):

```bash
cd scripts && bash ./build.sh        # one-click build, output under ../build/
cd ../build && ./testcluster 150 500 # 150 threads, 500x1000 writes + reads
```

`testcluster [threads] [ops_in_thousands]`: multi-threaded `set` writes first, then randomized `get` read verification.
Write throughput is similar across 100-200 threads; read throughput peaks around 120 threads. See [docs/benchmark.md](docs/benchmark.md) for tuning data.

### Online scale-out: add a standby (read replica)

Reuse the same certificates; the standby uses a separate `dbpath`:

```bash
cp -pr build build2
cp config/kdb.config.slave build2/kdb.config
cd build2 && ./testcluster 10 6
```

The primary is not writable until the standby catches up; once the standby authenticates and finishes syncing, the primary resumes writable and the standby serves reads as a read replica. See [config/kdb.config](config/kdb.config) (primary) and [config/kdb.config.slave](config/kdb.config.slave) (standby).

## Consistency state machine

Each node keeps a data state: `init → joining → joined → synced → donor`. A node can serve reads once joined (`joined`+); only a node set as master in `donor` can serve writes.

```mermaid
stateDiagram-v2
    [*] --> init
    init --> joining: deploy-master enters directly / connected + authed
    joining --> joined: initial sync done (deploy-master skips sync)
    joined --> synced: prepared transactions caught up
    synced --> donor: set master AND (single node OR standby synced and agrees)

    donor --> synced: set standby / session changed (auto demote)
    synced --> joined: restart (state persisted up to joined)
    donor --> joined: restart
    joining --> init: auth lost / disconnected (non deploy-master fallback)
```

- **Promote**: once a node reaches `synced`, setting it as master promotes it to `donor` (writable); in a replicated setup the peer must be `synced` and agree before the primary promotes and marks the peer as standby.
- **Demote**: setting a node as standby triggers `donor → synced` (stops writes); a changed primary/standby session auto-demotes the primary to avoid split-brain; if the peer goes offline while in `donor`, its tracked state drops to `synced`.
- **Restart**: state is persisted at most to `joined`; after restart a node re-catches-up from `joined` instead of serving on stale state.

### Setting master (isSetMaster)

- **Static config**: `is_deploy_master=1` in `kdb.config` marks the deploy master; a single node (no standby) auto-sets `isSetMaster=true` at the `synced` stage and promotes to `donor`.
- **Runtime switch**: a tool RPC (`onRequestToolSetState`) sets a node to master/slave; `isSetMaster` is persisted to the cluster state file, and setting one node as master notifies the peer to clear its `isSetMaster`, guaranteeing a single global master.

More details: [docs/architecture.en.md](docs/architecture.en.md).

## Limitations

- **Data model**: string KV only (no hash / list / set / zset).
- **Deletion**: key deletion is not exposed in the public API yet (the storage layer reserves a `DEL` operation type).
- **Topology**: two-node primary/standby with a single writer; multi-node clustering is on the [Roadmap](#roadmap).
- **Memory**: the full KV set resides in the in-memory view, so dataset size is bounded by RAM.
- **Protocol**: embedded as a C++ library; inter-node traffic uses a custom TLS RPC protocol (not Redis RESP).

## Roadmap

Planned directions, not yet implemented in the current version:

1. **Multi-node concurrent writes (multi-master)**: partition the write space via seq partitioning (or an explicit "partition ID") so multiple nodes write in parallel, enabling multi-master writes.
2. **Clustering with tunable consistency**: evolve two-phase commit (2PC) into three-phase (3PC) -- after a quorum finishes 1PC, 2PC asks nodes whether they are ready (reducing 3PC failure probability), then 3PC commits; with two consistency levels:
   - Strict mode: all nodes strongly consistent;
   - Relaxed mode: a majority of nodes strongly consistent.
3. **Cluster-wide read consistency**: on read, wait until all prepared seqs less than the current max seq are committed before returning, so reads observe the latest committed data (for high-consistency KV scenarios; not needed for KMS-like scenarios that require read RTO = 0).

## Docs

- Architecture and write path: [docs/architecture.en.md](docs/architecture.en.md)
- Design rationale and trade-offs: [docs/design.md](docs/design.md) (Chinese only for now)
- Stress-test report: [docs/benchmark.md](docs/benchmark.md)

## Dependencies

Boost and OpenSSL are statically linked at build time; no runtime `.so` packages are required.

### Ubuntu / Debian
```bash
sudo apt update
sudo apt install -y build-essential cmake libssl-dev \
     libboost-filesystem-dev libboost-system-dev libboost-date-time-dev
```

### CentOS / RHEL
```bash
sudo yum install -y gcc-c++ make cmake openssl-devel boost-devel
```

## License

This project is open-sourced under the **BSD-3-Clause** license. See [LICENSE](LICENSE).
