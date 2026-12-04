# OISC Lab: SUBLEQ on TinyCC

把真实 C 程序交给 TinyCC，直接编译成只有一条指令的 SUBLEQ 机器码，再在
可单步观察的单流或多流机器上运行。

这不是“先在宿主 CPU 上编译再模拟”的演示。TinyCC 是目标编译器本身：
预处理、类型检查、值栈、代码生成、运行时栈、指针和自修改操作数都参与
SUBLEQ 映像的生成。

![OISC Lab browser experiment bench](docs/assets/playground.png)

在线实验台：<https://rzyang-dev.github.io/OISC/>

你可以：

- 在浏览器里改汇编、单步执行、观察 PC、内存和输出，不需要安装任何东西。
- 用 TinyCC 编译 C，再运行、反汇编和比较 retired steps。
- 启动多个静态 stream，使用阻塞 FIFO、严格 channel 拓扑和共享数据 bank。
- 运行锁步 `sqsimd` lane：共享 PC、每 lane 私有数据、混合分支显式 fault。
- 运行 2-bit packed 三值权重的运行期 SIMD mask 解码。
- 运行 2-bit 三值权重 / 8-bit 激活的无乘法 low-bit dot-product 内核。
- 在硬件设计台里调频率、端口、取指、SRAM 和 penalty，实时查看资源瓶颈。
- 在 SUBLEQ 目标上运行目标侧 Forth，甚至跑 C4 自编译与嵌套 bootstrap。

## 先看效果

```sh
make demo
```

输出是一条从机器到语言的完整路径：

```text
[1/5] Raw SUBLEQ
    three words, one instruction, no hidden opcodes
    exit=42 steps=1

[2/5] C compiled directly to SUBLEQ
    Hello from TinyCC, executed by SUBLEQ.
    exit=0 steps=210322

[3/5] Two isolated streams with a strict channel
    stream 1 sent 42 to stream 0
    exit=42 steps=297200

[4/5] Four-lane SIMD ternary dot product
    -21 0 -8 9
    exit=42 steps=10 step-lanes=40

[5/5] Forth compiled by the same backend
    49
    source-level definition executed on the guest
```

浏览器实验台不需要构建：

```sh
open web/index.html       # macOS
xdg-open web/index.html   # Linux
start web/index.html      # Windows
```

它提供汇编、单步/连续运行、指令锁存器、串口输出、输入缓冲、内存观察和
内置诊断。浏览器 VM 与 `sqvm` 的汇编字节、输出、退出码和步数由
`make web-test` 逐项差分。

多流 trace 可视化器可直接回放 FIFO、唤醒、严格拓扑错误和 deadlock：
<https://rzyang-dev.github.io/OISC/streams.html>

硬件参数设计台可直接打开，不依赖服务器：

```sh
open web/design.html
```

它把 VM 实测 profile 投影到可编辑的 issue、fetch、端口、SRAM、DRAM 和
penalty 假设上，并明确区分实测与投影。

## 从哪里开始

- 想亲手试：`make demo` 或打开 [web/index.html](web/index.html)
- 想学习原理：从 [docs/learn.md](docs/learn.md) 开始，再看
  [docs/design.md](docs/design.md)
- 想研究多流：[docs/multi-stream.md](docs/multi-stream.md)
- 想看低精度并行路线：[docs/bitnet.md](docs/bitnet.md)
- 想看硬件探索路线：[docs/hardware-research.md](docs/hardware-research.md)
- 想验证实现：`make test`、`make research-test`、`make fuzz`、
  `make sanitize-streamed-tcc-test`
- 想测量和反推硬件参数：`make profile-bench`、`make hardware-envelope`、
  `make report`
- 想看已知边界：[docs/status.md](docs/status.md) 的“限制”一节
- 想读工作负载与硬件分析：[技术报告](output/pdf/OISC_Lab_Workload_Hardware_Report.pdf)
- 想参与贡献：[CONTRIBUTING.md](CONTRIBUTING.md)

当前重点是教学、编译器和机器语义实验，不是通用生产运行时。它适合编译器
与系统课程、OISC 爱好者、确定性调度和 IPC 实验；不应被理解为完整 C
工具链或通用 actor 系统。TinyCC 保持为固定被测对象，本项目不计划扩写
目标优化器；软件侧对照以手写汇编或小型源级变体为主。

