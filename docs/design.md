# SUBLEQ/TCC Design Notes

## 为什么先做模拟器

QEMU 前端需要先冻结一套机器语义，否则就会在编译器、加载器、I/O 和 QEMU
设备模型之间同时调试。当前阶段先用 `sqvm` 固化以下契约：

- flat 内存如何寻址
- 非对齐 32 位词如何读写
- I/O 端口如何表现
- banked 地址如何分割代码流和数据流
- 自修改代码是否被允许

机器契约稳定后，模拟器执行循环可以逐条映射到 TCG 前端。

## TCC 接入点

新增目标在以下位置接入：

- `tcc.h`: 目标宏、后端声明和 `TARGET_DEFS_ONLY` 包含
- `libtcc.c`: 单文件构建时包含 `subleq-gen.c` 与 `subleq-link.c`
- `tccelf.c`: 可执行文件输出改为 `tcc_output_subleq()`
- `configure`: 增加 `--cpu=subleq`
- `Makefile`: 增加 `DEF-subleq` 与 `subleq_FILES`

TinyCC 的 `SValue`、`vstack`、`loc`、`gv()`、`save_regs()` 和跳转链没有复制。
后端直接实现这些接口：

```text
load, store
gen_opi, gen_opf
gjmp, gjmp_addr, gjmp_cond, gjmp_append, gsym_addr
gfunc_call, gfunc_prolog, gfunc_epilog
```

## 寄存器分配映射

TCC 分配虚拟整数寄存器。每个虚拟寄存器在这里就是一个固定内存单元。因此
`load(r, sv)` 不是“加载到宿主寄存器”，而是“生成复制或间接读取到第 r 个内存
单元”。

这使所有 TCC spill 逻辑保持不变：

```text
SValue.r = n          runtime REGn
save_reg(n)           把 REGn 写入临时局部变量
restore via load()    从临时局部变量复制回 REGn
```

## 比较

SUBLEQ 的分支只检查减法结果是否小于等于零。为了复用 TCC 的 `VT_CMP` 机制：

1. `gen_opi()` 根据 `== != < <= > >=` 生成控制流
2. 结果被规范化为 `CMP_VALUE` 中的 `0` 或 `1`
3. `gjmp_cond()` 根据 TCC 请求的条件及其反转关系生成分支

比较操作不依赖宿主 CPU 标志位。

有序比较的 helper 直接抽取两个操作数的 bit 31，而不是通过 `0 - x` 判断符号。
这样可以区分 `INT_MIN` 与普通非负数，也避免有符号差值溢出。两个符号位相同时，
原始 32 位差不会溢出，可以继续使用 SUBLEQ 的减法分支；符号位不同时，有符号
比较直接由左操作数符号决定，无符号比较则使用相反的符号测试。

`== !=` 首先比较两个符号位。符号不同时不相等；符号相同时再比较两个原始值，
因此 `INT_MIN == 0` 不会因回绕减法被误判。所有比较 helper 都保存并恢复
虚拟寄存器，并把结果规范化为 `CMP_VALUE` 中的 `0` 或 `1`。

后端内部的 `sq_emit_eq()` 也不直接使用双向 `<= 0` 判定，因为差值恰好为
`0x80000000` 时两个方向都会落入“小于等于零”。实现先用
`difference <= 0` 与 `difference + 1 > 0` 两步共同确认差值为严格零，
避免高位无符号零除数检查把非零值当成零。

`VT_CMP` 被整数化时不能只复制 `CMP_VALUE`，因为 TCC 可能通过翻转 `cmp_op`
表示逻辑取反。后端在 `SValue.cmp_r` 中保留产生该值的比较算子；`load(VT_CMP)`
遇到其逻辑补集时物化为 `1 - CMP_VALUE`。`comparison_materialize.c` 和上游
`88_codeopt.c` 覆盖 `!!x`、比较取反和函数实参中的布尔化。

bit 31 的提取本身也必须避免 `0 - x`。实现使用三个模运算分支：

```text
x + 1 <= 0   排除普通正数和零，但会同时选中 INT_MAX
x - 1 <= 0   排除零，并区分普通负数与 INT_MIN
2*x + 1 <= 0 在 INT_MIN / INT_MAX 的歧义路径上作最后区分
```

这一符号提取被有符号比较、动态位运算和算术右移共同使用。比较 helper 通过
`CMP_VALUE` 返回结果并完整保留 `REG0..REG7`，因此调用点不需要 `save_regs()`；
二元算术 helper 仍必须保存活值，因为其结果会复用 `REG0`。

## 自修改间接读

设指针地址在 `ADDR`，目标虚拟寄存器为 `D`：

```text
zero D
T0 = -ADDR
patch A operand of LOAD = ADDR
LOAD: subleq PATCHED, D
negate D
```

`LOAD` 执行后 `D = -mem[ADDR]`，再通过临时单元恢复为 `mem[ADDR]`。

