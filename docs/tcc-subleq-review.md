# TinyCC SUBLEQ 后端聚焦审查

## 审查范围

本审查关注 TinyCC 单遍代码生成与 SUBLEQ 目标之间的契约，不重新评估
SUBLEQ 机器模型本身。重点文件：

- `vendor/tinycc/subleq-gen.c`
- `vendor/tinycc/subleq-link.c`
- `vendor/tinycc/tcc.h`
- `vendor/tinycc/libtcc.c`
- `vendor/tinycc/tccelf.c`
- `vendor/tinycc/Makefile`
- `vendor/tinycc/configure`
- `README.md`、`docs/design.md`
- `tests/run.sh`、`tests/cases/*` 以及 TinyCC 上游 `tests2`

仓库中的 `patches/` 目前是空目录，没有可审阅的补丁快照。为补足上下文，本次
将 `vendor/tinycc` 与 README 固定的上游提交
`79ba990875c3c316f8cd06672896063e38f40887` 做了源码差分。结果是
`tccgen.c` 与上游完全一致；改动集中在目标选择、单文件构建、输出分流和新增的
`subleq-gen.c` / `subleq-link.c`。

这个事实很重要：TCC 的 `SValue`、`vstack`、`loc`、`save_regs()`、
`VT_CMP/VT_JMP` 和跳转链仍按原样工作。后端必须完整解释这些状态，不能把
`subleq-gen.c` 当成一个孤立的汇编器。

## 结论

整体方向是对的：复用 TCC 的值栈和虚拟寄存器，而不是另造表达式 IR；函数帧、
递归、结构体参数和对象重定位也已经形成了可运行的 ABI 骨架。

当前最脆弱的不是“SUBLEQ 指令太少”，而是两类状态没有被完整建模：

1. `VT_CMP` 同时承载“比较结果值”和“尚未执行的条件跳转”两种语义，但后端
   只有一个运行时 `SQ_CMP_VALUE` 和一个编译期 `sq_last_cmp`。
2. 寄存器、参数、返回地址、比较值和临时值都映射到固定全局单元；单线程、
   无嵌套辅助调用的当前路径可以工作，但边界和扩展非常容易互相踩踏。

下面是按严重度排序的具体风险。

## P0：`VT_CMP` 物化忽略 `cmp_op`，`!!x` 会算错

相关代码：

- `vendor/tinycc/tccgen.c`：`vcheck_cmp()`、`vset_VT_CMP()`、
  `vset_VT_JMP()`、`gen_test_zero()`
- `vendor/tinycc/subleq-gen.c`：`sq_call_compare_helper()`、
  `load()` 的 `VT_CMP` 分支

TCC 在 `gen_test_zero()` 中可以把一个已有的 `VT_CMP` 通过翻转
`cmp_op` 来逻辑取反，而不重新生成比较指令。例如连续两个 `!` 会在
`cmp_op` 上留下待解释的翻转。

SUBLEQ 后端在 `sq_call_compare_helper()` 中把比较结果写入
`SQ_CMP_VALUE`，随后 `load()` 遇到 `VT_CMP` 时直接复制
`SQ_CMP_VALUE`，没有根据当前 `SValue.cmp_op` 与
`sq_last_cmp` 的关系做取反。因此一次逻辑翻转不会反映到整数结果里。

最小验证用例：

```c
#include "oisc.h"

int main(void)
{
    volatile int value = 42;
    int boolean = !!value;
    return boolean == 1 ? 42 : 20 + boolean;
}
```

预期退出码为 `42`。当前 `subleq-tcc` 编译后实际退出 `20`，说明
`boolean` 变成了 `0`；同一源码用宿主 C 编译器得到 `42`。

这不是孤立的 `!` 运算符问题。它会污染赋值、参数传递、`_Bool` 转换、三元
运算和逻辑表达式中的整数化结果。任何“已有比较结果再被取反或布尔化”的
TCC 单遍路径都可能踩到。

建议的最小回归测试：

