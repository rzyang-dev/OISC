# SUBLEQ 多流扩展调查

> 状态提示（2026-12-04）：本文保留 model 3 从设计到落地的调查过程。
> 当前支持矩阵和边界以 [status.md](status.md) 为准。实现章节已经过时时，
> 不应把本文的“建议”误读为未实现功能。

本文回答一个具体问题：当前仓库怎样从“只有一条 SUBLEQ 指令的极简单流
模型”，过渡到“指令流和数据流都可以有多条”的可执行模型，同时不破坏
TinyCC 后端、`sqvm` 和已有映像。

调查的早期基线是 `1bec1ac`，当前实现已推进到 model 3 v1。本文以
`tools/sqvm.c`、`runtime/oisc.c`、`include/subleq.h`、TinyCC 的
`subleq-gen.c` 和现有测试为准；文档描述与代码不一致时，以代码和测试为准。

结论先说：

- 当前 `SQ_MODEL_BANKED` 只有多个 bank，没有多个 PC。
- 当前 `SQ_MODEL_BANKED_MP` 有多个独立 PC 和单槽 mailbox，但它仍是
  字寻址、Harvard 风格的实验模型，不是现有 C 编译器可直接使用的目标。
- 真正适合继续验证 C 编译器的下一模型，应当保留 SUBLEQ 的单指令语义，
  使用字节寻址、统一 bank 和可自修改代码，再在它之上增加静态多流。
- 新能力应作为新 model 加入。不要改写 model 0/1/2 的已测语义，否则
  回退、差分测试和旧映像都会一起变形。

实现状态：model 3 已支持统一字节 bank、非对齐 32 位访问、逐 bank `R/W/X`
权限、自修改、静态多 stream、严格 round-robin、单槽 mailbox 和 deadlock
检测。有序 stream 对有 4 个独立 mailbox channel；`.queue` 可为任一 channel
加入固定容量 FIFO；可选 `.strict-channels` 会把 queue 声明冻结为完整允许
拓扑并对未声明通信 fail-fast。`.local` 提供每 stream 的 bank 254
本地数据窗口，`.context BASE` 可把 bank 0 的高地址数据区按 stream 重映射；
`wrap-streamed --shared SIZE [--shared2 SIZE]` 为 TCC 程序附加一到两个
跨 stream 共享的数据 bank；
动态创建 stream 和完整 per-stream ABI 仍属于后续阶段。

## 1. 当前映像格式和 VM 的真实约束

### 1.1 `.slexe` 外壳

`include/subleq.h` 定义的 `struct sq_header` 是 40 字节：

| 字段 | 当前含义 |
| --- | --- |
| `magic[8]` | `SUBLEQ1` |
| `version` | 当前为 1 |
| `model` | 0 flat、1 banked、2 banked-mp、3 streamed |
| `entry` | flat 的字节 PC，或 legacy banked 的 code bank 地址 |
| `image_size` | 头部之后的 payload 字节数 |
| `memory_size` | flat 的初始内存大小；banked 当前写 0 |
| `flags` | banked-mp 要求为 0，其他模型当前未形成完整扩展约定 |
| `reserved[2]` | banked-mp 要求为 0 |

`read_image()` 接受上述四个 model 和 version 1，要求文件长度严格等于
`sizeof(header) + image_size`。头目前直接按宿主 C 结构体写入文件，因此
现有工具默认约定了 32 位字段布局和宿主字节序；这不是一个已经规范化的
可移植序列化格式。

### 1.2 Flat model 0

执行语义是：

```text
mem[b] = mem[b] - mem[a]
if ((int32_t)mem[b] <= 0)
    pc = c
else
    pc += 12
```

约束如下：

- 地址是字节地址，访问的是 32 位小端词。
- 允许非对齐 32 位访问；读改写 4 个相邻字节。
- 指令三个词连续存放，占 12 字节。
- 获取指令、`a/b/c` 操作数和数据处在同一个地址空间。
- 代码可写，因此 TCC 后端用自修改 `a/b` 操作数实现指针解引用和动态跳转。
- 只有一个 PC，没有 bank 权限、独立流或 mailbox。
- `a = 0xffffffff` 表示输入到 `mem[b]`；`b = 0xffffffff` 表示输出
  `mem[a]` 的低 8 位；`b = 0xfffffffe` 表示整机退出；PC 为
  `0xffffffff` 时停机。
