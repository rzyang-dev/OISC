# SUBLEQ/TinyCC 项目阶段判断与路线

## 结论

这个项目已经足够有趣，主要不是因为“又写了一个 SUBLEQ 模拟器”，而是因为
下面几件事同时成立：

- TinyCC 仍在单遍编译和现有后端结构内工作。
- 真实 C 程序经过 TCC 生成自修改 SUBLEQ，再放进多个隔离执行流运行。
- 多个 stream 有确定性 round-robin、阻塞 FIFO、deadlock 检测和每流统计。
- C 程序可以直接调用 `oisc_stream_id`、`oisc_send`、`oisc_recv`、
  `oisc_send_channel`、`oisc_recv_channel` 和 `oisc_halt`。
- 测试不只跑“hello world”，还覆盖递归、qsort、argv、静态状态隔离、
  双向多轮 IPC、三流环、逐通道 FIFO、非法端口和随机 mailbox 序列。
- 528 行上游 C4 在 flat 和 model 3 单 stream 下都完成 smoke、自编译和
  nested bootstrap；streamed bootstrap 约 75 秒、129.5 亿 retired steps。
- streamed 热路径经过写观察开关缓存和已解析权限检查复用后，Forth smoke
  从约 2.10 秒降到 0.14 秒，C4 streamed smoke 从约 8 分钟降到 34 秒。
- `--context 0` 的 C4 smoke 也从约 61.7 秒降到 40.3 秒。
- 夜间压力扫描通过：100,000 个 2..4 流调度/IPC 图、5,000 个 mailbox
  序列、2,000 个真实 TCC shared barrier 案例和 1,000 个随机 shared ring。

当前最有价值的定位是：

> 一个可执行的研究平台，用来观察经典单指令机器、单遍 C 编译器、
> 自修改代码、静态多流和阻塞数据流如何在一个模型里相遇。

## 已经值得保留的边界

建议把当前 model 3 能力视为 v1，不轻易重写：

- 统一字节 bank，非对齐 32 位读写，代码可自修改。
- 静态 stream，上限 64，严格 round-robin。
- 每个有序 stream 对有 4 个 channel。
- channel 默认单槽 FIFO，可静态配置 1..65536。
- send 满阻塞、recv 空阻塞，阻塞不 retired，全部等待时报 deadlock。
- `c=0xffffffff` 只 halt 当前 stream，`b=0xfffffffe` 退出整机。
- 多 stream TCC 目前只承诺 `wrap-streamed --context 0` 的整映像复制模式。

`--context 0` 的代价是每个 stream 复制完整 `memory_size`。这很浪费，但换来
一个很干净的性质：TCC 的固定 ABI、栈、临时槽和自修改指令都天然隔离。
在找到替代方案前，不应为了省内存破坏这个可验证性。

## 推荐方向

面向 BitNet/SUBLEQ 专用硬件的当前证据和实验顺序，见
[hardware-research.md](hardware-research.md)。其中最优先的三项是：

- 反推目标延迟下的最低 issue/fetch/端口/SRAM 包络。
- 在大 shape 上同时扫描 packed decode、稀疏度、lane 宽度和 MIMD 映射。
- 保持 TinyCC 固定，只用手写汇编或源级变体做软件侧对照。

TinyCC 在这里是研究对象，不是待扩写的优化器。增加目标优化 pass 会显著扩大
维护面，不属于当前玩具项目的推荐方向。

### 1. 共享数据 bank 的 C ABI（最小版本已实现）

已实现固定大小 shared bank 和最小 ABI：

```c
void *oisc_shared_base(void);
unsigned oisc_shared_size(void);
```

`wrap-streamed --shared SIZE` 会创建该 bank。`stream_shared.c` 已用
mailbox barrier 验证一个 stream 写数组、另一个 stream 读取；
`fuzz_shared.py` 进一步随机化数组长度和内容，`fuzz_ring.py` 随机化 ring
条目数和两级 FIFO 容量。

下一阶段应继续限制范围：固定共享窗口、不做通用 bank-aware `malloc`。
可以增加多块共享 bank、所有权/同步约定和共享字符串/结构体测试，但应保持
32 位 bank-qualified 指针语义简单。

最小验收：

- 一个写者、一个读者共享固定大小数组。
- mailbox 只传递 barrier 令牌。
- 两个 stream 的本地上下文和栈仍隔离。
- 用 sanitizer 和随机 barrier 延迟运行。

