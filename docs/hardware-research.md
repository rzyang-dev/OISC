# SUBLEQ / BitNet 硬件研究路线

这份路线图只讨论可验证的下一步，不把当前 VM 时间当作芯片性能。完整测量、
配置假设和限制见
[技术报告](../output/pdf/OISC_Lab_Workload_Hardware_Report.pdf)。

## 现在得到的四条证据

### 1. 12 字节指令让取指成为第一阶瓶颈

普通 SUBLEQ 每步取回三个 32 位操作数，共 12 字节；数据路径是两读一写，
共 8 字节读和 4 字节写。以 1 GHz 单发射计算，仅取指就需要 12 GB/s，
逻辑数据读写还需要另外 12 GB/s。

`hardware_envelope.py` 在 1 ms、1 GHz、零 penalty 的预算下，反推算术负载
至少需要 4-wide issue、46 B/cycle 取指和 8R/4W。这个下界说明，若继续
使用 12 字节定长编码，单纯增加 lane 或数据端口无法解决高吞吐前端问题。

需要探索：

- 操作数压缩、差分编码或频繁地址寄存器。
- 指令 cache 到微操作队列的转换，避免每周期支付 12 B。
- 把三值 mask/decode 变成更短的专用向量控制，而不是重复完整 SUBLEQ。

### 2. TinyCC 作为固定被测对象

同一组 C 负载使用 `-O0/-O1/-O2` 得到逐字节相同的 SUBLEQ 映像。`-O2`
只定义 `__OPTIMIZE__`，没有改变后端代码。关闭异步 unwind 表能减小静态
映像，但退休步数不变。

这个结果说明 TinyCC 在这里是固定被测对象，不是需要继续扩写的优化器。
本项目不计划增加 TCC 优化 pass：那会变成真正的编译器工程，收益不确定，
也会把当前“能观察完整路径”的玩具项目拖进长期维护风险。

软件侧仍可做低成本、可回退的对照：

- 同一 C 算法的手写循环展开、常量特化和数据布局变体。
- 同一逻辑的预解码贡献槽与 packed runtime decode 汇编变体。
- 相同 shape 下手写 assembly 与 TinyCC 输出的直接比较。

这些实验只改输入程序或汇编，不改编译器。结论仍写成“在这个玩具生成码上”，
不能外推成 TinyCC 的理论极限。

### 3. dense runtime decode 的 data-path 上限是 50%

当前 4-lane packed ternary 内核每列执行 positive mask、negative mask、
正权重贡献、负权重贡献。dense 时正负 mask 互斥，因此每个数据 slot 最多
一半 lane 命中。列数 \(C\) 的退休指令数为 \(4C+3\)，其中 \(2C+3\) 是
控制/mask 操作。

这意味着 packed decode 用大约 4 倍指令换 16 倍权重压缩。它适合
memory-bound、权重流主导的配置；当控制或取指成为瓶颈时，应转向预解码、
更紧凑的三值 apply 原语，或直接消费 packed 权重。

### 4. mask-only 稀疏不自动减少延迟

列数扫描中，90% 稀疏把活跃 lane 操作降到约 5%，但 steps 不变。64 列、
4 lane、90% 稀疏时仍有 259 步和 102/128 条整指令 no-op。

lane 宽度增到 64 后，整指令 no-op 从 44.40% 降到 1.93%，但总 slot
利用率仍约 2.5%，内存从约 5.3 KiB 增到 2.30 MiB。宽度改善的是符号分组
碎片，不是稀疏本身。

若稀疏是目标工作负载的核心，硬件需要：

- 整 vector 零 mask 的廉价跳过。
- 压缩列索引或 nonzero bitmap。
- 稀疏格式直接寻址，而不是先展开再 mask。
- 对结构化稀疏（例如 2:4）定义固定调度，而非假定随机稀疏。