- `memory_size` 小于 16 MiB 时加载器会提升到 16 MiB。`--memory` 只能
  让内存更大，不能缩到声明的 `memory_size` 以下。

现有 C/TCC 路径只生成 model 0：

- `tcc_output_subleq()` 设定 `model = 0`、16 MiB 地址空间，入口为 `_start`。
- 生成的普通映像上限是 `0x00300000`，给固定 ABI、栈和运行时留空间。
- `runtime/oisc.c` 的 bump heap 固定为 `0x00400000..0x00800000`。
- `SQ_ABI_ARGC_ADDR` 是 `0x00800000`，命令行区从 `0x00b00000` 开始。
- TCC 虚拟寄存器在 `0x00c00000`，临时单元紧随其后，栈在
  `0x00d00000..0x00f00000`。
- `FP`、`SP`、返回地址、比较值和参数区都是全局固定地址。
- 所有指针仍是单个 32 位 flat 地址；`malloc`、`memcpy`、`strlen` 和
  自修改间接读写都默认这个前提。

因此，当前 C 目标的核心不是“SUBLEQ 只有一个内存方向”，而是“SUBLEQ
只有一个 PC、一个字节地址空间，并且代码与数据统一”。这三个条件共同
支撑 TinyCC 当前的指针、字节访问和自修改实现。

### 1.3 Legacy banked model 1

banked payload 是：

```text
code_count
data_count
code_size[code_count]       ; 以 32 位词计
data_size[data_count]       ; 以 32 位词计
code_bank[0 .. code_count)
data_bank[0 .. data_count)
```

寻址规则是：

```text
address = (bank << 24) | word_offset
pc 和 c 解释为 code bank
a 和 b 解释为 data bank
```

真实约束：

- 最多 256 个 code bank、256 个 data bank；至少有一个 code bank。
- code bank 与 data bank 编号相同也仍是两份独立数组，不是统一内存。
- `a/b` 只做词索引，没有 flat 模型的字节地址和非对齐词访问。
- `a/b` 不能指向 code bank，所以 legacy banked 程序不能直接执行
  “修改自身操作数”的 TCC 代码。
- 24 位低地址表示 16,777,216 个词。当前 loader 没有额外拒绝更大的
  bank，但任何经 `SQ_ADDR()` 生成或跨工具传递的地址只能表达这 24 位；
  超大 bank 会形成 loader 可装入、地址协议却无法完整命中的不一致。
- model 1 只有一个 PC。多个 code bank 是多个可取指的区域，不是多个
  并发执行上下文。
- legacy banked 从 PC 为 `0xffffffff` 的地址停机。因为分支目标是
  `c = -1` 时正好得到这个 PC，`c = -1` 在这个模型里是整机停机哨兵。
- legacy banked 执行循环检查 PC 是否落在 code bank 内以及是否有完整的
  三个词，但没有像 banked-mp 那样强制 `pc % 3 == 0`。汇编器正常输出
  三词对齐指令，恶意或手写映像则可以跳到非三词边界。

`tests/samples/banked_cross.sq` 已经覆盖同一指令读两个数据 bank、
跨 bank 分支和使用另一个数据 bank 中的退出值。这证明 bank 地址分割
可执行，但不证明多 PC。

### 1.4 Banked-mp model 2

model 2 保留 model 1 的 payload 前缀，再增加 trailer：

```text
extension_size
flags = 0
core_count
core_pc[core_count]
code_permissions[code_count]
data_permissions[data_count]
```

真实约束：

- `core_count` 为 1..64。
- code bank 和 data bank 都最多 255 个，bank 255 保留给控制地址。
- 每个 core 有独立 PC、等待方向和 mailbox 临时值。
- 所有 core 共享全部 code/data bank；独立 PC 不等于独立地址空间。
- 每个入口 PC 和运行期每次取指都要求 `pc % 3 == 0`。
- 调度严格按 core 编号轮转。每个 runnable core 每轮最多退休一条指令。
- 一条指令的 `a` 或 `b` 可写成
  `0xff000000 | core_id`，即 `0xff000000..0xff00003f`。