## 自修改间接写

目标地址需要出现在两条指令中：

```text
CLEAR: subleq PATCHED_A, PATCHED_B
       ; target = 0

ADD:   subleq -src, PATCHED_B2
       ; target += src
```

三个操作数词都由运行时地址填充。这样只需要一个通用 SUBLEQ 指令，就能实现
普通 C 指针写。

## 位运算

按位与、或、异或使用 32 步常量幂算法，而不是逐值减法或宿主辅助指令。

后端在数据段生成：

```text
POW[i] = 1 << i
```

helper 先单独处理 bit 31 的符号位，再对 bit 30 到 0：

1. 比较当前值是否大于等于 `POW[i]`
2. 若是，设置对应操作数位并减去 `POW[i]`
3. 根据操作类型计算结果位
4. 若结果位为 1，把 `POW[i]` 加回结果

每个位运算因此具有固定 O(32) 的指令级复杂度，不随输入数值大小退化。

所有 helper 都按引用生成。最终输出前检查符号表，只有仍为 `SHN_UNDEF` 的 helper
才会展开到 text。最小 `return 42` 程序因此从约 570 KB 降到约 2 KB。

## 窄内存

`char`、`unsigned char`、`short`、`unsigned short` 和 `_Bool` 使用独立 helper：

1. 从地址读取完整 32 位小端词
2. 按 8 位或 16 位掩码截断
3. 有符号类型在 `value >= sign_bit` 时减去 `2^bits` 做符号扩展
4. 写回时保留目标词中未覆盖的字节

因此非对齐字节和半字访问、重叠别名以及中间两个字节的写入都定义一致。
`_Bool` 写入按字节保存规范化后的 `0` 或 `1`。helper 保存并恢复虚拟寄存器，
通过独立返回临时单元把加载值交回 TCC 的 `load()`。

## 有符号乘除法

运行时 `* / %` helper 先提取两个操作数符号并转换为正幅值。乘法仍使用重复
加法；除法和取模使用 32 步 restoring division，通过 carry + low word 比较
33 位余数。最后按 C 规则恢复结果符号：

- 无符号除法按 bit 31 分开比较，不会把 `0x80000000` 以上的非零除数
  误判为非法或负数
- 商的符号是操作数符号异或
- 余数符号跟随被除数
- 除数幅值为 1 时直接返回被除数，幅值为 2 时用右移和差值求商余，
  避免 `INT_MIN / 1`、`INT_MIN / 2` 退化为十亿级重复减法
- 一般除法的成本固定为 32 轮，不再随商的大小增长
- 长除法核心只生成一份私有 `__sq_internal_udivmod_v1`，四个公开除法 helper
  共享它，商余通过保留槽返回
- 32 轮中的无符号比较调用私有 `__sq_internal_uge_v1`，避免把完整比较体
  内联 32 次造成镜像膨胀
- 除法内部使用的右移符号是 `__sq_internal_shr_v1`，不与可覆盖的公开
  `__sq_shr` 混用

当前实现不保证 `INT_MIN / -1` 等溢出未定义行为。

## 移位

左移通过重复执行 `x = x + x` 完成，次数来自右操作数。

右移一次使用同样的常量幂拆解：bit 31 单独按符号处理，bit 30 到 1 分别落入
bit 29 到 0。逻辑右移只复制旧 bit 31 到 bit 30；算术右移还把旧 bit 31 复制
到新 bit 31。外层循环重复一次右移，直到计数为零。

当前对计数小于等于零直接返回原值。C 标准中越界计数属于未定义行为，因此后端
没有额外模拟宿主 CPU 的计数掩码。

## 窄内存访问

`char`、`short` 和 `_Bool` 通过独立 helper 访问。helper 在入口保存全部虚拟寄存器，
在出口恢复，因此普通 `load/store` 调用不会破坏 TCC 值栈。

字节写的过程是：

```text
raw = mem32[address]
high = raw & 0xffffff00
low = value & 0x000000ff
mem32[address] = high | low
```

半字写使用 `0xffff0000` 和 `0x0000ffff`。读操作先掩码，再根据 `0x80` 或
`0x8000` 做符号扩展。这个实现直接符合当前字节寻址、允许非对齐 32 位词访问的
内存模型，`char *p` 修改 `int` 的单个字节也能得到预期结果。

## 运行时栈

当前使用真实运行时栈：

```text
SP = 0x00f00000
frame_size = align(max(-loc, param_end) + reserved, 16) * 2
new_SP = old_SP - frame_size
FP = new_SP + frame_size / 2
```

新帧保存：

```text
FP + 0    调用者 FP
FP + 4    返回地址
FP + 8    第一个参数
FP + 12   第二个参数
...
```

