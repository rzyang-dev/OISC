# OISC Lab Status

最后核对：2026-12-04，发布基线 `v0.4.0`；工作负载、profile 与技术报告为
其后的未发布增量。

本页是能力和边界的单一入口。设计文章描述来由与权衡；当文章与代码冲突时，
以本页、`include/`、`tools/sqvm.c` 和测试为准。

## 现在可以做什么

| 能力 | 状态 | 主要入口 |
| --- | --- | --- |
| Flat SUBLEQ model 0 | 稳定 | `tests/samples/*.sq`、`tools/sqvm.c` |
| TinyCC C 到 SUBLEQ | 当前主线 | `vendor/tinycc/subleq-gen.c` |
| Banked model 1 | 教学/实验 | `.model banked` |
| Banked multi-PC model 2 | 教学/实验 | `.model banked-mp` |
| Unified streamed model 3 | 当前多流主线 | `.model streamed` |
| SIMD lane model 4 | v1 实验 | `.model simd`、`.lanes` |
| 静态多 stream | 支持，最多 64 | `.stream` |
| 确定性 round-robin | 支持 | `--trace`、`--stats` |
| 机器可读调度 trace | 支持 | `--trace-json`、[trace.md](trace.md) |
| 每流 4 个 channel | 支持 | `oisc_send_channel`、`oisc_recv_channel` |
| 阻塞 FIFO | 容量 1..65536 | `.queue` |
| 严格 channel 拓扑 | 支持，opt-in | `.strict-channels`、`--strict-channels` |
| stream deadlock 诊断 | 支持 | `send/recv` 错误、deadlock wait 信息 |
| 共享数据 bank | 1 或 2 个 | `--shared`、`--shared2` |
| 每流 local/context bank | 支持 | `.local`、`.context` |
| 浏览器实验台 | 原型，已差分验证 | `web/index.html` |
| Model 3 trace 可视化 | 原型，已差分验证 | `web/streams.html` |
| 三值 BitNet 参考内核 | 标量与 MIMD 版本 | [examples/bitnet](../examples/bitnet/)、[bitnet.md](bitnet.md) |
| 机器画像与参数基准 | 支持 | `--profile-json`、[profiling.md](profiling.md) |
| 工作负载与硬件分析报告 | 9 页 PDF | [输出报告](../output/pdf/OISC_Lab_Workload_Hardware_Report.pdf) |
| QEMU RISC-V flat 后端 | 独立交叉检查 | `make qemu-flat-smoke` |
| QEMU model 3 前端 | 未实现 | 暂缓 |

## 当前 C 子集与限制

当前测试覆盖整数算术、比较、位运算、移位、循环、switch、递归、函数指针、
结构体按值参数与返回、旧式原型、窄整数、变参、argv、堆、qsort 和基础
格式化输出。

尚未支持：

- `long long` 算术和比较
- 浮点
- 通用跨 bank 指针或跨 bank `malloc`
- 完整宿主 libc
- 动态 stream 创建、销毁或迁移
- 单帧超过 4096 字节的局部存储

多 stream C 目前承诺 `wrap-streamed --context 0` 的完整映像复制模式。每个
stream 有独立代码、数据、栈和自修改状态，但内存开销高。`--context BASE > 0`
还不是完整 TCC ABI 隔离方案。

## 验证

```sh
make test
make demo
make web-test
make fuzz
make sanitize-streamed-tcc-test
make qemu-flat-smoke
```

`make test` 是常规门槛。`make web-test` 要求本机有 Node.js，并比较 JS 与 C
VM 的完整映像字节、stdout、退出码和步数。QEMU、C4 和长时间 fuzz 是显式
验证目标，不进入默认 CI。

## 许可证

原创代码使用 MIT。`vendor/tinycc/` 保持 TinyCC 上游 LGPL-2.1。细节见
[LICENSE](../LICENSE) 和 [THIRD_PARTY_NOTICES.md](../THIRD_PARTY_NOTICES.md)。