- `volatile int x = 42; int b = !!x;`，断言 `b == 1`
- `volatile int x = 0; int b = !!x;`，断言 `b == 0`
- `int b = !(x == 0);` 与 `int b = (x != 0);` 对比
- 把上述结果作为普通函数的第一、第二、第三实参，检查实参槽没有被条件状态污染

修复方向不是只给 `load(VT_CMP)` 加一个特判，而是明确 `VT_CMP` 的两种表示：
要么在需要数值时把所有比较统一物化为 `0/1` 寄存器值；要么让每个
`SValue` 携带可恢复的比较结果/反转状态，不能依赖一个全局最后比较。

## P1：条件跳转依赖单一 `sq_last_cmp`，合法条件表达式会编译失败

相关代码：

- `vendor/tinycc/subleq-gen.c`：静态变量 `sq_last_cmp`
- `vendor/tinycc/subleq-gen.c`：`sq_call_compare_helper()`、
  `sq_cond_complement()`、`gjmp_cond()`
- `vendor/tinycc/tccgen.c`：`gvtst()`、`gvtst_set()`

`gjmp_cond()` 只接受当前 `sq_last_cmp` 或其逻辑补集。这个假设在简单
`if (a < b)` 中成立，但在多个比较被合并、取反、短路或三元表达式回填时，
TCC 可能请求的是更早的 `SValue.cmp_op`，而不是后端最后一次生成的比较。

现有上游用例
`vendor/tinycc/tests/tests2/33_ternary_op.c` 在第 74 行编译失败：

```text
vendor/tinycc/tests/tests2/33_ternary_op.c:74: error: SUBLEQ: incompatible condition
```

失败点进入 `gjmp_cond()` 时，请求条件是 `TOK_NE`，而静态
`sq_last_cmp` 是 `TOK_ULE`，两者既不相等也不是逻辑补集。这个用例没有进入
`tests/run.sh` 的 52 个上游回归列表。

最小可验证入口目前就是该上游文件；建议先把第 74 行附近缩成独立回归，
再覆盖以下组合：

- `(a == b) == (c == d)`
- `(a < b) ? (c != d) : (e >= f)`
- `!!(a == b)` 作为 `if` 条件
- 同一表达式中连续出现有符号和无符号比较

这里不要把静态 `sq_last_cmp` 改成“每个函数重置”就当作修复。问题不是跨函数
泄漏本身，而是条件身份没有跟着 `SValue` / 跳转链走。

## P1：无符号除法/取模在除数最高位为 1 时走错分支

相关代码：

- `vendor/tinycc/subleq-gen.c`：`sq_emit_div_helper()`
- `vendor/tinycc/subleq-gen.c`：`gen_opi()` 的 `TOK_UDIV` /
  `TOK_UMOD`
- `vendor/tinycc/subleq-gen.c`：输出阶段生成 `__sq_udiv` / `__sq_umod`

`sq_emit_div_helper()` 用下面的判断识别“坏除数”：

```c
bad_divisor = sq_branch_le_cell(SQ_ARG_BASE + SQ_WORD_SIZE, 0);
```

这对有符号数是在检查 `divisor <= 0`，对无符号目标却被当成了
`divisor >= 0`。当无符号除数为 `0x80000000` 到 `0xffffffff` 时，
它的 bit 31 为 1，SUBLEQ 的“小于等于零”分支会直接跳到返回路径，
结果是商为 `0` 或余数为原被除数。

最小验证用例：

```c
#include "oisc.h"

int main(void)
{
    volatile unsigned value = 0xffffffffu;
    volatile unsigned divisor = 0x80000000u;
    return value / divisor == 1u ? 42 : 1;
}
```

预期退出码为 `42`；当前 `subleq-tcc` 构建目标是 `1`，宿主 C 构建结果是
`42`。`value % divisor` 同样需要覆盖，预期为 `0x7fffffff`。

最小修复边界应是单独的无符号除数路径：只拒绝 `divisor == 0`，不要把
最高位为 1 的非零无符号数当成坏除数。`__sq_udiv` 和 `__sq_umod` 必须共用
这一修复，并增加被除数/除数分别位于 `0x7fffffff`、`0x80000000`、
`0xffffffff` 的差分测试。