`VT_LOCAL` 和 `VT_LLOCAL` 不再使用编译期绝对帧地址。后端先生成
`address = FP + loc`，再通过自修改间接读写访问该地址。这使递归和函数指针
调用使用完全相同的 ABI。

栈从 `0x00f00000` 向下增长，当前下限是 `0x00d00000`。prologue 在分配前检查
新 `SP`，越界时直接跳转停机。函数帧有效偏移限制在 `[-2048, 2048)`，单帧
上限是 4096 字节。

限制：

- 4096 字节单帧上限会限制过大的局部变量集合
- 尚无栈保护区或回溯信息
- 变参使用固定的自定义快照区，不是宿主平台的通用 `va_list` 布局

当前已经使用 prologue patching：函数体生成结束后，epilog 把实际帧大小和半帧
偏移写回 prologue 引用的数据常量。

结构体按值返回使用 TCC 的隐藏首参数 ABI。prologue 把该指针保存到帧内槽并设置
`func_vc`；`return` 通过 runtime `memmove` 复制结构体值。

结构体按值参数在 caller 侧传地址。只要函数含有结构体参数，callee 就先把全部
固定参数槽快照到 `SQ_INCOMING_BASE`，再用 `memmove` 复制到帧内参数区；即使
结构体只有 1–4 字节也走同一路径，避免临时区覆盖后续实参。

## 对象文件重定位

当前可执行输出使用自定义映像，符号重定位类型只有：

```text
R_SUBLEQ_32
R_SUBLEQ_JUMP_SLOT
```

对象内的内部代码地址通过一个 local text-base symbol 重定位。`sq_code()` 在
生成 `.o` 时把地址写成相对 text section 的 addend；直接可执行文件由于 text
基址为 0，仍使用紧凑的立即数。

每个对象都有自己的 local `__sq_one`、`2^i`、掩码和 stack-top 常量，避免多个
对象重复定义全局内部符号。分支链区分两种语义：

- `sq_jmp_chain()`: 参数是待回填链
- `sq_jmp_code()`: 参数已经是固定代码目标

所有 `gsym_addr()` 回填、调用返回地址、自修改操作数地址和顺序执行 C 操作数
都会进入统一代码重定位。当前测试把 main、数据定义和指针使用者分别编译成三个
`.o`，覆盖跨对象数组和标量、`&values[1]` 的非零 addend、函数指针初始化以及
两种链接顺序。

全局函数指针变量是 LVAL：加载时必须读取其存储单元中的目标函数地址，而不是把
变量自身地址当成函数入口。数组 LVAL 仍取元素地址，两者不能共用同一条快捷路径。

### Helper ABI

最终输出阶段按引用生成 `__sq_*` helper。二元 helper 的逻辑签名为：

```c
int helper(int left, int right);
```

caller 把两个参数写入 `ARG_BASE` 和 `ARG_BASE + 4`，通过统一动态返回路径调用，
从 `REG0` 读取结果。`sq_helper_needed()` 只在该符号仍为 `SHN_UNDEF` 时生成实现。
因此用户可以在 C 中定义同名函数覆盖二元算术 helper；
`tests/cases/helper_override.c` 用自定义 `__sq_mul` 验证参数、返回值和跳过
生成三条契约。比较和窄内存 helper 使用内部结果/保存通道，不在公开覆盖契约内；
直接声明并调用这些内部 helper 会在 `gfunc_call()` 阶段报
`internal calling convention`，避免把未定义返回通道当成普通 C ABI。
最终输出会拒绝这些同名定义。

## Freestanding Runtime

`runtime/oisc.c` 使用本目标的 C 子集实现字符串与内存函数。构建顺序是：

1. 构建 `subleq-tcc`
2. 用 `subleq-tcc -nostdlib -c` 编译 `runtime/oisc.c`
3. 安装为 `$(tcc_lib_path)/subleq/oisc.o`

最终链接时，如果没有指定 `-nostdlib` 且存在 runtime 未定义符号，则加载该对象。
运行时中的循环、指针、窄内存访问和函数调用与普通用户代码走完全相同后端。
堆从 `0x00400000` 开始，上限为 `0x00800000`，当前采用只前进的 bump allocator。

输出阶段会直接扫描 `s1->symtab` 中的未定义符号。只有程序引用 runtime 提供的
函数时才加载 `oisc.o`；纯计算程序仍可只携带自己生成的代码和按需 helper。

仓库还提供最小 `stdio.h`、`string.h`、`stdlib.h`、`assert.h`，避免目标程序误用
宿主 SDK 头文件和宿主 ABI。当前测试直接编译并逐字比对 52 个 TinyCC 上游
`tests2` 用例。

## 命令行 ABI

模拟器启动 flat 映像前，在 `0x00b00000` 构造 `argv` 指针数组和参数字符串，并把：

```text
0x00800000 = argc
0x00800004 = argv
```

`_start` 直接调用 `main`，因此 TCC prologue 会从固定 ABI 槽复制 `argc/argv`。
程序名也会作为 `argv[0]` 提供。

