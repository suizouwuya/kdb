# TODO / 已知事项

[English](TODO.en.md) | 简体中文

本文件记录迁移过程中发现、但**未在本次直接修复**的问题（多为高风险或需设计决策的事项）。

## 高优先 / 需设计决策

- **大小端（endianness）兼容**：`src/base/kdbCoding.h` 的 `EncodeFixed*/DecodeFixed*`
  当前按本机字节序透传（编解码自洽）。同架构节点间通信与本地持久化均正确，但
  **跨字节序架构互通**（如 x86 与大端机器组同一集群）需在编解码处补充显式字节序转换。

- **OpenSSL 版本**：网络层使用 `TLSv1_2_*_method`（OpenSSL 1.0.1+/1.1.x 提供）。
  在 OpenSSL 3.0 上可编译运行，但会有弃用告警；建议后续迁移到 `TLS_method` +
  `SSL_CTX_set_min/max_proto_version`。

## 平台 / 构建

- **仅支持 Linux**：依赖 `epoll`、`SYS_gettid` 等接口，暂不支持 Windows / macOS；
  若需跨平台，需要抽象事件循环与平台相关系统调用。

## 代码质量（低优先）

- 存储引擎 `src/db/kdbStore.h` 顶部已有 TODO：组建集群时通过 md5 + sha 一并校验
  key + value 的完整性。
- 历史注释中仍保留部分性能调优记录与中文笔记；可逐步精简为正式文档。
- 激进命名规范化已统一文件名、类名、include guard；个别内部局部变量风格
  （如历史遗留的命名缩写）仍可进一步统一，但不影响功能。

## 验证

- 由于核心依赖 Linux 接口，迁移后的编译与运行验证需在 Linux 上执行
  `scripts/build.sh` 完成（开发机为 Windows 时无法本地编译验证）。