## P1：`INT_MIN / 正数` 合法但会退化成巨量重复减法

相关代码：

- `vendor/tinycc/subleq-gen.c`：`sq_emit_signed_div_helper()`
- `vendor/tinycc/subleq-gen.c`：`__sq_div` / `__sq_mod` 输出顺序

有符号除法 helper 先把负数取绝对值，再反复减法。`-INT_MIN` 在 32 位
补码下仍然是 `INT_MIN`，无法变成正幅值，所以 `INT_MIN / 1` 虽然合法，
却会沿着错误的重复减法路径运行到接近 32 位范围。

最小验证用例：

```c
#include "oisc.h"

int main(void)
{
    volatile int value = -2147483647 - 1;
    volatile int divisor = 1;
    return value / divisor == value ? 42 : 1;
}
```

以 `--max-steps 10000000` 运行时，当前目标得到
`sqvm: instruction limit reached`，而不是 `42`。README/design 已把
`INT_MIN / -1` 标为溢出未定义，但这里除数是正数，属于必须支持的合法输入。

最低成本的后续实验是先把 `INT_MIN` 作为分子单独短路到商/余数路径，再用
小位宽穷举验证符号规则；否则任何压力测试一旦碰到边界值都会表现为“程序太慢”
而不是“算术错误”。

## P2：helper override 的名义契约与实际返回通道不一致

相关代码：

- `vendor/tinycc/subleq-gen.c`：`sq_helper_needed()`、
  `sq_define_if_undefined()`
- `vendor/tinycc/subleq-gen.c`：`sq_call_binary_helper()`
- `vendor/tinycc/subleq-gen.c`：`sq_call_compare_helper()`
- `vendor/tinycc/subleq-gen.c`：`sq_emit_narrow_load()` /
  `sq_emit_narrow_store()`

当前自动 helper 至少存在三种不同的结果通道：

- 二元算术 helper：结果在 `REG0`
- 比较 helper：结果在全局 `SQ_CMP_VALUE`
- 窄内存读取 helper：结果在 `SQ_TMP20`

`sq_helper_needed()` 只检查符号是否还是 `SHN_UNDEF`，然后跳过同名自动实现。
它不知道调用方期待哪种返回通道。于是用户定义 `__sq_eq(int, int)` 时，普通
C ABI 会把返回值放在 `REG0`，但比较调用点继续读取 `SQ_CMP_VALUE`。

最小验证用例：

```c
#include "oisc.h"

int __sq_eq(int left, int right)
{
    (void)left;
    (void)right;
    return 1;
}

int main(void)
{
    volatile int left = 1;
    volatile int right = 2;
    return left == right ? 42 : 1;
}
```

当前目标退出 `1`，说明用户 helper 的返回值没有进入比较结果通道。README
关于“定义同名符号即可覆盖”的说法目前只对 `__sq_mul` 等二元算术 helper
可靠；`tests/cases/helper_override.c` 也只验证了这一种通道。

建议二选一：

- 只允许二元算术 helper 被覆盖，比较/窄内存 helper 在链接阶段显式报错
- 把 helper ABI 统一成“参数在固定槽，结果写入指定的结果槽”，并给 override
  测试增加比较和窄读取两例

## P2：固定全局 ABI/临时槽没有容量检查，且阻止多流复用

相关代码：

- `vendor/tinycc/subleq-gen.c`：`SQ_ARG_BASE`、`SQ_RET_SLOT`、
  `SQ_CMP_VALUE`、`SQ_FP`、`SQ_SP`、`SQ_TMP0..SQ_TMP20`
- `vendor/tinycc/subleq-gen.c`：`gfunc_call()`、`gfunc_prolog()`、
  `gfunc_epilog()`、`sq_emit_save_regs()` / `sq_emit_restore_regs()`
- `tools/sqvm.c`：`init_flat_args()`