## Variadic ABI

caller 在调用前把实参数量写到 `0x00810010`。variadic function 的 prologue 在
固定参数复制完成后，把所有 `ARG` 槽快照到 `0x00a00000`，避免后续嵌套调用覆盖。
运行时通过 `__oisc_arg(index)` helper 读取快照。

这不是标准 `va_list` 实现，但足以让由 SUBLEQ 自己编译的 `printf` 支持：

```text
%d %i %u %x %c %s %%
```

目前不支持 width、precision、浮点和超过固定快照容量的参数集合。

## 多流模型

flat 模型是学术上最常见的单内存空间。banked 模型是额外的工程实验：

- 多个代码 bank 提供多指令流
- 多个数据 bank 提供多数据流
- 地址高 8 位选 bank，低 24 位选 32 位词

它不以标准 C 为目标，而是用于测试：

- 跨指令流分支
- 同一算术指令读取两个不同数据 bank 的操作数
- 代码 bank 最后一个完整指令和数据 bank 最后一个词
- 非法 pc、数据操作数和 I/O 源目标的边界失败
- 确定性多 PC round-robin、mailbox 和权限检查

legacy `SQ_MODEL_BANKED` 只描述 code/data bank 数量、大小和内容；
`SQ_MODEL_BANKED_MP` 使用独立 model 编号和 trailer 增加逐 bank 权限与调度元数据。
`SQ_MODEL_STREAMED` 则把每个 bank 改成统一字节空间：取指、读写和自修改都走
同一套 `(bank << 24) | byte_offset` 地址。

### Banked 多 PC

多 PC 映像沿用 legacy payload 前缀，尾部追加：

```text
extension_bytes
flags = 0
core_count
core_entry[core_count]
code_permissions[code_count]
data_permissions[data_count]
```

汇编器语法是 `.stream LABEL` 和 `.perm data BANK ro|rw`。所有 core 共享代码和
数据 bank，但拥有独立 `pc`、mailbox 等待状态，并按 core 编号严格 round-robin，
每轮每个 runnable core 只退休一条 SUBLEQ。

通信只提供单槽 mailbox：

```text
a = 0xff000000 | sender_core    receive from sender
b = 0xff000000 | target_core    send value at a to target
```

槽满时发送者等待，槽空时接收者等待；全部 core halt 正常退出，仍有 core 等待但
没有可执行进展时报告 deadlock。`c = -1` 与其他 SUBLEQ 分支完全相同，只有减法
结果小于等于零时才 halt 当前 core；`b = -2` 退出整机。
数据 bank 权限按 `R/W` 检查，code bank 权限按 `X` 检查；model 1 行为不变。
加载测试还覆盖截断 bank、core_count=0、非法入口、非法 code 权限和 trailer
尾随字节，run 与 disasm 使用相同的边界检查。

### Streamed 多流原型

model 3 的 payload 顺序为 bank 数量、stream 数量、逐 bank 字节大小、入口 PC、
逐 bank `R/W/X` 权限和按 4 字节填充的 bank 内容。当前最多支持 64 个静态
stream。地址的高 8 位选择 bank，低 24 位是字节偏移；一个 32 位词允许非对齐
访问，代码和数据共享同一个可写空间。
bank 254 保留为 local-window 标记，不存在的 254 物理 bank 不能声明；物理
bank 0–253 才是可装入 bank。stream PC 必须 4 字节对齐，disassembler 也按
4 字节网格反汇编，因此 PC=4/8 等合法入口不会被漏掉。

`tests/samples/streamed_basic.sq` 从 bank 0 执行，在 bank 1 的两个非对齐地址
读写并返回 42。`tests/samples/streamed_selfmod.sq` 在执行中改写下一条指令的
`b` 操作数，再读取结果并返回 42。两项都固定检查 retired steps，防止加载器
或调度语义悄然变化。

model 3 的多个 stream 按编号严格 round-robin，每个 runnable stream 每轮执行
一条 SUBLEQ。`a` 或 `b` 为 `0xff000000 | stream_id` 时使用单槽 mailbox；
发送方在槽满时等待，接收方在槽空时等待，成功投递和唤醒各计一步。
`c=0xffffffff` 只停止当前 stream，`b=0xfffffffe` 退出整机。所有剩余 stream
都在等待且一整轮没有进展时报告确定性 deadlock。

`--stats` 除总 retired steps 和每 stream 步数外，还输出 `send-waits`、
`recv-waits`、`wakeups` 以及全局 `ipc-queue-high-water`；`--trace` 会标记
send/recv wait、wake 和 halt 事件，并在 IPC 事件中记录 channel。
mailbox/FIFO 调度问题因此可以直接从确定性 trace 或统计行定位，而不是只看
总步数。
deadlock 错误会列出每个等待 stream 的发送/接收方向、peer、channel 和 PC；
`fuzz_scheduler.py` 会对这些字段做结构化比较。