固定使用的 TinyCC 上游版本：

```text
79ba990875c3c316f8cd06672896063e38f40887
2026-11-27
```

## 构建与手工使用

```sh
make test
```

这条命令会在 `build/` 下构建：

- `build/tcc/subleq-tcc`: SUBLEQ 目标的 TinyCC
- `build/sqvm`: SUBLEQ 模拟器、汇编器和反汇编器

手工编译仓库中的示例：

```sh
build/tcc/subleq-tcc -Bbuild/tcc -Iinclude examples/hello.c -o hello.slexe
build/sqvm run hello.slexe
```

向 `main(argc, argv)` 传参：

```sh
build/sqvm run hello.slexe -- first second
```

汇编并运行经典 flat SUBLEQ：

```sh
build/sqvm asm tests/samples/hello.sq -o hello-sq.slexe
build/sqvm run hello-sq.slexe
```

运行多代码流、多数据流的 banked 实验：

```sh
build/sqvm asm tests/samples/banked.sq -o banked.slexe
build/sqvm run banked.slexe
```

`run` 和 `run-source` 接受 `--max-steps N`。默认上限仍是十亿条指令；边界测试和
CI 可以用较小上限确认失控程序及时失败。

### 跨平台测试与 CI

Linux 和 macOS 安装 C 编译器、GNU Make、Python 3 与常见 shell 工具后，直接运行：

```sh
make test
```

Windows 使用 MSYS2 的 `MINGW64` 环境，并显式选择 MinGW GCC：

```sh
make CC=gcc test
```

仓库的 GitHub Actions 工作流只支持手动 `workflow_dispatch`，不会在 push 或 PR
时自动运行。手动触发时可以选择 Linux、macOS、Windows 或全部平台；默认只跑
Linux。CI 只执行 `make test`，不包含耗时的 fuzz、sanitizer、C4 和 QEMU 测试。

`make fuzz` 运行固定种子的差分表达式测试和模型 3 跨 bank 直线 SUBLEQ 对拍。
表达式范围包括算术、比较、位运算、移位、`!!`/比较取反和嵌套三元组合；
streamed 对拍使用宿主参考模型检查多 bank 地址和 32 位回绕。两者都不进入
默认 `make test`，避免 CI 时间不可控。

`make forth-hardening-test` 单独覆盖目标侧 Forth 编译器的恶意/边界输入，
包括 `allot` 回绕、重名、嵌套定义、EOF、未闭合注释和控制栈第 16/17 层。

`make bench` 输出一组程序的目标镜像大小、执行步数和退出码，用于比较 C 后端、
Forth 和 runtime 优化的实际收益。

`make sanitize-test` 用 ASan/UBSan 构建独立模拟器并跑完整测试入口。它不进入
默认 `make test`，适合夜间或修改加载器、banked 调度器后的深度检查。

`make c4-fetch && make c4-smoke` 会显式获取、离线适配并运行 GPL-2.0 的小型
C 解释器 c4；源码不进入仓库，也可以继续用 `C4_SOURCE=/path/to/c4.c`
指定本地副本。当前 32 位适配版本可解释 `return 42`，耗时约 62 亿步。
`make c4-self` 进一步让目标上的 c4 编译原始 `c4.c` 自身，当前约
75 亿步。`make c4-bootstrap` 更让 c4 编译自身、再由编译出的 c4 处理第二个
`return 42` 程序，当前约 130 亿步。`make c4-streamed-smoke` 在 model 3
单 stream 下运行同一 C4，step 数与 flat 一致，当前主机约需 34 秒；
`c4-streamed-self` 和 `c4-streamed-bootstrap` 分别约需 43 和 75 秒。
`c4-streamed-context-smoke` 验证正式 `--context 0` 映射路径，约需 40 秒。
细节和许可证说明见
[docs/c4.md](docs/c4.md)。

### 小型 Forth 系统

[apps/forth/oisc-forth.c](apps/forth/oisc-forth.c) 是一个约 790 行的自包含 Forth
解释器，由 SUBLEQ 后端直接编译。它支持整数栈、冒号定义、`if/else/then`、
`begin/until/again`、`while/repeat`、`recurse`、`'`/`execute`、
`here/allot/,`、`&/|/^`、括号注释、变量、常量、内存访问和基础 I/O：

