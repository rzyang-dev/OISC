(function (root, factory) {
  if (typeof module === "object" && module.exports) {
    module.exports = factory(require("./engine.js"), require("./examples.js"));
  } else {
    root.runSubleqSelfTests = factory(root.SubleqLab, root.SUBLEQ_EXAMPLES);
  }
})(typeof globalThis !== "undefined" ? globalThis : this, function (Subleq, examples) {
  "use strict";

  function compileAndRun(source, input, limit) {
    const program = Subleq.assemble(source);
    const machine = new Subleq.SubleqMachine(65536);
    machine.load(program);
    machine.setInput(input || "");
    machine.run(limit == null ? 10000 : limit);
    return { program: program, machine: machine };
  }

  function runSelfTests() {
    const results = [];

    function test(name, body) {
      try {
        const detail = body();
        results.push({ name: name, ok: true, detail: detail || "" });
      } catch (error) {
        results.push({ name: name, ok: false, detail: error && error.message ? error.message : String(error) });
      }
    }

    function assert(condition, message) {
      if (!condition) {
        throw new Error(message);
      }
    }

    test("little-endian words", function () {
      const program = Subleq.assemble(".word 0x12345678\n.memory 64");
      assert(
        program.image[0] === 0x78 &&
          program.image[1] === 0x56 &&
          program.image[2] === 0x34 &&
          program.image[3] === 0x12,
        "0x12345678 was not emitted as 78 56 34 12"
      );
      return "78 56 34 12";
    });

    test("return 42", function () {
      const result = compileAndRun(examples.find((item) => item.id === "return42").source);
      assert(result.machine.reason === "exit", "machine did not exit");
      assert(result.machine.exitCode === 42, "exit code was " + result.machine.exitCode);
      assert(result.machine.steps === 1, "expected one retired instruction");
      return "exit=42 steps=1";
    });

    test("hello output port", function () {
      const result = compileAndRun(examples.find((item) => item.id === "hello").source);
      assert(result.machine.outputText() === "HELLO\n", "unexpected output");
      assert(result.machine.reason === "halt", "expected halt");
      return JSON.stringify(result.machine.outputText());
    });

    test("countdown branch loop", function () {
      const result = compileAndRun(examples.find((item) => item.id === "countdown").source);
      assert(result.machine.outputText() === "321\n", "unexpected loop output");
      assert(result.machine.steps === 12, "expected 12 retired instructions, got " + result.machine.steps);
      return "output=321\\n steps=12";
    });

    test("input port", function () {
      const source = [
        ".entry start",
        "start: subleq -1, BUFFER",
        "       subleq BUFFER, -1",
        "       subleq ZERO, ZERO, -1",
        "ZERO:  .word 0",
        "BUFFER: .word 0"
      ].join("\n");
      const result = compileAndRun(source, "Q");
      assert(result.machine.outputText() === "Q", "input byte did not round-trip");
      return "Q -> Q";
    });

    test("non-aligned 32-bit access", function () {
      const machine = new Subleq.SubleqMachine(64);
      machine.writeWord(1, 0x89abcdef);
      assert(machine.memory[1] === 0xef, "low byte mismatch");
      assert(machine.memory[2] === 0xcd, "second byte mismatch");
      assert(machine.readWord(1) === 0x89abcdef, "non-aligned round-trip failed");
      return "0x89ABCDEF @ 0x00000001";
    });

    test("negative c halt", function () {
      const result = compileAndRun([
        ".entry start",
        "start: subleq ZERO, ZERO, -7",
        "ZERO: .word 0"
      ].join("\n"));
      assert(result.machine.reason === "halt", "negative branch target did not halt");
      assert(result.machine.steps === 1, "halt should retire one instruction");
      return "c=-7 halted";
    });

    test("two-operand shorthand", function () {
      const program = Subleq.assemble([
        "start: subleq ZERO, ZERO",
        "next:  subleq ZERO, ZERO, -1",
        "ZERO:  .word 0"
      ].join("\n"));
      const start = program.symbols.start;
      const implicitTarget = program.image[start + 8] |
        (program.image[start + 9] << 8) |
        (program.image[start + 10] << 16) |
        (program.image[start + 11] << 24);
      assert(implicitTarget >>> 0 === start + 12, "implicit c should be the next PC");
      return "c=next PC";
    });

    return {
      results: results,
      passed: results.filter((result) => result.ok).length,
      failed: results.filter((result) => !result.ok).length
    };
  }

  if (typeof module === "object" && module.exports) {
    const runner = module.exports;
    runner.runSelfTests = runSelfTests;
    if (require.main === module) {
      const summary = runSelfTests();
      summary.results.forEach((result) => {
        console.log((result.ok ? "PASS " : "FAIL ") + result.name + " :: " + result.detail);
      });
      console.log("\n" + summary.passed + " passed, " + summary.failed + " failed");
      process.exitCode = summary.failed === 0 ? 0 : 1;
    }
  }

  return runSelfTests;
});
