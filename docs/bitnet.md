# BitNet、SUBLEQ、SIMD 与 MIMD

这是一条研究路线，不是对现有实现的性能承诺。目标是把 OISC Lab 从“能跑
真实 C 的单指令机器”推进到“能实验低精度数据并行计算的机器家族”。

## 为什么值得研究

BitNet 类模型使用低比特权重，尤其是三值权重 `{-1, 0, 1}`。矩阵乘中的
每个乘积可以退化成：

```text
w =  1  ->  sum += activation
w =  0  ->  sum += 0
w = -1  ->  sum -= activation
```

这使乘加阵列可以被条件加/减、选择和数据广播替代。SUBLEQ 只有一次减法
和一次条件分支，正好覆盖其中最基本的两类操作：

```text
mem[b] -= mem[a]
if result <= 0: pc = c
```

但“BitNet 约等于 SUBLEQ”是不严谨的。真实系统仍然需要：

- 三值权重打包、解包和所有权重布局
- 8 位激活、量化、scale 和必要的舍入
- 地址生成、数据搬运、累加器清零和结果回写
- lane 间广播、reduce、barrier 和状态隔离
- 控制流和稀疏零权重的处理

这些成本正是实验平台应该显式暴露的部分。

## 当前实现处在哪一层

| 能力 | 当前状态 | 与 BitNet 的关系 |
| --- | --- | --- |
| Flat model 0 | 单 PC、统一字节内存 | 语义基线，不是并行模型 |
| Banked model 1 | 多 bank、单 PC | 内存分区雏形 |
| Banked MP model 2 | 多 PC、固定轮转 | MIMD 调度原型 |
| Streamed model 3 | 统一 bank、多 stream、IPC | 可运行的低精度数据并行实验底座 |
| SIMD model 4 | 锁步 lane、私有数据、mask、统一分支 | `sqsimd` v1 实验模型 |
| 浏览器 model 0 | 单步和内存观察 | 教学和 trace 基线 |
| Stream trace JSON | 调度、FIFO、deadlock 可回放 | 未来 MIMD 推理调试入口 |

model 3 不是 SIMD：每个 stream 有自己的 PC 和等待状态。它适合做 MIMD
原型，或者用软件循环模拟多个 lane，但不能声称已经支持硬件级锁步向量。

## 建议的机器分层

### 1. Scalar SUBLEQ

保留 model 0 作为黄金语义：

- 一条指令、12 字节、32 位小端字
- 非对齐访问、I/O、halt 和 exit 的现有契约
- C、Forth、C4 和 QEMU flat 的回归基线

任何 SIMD/MIMD 变化都不应改写这一层。

### 2. SIMD lane model

独立 model 4 已经实现第一版 `sqsimd`，用于锁步数据并行：

- 一份指令流、一个共享 PC
- `W` 个 lane，每个 lane 拥有独立数据 bank 或 local window
- 指令执行时对全部 lane 执行同一个 `a/b` 地址模式
- lane 结果写入各自的 `b`
- 第一版只支持统一控制流；分支结果不一致时显式 fault
- mask 用于谓词化数据操作，但不会把不同分支拆成独立路径
- 第一版不实现 shuffle 或任意 cross-lane 写

汇编示例：

```text
.model simd
.lanes 4
.code 64
.data 32
.entry start

start:
    subleq ZERO, VALUE, done
done:
    subleq ZERO, ZERO, -1

.var ZERO 0 0 0 0
.var VALUE -1 1 1 1
```

这个程序会在 `done` 前报告 divergent branch，而不是偷偷把 4 个 lane
拆成 4 条不同执行路径。若混合结果的两个分支目标相同，则不构成实际
divergence；这允许 `c=next_pc` 的无分支向量操作。

运行：

```sh
build/sqvm asm tests/samples/simd_exit.sq -o /tmp/simd.slexe
build/sqvm run /tmp/simd.slexe --stats
```

当前入口：

- `tests/samples/simd_exit.sq`：lane 0 通过 `-2` 端口退出 42
- `tests/samples/simd_halt.sq`：统一结果分支到 halt
- `tests/samples/simd_echo.sq`：输入广播和逐 lane 输出
- `tests/samples/simd_mask.sq`：设置 mask 并只更新选中的 lane
- `tests/samples/simd_no_active.sq`：全部 lane 关闭时确定性 no-op
- `tests/samples/simd_divergent.sq`：混合分支显式 fault
- `tests/samples/simd_bad_values.sq`：每 lane 初始化数量校验
- `tests/fuzz_simd.py`：随机 lane 数、初值和减法序列，与 Python 参考
  模型比较每个 lane 的低字节输出和退出码；mask 也随机生成