`'` 和 `execute` 同时支持用户词与 primitive words，原始词使用负 execution token，
可用于 Forth 自己构造和执行 threaded-code 数组。
`tests/forth/threaded_compile.fs` 会把这些 token 编译成代码数组并执行，
其中算术操作直接分派回 Forth primitive。
`tests/forth/dynamic_word.fs` 还能在目标运行期通过 `new-word`、
`compile-xt` 和 `compile-lit` 创建并编译新的字典词。
`code-length` 和 `code@` 可以检查运行期生成的指令流。
`tests/forth/selfhost_compile_word.fs` 已从 token 数组编译出完整的新词并执行，
形成最小 Forth 编译器的自举闭环。
`tests/forth/text_compile.fs` 进一步从字符数组执行 tokenization、数字解析和
名称查找，直接编译文本源 `2 3 + 4 *`，是目标侧文本级编译闭环。
`compile-op`、`compile-value`、`code-length` 和 `patch-code` 把控制流回填也
交给目标侧 Forth；`tests/forth/text_control_compile.fs` 从带符号数字的文本源
编译 `if/else/then`，并验证嵌套分支，分别执行并得到 `42`、`-7` 和 `42`。
`tests/forth/text_loop_compile.fs` 继续编译 `while/repeat` 与 `until`，同时
覆盖正、负计数器，结果分别为 `15`、`-10`、`10` 和 `-6`。
`tests/forth/text_key_compile.fs` 不再预分配 source 数组，而是直接通过 `key`
增量读取 token。它以 `;` 结束一个多行源块，编译 `if`、正负计数器
`while/repeat`、`until` 和 `recurse`，还能读取 `: name ... ;` 连续安装多个
运行期词，并让后定义的词调用前一个词。它支持行/括号注释，并对超长 token、
未知词、控制栈溢出和未闭合结构 fail-fast。
同一路径也识别 `variable` 和 `constant`，可在目标运行期分配数据单元并定义
读写这些单元的普通 Forth 词。

```sh
build/tcc/subleq-tcc -Bbuild/tcc -Iinclude \
    apps/forth/oisc-forth.c -o /tmp/oisc-forth.slexe
build/sqvm run /tmp/oisc-forth.slexe < tests/forth/smoke.fs
```

## 机器模型

### Flat SUBLEQ

核心执行仍然是一条指令：

```text
mem[b] -= mem[a]
if mem[b] <= 0:
    pc = c
else:
    pc += 12
```

为了保持普通 C 的字节布局，flat 模型采用：

- 字节寻址
- 每个可寻址单元是 32 位小端词
- 允许非对齐 32 位读写
- 一条指令占三个 32 位词，共 12 字节

这不是唯一的 SUBLEQ 定义，但它让 `char`、`int`、指针和 TCC 的数据布局能
直接对齐。模拟器通过读改写 4 个相邻字节实现非对齐词访问。

I/O 使用保留地址：

```text
a = 0xffffffff       输入一个字节到 mem[b]
b = 0xffffffff       输出 mem[a] 的低 8 位
b = 0xfffffffe       以 mem[a] 的低 8 位作为退出码
pc = 0xffffffff      停机
```

### Banked SUBLEQ

banked 模型把指令流和数据流拆开：

```text
address = (bank << 24) | word_offset
pc 总是落在 code bank
a/b 总是落在 data bank
c 总是落在 code bank
```

当前实验支持最多 256 个代码 bank 和 256 个数据 bank。每个 bank 使用独立大小，
所以可以构造 Harvard 风格的多指令流、多数据流程序。测试覆盖跨代码 bank 跳转、
跨数据 bank 算术、末尾词访问、两操作数简写和非法 pc/数据/I/O 边界。

`.model banked-mp` 进一步加入确定性多 PC 调度：

```text
.stream producer
.stream consumer
.perm data 0 ro
```

多个 stream 按编号严格轮转，每个可运行 stream 每轮执行一条指令。一条指令的
`a` 或 `b` 可以使用 `0xff000000 | core_id` 作为单槽 mailbox 通道；`c=-1`
只在减法结果小于等于零时停止当前 stream，`b=-2` 仍退出整个机器。数据 bank 权限支持 `ro` 和 `rw`，
所有等待中的 stream 无法继续时报告确定性 deadlock。