- `a` 是通道时执行 receive：从指定 core 的单槽 mailbox 取值，写入
  `mem[b]`，然后顺序前进；没有值则等待。
- `b` 是通道时执行 send：把 `mem[a]` 写入指定 core 的 mailbox，然后
  顺序前进；槽满则等待。
- mailbox 是全 core 的 `core_count * core_count` 矩阵，每个有序 core
  对一个 32 位槽，容量为 1。
- 等待不计为成功退休，也不增加 `steps`；成功投递或唤醒增加一步。
- 所有 core 都等待且一轮没有进展时报告确定性 deadlock。
- 普通算术的 `c = -1` 只在结果 `<= 0` 时停止当前 core；结果 `> 0`
  仍走下一条指令。`b = -2` 仍然立即退出整机。
- code 权限只有 `X`；data 权限是 `R`、`W` 或 `RW`。权限按整个 bank
  设置，不按 core 设置。
- 输入、输出和全局退出仍是整机共享端口，任何 core 都可以使用。

这里已经有两个必须区分的概念：

- **代码流**：可独立取指的代码区域。
- **执行流/流实例**：独立 PC 和等待状态。

同一代码 bank 可以被多个 stream 同时执行，所以 stream 身份是
`core_id`，不是 bank 编号。当前没有动态创建 stream、销毁 stream、
抢占式调度、跨 core 直接修改 PC 或结构化 join。

### 1.5 现阶段编译器缺口

不能把 model 1 或 model 2 直接称为“多流 C 目标”，因为至少存在以下
硬冲突：

1. TCC 输出只有 model 0。
2. TCC 依赖统一内存中的自修改代码；model 1/2 的 `a/b` 不能写 code。
3. TCC 依赖字节地址、非对齐 32 位访问和 `char *`；model 1/2 的数据
   操作数是词索引。
4. TCC 的 `FP/SP/REG/CMP` 是全局地址。多个 core 共用这些单元会互相
   覆盖，而当前 model 2 没有 per-stream ABI。
5. runtime 的堆和字符串函数默认一个连续 flat 地址空间；跨 bank 指针
   没有 bank-aware 的 `malloc`、`memcpy` 或比较规则。

所以当前 banked-mp 的正确价值是调度器和通信语义原型，不是 TinyCC 的
现成后端。

## 2. 多流扩展的最小可行语义

### 2.1 设计边界

最小扩展应当满足这些条件：

- 仍然只有 SUBLEQ 一条算术指令，不为每个通信操作增加 CPU opcode。
- 地址仍是 32 位，指令流和数据流均通过保留地址触发。
- 调度确定、可单步、可在有限步数内判定 deadlock。
- 代码和数据都可以在 bank 间明确选址。
- 至少允许一个 bank 内继续使用自修改，以保留 TCC 的验证能力。
- 旧 model 0/1/2 的字节格式和执行语义不变。
- 新语义必须在独立 model 中试验，失败时可删除整个分支回退。

### 2.2 建议的 model 3：streamed unified banks

建议名称暂定为 `SQ_MODEL_STREAMED`，编号 3。名称和编号在实现前应固定，
但不要在文章中把尚未实现的行为写成已支持。

核心语义：

```text
address = (bank << 24) | byte_offset
word    = little-endian 32 bits at address
pc      = current stream 的 code address
```

与现有模型相比的关键变化：

- 使用 255 个统一 bank；bank 255 保留给控制地址。
- 每个 bank 是字节寻址，低 24 位最大覆盖 16 MiB。
- 允许非对齐 32 位读写，语义与 flat model 0 相同。
- bank 同时容纳指令和数据，允许自修改代码。
- `a`、`b`、`c` 都是统一的 bank 地址；不再由操作数位置强制区分
  code/data bank。
- `pc` 必须落在已装入 bank 内，并且按 4 字节对齐，保证一个词不会
  跨越无法定位的边界；正常编译器生成的三词指令仍按 12 字节前进。
- 每个 stream 只有 `pc`、等待状态和必要的 mailbox 临时值。真正的
  函数帧、虚拟寄存器和堆策略仍放内存，不偷偷加入 CPU 寄存器堆。
