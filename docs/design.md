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

## 静态帧

当前函数帧由函数名哈希分配：

```text
frame = FRAME_BASE + hash(name) * FRAME_STRIDE + FRAME_STRIDE / 2
```

优点：

- 不需要运行时栈指针
- 多文件单进程编译时函数帧稳定
- `VT_LOCAL` 可以直接翻译为绝对地址

限制：

- 不支持递归
- 帧上限受固定区域约束
- 函数名哈希碰撞会直接报错

下一步应改为真正的运行时栈，并让 `VT_LOCAL` 先生成动态地址。

## 对象文件重定位

当前可执行输出使用自定义映像，符号重定位类型只有：

```text
R_SUBLEQ_32
R_SUBLEQ_JUMP_SLOT
```

对象内的外部符号和全局初始化可以重定位。内部标签跳转仍以当前 text section
内的绝对字节地址编码，所以链接多个独立 `.o` 时不会自动加上 section 偏移。

修复思路：

- 为每个内部标签创建匿名 section-relative 符号
- 所有 `gsym_addr()` 和固定 PC 常量都生成重定位
- 让链接器对分支操作数执行统一的 `base + addend`

## 多流模型

flat 模型是学术上最常见的单内存空间。banked 模型是额外的工程实验：

- 多个代码 bank 提供多指令流
- 多个数据 bank 提供多数据流
- 地址高 8 位选 bank，低 24 位选 32 位词

它不以标准 C 为目标，而是用于测试：

- 跨指令流分支
- 跨数据流操作数
- bank 权限和边界检查
- 将来的多核/多流 SUBLEQ 调度