`.model streamed` 增加一个独立的新模型：bank 使用字节寻址，代码和数据共享
同一地址空间，因此可以在目标上修改后续指令。多个静态 stream 按编号严格
轮转，共享统一字节 bank。每个有序 stream 对有 4 个 mailbox channel，地址为
`0xff000000 | (channel << 6) | stream_id`，默认容量均为 1。
当前实现覆盖跨 bank 数据访问、非对齐 32 位词、自修改、mailbox 和确定性
deadlock；`streamed_mp_backpressure.sq` 验证槽满阻塞，
`streamed_mp_selfmod.sq` 验证跨 stream 共享写入经 mailbox 形成同步屏障。
逐 bank 权限可以用 `.perm BANK rwx|ro` 等语法声明；该模型不会改写
model 0/1/2 的既有语义。
`.queue SOURCE TARGET CAPACITY [CHANNEL]` 可把指定有向 stream 对、指定
channel 扩展为固定容量 FIFO；省略 channel 时仍为 0。`streamed_mp_fifo.sq`
验证 channel 0 容量 2 时的保序和超前发送。
`.strict-channels` 把已声明的 `.queue` 变成完整的允许拓扑：未声明的
stream 对和 channel 在第一次 send/recv 时直接报错，而不是创建默认单槽。
`streamed_strict_channels.sq` 验证合法声明，`streamed_strict_undeclared.sq`
验证零声明拓扑会拒绝第一笔通信；对应的 C 路径使用
`wrap-streamed --strict-channels`。
`.local STREAM BANK` 把 bank 254 映射为每个 stream 的本地数据窗口；
`streamed_mp_local.sq` 让两个 stream 使用同一 `254:0` 地址但读写不同物理 bank。
`.context BASE` 进一步把 bank 0 中 `offset >= BASE` 的普通绝对地址重映射到
对应 local bank，而取指仍共享物理代码；这为未来隔离 TCC ABI/栈区提供基础。
保留地址 `0xfffffff0` 读取当前 stream id；`streamed_mp_id.sq` 让 worker
读取自身编号并发送 42。
调试自修改补丁时，可设置 `SQVM_TRACE_WRITES=1` 让 `--trace` 同时打印每次
写回的物理 bank、offset 和值。
TinyCC 侧提供 `int oisc_stream_id(void)`，`make streamed-tcc-test` 用同一
份 C 代码让两个 stream 分别打印 `0`/`1` 并按角色退出。
`oisc_send(value,target)` 和 `oisc_recv(source)` 把动态 mailbox 地址通过
自修改补丁写入指令；普通 C 程序因此可以在流之间传值。
这两个 helper 的补丁必须落在各自的代码副本中，所以多 stream TCC 程序要
使用 `wrap-streamed --streams N --context 0`。
`oisc_halt()` 只停止当前 stream，用于让生产者发送后退出而不抢先结束整机；
`stream_mailbox.c` 的退出码因此由接收方拿到的真实消息决定。
send/recv helper 在构造通道地址前会把端口限制为无符号 `0..63`；高位、
负数和 `>=64` 的值会落到保留控制地址并触发明确错误，不会回绕成普通内存读写。
`oisc_send_channel(value,target,channel)` 与
`oisc_recv_channel(source,channel)` 在同一对流上提供 4 个独立通道
（`0..3`）。地址低 8 位编码 `channel << 6 | stream`；每个 channel 都可
通过 `.queue` 或 `wrap-streamed --queue` 单独配置 FIFO，未配置时默认单槽。
`tests/fuzz_mailbox.py` 随机生成 1..12 条消息、容量 1..6 的 FIFO，逐字节
比对消费者输出，并检查两个 stream 都真正推进；`make fuzz` 默认跑 24 个 seed。
`tests/fuzz_scheduler.py` 用独立 Python round-robin 参考模型随机生成
2..4 个 stream 的 send/recv/output/halt/exit 序列，并比较退出码、stdout、
总步数、逐流等待/唤醒统计、队列高水位和 deadlock。每个 stream 的真实
SUBLEQ body 会运行 1..3 轮；每个 IPC op 前还有一个条件分支，`0` 时跳过，
`1` 时执行。参考模型同时计入 loop check、branch 和 back-edge。
deadlock 时 VM 会逐流打印 `send/recv direction`、peer、channel 和 PC，
参考模型也会核对等待方向，不再是只有一行“全部等待”。
`sqvm run --trace-json` 把同一调度过程输出为 NDJSON，包含 meta、step、
wait、wake、transfer、halt、exit 和 deadlock 事件，可直接驱动时间线、
调试器或论文图表；协议见 [docs/trace.md](docs/trace.md)。
![Model 3 stream trace viewer](docs/assets/stream-traces.png)