- stream 初始集合静态写在映像中，首期上限 64，语义与现有 banked-mp
  相同。

单条指令仍定义为：

```text
mem[b] = mem[b] - mem[a]
if ((int32_t)mem[b] <= 0)
    pc = c
else
    pc += 12
```

其中 fetch、两个读取和写回都必须做 bank/offset 检查。一个成功退休的
SUBLEQ 对整机表现为一个不可分割的字操作；调度器是单线程的，所以不需要
额外内存栅栏，但跨 stream 共享普通数据仍要程序自己同步。

建议继续保留现有控制地址：

```text
a = 0xffffffff        输入到 mem[b]
b = 0xffffffff        输出 mem[a] 的低 8 位
b = 0xfffffffe        立即退出整机
c = 0xffffffff        分支成立时停止当前 stream
```

`c = 0xffffffff` 在 model 0 是整机停止，但在多流模型里应定义为
当前 stream halt。这是 model 3 的明确差异，不能错误地复用到 model 2。
bank 255 的保留正好避免它和合法数据地址冲突。

### 2.3 Banked memory 的最小规则

MVP 不需要完整的虚拟内存或页表。只需要：

- `bank_count <= 255`。
- 每个 bank 有实际字节长度和可选 `R/W/X` 权限。
- 取指要求 `X`；`a` 读要求 `R`；`b` 写要求 `W`。普通 SUBLEQ 对
  `b` 同时读写，所以需要 `RW`。
- 所有对象只在一个 bank 内分配。首期禁止普通 C 对象跨 16 MiB bank
  边界，避免把指针加法和 bank 进位塞进第一条版本。
- 指针仍是 32 位 bank 地址。跨 bank 访问必须显式使用带 bank 的地址，
  不让整数指针在 16 MiB 末尾无提示地进位到下一个 bank。

这比“每 bank 独立同构小 CPU”更接近现有 TCC，因为它保留了当前
自修改间接寻址。代价是程序可以修改自己的指令，验证时不能假设 code
只读；需要写保护时再通过权限关闭。

### 2.4 独立 PC 和流间控制

首期建议：

- `.stream LABEL` 创建一个初始执行流，顺序编号即调度顺序。
- 所有 stream 同时存在，执行固定条数或全部 halt 后结束。
- `c` 只改变当前 stream 的 PC，可以跨 bank，但不改变“哪个 stream
  正在执行”。
- 没有隐式 spawn。需要多个并发活动时，在映像中静态声明多个入口。
- 没有原生 join 和取消。需要 join 时，指定一个协调 stream，收齐每个
  worker 的完成消息后再发全局退出。
- `b = -2` 仍是整机紧急退出；正常结束优先让所有 stream 自然 halt。

“从一条流跳到另一条流”需要刻意区分两件事：

1. 跳到另一个代码 bank 继续当前 stream，这是现有 `c` 已能表达的控制流。
2. 把控制权转移给另一个独立 stream，这不是 SUBLEQ 的分支能直接表达的
   操作；当前 VM 也没有跨 core 改 PC 的端口。

如果以后确实要 continuation 风格的控制转移，最小纯 SUBLEQ 做法是：
发送一个 continuation 编号到固定 mailbox，接收方用有限分支表选择入口。
这会增加编译器和控制栈复杂度。不要为了“看起来像 actor”先加入隐式
抢占、动态创建或任意远程改 PC。

### 2.5 数据流寻址与同步

必须区分“数据 bank”和“数据流”：

- **数据 bank** 是可随机寻址的存储区域，现有 model 1/2 已有多个。
- **数据流** 是有顺序、可阻塞、可能背压的值序列；现有 VM 只有单槽
  mailbox，没有通用流。

MVP 推荐保留两条同时可用的路径：

1. 普通 SUBLEQ 用绝对 bank 地址读写共享数据。
2. 用一对 core 之间的单槽 mailbox 做显式同步和传值。

mailbox 适合：

- 生产者/消费者握手。
- 一次性令牌。
- 屏障中的完成通知。
- 小控制消息。

mailbox 不适合：

- 大批量数据。
- 多生产者/多消费者排队。
- 需要容量大于 1 的流水线。