### 2. 明确 channel 的所有权与多生产者策略

目前 channel 是流对加通道号，默认拓扑保持开放；`--strict-channels` 或
`.strict-channels` 可把 queue 声明冻结为完整允许图，未声明 send/recv 会在
首次执行时给出 stream、peer、channel 和 PC。它仍不做 sender/receiver
身份表，也没有多生产者仲裁。固定 4 个 channel 已足够做玩具数据流图，
下一步可以研究：

- 一个 channel 是否严格单生产者、单消费者。
- 错误发送方是否应得到可诊断错误。
- 广播、fan-in 或 select 是否需要，还是交给 C 层协议。

不建议首先增加任意数量动态 channel。先把静态所有权语义和错误模型冻结，
比扩大编号空间更重要。

### 3. 调度与 IPC 参考模型（基础版本已实现）

`fuzz_scheduler.py` 已提供独立 Python round-robin 调度器，随机生成 send、
recv、output、halt、exit 和逐 channel 容量，支持随机 2..4 个 stream，
每流 body 还经过 1..3 轮真实 SUBLEQ loop，每个 IPC op 前有条件分支。
模型比较退出码、stdout、总步数、逐流等待/唤醒次数、队列高水位以及
deadlock。下一阶段可以扩展为：

- 对 deadlock 用例比较等待方向，而不只比较退出码。

这是继续增强 VM 置信度最便宜的方式。

### 4. 共享代码加私有数据的 TCC 模式

这是高研究价值、高复杂度方向。目标是不再复制完整代码 bank，而让多个
stream 共享物理代码，仅私有化数据、栈和 ABI。

真正的阻碍是自修改：TCC 后端把指针解引用、动态跳转和 mailbox channel
都写回指令操作数。共享代码时两个 stream 会竞争同一个补丁。可行路线包括：

- 把自修改辅助指令搬进 per-stream local bank。
- 用显式虚拟寄存器内存而不是改代码。
- 只在可控函数段允许共享代码，其他代码复制。

在解决这个问题前，不应声称 `--context BASE > 0` 是完整 TCC 多流模式。

### 5. QEMU 的最小 time-box spike（flat 交叉后端已实现）

已经实现 `make qemu-flat-smoke`：RISC-V freestanding flat SUBLEQ 解释器在
QEMU `virt` 上运行，覆盖 UART、非对齐访问、qsort 和输入回显。这不是 TCG
target，只是一个独立执行后端。

仍不建议现在做 model 3 的 QEMU 前端。机器语义、私有 ABI、自修改和阻塞调度
都还在 `sqvm` 里快速演进，QEMU 会把每次实验变成更大的维护面。

如果确实要研究 QEMU，限定为：

- flat model 0，单 stream。
- UART 输入输出和 halt。
- 跑现有 golden，与 `sqvm` 比对 stdout、退出码和关键 PC trace。
- 不碰 bank、context、mailbox 和多 stream。

只有 flat QEMU 前端稳定且性能收益明确时，才考虑第二步。

## 暂不推荐

- 动态 spawn/destroy stream。
- 抢占式调度或任意远程修改 PC。
- 一开始就实现通用 actor runtime。
- 通用 bank-aware 指针和跨 bank `malloc`。
- 在 QEMU 里重写一遍现有 model 3 调度器。

这些方向都可能有趣，但会同时放大地址模型、TCC ABI、调度和测试复杂度。
当前平台更适合先把“共享数据 + 明确 channel 语义 + 可差分调度”做扎实。

## 推荐里程碑

1. 固定共享窗口 + mailbox barrier 的双流 C 示例。
2. channel 所有权诊断和静态数据流图验证。
3. 独立 Python 调度参考模型，固定 500..1000 个 seed。
4. 评估把自修改 scratch 放入 per-stream bank，削减整映像复制。
5. 保留 QEMU flat 交叉后端，自定义 TCG target 继续延后。

面向低精度 SIMD/MIMD 的更长期路线单独记录在
[bitnet.md](bitnet.md)：先做三值 dot-product 参考内核，再定义锁步 lane
模型，最后评估 RTL 或 QEMU 后端。当前 model 3 是多 PC 的 MIMD 雏形，
不能直接等同于 SIMD。