streamed 热路径会缓存 `SQVM_TRACE_WRITES` 的进程级开关，避免每次写回调用
`getenv`；read/write helper 在地址解析后复用已解析的权限和范围检查。
对无 context/local 映射的单 stream 算术还增加了直接内存快路径，在保留范围
和权限检查的前提下绕过通用 helper。同一 Forth smoke 映像从约 2.10 秒降到
0.14 秒，streamed C4 smoke 从约 8 分钟降到 34 秒，SUBLEQ step 数不变。
`--context 0` 的 bank-0 数据访问也增加了等价 local-bank 快路径。C4
context0 smoke 从约 61.7 秒降到 40.3 秒，step 数仍完全一致。
保留数据端口 `a=0xfffffff0` 把当前 stream 编号写入 `b`，用于共享代码内的
角色分派；`streamed_mp_id.sq` 中 worker 读到 1、加 41 后发送 42。
TinyCC 后端在引用 `oisc_stream_id()` 时生成一个最小 helper，通过该端口返回
当前 stream id。`stream_id_roles.c` 的两个 context 副本分别输出 `0` 和 `1`，
并让 id=1 的流先返回 42。
`oisc_send(value,target)` / `oisc_recv(source)` 也在输出阶段生成 helper。
它们把 `0xff000000 | stream_id` 写入发送指令的 `b` 或接收指令的 `a`，
再执行真实 mailbox 操作；发送成功返回原值，接收成功返回收到的值。
多 stream TCC 程序必须使用 `--context 0` 的整映像复制模式，否则共享代码
里的自修改 channel 操作数会被不同 stream 互相覆盖。
`oisc_halt()` 生成 `c=0xffffffff` 的零减法，只停止调用它的 stream。
`stream_mailbox.c` 的发送方投递后立即 halt，最终退出码只能来自接收方
实际收到的 `42`，避免发送 helper 的返回值掩盖消息丢失。
helper 在计算 channel 地址前检查端口是否落在无符号 `0..63`。检查使用
`port+1 <= 0` 和 `64-port <= 0` 两组 SUBLEQ 分支，覆盖负数、`INT_MAX`
及高位回绕值；非法端口被改写为 `0xff000100`，由 model 3 报
`invalid stream control address`。
同一对流现在有 4 个逻辑通道。地址低 8 位解释为
`(channel << 6) | stream`，因此 `0xff000000..0xff0000ff` 全部属于 streamed
mailbox 控制区；model 2 仍只识别 channel 0 的旧范围。C ABI 对应
`oisc_send_channel(value,target,channel)` 和
`oisc_recv_channel(source,channel)`。
`.queue SOURCE TARGET CAPACITY [CHANNEL]` 为 channel 0..3 分别配置 FIFO，
省略 channel 时仍为 0。
非法 channel `4` 或负数会被改写为
`0xff000100` 并报统一控制地址错误。
`fuzz_mailbox.py` 用随机消息和容量驱动 producer/consumer 双流程序，直接
比较 stdout 字节序列、退出码和两边 retired steps，补上调度与 FIFO 的随机
差分覆盖。
`stream_mailbox.c` 让 stream 1 发送 42、stream 0 接收并返回 42。helper 常量
使用静态 local-data symbol，而不是在输出阶段重新创建 token 常量，避免
preprocessor 已销毁 token string 后出现 use-after-free。
helper 的补丁路径、成功返回和 channel 指令按这个顺序分开布局：补丁后跳到
最后的 channel 指令，channel 成功退休后再跳到返回块。这样空槽/满槽唤醒
不会重新执行补丁块。`stream_mailbox_sequence.c` 用双向四轮交换覆盖重复
调用、`0`、负值和最终同步；`stream_mailbox_bad_target.c` 验证越界 target
不会被低位截断成另一个 stream。
`sqvm wrap-streamed --queue SOURCE:TARGET:CAPACITY[:CHANNEL]` 会在包装后的
映像中写入同一套 queue trailer。新的 channel 队列项使用 16 字节编码和
扩展 flag；旧的 12 字节项仍可加载。`stream_mailbox_fifo.c` 与
`stream_mailbox_fifo_channel.c` 分别验证 channel 0 和 channel 3。
`stream_mailbox_three.c` 把同一 ABI 扩到三个 stream 的 `0->1->2->0`
环，验证不同有向流对不会共用消息槽。
`wrap-streamed --shared SIZE` 在 local banks 后附加一个大小独立的共享
数据 bank，扩展 trailer 记录 shared bank 编号。VM 保留端口
`0xffffffd0`/`0xffffffd1` 返回 `SQ_ADDR(shared_bank,0)` 和字节长度；
TinyCC helper 暴露 `oisc_shared_base()` 与 `oisc_shared_size()`。
`stream_shared.c` 的 writer 写两个 32 位字后发送 barrier 令牌，reader
收到令牌后读取共享数组并返回 42。共享 bank 是普通地址空间的一部分，
因此 TCC 的现有指针、非对齐字访问和间接读写路径都可直接使用。
`stream_shared_sequence.c` 连续四轮复用共享槽，覆盖 `0`、全 1、
`INT_MAX` 和 `INT_MIN` 位模式；每轮 reader 验证值后才发送 ack，writer
收到 ack 后才覆盖下一轮数据。
`stream_shared_bytes.c` 验证 shared bank 上的字节串和 `unsigned short`
数组；这些访问经过 TCC 的 `__sq_st8/__sq_st16` 和窄加载 helper，而不是
只走 32 位字路径。
`stream_shared_ring.c` 在 shared bank 中维护 8 个槽位，producer 通过
channel 0 容量 4 的 ready FIFO 发送 token，consumer 验证槽位后通过
channel 1 容量 8 的 ack FIFO 回复。producer 收齐全部 ack 后才退出 42，
consumer 只 halt 自己；该用例覆盖 C 循环、shared 索引和真实背压。

