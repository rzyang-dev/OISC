# QEMU Front-End Evaluation

## 结论

当前阶段不实现独立 QEMU system target。

`sqvm` 已经覆盖编译器验证最需要的部分：单步 trace、可配置步数上限、自修改代码、
非对齐 32 位词、flat/banked 地址模型和 I/O。QEMU 前端在技术上可实现，但会增加
一套 TCG 内存 helper、机器模型、设备模型和构建目标，对当前 C 编译器正确性验证
没有直接收益。

## 当前机器契约

flat 模型：

- 字节寻址
- 32 位小端词
- 允许非对齐读写
- 写入 4 个重叠字节
- 12 字节一条 SUBLEQ
- 允许自修改指令流

banked 模型：

- `bank << 24 | word_offset`
- 多 code bank 与多 data bank
- 输入、输出、退出使用保留地址
- `banked-mp` 使用确定性 round-robin 多 PC、单槽 mailbox 和 bank 权限

## 可行的 QEMU 路径

### 1. System-mode TCG target

新增 `target/subleq` 和一台最小 machine：

- CPU reset
- flat RAM
- 轮询 UART 或 MMIO console
- halt/branch 到保留地址时停止机器

TCG 实现需要把一条 SUBLEQ 展开为：

1. 从 code address 读取 `a/b/c`
2. 读取 `mem[a]` 与 `mem[b]`
3. 计算 `mem[b] - mem[a]`
4. 非对齐写回 32 位词
5. 根据有符号结果选择 `c` 或 `pc + 12`

难点不在算术，而在：

- QEMU 新版 target 接口和 machine boilerplate
- 非对齐重叠词访问
- 自修改代码后的 translation-block invalidation
- banked 模式作为第二个 CPU feature/machine
- 从自定义 `.slexe` 加载内存映像

### 2. 把 `.slexe` 翻译成现有 QEMU 机器

可以先把 SUBLEQ 编译成 RISC-V 或 x86 解释器循环，再让 QEMU 执行。这条路较容易，
但它验证的是翻译后的宿主程序，不再是“QEMU 直接执行 OISC”，研究价值较低。

## 为什么暂缓

- `sqvm` 的调试能力在自修改和间接寻址阶段更重要。
- QEMU 不会自动发现 TCC `SValue`、调用 ABI 或重定位错误。
- 当前每次 `make test` 都能在秒级覆盖大部分行为和边界错误，QEMU target 构建会
  使反馈变慢。
- banked 多流模型还处于实验阶段，过早固化到 QEMU machine ABI 会限制设计。

## 重启条件

满足以下任一条件时再启动 QEMU 前端：

1. SUBLEQ 后端能够自举编译 TinyCC。
2. 需要运行完整 OS、驱动或跨机器启动测试。
3. banked 多代码流/多数据流调度语义已经稳定。
4. `sqvm` 性能成为大规模测试瓶颈。

届时优先实现 flat system-mode target，再决定 banked 是否作为独立 CPU 模式。

## 环境探测记录

2026-12-04 在项目主机上确认：

```text
QEMU emulator version 11.1.4
/opt/homebrew/bin/qemu-system-x86_64
/opt/homebrew/bin/qemu-system-arm
/opt/homebrew/bin/qemu-system-riscv32
```

因此 QEMU 本身可用，安装不是当前阻塞点。暂缓原因仍是工程收益：

- 新增 target 需要跟随 QEMU 11 的 target/machine API。
- 非对齐重叠 32 位访问需要专门 memory helper。
- 自修改代码要求正确的 TB invalidation。
- model 3 的 context、shared bank、mailbox 和确定性 round-robin 尚未冻结为
  适合硬件化的 ABI。

如果启动 spike，建议先只实现 flat model 0 的 x86-64 或 RISC-V system target，
支持 UART 和 halt，并用现有 return42/字符串用例与 `sqvm` 做 golden 对比。

## 已实现的 flat 交叉执行后端

当前没有新增 QEMU TCG target；但已经实现一个独立的 RISC-V flat 交叉执行器：

- [qemu_flat_runtime.S.in](../tools/qemu_flat_runtime.S.in) 是 freestanding
  SUBLEQ 解释器，直接由 `llvm-mc` 汇编成从 `0x80000000` 启动的 raw image。
- [qemu_flat.py](../tools/qemu_flat.py) 读取 flat `.slexe`，嵌入 payload，
  通过 QEMU `virt` machine、NS16550 UART 和 SiFive test finisher 运行。
- 解释器使用逐字节 load/store，因此保留 flat 模型的非对齐 32 位访问语义。
- UART 输入、`putchar` 输出和 `b=0xfffffffe` 退出都已实现。
- 初始内存按 flat ABI 写入 `argc/argv`、命令行指针和字符串。

运行：

```sh
make qemu-flat-smoke
```

当前覆盖：

| case | 结果 |
| --- | --- |
| `return42` | `exit=2a` |
| `narrow_unaligned` | `exit=2a` |
| `qsort` | `exit=8d` |
| `input_echo` | UART 回显 `abc`，`exit=00` |
| `printf` | 完整 runtime 格式化输出，`exit=00` |
| `argv_sum 20 22` | `exit=2a` |

这不是 QEMU 自定义 OISC 前端，也不是 model 3 调度器；它的价值是用第二个
完全独立的执行环境交叉验证 flat 映像、非对齐内存和 I/O 语义。目标仍保持
manual-only，不进入默认测试或 CI。
