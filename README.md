# kdb

[English](README.en.md) | 简体中文

**kdb** 是一个自包含、基于 TLS 的**主备（primary/standby）强一致复制键值存储**库（C++11）。
它实现了带 redo 日志的事务存储引擎、双机数据一致性状态机、节点热加入与防篡改校验，
仅依赖 STL、Linux 标准接口、OpenSSL 与 Boost，便于学习与研究分布式存储的核心机制。

> 本项目依赖 Linux 专有接口（epoll 等），需在 **Linux** 上编译运行。

## 特性

- **持久化存储引擎**：data 文件 + redo 日志，崩溃可恢复；按 seqID 分片，自动轮转。
- **事务语义**：`prepare / commit / rollback` 两阶段，支持条件写（`setIf` / `updateIf`）。
- **主备复制**：基于状态机（`init → joining → joined → synced → donor`）的一致性复制。
- **节点热加入**：运行中接入备节点，主自动停写降级、追平后再升回可写。
- **防篡改**：基于 SHA 的 data / redo 指纹校验，启动与运行期检测。
- **全程 TLS**：节点间通信始终启用双向认证。
- **零私有依赖**：仅 STL / Linux / OpenSSL / Boost，静态链接后运行期无需额外 `.so`。

## 目录结构

```
kdb/
├── CMakeLists.txt        # 根工程：构建 libkdbcluster + testcluster
├── include/kdb/          # 对外公共头（kdbCluster.h、kdbClusterDefine.h）
├── src/
│   ├── base/             # 跨平台基础（预编译头、编码、TLS 证书等）
│   ├── util/             # 通用工具（日志、配置、文件、锁、事件、ByteBuffer 等）
│   ├── db/               # 存储引擎（kdbStore / kdbStoreFile）
│   ├── rpc/              # 节点间 RPC 协议与框架
│   ├── network/          # epoll / TLS 网络层
│   └── cluster/          # 主备一致性集群实现（kdbClusterImpl）
├── tests/cluster/        # 多线程压力测试 / 示例程序（testcluster）
├── config/               # 示例配置（单节点 / 主 / 备）
├── scripts/              # build.sh（一键构建）、buildca.sh（生成自签证书）
├── docs/                 # 设计说明与 TODO
├── LICENSE
├── CHANGELOG.md
└── README.md
```

## 依赖安装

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

## 构建

一键构建（默认 Debug，便于 GDB 调试）：
```bash
cd scripts
./build.sh                 # 或 BUILD_TYPE=Release ./build.sh
```

`build.sh` 会：
1. 若证书不存在，调用 `buildca.sh` 生成自签证书到 `build/cert/`；
2. 用 CMake 配置并编译，产物为 `build/testcluster` 与静态库 `libkdbcluster.a`；
3. 复制 `config/kdb.config` 到 `build/`，并准备 `build/kdbdata/`。

也可手动构建：
```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release \
      -DBoost_USE_STATIC_LIBS=ON -DOPENSSL_USE_STATIC_LIBS=ON
cmake --build build -j
```

## 运行

### 单节点
```bash
cd build
./testcluster              # 使用同目录 kdb.config
./testcluster 20 5         # 20 线程，5000 次操作
```
程序启动单节点（`is_deploy_master=1`），等待可写后执行多线程 set/get 压力测试。

### 主备双机（同机演示）
使用**不同 `dbpath`**，避免两进程共用集群状态文件：

| 角色 | 配置示例 | 监听端口 |
|------|----------|----------|
| 部署主 node1 | `config/kdb.config.master` | 18066 |
| 备 node2     | `config/kdb.config.slave`  | 18067 |

```bash
cd build
# 终端 1：主
cp ../config/kdb.config.master ./kdb.config && ./testcluster
# 终端 2：备（另起目录、不同 dbpath）
cp ../config/kdb.config.slave  ./kdb.config && ./testcluster
```
部署主在备未上线前不会进入 `donor`，`isCanWrite()` 为假；备认证并同步完成后双方才可写。

### 热加入
主配置 `slaveip`/`slaveport` 为空时，可先单节点压测，运行中再启动备节点；主会自动停写降级、追平后升回可写。详见 [docs/architecture.md](docs/architecture.md)。

压测数据与结论详见 [docs/benchmark.md](docs/benchmark.md)。

## TLS 与证书

- 节点间通信始终启用 TLS（双向认证），证书由 `scripts/buildca.sh` 用 OpenSSL 生成的自签 CA 签发。
- 证书目录在 `kdb.config` 的 `[kdb] certdir` 中配置（默认 `./cert`，相对配置文件所在目录）；
  环境变量 `KDB_CERT_DIR` 可覆盖（仅调试或构建脚本使用）。

## 已知事项

详见 [docs/TODO.md](docs/TODO.md)（大小端跨架构、OpenSSL 版本告警等）。

## 许可

本项目**不对外开源，仅供学习与技术交流使用，保留所有权利**。详见 [LICENSE](LICENSE)。
