# Architecture

中文版：[architecture.md](architecture.md)

ksdb (Key Sync Database) is a primary/standby replicated key-value store. A single binary embeds the
storage engine, the consistency state machine, and a TLS RPC layer.

> Design rationale -- why multi-threaded instead of single-threaded, why 2PC
> instead of Raft, comparisons with Redis replication / MariaDB semi-sync /
> Galera, and the ms-to-us performance optimization journey -- is documented in
> [design.md](design.md) (Chinese only for now).

## Modules

- **db** (`kdbStore`, `kdbStoreFile`): the storage engine. Writes go through a
  redo log (WAL) and are checkpointed into sharded data files; SHA fingerprints
  protect both data and redo against tampering.
- **rpc / network**: a lightweight request/response RPC framework over an
  epoll-driven, always-TLS transport.
- **cluster** (`kdbClusterImpl`): the public `kdbCluster` API plus the
  primary/standby consistency state machine.

## Consistency state machine

```
init -> joining -> joined -> synced -> donor
```

- `init`: just started.
- `joining`: connected and authenticated to the peer; syncing data.
- `joined`: initial data sync done; from here on the node can serve reads.
- `synced`: data in sync; not yet serving writes, but ready to.
- `donor`: serving writes (only a node set as master reaches writable `donor`).

A single deploy-master node goes `init -> synced -> donor`. When a standby
joins, the master freezes writes (`donor -> synced`), lets the standby catch up
via `GetAllData` paging and `JoinCluster`, then resumes as `donor`. Per-write
two-phase replication (`prepare -> commit/rollback`) keeps both sides identical.

### Promotion / demotion and setting master

- **Promotion**: a `synced` node set as master becomes writable `donor`; in a
  replicated setup the peer must be `synced` and agree first.
- **Demotion**: setting a node as standby drops `donor -> synced`; a changed
  primary/standby session auto-demotes the primary to avoid split-brain; on
  restart, state is persisted at most to `joined` and re-catches-up.
- **`isSetMaster`**: set either statically (`is_deploy_master=1`, single node
  auto-promotes) or at runtime via a tool RPC; setting one node as master clears
  the peer's flag to keep a single global master.

### Reads and availability

Any node at `joined` or above (including the standby) serves reads from its
in-memory KV view, off the replication path. Combined with per-write two-phase
replication this gives RPO = 0 (no committed data lost on failover) and read
RTO = 0 (the standby always holds a ready read replica). Note: standby reads
may briefly lag the primary (while a transaction is `prepared` but not yet
`commit`ted on the standby, it still returns the old value), so stale reads
are possible.

## Write path

1. Client calls `set` / `setIf` / `update` / `insert` on `kdbCluster`.
2. The engine `prepare`s a transaction (append to redo log, fsync).
3. On a replicated cluster, the peer prepares the same transaction.
4. `commit` applies it to the in-memory view and schedules a checkpoint.

## Storage layout & flush timing

On-disk layout under the db directory:

```
kdbdata/
├── kdb.lock                  # process-exclusive lock
├── data/
│   ├── data00001.dat         # data snap: data files sharded by seqID
│   └── redosnap.dat          # redo checkpoint: in-flight txns + flush point
├── ha/
│   └── cluster.dat           # cluster state machine: topology + data state
└── redo/
    ├── redo00001.dat         # WAL: redo log
    └── redocache.dat         # redo checkpoint: redo flush point + fingerprint
```

**1. Redo log (WAL)** — `redo/redo*.dat` (each <= 10MB, up to 10,000 files,
auto-rotated when full).

- When: every `prepare` synchronously appends and `fsync`s, before `commit`.
- Why: write-ahead logging is the basis for crash recovery and RPO = 0; in a
  replicated cluster both the local and peer sides `fsync` before `commit`.

**2. Redo checkpoint (redo snap)** — two files:

- `data/redosnap.dat` (`FileRedoSnap` = head + all uncompleted transactions).
  - When: generated together with the data checkpoint (`writeFileRedoSnap`,
    called from `updateToDataFile`).
  - Why: it freezes the set of prepared-but-not-committed transactions plus the
    redo flush point (`lastredo` / `maxseq` / `shaData` live in the head), so a
    restart only replays redo after that point instead of scanning all of it.
- `redo/redocache.dat` (`FileRedoCache` = last write position + `shaRedo`).
  - When: once per second (only if changed), immediately on redo rotation, and
    immediately after the first write to each redo file.
  - Why: quickly locate the redo recovery start point and keep the redo
    tamper-proof fingerprint (`shaRedo`).

**3. Data snap (data + data checkpoint)** — `data/data*.dat` (`FileDataHead` +
`FileDataItem`, sharded by seqID at 100,000 records each).

- When: the background `loopUpdateToData` thread flushes every 5 minutes
  (`REFRESH_UPDATE_DATA_TIME_INTERVAL`), or within ~1s once the pending cache
  reaches 10,000 entries (`REFRESH_CACHE_TRIGGER_COUNT`).
- Why: merging committed transactions from redo into compact data files bounds
  the redo size and speeds up restart loading; the data fingerprint `shaData`
  (stored in the redosnap head) is verified synchronously at startup.

**4. Cluster state machine data** — two persistence points:

- `ha/cluster.dat`: full topology and data state — `cluster.master / clusterid
  / have_slave`, and per-node `nodeid / ip / port / is_master / state`.
  - When: on any cluster state change (`saveClusterData`).
  - Why: restores the primary/standby topology and role after restart; `state`
    is persisted at most to `joined` so a node re-catches-up rather than serving
    from a stale state.
- `hastate.config` (next to the config file): a 1-byte authoritative
  `isSetMaster` flag (`'1'` / `'0'`).
  - When: written when set as master/standby at runtime via a tool RPC.
  - Why: the authoritative source for the set-master flag; on load it overrides
    `is_master` in `cluster.dat` to keep a single global master.

