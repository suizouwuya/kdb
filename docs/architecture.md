# 架构概览

English: [architecture.en.md](architecture.en.md)

ksdb（Key Sync Database）是一个主备复制键值存储，单个二进制内聚了存储引擎、一致性状态机与 TLS RPC 层。

> 设计缘由——为什么多线程而不是单线程、为什么 2PC 而不是 Raft、与 Redis 复制 /
> MariaDB 半同步 / Galera 的对比、以及毫秒到微秒的性能优化历程——见
> [design.md](design.md)。

## 模块

- **db**（`kdbStore` / `kdbStoreFile`）：存储引擎。写入先落 redo 日志（WAL），
  再 checkpoint 到按 seqID 分片的 data 文件；data 与 redo 均有 SHA 指纹防篡改。
- **rpc / network**：基于 epoll、全程 TLS 的轻量请求/响应 RPC 框架。
- **cluster**（`kdbClusterImpl`）：对外 `kdbCluster` 接口 + 主备一致性状态机。

```mermaid
flowchart TB
    App[业务代码] -->|"set / get / findKeys"| ClusterAPI["kdbCluster 接口"]
    ClusterAPI --> ClusterImpl["cluster：kdbClusterImpl（主备一致性状态机）"]
    ClusterImpl --> Store["db：kdbStore（内存 KV 视图 + 事务）"]
    ClusterImpl --> Rpc["rpc：请求/响应框架"]
    Rpc --> Net["network：epoll + TLS 双向认证"]
    Net <-->|"复制 / 运维 RPC"| Peer["对端节点"]
    Store --> StoreFile["db：kdbStoreFile（redo WAL + data checkpoint）"]
    StoreFile --> Disk[("kdbdata/ 目录：redo、data、ha")]
```

## 一致性状态机

```
init -> joining -> joined -> synced -> donor
```

- `init`：刚启动。
- `joining`：已连接并对端认证，正在同步数据。
- `joined`：初始数据同步完成；从此节点可提供读。
- `synced`：数据已同步；尚未对外写，但已具备写能力。
- `donor`：对外提供写（仅被设为主节点的节点可达可写 `donor`）。

单部署主节点：`init -> synced -> donor`。备节点加入时，主先冻结写入
（`donor -> synced`），备通过 `GetAllData` 分页与 `JoinCluster` 追平，主随后升回
`donor`。逐笔两阶段复制（`prepare -> commit/rollback`）保证主备 KV 一致。

### 升级 / 降级与设主

- **升级**：处于 `synced` 的节点被设为主即升为可写的 `donor`；主备场景下需对端已
  `synced` 并同意。
- **降级**：被设为备时 `donor -> synced` 停写；主备会话变更时主自动降级以避免脑裂；
  重启时状态最高持久化到 `joined`，重启后重新追平。
- **`isSetMaster` 设主**：静态配置（`is_deploy_master=1`，单节点自动升主）与运行时
  工具 RPC 两种方式；设某节点为主会清除对端标志，保证全局唯一主。

### 读与可用性

任何 `joined` 及以上的节点（含备）都从内存 KV 视图提供读、不经复制路径。
结合逐笔两阶段复制，得到 RPO = 0（已提交数据故障切换不丢）与读 RTO = 0（备始终持有
就绪的只读副本）。注意：备节点读取可能短暂滞后于主（事务在备上 `prepared`
但尚未 `commit` 期间，备仍返回旧值），即存在读旧数据的可能。

## 写入路径

1. 客户端调用 `kdbCluster` 的 `set` / `setIf` / `update` / `insert`；
2. 引擎 `prepare` 事务（追加 redo 日志并 fsync）；
3. 在复制集群中，对端 prepare 同一事务；
4. `commit` 应用到内存视图并安排 checkpoint。

主备模式下一次写入的两阶段时序：