`SQ_ARG_BASE` 从 `0x00800000` 开始，而 `SQ_RET_SLOT` 在
`0x00810000`；中间只有 64 KiB，也就是 16,384 个 32 位参数槽。
`gfunc_call()` 直接按 `SQ_ARG_BASE + i * 4` 写入，没有检查参数数量，
超过边界后会静默踩到返回槽、比较结果、FP/SP。

更现实的风险是 ABI 的可组合性：

- `SQ_CMP_VALUE` 是全局单元，比较 helper 和嵌套表达式不能同时持有两个
  未物化的比较结果
- `SQ_RET_SLOT` 是全局单元，依赖 callee prologue 在任何嵌套调用前保存它
- `SQ_TMP12..SQ_TMP19` 是 helper 的全局保存区，比较 helper 保存
  `REG0..REG7`；未来一旦允许 helper 内部再调普通函数，或把 banked
  stream 接到这套 ABI，保存区就会互相覆盖
- flat C ABI 的 `argc/argv` 由模拟器在 `init_flat_args()` 预置到
  `0x00800000/0x00800004`，`_start` 本身不构造它们；QEMU 前端或新的
  loader 如果忘记这一步，`main(argc, argv)` 会静默读错

当前单线程 C 测试不必立即重写，但至少应加编译期上限和断言：

```c
if (nb_args > SQ_MAX_CALL_ARGS)
    tcc_error("SUBLEQ: too many call arguments");
```

并用自动生成的 `N=16384/16385` 参数用例确认超限是编译错误而不是运行时
踩槽。后续如果认真做多指令流/多数据流 C 目标，应把参数区、比较结果、返回
地址和临时保存区绑定到每个 stream 或每帧，而不是继续复用全局地址。

## P2：调用参数“边取边写”与 helper 使用同一组 `ARG_BASE` 槽

相关代码：

- `vendor/tinycc/subleq-gen.c`：`gfunc_call()`
- `vendor/tinycc/subleq-gen.c`：`sq_call_binary_helper()`
- `vendor/tinycc/subleq-gen.c`：`sq_call_compare_helper()`
- `vendor/tinycc/subleq-gen.c`：`sq_emit_narrow_load()` /
  `sq_emit_narrow_store()`

`gfunc_call()` 从最后一个实参开始，逐个调用 `gv()`、写入
`SQ_ARG_BASE + i * 4`，然后 `vpop()`。如果某个较早实参在 `gv()` 时才触发
窄内存 helper 或比较 helper，这些 helper 会重新写入
`SQ_ARG_BASE` / `SQ_ARG_BASE + 4`，从而覆盖已经存好的较晚实参。

当前普通原型参数通常会在 `gfunc_param_typed()` 阶段先完成窄加载，所以已有
测试未必触发；但这是单遍代码生成中非常危险的隐式前提。建议最小验证应覆盖：

- 老式无原型函数调用，前一个实参是 `char`/`short` 左值
- 可变参数调用，前一个实参是窄左值，后一个实参是普通整数
- 前一个实参是 `VT_CMP`，后一个实参是 `sizeof` 或常量

更稳的做法是先完成所有实参的 `gv()` 物化，再统一写入 ABI 槽；或者把
“暂存调用参数”放到当前帧内的独立区域，确保 helper 写 `ARG_BASE` 不会
破坏尚未完成的调用。

## 单遍状态中应优先盯住的点

按代码路径看，最容易出问题的是：

1. `vcheck_cmp()` 只在栈顶物化比较；后端却用一个全局比较值解释后续分支。
2. `save_regs()` 的 spill 会经过 `store()`，而 `store()` 可能进入窄内存
   helper；因此 spill 逻辑和 helper 的寄存器保存约定必须严格一致。
3. `gfunc_call()` 依赖固定的 `ARG_BASE`，但 helper 也使用同一个区域。
4. `gfunc_prolog()` 依赖 `SQ_RET_SLOT` 在任何嵌套调用前被存到帧里；
   结构体参数和变参路径已经做了快照，说明这个约束是实际存在的。