如果实验证明需要真正的有序数据流，下一步才是固定容量 FIFO，并至少
冻结以下语义：

- 通道有唯一编号和声明容量。
- send 在满时阻塞，recv 在空时阻塞。
- FIFO 严格保序。
- 一个值只被一个接收方消费。
- `steps` 只统计成功指令退休，不统计空轮询。
- 所有等待且无进展时统一报告 deadlock。

在这些约束实现前，“多数据流”应理解为多个可寻址数据 bank，而不是完整
dataflow machine。

### 2.6 故障与停机的可测试定义

新模型不应只报告 `bus error`。建议保持当前 `sqvm` 的风格，错误文本至少
包含 core、pc、bank 和操作：

| 条件 | 结果 |
| --- | --- |
| bank 超界或 offset 超出 bank 长度 | 立即错误，不静默回绕 |
| PC 未对齐或超出 code 范围 | 立即错误 |
| 取指 bank 没有 `X` | 立即错误 |
| `a` 没有 `R` | 立即错误 |
| `b` 没有 `W/RW` | 立即错误 |
| 通道号超出 `core_count` | 立即错误 |
| mailbox 满/空 | 阻塞对应 stream |
| 全部剩余 stream 等待且无投递 | deterministic deadlock |
| 超过 `--max-steps` | 立即错误 |
| 所有 stream halt | 正常返回 0 |
| 任一 stream 执行 `b = -2` | 立即返回低 8 位退出码 |

## 3. 不破坏现有工具的最小实现步骤

每一步都应是独立可回退的阶段。推荐先完成 VM 和汇编器，不要同时改
TinyCC。

### 步骤 0：冻结 model 0/1/2 行为

保留现有测试，并追加不依赖新代码的 golden 检查：

- flat `hello.sq`。
- `banked_cross.sq` 的退出码和步数。
- `banked_mp_mailbox.sq` 的退出码、trace 和 disasm。
- `banked_mp_backpressure.sq` 的 `steps=10`。
- `banked_mp_deadlock.sq` 的固定错误。

回退方式：本步骤只增加测试；不需要改 VM。

### 步骤 1：加入新 model 常量和新映像读取分支

新增 `SQ_MODEL_STREAMED` 和 model 3 payload loader。建议 model 3 使用
新的明确 payload，而不是硬塞进 model 1：

```text
bank_count
stream_count
bank_size_bytes[bank_count]
stream_pc[stream_count]
bank_permissions[bank_count]
bank_data[bank_count]
```

每个 bank 的 payload 填充到 4 字节边界。这里保留 model 1/2 的旧前缀
不变。`read_image()` 可以继续校验版本 1 和严格文件长度；旧 sqvm 遇到
model 3 会拒绝，这是清晰的向前不兼容，而不是错误解析。

回退方式：删除 model 3 分支，model 0/1/2 不受影响。

### 步骤 2：先实现一个 stream 的 unified byte bank

先让 model 3 的 `stream_count = 1` 可执行，验证：

- 字节寻址和 flat 一致。
- 非对齐 32 位读写一致。
- 自修改一条 `a/b` 操作数与 flat 行为一致。
- bank 越界、PC 对齐和权限错误位置清楚。

此时不要加入 mailbox，也不要修改 TCC。一个 stream 的模型 3 应当能和
相同行为的 flat 程序做逐步差分；这会尽早发现地址编码错误。

回退方式：模型 3 仍是可选分支，默认 `make test` 的旧路径不变。

### 步骤 3：把 banked-mp 调度器抽成模型 3 的确定性多 stream

复用现有 round-robin 的顺序和等待状态，但不要复用 model 2 的
code/data 分离语义。最小验收是：

- 两个 stream 从两个 bank 启动。
- 两边各自执行自修改代码。
- 一侧通过 mailbox 把结果交给另一侧。
- trace 中包含 core、bank、byte PC。
- 无进展时返回 deadlock，超过步数上限时返回 step limit。

回退方式：新调度器只挂在 model 3；model 2 路径保持逐字不变。

### 步骤 4：增加 `.model streamed` 汇编语法

建议避免复用 `.code/.data`，因为这两个词已经承诺 Harvard 分裂。最小
语法可以是：

