# OISC Lab 实验手册

这页面向第一次接触 OISC、SUBLEQ 或编译器后端的人。目标不是读完所有设计
文档，而是用四组实验建立直觉：

1. 一条 `subleq` 如何完成计算和退出。
2. TinyCC 如何把真实 C 变成自修改 SUBLEQ。
3. 两个 stream 如何通过严格声明的 channel 通信。
4. 如何用 trace、steps 和失败信息验证机器行为。

所有命令都在仓库根目录运行。先执行：

```sh
make demo
```

它会构建 TinyCC 目标、运行时和 `sqvm`，然后运行四个可复现的小实验。

## 实验 1：一条指令退出状态 42

源文件只有一条有效指令：

```text
.entry _start

_start:
    subleq ANSWER, -2

ANSWER:
    .word 42
```

运行：

```sh
build/sqvm asm examples/return42.sq -o /tmp/return42.slexe
build/sqvm disasm /tmp/return42.slexe
build/sqvm run /tmp/return42.slexe --stats
echo $?
```

预期关键结果：

```text
00000000: subleq 0000000c fffffffe 0000000c
steps=1
42
```

第二操作数是退出端口 `0xfffffffe`。机器读取 `ANSWER` 的低 8 位并将其作为
退出码。没有加法、比较、跳转或专门 I/O 指令，只有 SUBLEQ。

可以修改 `ANSWER` 的值，观察退出码和汇编映像字节如何改变。

## 实验 2：真实 C 进入单指令机器

编译仓库中的 C 示例：

```sh
build/tcc/subleq-tcc -Bbuild/tcc -Iinclude \
    examples/hello.c -o /tmp/hello.slexe
build/sqvm run /tmp/hello.slexe --stats
```

预期输出：

```text
Hello from TinyCC, executed by SUBLEQ.
```

`--stats` 会报告实际 retired steps。这个程序的输出、函数调用、字符串数据、
循环和指针访问都由 SUBLEQ 指令完成。

查看映像：

```sh
build/sqvm disasm /tmp/hello.slexe | sed -n '1,40p'
```

注意大量 `a` 或 `b` 操作数会指向数据单元。TinyCC 后端通过写回后续指令的
操作数实现间接读、间接写和动态跳转，这就是“自修改代码”在这里的实际含义。

## 实验 3：两个 stream 的严格握手

编译双流 C 程序：

```sh
build/tcc/subleq-tcc -Bbuild/tcc -Iinclude \
    examples/two_streams.c -o /tmp/two_streams.slexe
```

把它包装成两个隔离 stream。`--queue 1:0:1:0` 同时声明：

- 允许 `stream 1 -> stream 0`
- channel 0
- FIFO 容量 1

```sh
build/sqvm wrap-streamed /tmp/two_streams.slexe \
    -o /tmp/two_streams.sl3 \
    --streams 2 --context 0 \
    --strict-channels --queue 1:0:1:0
build/sqvm run /tmp/two_streams.sl3 --stats
```

预期输出：

```text
stream 1 sent 42 to stream 0
```

退出码为 `42`。两个 stream 各自拥有完整私有映像，所以代码、栈和自修改
操作数不会互相污染。

现在移除 `--queue 1:0:1:0` 再次包装。严格拓扑没有允许边，接收方会在第一次
`recv` 时报告：

```text
strict channels: undeclared recv stream=0 peer=1 channel=0 ...
```

这是静态数据流图的价值：错误不会被解释成普通超时或错误返回值。

## 实验 4：观察调度和 deadlock

运行低层 stream 样例：

```sh
build/sqvm run-source tests/samples/streamed_mp_backpressure.sq \
    --trace --stats
```

trace 会显示 `send-wait` 和 `send-wake`。`--stats` 会报告每个 stream 的
retired steps、等待次数、唤醒次数和 FIFO 高水位。

再运行：

```sh
build/sqvm run-source tests/samples/streamed_mp_deadlock.sq --trace
```

deadlock 报告会列出每个等待 stream 的方向、peer、channel 和 PC。它不依赖
宿主线程超时，也不需要随机猜测哪个线程卡住了。

同一事件流也可以保存为 NDJSON 并拖入 `web/streams.html`：

```sh
build/sqvm run-source tests/samples/streamed_mp_fifo_channel.sq \
    --trace-json >program.out 2>trace.ndjson
```

浏览器会按事件回放 stream 的 runnable/waiting/exit 状态、queue depth、
wakeup、严格拓扑错误和 deadlock。

## 浏览器实验台

打开 `web/index.html`。它不需要安装、构建或后端服务。

可以试：

- 选择 `Return 42`，单步一次，观察 PC、指令锁存器和退出码。
- 选择 `Hello / output`，运行到停机，观察串口输出。
- 选择 `Countdown loop`，单步观察 `COUNT` 和 `CHAR` 如何被减法修改。
- 点击 `DIAGNOSTICS`，确认内置的 8 个语义测试全部通过。

`make web-test` 不只运行浏览器自身测试，还会把相同汇编交给浏览器 VM 和
`sqvm`，比较完整映像字节、stdout、退出码和步数。

## 继续探索

- 在 `examples/return42.sq` 中输出一个字符，再退出。
- 用 `.strict-channels` 构造 `0 -> 1 -> 2 -> 0` 环，并故意删除一条边。
- 用 `make bench` 比较 C、Forth 和不同 runtime 路径的 steps。
- 阅读 [status.md](status.md) 选择一个尚未完成的边界。
- 阅读 [design.md](design.md) 理解 TinyCC 的 `SValue` 和 SUBLEQ ABI。