### SIMD model 4

`.model simd` 提供独立的锁步 lane 模型：所有 lane 共享 code bank 和一个
PC，每个 lane 拥有私有 data bank。同一条 `subleq` 对全部 lane 执行；
分支结果若在所有 lane 中一致则统一跳转，混合结果会报
`divergent branch across N lanes`，不会偷偷串行化。

v1 支持 lane 数量 1..64、`.var NAME v0 v1 ...`、输入广播到全部 lane，
输出按 lane 顺序各写一个低字节，退出码读取 lane 0；暂不支持 shuffle、
gather 或 lane 修改共享代码。`0xfffffffd` 端口输出逐 lane 有符号 32 位值，
因此可以直接观察向量归约前的完整结果。`0xfffffffc` 设置 lane mask，
`0xfffffffb` 读取当前 mask；关闭的 lane 跳过普通数据操作和分支判定。
最小入口是 `tests/samples/simd_exit.sq`，低精度硬件路线见
[docs/bitnet.md](docs/bitnet.md)。

`stream_mailbox_sequence.c` 进一步做双向多轮交换，覆盖 `0`、负值和重复
调用，也会验证越界 target 在 VM 中确定性报错。
`wrap-streamed --queue SOURCE:TARGET:CAPACITY[:CHANNEL]` 可把 C mailbox
升级为固定容量 FIFO；`stream_mailbox_fifo.c` 和
`stream_mailbox_fifo_channel.c` 分别验证 channel 0 与 channel 3 的保序接收。
`stream_mailbox_three.c` 让三个 stream 组成 `0->1->2->0` 环，每条边都有
独立的有向队列。
`wrap-streamed --shared SIZE` 会附加一个共享数据 bank；
`oisc_shared_base()` / `oisc_shared_size()` 让 C 程序取得普通指针和长度。
`--shared2 SIZE` 再附加第二个共享 bank，`oisc_shared_base_n(0|1)` 和
`oisc_shared_size_n(0|1)` 通过只读目录 bank 同时取得基址与长度。
`stream_shared.c` 让 writer 写两个 32 位字，经 mailbox barrier 后由 reader
验证，而两边的代码、栈和本地数据仍保持私有。
`stream_shared_sequence.c` 进一步连续四轮传递 `0`、`-1`、`INT_MAX`、
`INT_MIN` 位模式，每轮都用双向 mailbox handshake 隔开共享写和共享读。
`tests/fuzz_shared.py` 随机生成共享数组长度和值，编译真实 TCC 程序并
逐轮按 barrier 收发；`make fuzz` 默认跑 12 个 seed。
`stream_shared_bytes.c` 通过同一个 shared pointer 写字符串和 16 位数组，
覆盖 `unsigned char`、`unsigned short` 的窄读写 helper。
`stream_shared_ring.c` 用容量 4 的 ready 队列和容量 8 的 ack 队列传递
8 个 ring 项；producer 收齐全部 ack 后才返回 42，测试同时验证循环、
shared 索引和 channel 背压。
`tests/fuzz_ring.py` 随机化 item 数、ready 容量和 ack 容量，编译同一份
TCC 程序并检查双方推进与队列高水位；ack 容量下界取 item 数，避免把合法
的死锁协议误当成成功路径。

`sqvm wrap-streamed` 可以把 TinyCC 生成的 flat 映像放进 model 3 的 bank 0，
用于逐步验证现有 C ABI、栈和自修改代码能否原样运行在统一字节 bank 中。
`--streams N --context BASE` 会为每个 stream 复制完整本地 bank；非默认的
`make streamed-tcc-test` 让两个递归 Fibonacci TCC 程序共享逻辑代码地址，
分别维护自修改操作数和栈，并共同返回 55。

现有 banked 模型为什么还不是可直接承载 TinyCC 的多流目标、如何以新 model
逐步加入统一字节 bank，以及三条按风险排序的实验，见
[docs/multi-stream.md](docs/multi-stream.md)。
当前能力边界、值得继续的共享数据/调度/ABI 方向，以及为何暂缓 QEMU，
见 [docs/roadmap.md](docs/roadmap.md)。
flat 映像还可在 QEMU RISC-V `virt` 上通过独立 freestanding 解释器运行：
`make qemu-flat-smoke` 覆盖 return42、非对齐访问、qsort、UART 输入输出和
`argc/argv`，以及完整 runtime `printf` 输出。
这是交叉执行后端，不是 QEMU TCG OISC target；细节见
[docs/qemu.md](docs/qemu.md)。