`streamed_mp_mailbox.sq` 让 bank 0 的 main 先等待，bank 1 的 worker 发送 42
后停机，main 被唤醒并退出 42，固定为 4 步。`streamed_mp_backpressure.sq`
让 worker 在 main 消费第一个值前尝试第二次发送，验证槽满阻塞和确定性唤醒，
共 8 步。`streamed_mp_deadlock.sq` 让两个 stream 互相等待并验证统一错误文本。
`streamed_mp_selfmod.sq` 让 bank 1 的 worker 修改 bank 0 中 main 后续读取的
退出值，再通过 mailbox 通知 main；main 最终退出 42，固定为 5 步。这条用例把
共享内存可见性和单槽 mailbox 的同步顺序放在同一个测试里。
`streamed_mp_three.sq` 用三个独立代码 bank 组成 producer/transform/consumer
流水线，验证编号轮转和连续 mailbox 传递，固定为 8 步。

model 3 的 mailbox 默认容量为 1。`.queue SOURCE TARGET CAPACITY` 会在可选
payload trailer 中为该有向通道声明固定容量 FIFO；发送保持严格入队顺序，
队列满时发送者等待，队列空时接收者等待。`streamed_mp_fifo.sq` 用容量 2
让 producer 在 consumer 首次接收前连续入队两次，再以 10 步完成三值传递。

bank 254 保留为 stream-local 数据窗口，`.local STREAM BANK` 为每个 stream
声明实际 bank。数据读写遇到 `254:offset` 时按当前 stream 重映射；取指仍使用
物理 PC。`streamed_mp_local.sq` 中两个 stream 访问相同 `254:0`，但分别落到
bank 1 和 bank 2，从而保持私有变量互不覆盖。该窗口是后续 per-stream TCC
寄存器、栈和比较状态的放置点。

`.context BASE` 在 local mapping 存在时继续把 bank 0 中 `offset >= BASE`
的数据地址按 stream 重映射到 local bank，保持原 offset。代码取指不经过该
窗口，因此多个 stream 可以共享同一物理代码段，同时使用各自的数据区。
`streamed_mp_context.sq` 用绝对地址 `0:4096` 验证两个 stream 的私有数据；
这对应未来把 TCC 的 ABI、临时槽、栈和堆统一放到 context 区。
当前 context 窗口只重映射数据访问，不重映射取指；因此 `BASE` 必须高于仍需要
物理自修改的代码操作数区。若 TCC 的间接读写补丁也要落在本地 bank，需要下一
阶段把代码副本和 PC 一并 bank-qualified。

`sqvm wrap-streamed INPUT -o OUTPUT` 可以把现有 flat 映像嵌入 model 3 的
bank 0，保持入口地址和字节偏移不变。默认测试将 TinyCC 的 `return42` 映像
包装后执行，退出码和 160 步都与 flat 版本一致。这是后续 bank-aware TCC
ABI 之前的单 stream 兼容检查。手工压力验证中，`qsort` 在 flat/streamed
下都退出 141 且执行 1,146,230 步；Forth smoke 在两种模型下都通过并执行
28,320,389 步。
包装后的程序继续接收 `argc/argv`；bank-qualified 表达式超出 24 位 offset
或改变 bank 会令汇编失败，表达式算术溢出也由无 UB 的检查拒绝。