```text
.model streamed
.stream main
.stream worker

.bank 0
main:
    subleq ...

.bank 1
worker:
    subleq ...
```

`.bank N` 内的标签是字节偏移，`subleq` 写 12 字节，`.word` 写 4 字节。
默认每个 bank 可读写执行；权限指令作为后续扩展。disassembler 至少
输出 bank、字节 PC、stream entry 和每个 bank 的权限。

回退方式：移除 `.model streamed` 解析；banked 汇编器不进入该分支。

### 步骤 5：只有在 VM 稳定后才接 C 后端

第一座桥不应直接声称“TCC 支持多流”。先做单 stream 兼容：

- 把现有 flat 程序完整放入 model 3 的 bank 0。
- 让它的 fixed ABI 仍然位于 bank 0 的相同低偏移。
- 用差分测试对比 flat 和 model 3 的输出、步数和退出码。

之后才做多 stream C：

1. 让 TCC 的固定单元可以按 stream 或上下文 bank 重定位。
2. 让 `FP/SP/REG/CMP/ARG` 不再是全局共享单元。
3. 让堆和 runtime 明确知道 bank，禁止对象跨 bank。
4. 让函数地址、分支目标和自修改操作数都使用 bank-qualified 地址。
5. 用一个 C 程序同时编译到 flat 和 streamed，逐行比较输出。

第 5 步之前，多流模型提高的是 VM 语义验证能力；第 5 步之后，才开始
真正验证 TCC 的 `SValue`、值栈、指针和 ABI 在 banked 地址下的正确性。

## 4. 三个可测试实验

下面的实验保留了 model 3 落地前的验收思路。当前 model 3 已经由
`tests/run.sh`、`tests/streamed_tcc.sh` 和 `make fuzz` 实际覆盖；本节示例
中的旧语法不应直接当作当前 CLI 规范。

### 实验 1（低风险）：单 PC 跨 bank 地址

验证点多数据 bank 寻址、跨 code bank 分支和 bank 末尾词访问，不涉及
独立 PC。

```sh
build/sqvm run-source tests/samples/banked_cross.sq --stats
build/sqvm run-source tests/samples/banked_bounds.sq --stats
```

当前实测：

```text
banked_cross.sq:  exit 7,  steps=5
banked_bounds.sq: exit 42, steps=2
```

通过条件：退出码和步数都固定；任何地址边界变化都必须改变测试而不是
静默吞掉错误。

### 实验 2（中风险）：独立 PC、mailbox、背压和 deadlock

验证两个 core 的轮转、mailbox 容量 1、发送阻塞、接收阻塞和确定性
deadlock。这些都是现有 model 2 能力。

```sh
build/sqvm run-source tests/samples/banked_mp_mailbox.sq --stats
build/sqvm run-source tests/samples/banked_mp_backpressure.sq --stats
build/sqvm run-source tests/samples/banked_mp_deadlock.sq --stats
```

当前实测：

```text
banked_mp_mailbox.sq:      exit 42, steps=4
banked_mp_backpressure.sq: exit 42, steps=10
banked_mp_deadlock.sq:     exit 1
sqvm: scheduler deadlock: all remaining cores are waiting
```

通过条件：退出码、步数和 deadlock 文本都稳定。增加第三个 core 时，
必须继续按 core 编号轮转，不能依赖宿主线程时序。

### 实验 3（高风险）：统一 bank 内的双流自修改

这个实验只有在 model 3 分支存在后才可执行。它同时覆盖：

- 两个 stream 从不同 bank 启动。
- 一个 stream 修改自己的指令操作数。
- 自修改后的指令产生 mailbox 消息。
- 另一个 stream 接收并决定整机退出码。

示意源如下，语法按本文步骤 4 的建议形式：

```text
.model streamed
.stream main
.stream worker

.bank 0
main:
    subleq 0xff000001, GOT, done
done:
    subleq GOT, -2
GOT:
    .word 0

.bank 1
worker:
    subleq NEG_RESULT, read+4, patch_done
patch_done:
read:
    subleq ONE, 0, send
send:
    subleq RESULT, 0xff000000, finish
finish:
    subleq ZERO, ZERO, -1
ZERO:
    .word 0
ONE:
    .word 1
NEG_RESULT:
    .word 0 - RESULT
RESULT:
    .word 42
```