## TinyCC 后端设计

### 值栈与机器寄存器

TCC 的 `SValue` 值栈仍是编译期唯一的值栈。后端只把 TCC 分配的虚拟整数寄存器
映射为固定内存单元：

```text
virtual register r -> REG_BASE + 4*r
```

后端没有另造表达式 IR。`load()`、`store()`、`gen_opi()`、`gfunc_call()`、
`gfunc_prolog()` 和 `gfunc_epilog()` 直接遵循 TCC 的调用契约。

主要映射如下：

| `SValue` 状态 | SUBLEQ 后端行为 |
| --- | --- |
| `VT_CONST` | 立即数或符号地址 |
| `VT_LOCAL|VT_LVAL` | 当前 `FP` 帧中的间接字 |
| `VT_LLOCAL` | 先取指针，再走间接读写 |
| 寄存器 + `VT_LVAL` | 自修改指令实现 `*p` |
| `VT_CMP` | 固定比较结果单元驱动条件跳转 |
| `VT_JMP/VT_JMPI` | 复用 TCC 的跳转链 |

### 函数 ABI

- 参数先放入固定 `ARG0..ARGn` 单元
- 被调函数在 prologue 中从运行时栈分配新的 `FP` 帧，并复制参数
- 返回值放在 `REG0`
- `RET_SLOT` 保存当前调用点
- 新帧保存调用者的 `FP` 和返回地址，返回时恢复

`SP` 从 `0x00f00000` 向下增长。epilog 根据实际 `loc` 和参数数量回填帧大小，
`FP` 指向帧中点，局部变量通过 `FP + TCC loc` 计算地址，再走现有的自修改间接
读写。递归和函数指针调用共用同一套 ABI。

### Freestanding 运行时

`make` 会生成 `build/tcc/subleq/oisc.o`。除非使用 `-nostdlib`，只有程序实际
引用 runtime 符号时 `subleq-tcc` 才自动链接该对象。当前提供：

- `puts`、`putint`
- 基础 `printf`：`%d/%i/%u/%x/%c/%s/%%`
- `oisc_strlen`、`oisc_strcmp`、`oisc_strcpy`
- 标准命名 `strlen/strcmp/strcpy/strncpy/strcat/strchr/strrchr/memcmp`
- `atoi`
- `oisc_memcpy`、`oisc_memset`
- `malloc`、`calloc`、`free`（4 MiB bump heap）
- 带函数指针比较器的 `qsort`

这些函数由 SUBLEQ 后端自己编译，不依赖宿主 libc。

二元算术 helper 使用 `int helper(int left, int right)` 形式：参数由标准
SUBLEQ 调用路径放到 `ARG0/ARG1`，结果从 `REG0` 返回。若用户代码已经定义
`__sq_mul`、`__sq_udiv`、`__sq_shl` 等符号，后端会跳过自动 helper 生成，
因此可以在 C 中替换或实验自己的实现。当前稳定测试只覆盖 `__sq_mul` 覆盖。
比较和窄内存 helper 使用内部结果通道，同名覆盖会在输出阶段报错。

### 指针与自修改代码

经典 SUBLEQ 没有间接寻址。当前后端在调用点生成一小段自修改代码：

1. 把指针值复制到某个 `subleq` 操作数词中
2. 执行该指令，相当于访问 `*p`
3. 对读操作再取反恢复原值

这保持了单指令语义，同时让局部数组、全局数组、函数参数指针和函数指针可用。

## 当前 C 子集

已经验证：