`wrap-streamed --streams N --context BASE` 为每个 stream 复制完整
`memory_size` bank，并在 trailer 中写入 local/context 映射。使用
`--context 0` 时，取指和所有数据访问都按 stream 重映射，因此代码自修改、
调用目标、栈、堆和静态数据全部落在各自副本中。非默认目标
`make streamed-tcc-test` 并发运行两个递归 `fib(10)` 程序：两个 stream 的
retired steps 分别为 86,321/86,320，最终共同退出 55。
同一目标还并发运行两个 `argv_sum` 和两个带静态全局状态的程序，分别返回
42/30，确认 local bank 也隔离 `.data/.bss` 与命令行 ABI。
两个 `qsort` 并发运行同样通过，分别执行约 1,146,230 步并返回 141，覆盖堆、
运行时和自修改间接访问的多流隔离。
包装器要求 flat entry 四字节对齐，否则拒绝生成后续必然无效的 model 3 映像。
context 模式下 `argc/argv` 会写入每个 local bank；压力目标同时验证两个
`argv_sum` 流都能读取 `20 22` 并返回 42。

汇编器 `.perm BANK ACCESS` 接受 `r/w/x` 的子集和 `ro` 简写。入口检查要求
对应 bank 有 `X`；普通 SUBLEQ 对 `a` 要求 `R`，对 `b` 要求 `R/W`。
`streamed_permissions.sq` 验证只读数据 bank，`streamed_write_ro.sq` 验证
写保护失败不会进入后续代码。

## 小型 Forth 工作负载

`apps/forth/oisc-forth.c` 是第一个接近千行、具有独立语义的 C 工作负载。它复用
当前 C ABI 和 freestanding runtime，在目标上实现：

- 固定容量整数栈和返回帧
- 名称字典、冒号定义和嵌套调用
- `if/else/then`、`begin/until/again` 和 `while/repeat` 的分支回填
- `recurse`、`'` 与 `execute` 执行 token
- `& | ^`、变量、常量、`@ ! c@ c!`
- `here allot , cells cell+` 数据空间操作
- 标准 `( ... )` 注释
- 数字输出、字符输出、键盘输入和字典列举

解释器本身约 790 行 C，编译后的 SUBLEQ 映像是普通用户程序，不经过宿主解释器。
`tests/forth/smoke.fs` 和 `advanced.fs` 用目标上的 Forth 自身执行定义、条件、
多种循环、递归、执行 token 和内存分配。这为后续用 Forth 编写编译器并形成
自举闭环提供了固定工作负载和性能基线。

`tests/forth/threaded.fs` 用 `here ,` 构造执行 token 数组，再通过 `execute`
和循环解释该数组。它验证的是目标上的 threaded-code 执行路径，而不是 C 外层
解释器直接调用固定函数。

execution token 对用户词使用非负字典下标，对 primitive words 使用负 opcode。
`' +`、`' *` 等原始词因而也能进入数组并由 `execute` 分派；
`tests/forth/exec_xt.fs` 同时验证了立即模式和定义内编译后的原始词 token。

`tests/forth/threaded_compile.fs` 已用这些 execution token 完成一次真正的小型
threaded 编译：字面量使用 `0` 伪指令保存，算术词直接编译成 `' +`、`' *`、
`' dup` 的 token。运行时只解释 LIT 和 `execute`，不再维护自定义算术 opcode
分派表。

`tests/forth/dynamic_word.fs` 进一步开放运行期字典：`new-word` 从目标内存字符
数组创建词，`compile-xt`/`compile-lit` 向该词的 threaded code 追加 primitive、
用户词和字面量；`code-length`/`code@` 检查生成后的指令单元。脚本在运行时
创建 `twice` 和 `answer` 两个词，执行结果均为 42。
这已经具备目标侧 Forth 编译器需要的字典、代码空间和编译状态基础。

`tests/forth/selfhost_compile_word.fs` 把这些原语串成完整编译器：Forth 扫描
token 数组，正数编译为 LIT，负 execution token 编译为 primitive 调用，并创建
名为 `compiled` 的新词。执行该词得到 `20`。这是当前最小但完整的 Forth 内编译、
字典安装和执行闭环，仍未覆盖运行期源文本词法分析。

`tests/forth/text_compile.fs` 随后补齐这一层：它在目标上扫描字符数组、跳过空格、
切分 token、解析十进制数，并通过 `search-name` 查找 primitive execution token。
源文本 `2 3 + 4 *` 被编译成新词并执行得到 `20`。至此，小型 Forth 的文本解析、
字典查找、代码生成、词安装和执行全部在 SUBLEQ 目标侧完成。

`compile-op`/`compile-value` 向运行期创建的词追加指令和操作数，
`code-length` 返回当前词长，`patch-code` 修改已有单元。它们把 `if/else/then`
所需的分支回填从宿主 C 编译器移回目标侧。负数字面量、正负两条路径和条件分支
由 `tests/forth/text_control_compile.fs` 验证；第三个源使用嵌套分支，确认内层
`else` 的补丁地址不会覆盖外层控制项。三个执行结果为 `42`、`-7` 与 `42`。

