# ksdb

[English](README.en.md) | 简体中文

**ksdb**（Key Sync Database，代码与配置中统一使用前缀 `kdb`）是一个自包含、基于 TLS 的强一致主备复制 **键值（KV）数据库** 库（C++11），
可作为嵌入式 KV 存储直接集成。它内聚了带 redo 日志的事务存储引擎、双机一致性状态机、
在线扩容与防篡改校验，仅依赖 STL / Linux / OpenSSL / Boost。

设计取舍——为什么逐笔 2PC 而不是 Raft、为什么放弃此前的 raft + leveldb 方案、以及毫秒到微秒的优化历程——见 [docs/design.md](docs/design.md)。

> 仅依赖 Linux 专有接口（epoll 等），需在 **Linux** 上编译运行。首次构建前请先安装[环境依赖](#环境依赖)。

## 性能与可靠性指标

- **RPO = 0**：强一致复制，已提交数据故障切换零丢失（主提交前对端已 `prepare` 并 `fsync`）。
- **读 RTO = 0**：备节点始终持有就绪的只读副本，读不经复制路径、零重建，可即时承接读流量（备节点读取可能短暂滞后于主，见下文说明）。
- **写入吞吐**：单机 **~8.6 万 ops/s**、主备 **~3.4 万 ops/s**（NVMe）。
- **读取吞吐**：**~86 万 ops/s**（NVMe）。

完整测试方法、环境对比与原始日志见 [docs/benchmark.md](docs/benchmark.md)。

## 功能与特性

- **强一致主备复制**：逐笔两阶段（`prepare → commit/rollback`）复制，主备 KV 始终一致。
- **只读副本**：任何完成加入（`joined`）的节点（含备）均可承接读请求，读直接命中内存 KV 视图；但需注意备节点读取可能短暂滞后于主（读到旧数据），有优化方案，见[优化](#将来优化)。
- **崩溃可恢复**：data 文件 + redo 日志（WAL），按 seqID 分片、自动轮转。
- **事务语义**：`prepare / commit / rollback` 两阶段，支持条件写（`setIf` / `updateIf`）。
- **在线扩容**：运行中接入备节点，主自动停写降级、追平后再升回可写。
- **防篡改**：基于 SHA 的 data / redo 指纹校验，启动与运行期检测。
- **层级前缀查询**：`findKeys` 支持按 key 前缀（含/不含子层级）检索。
- **运行时运维 RPC**：通过工具 RPC 在线切换主备角色、查询集群状态、移除节点。
- **全程 TLS**：节点间通信始终启用双向认证。
- **零私有依赖**：仅 STL / Linux / OpenSSL / Boost，静态链接后运行期无需额外 `.so`。

## 快速开始

一键构建并运行单节点压测（证书自动生成、Boost/OpenSSL 静态链接）：

```bash
cd scripts && bash ./build.sh        # 一键构建，产物在 ../build/
cd ../build && ./testcluster 150 500 # 150 并发，500×1000 次写入 + 读
```

`testcluster [线程数] [操作量(千)]`：先做多线程 `set` 写入压测，再做随机 `get` 读校验。

### 在线扩容备节点（读副本）

复用同一套证书，备节点使用独立 `dbpath`：

```bash
cp -pr build build2
cp config/kdb.config.slave build2/kdb.config
cd build2 && ./testcluster 10 6
```

主在备节点追平前不可写；备完成认证与数据同步后，主自动升回可写，备同时作为只读副本对外提供读。配置差异见 [config/kdb.config](config/kdb.config)（主）与 [config/kdb.config.slave](config/kdb.config.slave)（备）。

## 一致性状态机

每个节点维护一个数据状态：`init → joining → joined → synced → donor`。完成加入（`joined` 及以上）即可读；唯有被设为主的 `donor` 节点对外可写。

```mermaid
stateDiagram-v2
    [*] --> init
    init --> joining: 部署主直接进入 / 连接+认证成功
    joining --> joined: 数据同步完成（部署主跳过同步）
    joined --> synced: prepared 事务追平
    synced --> donor: 设为主且（单节点 或 备已 synced 并同意升级）

    donor --> synced: 设为备 / 主备会话变更（自动降级）
    synced --> joined: 重启服务（持久化最高到 joined）
    donor --> joined: 重启服务
    joining --> init: 认证失效 / 连接断开（非部署主回退）
```

- **升级**：节点追平数据进入 `synced` 后，被设为主即升至 `donor` 可写；主备场景下需对端已 `synced` 并同意，主才升级并将对端置为备。
- **降级**：被设为备时 `donor → synced` 停写；主备连接会话变更（对端重连）时主自动降级避免脑裂；对端掉线且其状态为 `donor` 时其状态降为 `synced`。
- **重启**：状态最高持久化到 `joined`，重启后从 `joined` 重新追平，避免基于过期状态直接对外服务。

### 设置为主（isSetMaster）

- **静态配置**：`kdb.config` 中 `is_deploy_master=1` 标识部署主；单节点（无备）启动时在 `synced` 阶段自动置 `isSetMaster=true` 并升至 `donor`。
- **运行时切换**：通过工具 RPC（`onRequestToolSetState`）将节点设为 master/slave，`isSetMaster` 持久化到集群状态文件；设为主时会通知对端将其 `isSetMaster` 置 false，保证全局唯一主。

更多细节见 [docs/architecture.md](docs/architecture.md)。

## 当前限制

- **数据模型**：仅支持 string 类型 KV（无 hash / list / set / zset 等结构）。
- **删除操作**：对外 API 暂未开放 key 删除（存储层已预留 `DEL` 操作类型）。
- **拓扑规模**：当前为双节点主备（单写者），多节点集群见[将来优化](#将来优化)。
- **内存占用**：全量 KV 驻留内存视图，数据集规模受内存限制。
- **访问协议**：以 C++ 库形式嵌入使用，节点间为自定义 TLS RPC 协议（非 Redis RESP）。

## 将来优化

以下为规划中的演进方向，当前版本暂未实现：

1. **多节点同写（双主同写）**：通过 seq 分区管理（或引入「分区 ID」概念）划分写入空间，使多节点并行写入，进而支持双主同写。
2. **集群化与可调一致性**：将两阶段提交（2PC）演进为三阶段（3PC）—— 1PC 半数节点完成后，2PC 询问各节点是否准备妥当（降低 3PC 失败概率），3PC 执行 `commit`；并提供两档一致性级别：
   - 严谨模式：所有节点强一致；
   - 宽松模式：半数以上节点强一致。
3. **集群下的读强一致**：读取时等待所有「小于当前 max seq 的 prepared seq」`commit` 完成后再返回，保证读到最新已提交数据（适用高一致性 KV 场景；KMS 等场景无需此约束，以保障读 RTO=0）。

## 相关文档

- 架构与写入路径：[docs/architecture.md](docs/architecture.md)
- 设计取舍与选型对比：[docs/design.md](docs/design.md)
- 压力测试报告：[docs/benchmark.md](docs/benchmark.md)

## 环境依赖

编译时静态链接 Boost 与 OpenSSL，运行期无需再安装其 `.so` 包。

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

## 许可

本项目以 **BSD-3-Clause** 协议开源，详见 [LICENSE](LICENSE)。