```mermaid
sequenceDiagram
    participant C as 客户端
    participant M as 主（donor）
    participant S as 备（synced）

    C->>M: set(k, v)
    M->>M: prepare：追加 redo 日志 + fsync
    M->>S: 复制事务（prepare）
    S->>S: prepare：追加 redo 日志 + fsync
    S-->>M: prepare 确认
    M->>M: commit：应用内存视图（commit 日志异步落盘）
    M->>S: commit
    S->>S: commit：应用内存视图
    S-->>M: commit 确认
    M-->>C: 返回成功
    Note over M,S: 对端 prepare 失败 / 超时则双方 rollback（同步落盘）
```

## 存储布局与落盘时机

db 目录下的磁盘布局：

```
kdbdata/
├── kdb.lock                  # 进程独占锁
├── data/
│   ├── data00001.dat         # data snap：按 seqID 分片的 data 文件
│   └── redosnap.dat          # redo checkpoint：未完成事务快照 + 刷新点
├── ha/
│   └── cluster.dat           # 集群状态机：拓扑 + 数据状态
└── redo/
    ├── redo00001.dat         # WAL：redo 日志
    └── redocache.dat         # redo checkpoint：redo 刷新点 + 指纹
```

**1. redo 日志（WAL）** —— `redo/redo*.dat`（单文件 ≤ 10MB，最多 1 万个，写满自动轮转）。

- 何时存：每次 `prepare` 同步 append + `fsync`，在 `commit` 之前完成。
- 为什么：「先写日志后改数据」是崩溃可恢复与 RPO = 0 的根基；主备场景下本端与对端
  均 `fsync` 后才 `commit`。

**2. redo checkpoint（redo snap）** —— 含两个文件：

- `data/redosnap.dat`（`FileRedoSnap` = head + 所有未完成事务）。
  - 何时存：与 data checkpoint 同时生成（`writeFileRedoSnap`，由 `updateToDataFile` 调用）。
  - 为什么：固化 checkpoint 时刻「已 prepared 未 commit/rollback」的事务集与 redo 刷新点
    （`lastredo` / `maxseq` / `shaData` 等在 head 中），重启只需重放该刷新点之后的 redo，
    无需全量扫描。
- `redo/redocache.dat`（`FileRedoCache` = 最后写入位置 + `shaRedo`）。
  - 何时存：每秒一次（有更新才写）、redo 文件轮转时立即写、每个 redo 文件首次写入后立即写。
  - 为什么：快速定位 redo 恢复起点，并保存 redo 防篡改指纹（`shaRedo`）。

**3. data snap（data + data checkpoint）** —— `data/data*.dat`（`FileDataHead` +
`FileDataItem`，按 seqID 每 10 万条分片）。

- 何时存：后台线程 `loopUpdateToData` 周期触发——默认每 5 分钟
  （`REFRESH_UPDATE_DATA_TIME_INTERVAL`），或待落盘缓存达 1 万条
  （`REFRESH_CACHE_TRIGGER_COUNT`）时约 1 秒内提前刷盘。
- 为什么：把已 commit 的事务从 redo 合并进紧凑的 data 文件，限制 redo 体积、加速重启加载；
  data 指纹 `shaData`（记于 redosnap head）在启动时同步校验防篡改。

**4. 集群状态机数据** —— 两处持久化：

- `ha/cluster.dat`：完整拓扑与数据状态——`cluster.master / clusterid / have_slave`，
  以及每个节点的 `nodeid / ip / port / is_master / state`。
  - 何时存：集群状态变更时 `saveClusterData`。
  - 为什么：重启后恢复主备拓扑与角色；`state` 最高只持久化到 `joined`，重启后重新追平，
    避免基于过期状态直接对外服务。
- `hastate.config`（配置文件同目录）：1 字节 `isSetMaster` 权威标志（`'1'` / `'0'`）。
  - 何时存：运行时通过工具 RPC 设主/备时写入。
  - 为什么：设主标志的权威来源，加载时覆盖 `cluster.dat` 中的 `is_master`，保证全局唯一主。