`tests/forth/text_loop_compile.fs` 把同一机制扩展到向后分支：`begin` 记录当前
词长，`until` 直接回填起点，`while/repeat` 则同时维护前向退出槽和后向回跳。
四个正负计数器程序验证了 `while/repeat` 与 `until`，结果分别为
`15`、`-10`、`10` 和 `-6`。

`tests/forth/text_key_compile.fs` 把字符数组替换为目标侧 `key` 流。外层
解释器执行 `compile-key-stream` 时，内层 tokenizer 直接消费随后多行 source，
跳过换行、`\` 行注释和 `( ... )` 注释，并在 `;` 处结束。控制栈支持
`if/else/then`、`while/repeat` 和 `until`；`recurse` 编译成对当前词的调用，
单独编译的倒计数词得到 72。token 缓冲和控制栈都有显式深度上限；超长 token、
未知词、未闭合控制结构和第 17 层嵌套都会调用目标侧 `abort`，不再静默覆盖
相邻状态。
同一 tokenizer 还能读取 `: name ... ;` 形式的连续定义，运行时为每个名字调用
`new-word` 并安装代码；测试中的 `twice` 与 `answer` 来自同一 source 流，
后者调用前者并最终得到 42。
`variable`/`constant` 同样由 source driver 处理：前者用 `here` 保留数据单元并
把地址编译进新词，后者读取下一条数字 token 并编译为字面量。测试随后定义
`init-counter` 和 `bump`，连续执行两次更新后得到 7。

`tests/forth/expression.fs` 进一步在 Forth 内实现字符扫描、数字解析和递归下降
表达式求值，支持优先级、圆括号和一元负号，能计算 `12+(3*4)-5` 与 `-3+10`。
这条路径已经具备“目标语言解释目标语言”的雏形，后续可把输入源扩展到 C 子集
或另一门小型语言。

`tests/forth/selfhost.fs` 实现了一个更完整的闭环：Forth 先将 token 数组编译成
自定义 stack-VM opcode 数组，再由 Forth 编写的 VM 解释执行。两段源程序分别得到
`20` 和 `49`。这里的编译器、代码生成器和 VM 都在 SUBLEQ 上运行，不依赖 C 外层
`compile_colon()`。它仍不是完整 Forth 自举，但已经跨过“仅解释固定 token 数组”
的阶段。

`tests/forth/selfhost_control.fs` 再增加 `if/else/then` token、分支回填和 VM
`ZBRANCH/BRANCH` 执行。两段控制流程序分别得到 `42` 和 `7`，验证目标侧编译器
不仅能生成线性代码，也能维护控制栈并修正前向分支地址。

`tests/forth/selfhost_loop.fs` 编译 `begin/until` 后向分支。目标程序在 VM 中循环
计算并得到 `16`，说明 Forth 编译器已经同时覆盖前向 patch 和后向回跳。当前 VM
仍使用固定 opcode 集合和单循环控制栈，但编译、代码生成和执行都在目标上完成。

## 差分表达式测试

`tests/fuzz_expr.py` 用固定随机种子生成合法 32 位表达式，操作数通过 `volatile`
变量从内存读取，避免在 TinyCC 前端被常量折叠。每个用例分别由宿主编译器和
`subleq-tcc` 编译，再比较 `putint`/`puthex` 输出。高位无符号结果使用十六进制
输出，避免纯 SUBLEQ 十进制除法主导运行时间。

生成器同时覆盖 `!!x`、比较取反、比较恒等关系、布尔优先级和嵌套三元表达式，
用于约束 `VT_CMP`/`CMP_VALUE` 的物化语义，而不只验证算术指令。

`make fuzz` 默认只跑 8 个用例，适合本地和有限 CI；更深批次可手工增加
`--seed` 与 `--count`。该测试关注算术、比较、位运算、移位和 helper 组合，
不替代手写 ABI、对象重定位和机器边界测试。

`tests/fuzz_streamed.py` 随机生成 model 3 下跨两个数据 bank 的直线 SUBLEQ
程序。宿主编译器侧独立执行相同的 32 位回绕减法，再把结果低 8 位与 `sqvm`
退出码比较。它覆盖汇编器标签、统一 bank 寻址和读写语义；默认 `make fuzz`
跑 16 个 12 指令用例，手工可增加 `--instructions`。

## 性能基线

`make bench` 使用 `sqvm --stats` 记录目标镜像大小和 retired SUBLEQ 指令数。
当前参考值：

| 工作负载 | 镜像字节 | 指令数 |
| --- | ---: | ---: |
| return42 | 2040 | 160 |
| bitwise-high | 126004 | 15398 |
| sort-heap | 635400 | 40335 |
| qsort | 628596 | 1146230 |
| Forth smoke | 1202040 | 28319985 |
| Forth advanced | 1202040 | 39194660 |

这些数字是机器无关的 OISC 步数，不用于比较宿主 wall-clock。后续优化至少应保持
所有行为测试通过，并用该表说明镜像大小或执行步数的变化。
