# Architecture / 架构概览

English summary first, 中文在后。

## Overview (English)

kdb is a primary/standby replicated key-value store. A single binary embeds the
storage engine, the consistency state machine, and a TLS RPC layer.

### Modules

- **db** (`kdbStore`, `kdbStoreFile`): the storage engine. Writes go through a
  redo log (WAL) and are checkpointed into sharded data files; SHA fingerprints
  protect both data and redo against tampering.
- **rpc / network**: a lightweight request/response RPC framework over an
  epoll-driven, always-TLS transport.
- **cluster** (`kdbClusterImpl`): the public `kdbCluster` API plus the
  primary/standby consistency state machine.

### Consistency state machine

```
init -> joining -> joined -> synced -> donor
```

- `init`: just started.
- `joining`: connected and authenticated to the peer; syncing data.
- `joined`: initial data sync done.
- `synced`: data in sync; not yet serving writes, but ready to.
- `donor`: serving reads and writes.

A single deploy-master node goes `init -> synced -> donor`. When a standby
joins, the master freezes writes (`donor -> synced`), lets the standby catch up
via `GetAllData` paging and `JoinCluster`, then resumes as `donor`. Per-write
two-phase replication (`prepare -> commit/rollback`) keeps both sides identical.

### Write path

1. Client calls `set` / `setIf` / `update` / `insert` on `kdbCluster`.
2. The engine `prepare`s a transaction (append to redo log, fsync).
3. On a replicated cluster, the peer prepares the same transaction.
4. `commit` applies it to the in-memory view and schedules a checkpoint.

## 概览（中文）

kdb 是一个主备复制键值存储，单个二进制内聚了存储引擎、一致性状态机与 TLS RPC 层。

### 模块

- **db**（`kdbStore` / `kdbStoreFile`）：存储引擎。写入先落 redo 日志（WAL），
  再 checkpoint 到按 seqID 分片的 data 文件；data 与 redo 均有 SHA 指纹防篡改。
- **rpc / network**：基于 epoll、全程 TLS 的轻量请求/响应 RPC 框架。
- **cluster**（`kdbClusterImpl`）：对外 `kdbCluster` 接口 + 主备一致性状态机。

### 一致性状态机

```
init -> joining -> joined -> synced -> donor
```

单部署主节点：`init -> synced -> donor`。备节点加入时，主先冻结写入
（`donor -> synced`），备通过 `GetAllData` 分页与 `JoinCluster` 追平，主随后升回
`donor`。逐笔两阶段复制（`prepare -> commit/rollback`）保证主备 KV 一致。

### 写入路径

1. 客户端调用 `kdbCluster` 的 `set` / `setIf` / `update` / `insert`；
2. 引擎 `prepare` 事务（追加 redo 日志并 fsync）；
3. 在复制集群中，对端 prepare 同一事务；
4. `commit` 应用到内存视图并安排 checkpoint。