5. `sq_last_cmp` 是跨语句、跨函数保留的静态量；它没有与
   `SValue.cmp_op` 绑定，也没有在函数边界重置，不能作为可靠的比较身份。

## 最高优先级的 3 个后续实验

### 实验 1：把比较值/条件值统一成一个明确 ABI

先不优化指令数，先建立可证明正确的表示：

- 所有 `VT_CMP` 的数值物化都产生 `0/1`
- 所有条件跳转都从对应的 `SValue` 或专用条件槽读取，不依赖
  `sq_last_cmp` 的“最后一次”
- 记录比较结果的 `cmp_op`、反转状态和跳转链，覆盖 `&&`、`||`、三元、
  `!!` 和 `_Bool` 转换

验收用例应包含 `tests2/33_ternary_op.c` 的第 74 行片区、`!!x` 赋值，
以及有符号/无符号比较的组合。这个实验应排在算术优化之前，因为它决定
TCC 前端语义是否可信。

### 实验 2：重做调用参数暂存和 helper ABI

目标是把“值栈寄存器”“调用参数槽”“helper 参数/结果”三套东西分开：

- 所有实参先物化，再统一写入调用区
- 调用参数槽放入当前帧或独立的 per-call 区域，并做数量检查
- helper 统一使用一种结果通道，或至少由调用点显式标注通道
- 覆盖 8 个以上参数、嵌套调用、结构体参数、变参、窄左值和函数指针调用

最小回归起点是当前的 8 参数调用压力测试，然后加入 16、32、128 参数和
自动生成的 16384/16385 边界用例。

### 实验 3：把除法/取模拆成边界正确的小型算法实验

不要继续用同一个重复减法 helper 覆盖所有情况。建议先在宿主侧写一个
32 位参考模型，做小位宽穷举，再移植到 SUBLEQ：

- 无符号除数 `>= 0x80000000` 的商和余数
- `INT_MIN / 正数`、`INT_MIN % 正数`
- 除数 `0` 的错误路径
- 高位无符号数、`INT_MAX`、`INT_MIN` 与零邻域

目标是先保证边界正确，再用指令数统计决定是否值得做二进制长除法。
当前重复减法即使在正确路径上也会让合法输入撞上十亿步默认上限，这属于
可观察到的挂起风险。

## 实际执行的搜索与测试

本次实际执行了：

- `rg` 搜索 `subleq`、`SUBLEQ`、`VT_CMP`、`VT_JMP`、`save_regs`、
  `gfunc_*`、`ARG_*`、`REG_*`、`tmp` 等符号
- `find patches vendor/tinycc docs tests`，确认 `patches/` 为空
- 读取 `README.md`、`docs/design.md`、`tests/run.sh`、
  `vendor/tinycc/subleq-gen.c`、`subleq-link.c`、`tccgen.c` 相关段
- 从固定上游提交下载源码并做差分；确认 `tccgen.c` 未修改，
  集成改动集中在 `tcc.h`、`libtcc.c`、`tccelf.c`、`Makefile`、
  `configure` 和新增的 SUBLEQ 文件
- 编译运行 `tests2/88_codeopt.c`：输出 `wrong2`，与期望的第二个
  `okay` 不符；该问题与 `!!x` 物化错误一致
- 编译 `tests2/33_ternary_op.c`：在第 74 行得到
  `SUBLEQ: incompatible condition`
- 编译运行 `!!x` 最小用例：SUBLEQ 目标退出 `20`，宿主编译器退出 `42`
- 编译运行无符号除数 `0x80000000` 用例：SUBLEQ 目标退出 `1`，
  宿主编译器退出 `42`
- 编译运行 `INT_MIN / 1` 用例：`--max-steps 10000000` 时报
  `instruction limit reached`
- 编译运行 8 参数、嵌套 `twice()` 调用压力用例：通过，退出 `42`
- 编译运行 16 字节对齐函数用例：通过，退出 `42`
- 编译运行最小 `__sq_eq` override 用例：目标退出 `1`，说明 override
  返回值没有进入比较结果通道

本文件只新增审查记录，没有修改代码或既有测试。