预期：

```text
exit 41
```

解释：

1. core 0 先尝试从 core 1 接收，空 mailbox 使它等待。
2. core 1 把 `read+4` 处的 `b` 操作数从 0 改成 `RESULT` 的地址。
3. 自修改后的 `read` 执行 `RESULT = 42 - 1 = 41`。
4. core 1 把 41 发给 core 0。
5. core 0 被唤醒，写入 `GOT`，随后以低 8 位 41 退出整机。

如果采用与当前 model 2 相同的步数定义，预期固定为 `steps=5`。初次实现
可以只断言退出码、`core=1` trace 中出现自修改后的 bank 地址，以及
`steps <= 32`；语义稳定后再把步数收紧为精确 golden。

回退方式：所有 fixture 放在 `tests/multi_stream/` 或等价的新目录，
不进入默认 `make test`，直到 model 3 loader、调度器和 disassembler
都通过单独目标。失败时删除新 model 代码和 fixture，旧 model 不受影响。

## 5. 学术玩具与实际编译器验证的分界

### 5.1 主要属于玩具的部分

以下方向容易产生演示效果，但对当前 TinyCC 验证的边际收益较低：

- 无上限地增加 code/data bank 数量。
- 任意 core 远程修改另一个 core 的 PC。
- 动态创建、迁移和销毁 stream。
- 没有容量、顺序和背压定义的多数据流。
- 让每个 stream 拥有隐式寄存器堆，逐渐偏离单指令模型。
- 让自修改调度器或自修改通信拓扑成为常态。
- 在没有 consumer 和 deadlock 判定的情况下追求“dataflow 图”。

这些并非永远没有价值，但应作为第二个研究问题。它们不能替代当前最
需要解决的问题：bank-qualified 指针、per-stream ABI 和可重复的 C
程序验证。

### 5.2 会实际提高编译器验证能力的部分

按收益排序：

1. **统一 bank 内的字节寻址和自修改。** 直接覆盖 TCC 的间接读写、
   `char *`、非对齐词和动态跳转，是最接近现有后端的一条延伸。
2. **bank-qualified 自修改数重定位。** 能发现当前 flat 地址被硬编码、
   跨 bank 地址被截断、操作数补丁没有重定位等真实错误。
3. **per-stream ABI。** 每个 stream 有自己的 `FP/SP/REG/CMP/ARG`，
   才能发现多函数、递归、函数指针和堆在并发上下文下的状态污染。
4. **固定容量数据流和背压。** 如果目标语言或运行时真的生成生产者/
   消费者代码，这能验证控制流和数据流分离；否则只是 VM 特性。
5. **确定调度、断点和错误定位。** 当前 `sqvm --trace --stats` 已经比
   QEMU 前端更适合编译期回归；core、bank、byte PC 的 trace 应继续加强。
6. **C 程序差分测试。** 同一份 C 同时编译到 flat 和 streamed，逐字
   比较 stdout、退出码；这比任何手工 hello world 都更能证明扩展没有
   破坏 TCC 的值栈和地址重定位。

### 5.3 建议的下一步

如果继续实践，推荐顺序是：

1. 保留 model 1 作为“多 bank、单 PC”的教学基线。
2. 保留 model 2 作为“独立 PC、单槽 mailbox”的调度基线。
3. 用 model 3 先实现“单 stream 的统一 bank”，与 flat 逐指令差分。
4. 加第二个 stream，但只验证自修改和 mailbox，不急着接 TCC。
5. 等 VM trace 和边界测试稳定后，再做单 stream flat 兼容。
6. 最后才把 TCC 的固定 ABI 单元和 runtime 堆改成 per-stream/bank-aware。

QEMU 前端暂时不是这条路线的前置条件。`sqvm` 已经提供可配置步数、
确定性 trace、非对齐访问、自修改和 bank 边界检查；在这些语义冻结之前，
移植到 QEMU 只会同时调试机器语义、加载器和 TCG 内存 helper。只有当
model 3 的多流语义和至少一个真实 C 工作负载稳定后，QEMU 才值得作为
第二个执行后端。