- `int`、指针、函数返回
- `char`、`unsigned char`、`short`、`unsigned short`、`_Bool`
- 基本位域读写
- 结构体按值返回
- 结构体按值传参与混合标量参数
- 全局变量、局部变量、数组
- `if`、`while`、`for`
- `do/while`、`switch`、`goto`、逻辑短路
- `+`、`-`
- `*`、`/`、`%`
- 运行时有符号乘法和 C 截断除法/余数
- `&`、`|`、`^` 和由 `^ -1` 实现的按位取反
- `<<`、逻辑 `>>` 和算术 `>>`
- 有符号和无符号比较，包括 `INT_MIN`、零和高位无符号边界
- 普通函数调用、嵌套调用、函数指针调用
- `main(argc, argv)` 命令行参数
- 静态局部变量和静态全局状态
- 直接递归、双递归和跨递归保留局部变量
- 多 `.c` 文件在同一次 TCC 调用中编译和链接
- 独立 `-c` 对象文件之间的函数、分支和内部常量重定位
- 自动链接由 SUBLEQ 自身编译的 freestanding 运行时
- 按需生成算术、位运算和窄内存 helper
- `putchar`、`getchar`、`exit`

## 已知边界

这是探索型后端，不是完整 C ABI：

- 不支持浮点、`long long`、VLA；变参函数目前使用固定的自定义快照 ABI，
  不是宿主平台通用的 C ABI。
- 单函数帧上限为 4096 字节，栈向下增长到 `0x00d00000` 后停机。
- 复杂聚合初始化、跨字大位域和非 32 位原子操作尚未完整验证。
- 除法使用固定 32 步 restoring division；除数为 1/2 时有快速路径。
  `INT_MIN / -1` 等溢出仍属于未定义行为。
- 当前阶段明确不实现 QEMU 自定义前端。选择理由和重启条件见
  [docs/qemu.md](docs/qemu.md)；现阶段 `sqvm` 更适合验证自修改代码、
  比较标志和 bank 跳转。

对 `VT_CMP`、比较跳转、除法边界、helper override 和固定 ABI 槽的聚焦审查见
[docs/tcc-subleq-review.md](docs/tcc-subleq-review.md)。

## 测试

`tests/run.sh` 覆盖：

- 返回值和循环
- 多层函数调用
- 函数指针
- 递归和双递归
- 全局/局部数组与指针读写
- 纯 SUBLEQ 的乘除法辅助例程
- 32 位按位与、或、异或及符号位行为
- 无符号高位比较
- 负数乘法、除法和取模
- 左移、逻辑右移和负数算术右移
- 字节/半字大小端布局、非对齐读写、符号扩展、重叠别名和 `_Bool` 规范化
- 字符输出
- 标准输入回显
- 多 C 源文件
- 单对象、跨两个对象以及三对象的数据/函数指针重定位与链接顺序
- freestanding 运行时自动链接与字符串/数字输出
- 自定义 variadic ABI 和基础 `printf`
- 运行时堆分配和动态数组访问
- 堆数组冒泡排序集成程序
- 回调式 `qsort` 集成程序
- `main(argc, argv)` 字符串和指针数组
- 从 `argv` 解析整数
- switch、do/while、goto 与逻辑短路
- flat 汇编程序
- banked 多代码流、多数据流程序
- banked 反汇编输出
- 可配置模拟器步数上限和窄类型多实参/窄返回值 ABI
- 由 SUBLEQ C 后端编译并运行的 790 行 Forth 解释器
- 52 个 TinyCC 上游 `tests2` 逐字输出兼容用例

## 后续方向

1. 完善可变参数 ABI，并加入寄存器/参数区的栈回溯信息。
2. 完成复杂聚合初始化和更完整的调用 ABI。
3. 把比较和算术辅助例程做成可链接的 SUBLEQ 标准库。
4. 在机器语义稳定后，再决定 QEMU 前端是否值得实现。

## 参考资料

- TinyCC: https://github.com/TinyCC/tinycc
- David Roberts 的 SUBLEQ CPU 与解释器:
  https://github.com/davidar/subleq
- Oleg Mazonka 的 Higher Subleq:
  https://github.com/8l/hsq
- Tom Hebb 的 C 到 FlipJump 编译器，作为 C 到 OISC 的工程参考:
  https://github.com/tomhea/c2fj

TinyCC 原源码及许可证保留在 `vendor/tinycc/`。新增的 SUBLEQ 目标代码从
`subleq-gen.c`、`subleq-link.c` 开始阅读。

## 许可证

本项目原创代码使用 MIT 许可证，见 [LICENSE](LICENSE)。
`vendor/tinycc/` 中的 TinyCC 源码及其 SUBLEQ 目标修改继续遵循上游
LGPL-2.1，详见 [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md) 和
`vendor/tinycc/COPYING`。