一个不碰 TinyCC 的汇编生成实验进一步显示了粒度差异：1024 列、4 lane、
90\% 逐元素随机稀疏时，约 65.3\% 的列恰好整列为零，代码生成器删除这些列
可省 65.3\% 步骤；若直接把 90\% 的列整体设零，则可省 90\% 步骤，并把
总 slot 利用率从约 2.5\% 恢复到约 24.8\%。这说明稀疏布局和代码生成可以
比新增硬件 mask 更早产生效果。

## 设计空间

### A. 固定编译器，变化程序

不进入 TCC 优化器开发。若需要软件侧对照，只在测试程序中改变循环结构、
常量、数据布局，或直接写一个小型 SUBLEQ/SIMD 汇编内核。

成功门槛：

- 每个对照都能说明改的是源码或汇编，而不是偷偷假设了新的编译器优化。
- C 回归集保持不变，VM 和 assembler 不需要新增复杂语义。
- 实验规模控制在几分钟内可重跑、结果可以放进一张表。

### B. 共享代码的 SIMD

当前 model 4 已经区分共享 PC、私有 lane 数据和 mask。下一步不宜直接扩大
RTL，而应先把 shape 做大：

- 64x256、256x1024、1024x4096。
- 0%、50%、90% 和结构化稀疏。
- 1、2、4、8、16、32、64 lane。
- 预解码贡献槽与 packed runtime decode 同 shape 对拍。

核心指标是 `steps`、`control_ops`、`data_lane_ops`、`masked_noops`、
code/data footprint 和最低 SRAM。host 时间只用于调试，不进入芯片结论。

### C. 多 stream MIMD

当前四流 BitNet 版本复制完整 TCC 映像，约 80 MiB；这不应成为最终硬件模型。
共享代码、私有数据、栈和自修改 scratch 的 TCC 方案只作为长期探索，
不进入近期承诺。若尝试，应先限定成一个可丢弃的 time-box spike。

成功门槛：

- 四流总内存不超过单流映像的约 1.25 倍。
- 每流仍保持独立栈、临时槽和 patch 状态。
- channel/FIFO 的 retry、wake 和 deadlock trace 与参考调度器一致。
- row-parallel、column-parallel 和 producer/consumer 三种映射至少各跑一个
  shape。

### D. 周期精确与 RTL

这是远期验证，不是当前玩具项目的交付项。等前三条线稳定后，才考虑最小
PE 或 lane 阵列：

- 验证 2R+1W 端口、12 B 取指、mask 生成和整指令跳过。
- 标定 redirect、patch、control、broadcast、reduce 的周期。
- 用同一 trace 对拍 Python 投影、周期模型和 RTL。
- 最后才讨论面积、TOPS/W 或与成熟 CPU/SIMD/GPU 的能效比较。

## 什么情况下可能更好

下列条件应作为实验假设，而不是宣传结论：

- 三值/二值权重 dense、规则，lane 利用率长期高于约 70%。
- 权重、激活和 hot code 可驻留 SRAM，片外流不是主导项。
- 有效 PC redirect 和自修改写比例低。
- 数据布局能让控制操作占比远低于当前 runtime decode 的一半。
- 稀疏工作负载有整指令跳过或压缩寻址，而不是只做 lane mask。
- MIMD 共享代码和私有状态成立，通信停留在局部 FIFO/共享 bank。

反例同样重要：控制密集、动态对象、频繁自修改、跨 bank 指针和随机稀疏
更适合传统 CPU/SIMD，或采用混合架构。

## 推荐里程碑

1. 把 ternary 扫描扩大到 256--4096 列，加入一个简单的结构化稀疏模式。
2. 做一个明确的玩具扩展实验：整 vector 零 mask 跳过或压缩列索引二选一。
3. 保持 TinyCC 固定，增加一两个手写汇编/SIMD 内核作为软件侧对照。
4. 把共享代码、私有数据的 TCC 模式保持在探索项，不承诺近期实现。
5. 冻结最小周期模型，只选一个很小的 PE 阵列做 RTL spike。
6. 若做现有架构比较，严格限定同 shape、同量化、同 sparsity、同工作集。