v1 的控制语义：

- 所有 lane 共用 code bank 和一个 PC。
- `a`、`b` 是每个 lane 私有 data bank 内的字节偏移。
- 输入端口把同一个字节广播到全部 lane。
- 输出端口按 lane `0..N-1` 顺序各写一个低字节。
- `0xfffffffd` 输出端口按 lane 输出有符号 32 位十进制值，以空格分隔。
- `0xfffffffc` 是 set-mask 端口，从 `a` 地址读取每个 lane 的非零状态。
- `0xfffffffb` 是 get-mask 端口，把当前 mask 写入 `b` 地址。
- `0xfffffffa` 从 `a` 读取 packed 权重，按 `c` 指定的 2-bit shift 选择
  code 1 lane，生成 positive mask。
- `0xfffffff9` 使用相同 packed 输入选择 code 2 lane，生成 negative mask。
- mask 关闭的 lane 跳过普通 SUBLEQ 数据读写，也不参与分支判定。
- 所有 lane 都被关闭时，普通数据操作是确定性 no-op。
- I/O 端口不受 mask 影响，便于无歧义地读取全 lane 状态。
- 退出端口只读取 lane 0 的低 8 位。
- 第一版不允许 lane 修改共享 code bank，也不提供 shuffle/gather。

最小语义：

```text
for lane in active_lanes:
    data[lane][b] -= data[lane][a]
    result[lane] = signed(data[lane][b])

if no active lane:
    pc += 12
else if all result[lane] <= 0:
    pc = c
else if all result[lane] > 0:
    pc += 12
else:
    divergent branch fault
```

这比“把多个 stream 当 SIMD”更容易验证，也能直接测出每个向量操作的有效
work 和 address-generation 成本。

### 3. MIMD stream model

继续扩展 model 3，而不是重写它：

- 每 stream 独立 PC 和本地数据
- 静态 channel 拓扑、FIFO、deadlock 和 trace
- 增加 barrier、broadcast 和确定性 reduce 的最小原语
- 让 row-per-stream、column-per-stream 和三值 tensor kernel 可实验

这一层适合研究：

- 矩阵行并行
- 权重广播和激活分区
- producer/consumer 层级流水
- 多 lane 结果归约
- 调度顺序对缓存、队列和尾部延迟的影响

## 第一个可执行内核

先不要追求完整 Transformer。做一个可验证的三值矩阵向量乘：

```text
out[row] = sum(col) ternary_weight[row][col] * activation[col]
```

验收条件：

- 权重只使用 `{-1, 0, 1}`
- 激活使用可由当前 C 后端承载的 8 位值
- kernel 不依赖硬件乘法；实现用条件加/减
- 4x8 或 8x8 规模产生固定 golden 输出
- flat、streamed 单 stream 和 streamed 多 stream 的步骤数都可比较
- 先比较正确性和 retired steps，不宣称真实芯片能效

当前可执行的第一版在
[`examples/bitnet/ternary_dot.c`](../examples/bitnet/ternary_dot.c)：

- 4x8 三值权重矩阵
- 每 4 个权重打包进 1 字节，使用 2-bit code
- 8 位有符号激活
- 只用比较、条件加/减和整数累加
- 输出 `-21 0 -8 9`，退出 42
- 同时跑 flat 和 streamed 单流，比较 stdout
- 当前基线为 `1072907` retired steps，flat 与 streamed 单流一致

MIMD 行并行版本在
[`examples/bitnet/ternary_rows_mimd.c`](../examples/bitnet/ternary_rows_mimd.c)：

- stream 0 计算第 0 行并接收三个 worker 的结果
- stream 1..3 各计算一行
- 三条严格声明的 channel 汇聚到 stream 0
- 输出与 scalar 版本相同的 `-21 0 -8 9`
- 当前基线为 `1051910` total retired steps；stream 0 为约 `547400`，
  worker 约为每流 `168100` steps

4-lane SIMD 版本在
[`tests/samples/simd_bitnet_dot.sq`](../tests/samples/simd_bitnet_dot.sq)：

- 每 lane 对应一个矩阵行
- 8 个预解码的三值贡献槽通过 `subleq` 累加到 4 个 lane
- 使用 `0xfffffffd` 端口逐 lane 输出 32 位结果
- 输出同样为 `-21 0 -8 9`
- 当前固定为 `steps=10`、`simd-step-lanes=40`

运行期 2-bit 解码版本在
[`tests/samples/simd_bitnet_runtime_decode.sq`](../tests/samples/simd_bitnet_runtime_decode.sq)：

- 使用 positive/negative ternary mask 端口逐列解码 packed 权重
- 不需要 lane 分歧控制流
- 输出仍为 `-21 0 -8 9`
- 当前为 `steps=34`、18 次 decode/control 操作、21 次活跃 lane 数据操作
- 与预解码版本的 10 steps / 32 active ops 形成直接取舍

预解码 SIMD 路径在 kernel 装载之前展开 sign；runtime-decode SIMD 路径
则在目标机器上通过 ternary-mask 控制端口解码 packed 权重。scalar、
MIMD、预解码 SIMD 和 runtime-decode SIMD 四条路径分别覆盖低比特布局、
控制流解码、最小向量指令数和 mask 驱动解码开销。

运行：

```sh
make test
make ternary-sweep
make ternary-structure-sweep
```

### 稀疏度扫描得到的设计边界

`tools/ternary_kernel_sweep.py` 会生成 2-bit packed 权重，在 `sqsimd` 上
验证运行期 mask 解码，并扫描列数 `8,16,32,64` 与稀疏度 `0,50,90%`。
当前 4-lane 结果显示：

- 退休指令数固定为 `4C+3`，其中 `2C+3` 是 mask/decode 与控制操作。
  稀疏度不会改变这两个数。
- dense 时 positive/negative mask 互斥，因此数据 lane 利用率上限是
  50%；64 列时活跃操作为 256/512。
- 90% 稀疏时活跃操作降到 26/512，data-path 利用率约 5.08%，
  但总 steps 仍为 259。
- dense 4-lane 64 列已有 14/128 条数据指令因整组同号而没有活跃 lane；
  90% 稀疏时增至 102/128。

因此 mask-only 稀疏首先节省端口、lane ALU 和能量，不会自动改善退休周期。
若目标是把稀疏变成延迟优势，硬件必须能跳过整条零 mask 指令、根据压缩
列索引取数，或直接在稀疏格式上寻址。否则应优先优化 dense 情况下的控制
占比、预解码布局和 lane 宽度。

`ternary_structure_sweep.py` 进一步比较了两种玩具级代码生成方式：

- 逐元素随机稀疏仍然发射全部列，只靠 mask 关闭 lane。
- 生成器识别并删除至少有一个非零权重的列以外的全零列。

1024 列、4 lane、90\% 元素稀疏时，列消除省约 65.3\% 步骤；90\% 整列稀疏
时省 90\% 步骤，总 slot 利用率从约 2.5\% 恢复到约 24.8\%。这是汇编生成器
层面的实验，不修改 TinyCC。

后续再加：

- barrier/reduce 版本
- 整 vector 零 mask 的跳过/分支指令
- 压缩列索引或稀疏 tensor 格式
- 更大 shape 的 scalar/SIMD/MIMD 对拍
- trace 可视化中的 lane 活跃度、队列深度和 reduce 树

## 硬件研究路线

如果继续走向 RTL 或 QEMU：

1. 先冻结 scalar SUBLEQ 和 `sqsimd` 的 ISA 语义。
2. 用 trace 和差分模型验证 lane 锁步、广播和 reduce。
3. 设计 lane-local SRAM、共享权重广播和确定性 barrier。
4. 再做最小 RTL 或 QEMU target，而不是直接把整个 model 3 搬进 QEMU。

这条路线不需要假装 SUBLEQ 就是 BitNet 芯片。它真正提供的是：

> 一个可以逐步把低精度算子、数据布局、lane 并行、MIMD 调度和确定性
> trace 放在同一套可执行语义里验证的实验平台。

## 当前优先级

1. 把 packed decode、稀疏度和 lane 宽度组合成更大 shape 的稳定扫描。
2. 明确 MIMD 共享代码/私有数据方案，避免每个 stream 复制完整 TCC 映像。
3. 从 trace 反推目标工艺下的端口、SRAM、取指和 penalty 预算。
4. 再决定是否增加 shuffle、reduce、整指令零 mask 跳过，以及是否投入
   RTL/QEMU。

相关文档：

- [status.md](status.md)
- [multi-stream.md](multi-stream.md)
- [trace.md](trace.md)
- [hardware-research.md](hardware-research.md)
