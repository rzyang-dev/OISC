(function (root, factory) {
  if (typeof module === "object" && module.exports) {
    module.exports = factory();
  } else {
    root.SubleqLab = factory();
  }
})(typeof globalThis !== "undefined" ? globalThis : this, function () {
  "use strict";

  const U32 = 0xffffffff;
  const IO_INPUT = 0xffffffff;
  const IO_OUTPUT = 0xffffffff;
  const IO_EXIT = 0xfffffffe;
  const DEFAULT_MEMORY = 16 * 1024 * 1024;

  class AssemblyError extends Error {
    constructor(message, line) {
      super(line ? "line " + line + ": " + message : message);
      this.name = "AssemblyError";
      this.line = line || null;
    }
  }

  function fail(message, line) {
    throw new AssemblyError(message, line);
  }

  function stripComment(line) {
    let quoted = false;
    let escaped = false;

    for (let i = 0; i < line.length; i += 1) {
      const ch = line[i];
      if (escaped) {
        escaped = false;
      } else if (quoted && ch === "\\") {
        escaped = true;
      } else if (ch === "\"") {
        quoted = !quoted;
      } else if (ch === ";" && !quoted) {
        return line.slice(0, i);
      }
    }
    return line;
  }

  function splitTopLevel(text, separator) {
    const parts = [];
    let depth = 0;
    let quoted = false;
    let escaped = false;
    let start = 0;

    for (let i = 0; i < text.length; i += 1) {
      const ch = text[i];
      if (escaped) {
        escaped = false;
        continue;
      }
      if (quoted && ch === "\\") {
        escaped = true;
        continue;
      }
      if (ch === "\"") {
        quoted = !quoted;
        continue;
      }
      if (quoted) {
        continue;
      }
      if (ch === "(") {
        depth += 1;
      } else if (ch === ")") {
        depth -= 1;
      } else if (ch === separator && depth === 0) {
        parts.push(text.slice(start, i));
        start = i + 1;
      }
    }
    parts.push(text.slice(start));
    return parts;
  }

  function tokenizeExpression(expression, line) {
    const tokens = [];
    let i = 0;

    while (i < expression.length) {
      const ch = expression[i];
      if (/\s/.test(ch)) {
        i += 1;
        continue;
      }
      if (ch === "(" || ch === ")" || "+-*/%&|^~".includes(ch)) {
        tokens.push({ type: "op", value: ch });
        i += 1;
        continue;
      }
      if (ch === "'") {
        let value = 0;
        i += 1;
        if (expression[i] === "\\") {
          i += 1;
          const escapes = { n: 10, r: 13, t: 9, "0": 0, "\\": 92, "'": 39 };
          if (!(expression[i] in escapes)) {
            fail("unsupported character escape", line);
          }
          value = escapes[expression[i]];
          i += 1;
        } else {
          value = expression.charCodeAt(i);
          i += 1;
        }
        if (expression[i] !== "'") {
          fail("unterminated character literal", line);
        }
        i += 1;
        tokens.push({ type: "number", value: value >>> 0 });
        continue;
      }
      if (/[0-9]/.test(ch)) {
        const match = expression.slice(i).match(/^(?:0[xX][0-9a-fA-F]+|0[bB][01]+|[0-9]+)/);
        if (!match) {
          fail("bad number", line);
        }
        const raw = match[0];
        let value;
        if (/^0[xX]/.test(raw)) {
          value = parseInt(raw.slice(2), 16);
        } else if (/^0[bB]/.test(raw)) {
          value = parseInt(raw.slice(2), 2);
        } else {
          value = parseInt(raw, 10);
        }
        if (!Number.isFinite(value)) {
          fail("number out of range", line);
        }
        tokens.push({ type: "number", value: value >>> 0 });
        i += raw.length;
        continue;
      }
      if (/[A-Za-z_.]/.test(ch)) {
        const match = expression.slice(i).match(/^[A-Za-z_.][A-Za-z0-9_.]*/);
        tokens.push({ type: "symbol", value: match[0] });
        i += match[0].length;
        continue;
      }
      fail("unexpected character in expression: " + ch, line);
    }
    return tokens;
  }

  function evaluateExpression(expression, symbols, line) {
    const tokens = tokenizeExpression(expression.trim(), line);
    let index = 0;

    function peek() {
      return tokens[index];
    }

    function consume() {
      const token = tokens[index];
      index += 1;
      return token;
    }

    function parsePrimary() {
      const token = consume();
      if (!token) {
        fail("missing expression", line);
      }
      if (token.type === "number") {
        return token.value >>> 0;
      }
      if (token.type === "symbol") {
        if (!Object.prototype.hasOwnProperty.call(symbols, token.value)) {
          fail("unknown symbol '" + token.value + "'", line);
        }
        return symbols[token.value] >>> 0;
      }
      if (token.value === "(") {
        const value = parseBitOr();
        if (!peek() || consume().value !== ")") {
          fail("missing closing parenthesis", line);
        }
        return value;
      }
      fail("unexpected token '" + token.value + "'", line);
    }

    function parseUnary() {
      if (peek() && (peek().value === "-" || peek().value === "+" || peek().value === "~")) {
        const op = consume().value;
        const value = parseUnary();
        if (op === "-") {
          return (0 - value) >>> 0;
        }
        if (op === "~") {
          return (~value) >>> 0;
        }
        return value;
      }
      return parsePrimary();
    }

    function parseProduct() {
      let value = parseUnary();
      while (peek() && ["*", "/", "%"].includes(peek().value)) {
        const op = consume().value;
        const right = parseUnary();
        if (op === "*") {
          value = Math.imul(value, right) >>> 0;
        } else {
          const divisor = right | 0;
          if (divisor === 0) {
            fail("division by zero", line);
          }
          const dividend = value | 0;
          if (op === "/") {
            value = Math.trunc(dividend / divisor) >>> 0;
          } else {
            value = (dividend % divisor) >>> 0;
          }
        }
      }
      return value;
    }

    function parseSum() {
      let value = parseProduct();
      while (peek() && (peek().value === "+" || peek().value === "-")) {
        const op = consume().value;
        const right = parseProduct();
        value = (op === "+" ? value + right : value - right) >>> 0;
      }
      return value;
    }

    function parseBitAnd() {
      let value = parseSum();
      while (peek() && peek().value === "&") {
        consume();
        value = (value & parseSum()) >>> 0;
      }
      return value;
    }

    function parseBitXor() {
      let value = parseBitAnd();
      while (peek() && peek().value === "^") {
        consume();
        value = (value ^ parseBitAnd()) >>> 0;
      }
      return value;
    }

    function parseBitOr() {
      let value = parseBitXor();
      while (peek() && peek().value === "|") {
        consume();
        value = (value | parseBitXor()) >>> 0;
      }
      return value;
    }

    if (tokens.length === 0) {
      fail("empty expression", line);
    }
    const result = parseBitOr();
    if (index !== tokens.length) {
      fail("unexpected token '" + tokens[index].value + "'", line);
    }
    return result >>> 0;
  }

  function decodeStringLiteral(text, line) {
    const trimmed = text.trim();
    if (trimmed[0] !== "\"") {
      fail("expected a quoted string", line);
    }
    const result = [];
    let escaped = false;
    let closed = false;

    for (let i = 1; i < trimmed.length; i += 1) {
      const ch = trimmed[i];
      if (escaped) {
        const escapes = { n: 10, r: 13, t: 9, "0": 0, "\\": 92, "\"": 34 };
        if (!(ch in escapes)) {
          fail("unsupported string escape \\\\" + ch, line);
        }
        result.push(escapes[ch]);
        escaped = false;
      } else if (ch === "\\") {
        escaped = true;
      } else if (ch === "\"") {
        closed = true;
        if (trimmed.slice(i + 1).trim()) {
          fail("extra text after string", line);
        }
        break;
      } else {
        const code = ch.charCodeAt(0);
        if (code > 255) {
          fail("string contains a non-byte character", line);
        }
        result.push(code);
      }
    }
    if (!closed) {
      fail("unterminated string", line);
    }
    return result;
  }

  function splitOperands(text, line) {
    const trimmed = text.trim();
    if (!trimmed) {
      return [];
    }
    if (trimmed.includes(",")) {
      return splitTopLevel(trimmed, ",").map((part) => part.trim());
    }
    return trimmed.split(/\s+/);
  }

  function assemble(source, options) {
    const config = options || {};
    const defaultMemory = config.memorySize || DEFAULT_MEMORY;
    const bytes = [];
    const symbols = Object.create(null);
    const patches = [];
    const sourceMap = [];
    let memorySize = defaultMemory;
    let entryExpression = null;
    let entryLine = null;
    let origin = 0;

    function emitByte(value) {
      bytes.push(value & 0xff);
    }

    function emitWord(expression, line) {
      const position = bytes.length;
      if (typeof expression === "number") {
        const value = expression >>> 0;
        emitByte(value);
        emitByte(value >>> 8);
        emitByte(value >>> 16);
        emitByte(value >>> 24);
        return;
      }
      patches.push({ position: position, expression: expression, line: line });
      emitByte(0);
      emitByte(0);
      emitByte(0);
      emitByte(0);
    }

    function emitDirective(name, args, line) {
      if (name === ".model") {
        if (args.trim() !== "flat") {
          fail("model 0 assembler accepts only .model flat", line);
        }
        return;
      }
      if (name === ".entry") {
        if (!args.trim()) {
          fail(".entry needs an address", line);
        }
        entryExpression = args.trim();
        entryLine = line;
        return;
      }
      if (name === ".memory") {
        if (!args.trim()) {
          fail(".memory needs a byte count", line);
        }
        const value = evaluateExpression(args, symbols, line);
        if (value < 16) {
          fail(".memory must be at least 16 bytes", line);
        }
        memorySize = value;
        return;
      }
      if (name === ".org") {
        if (!args.trim()) {
          fail(".org needs an address", line);
        }
        const value = evaluateExpression(args, symbols, line);
        if (value < bytes.length) {
          fail(".org cannot move backwards", line);
        }
        while (bytes.length < value) {
          emitByte(0);
        }
        origin = value;
        return;
      }
      if (name === ".align") {
        if (!args.trim()) {
          fail(".align needs a byte boundary", line);
        }
        const alignment = evaluateExpression(args, symbols, line);
        if (alignment === 0 || (alignment & (alignment - 1)) !== 0) {
          fail(".align needs a power of two", line);
        }
        while (bytes.length % alignment !== 0) {
          emitByte(0);
        }
        return;
      }
      if (name === ".space") {
        if (!args.trim()) {
          fail(".space needs a byte count", line);
        }
        const count = evaluateExpression(args, symbols, line);
        if (count > memorySize || bytes.length + count > memorySize) {
          fail(".space exceeds configured memory", line);
        }
        for (let i = 0; i < count; i += 1) {
          emitByte(0);
        }
        return;
      }
      if (name === ".word") {
        if (!args.trim()) {
          return;
        }
        splitTopLevel(args, ",").forEach((part) => {
          if (!part.trim()) {
            fail("empty .word expression", line);
          }
          emitWord(part.trim(), line);
        });
        return;
      }
      if (name === ".byte") {
        if (!args.trim()) {
          return;
        }
        splitTopLevel(args, ",").forEach((part) => {
          if (!part.trim()) {
            fail("empty .byte expression", line);
          }
          emitByte(evaluateExpression(part, symbols, line));
        });
        return;
      }
      if (name === ".string" || name === ".ascii" || name === ".asciz") {
        const values = decodeStringLiteral(args, line);
        values.forEach(emitByte);
        if (name !== ".ascii") {
          emitByte(0);
        }
        return;
      }
      fail("unknown directive '" + name + "'", line);
    }

    const lines = String(source).replace(/\r\n?/g, "\n").split("\n");
    lines.forEach((rawLine, index) => {
      const line = index + 1;
      let text = stripComment(rawLine).trim();
      if (!text) {
        return;
      }

      let labelMatch;
      while ((labelMatch = text.match(/^([A-Za-z_.][A-Za-z0-9_.]*)\s*:\s*(.*)$/))) {
        const name = labelMatch[1];
        if (Object.prototype.hasOwnProperty.call(symbols, name)) {
          fail("duplicate label '" + name + "'", line);
        }
        symbols[name] = bytes.length >>> 0;
        text = labelMatch[2].trim();
        if (!text) {
          return;
        }
      }

      const firstSpace = text.search(/\s/);
      const mnemonic = (firstSpace < 0 ? text : text.slice(0, firstSpace)).toLowerCase();
      const args = firstSpace < 0 ? "" : text.slice(firstSpace + 1).trim();

      if (mnemonic[0] === ".") {
        emitDirective(mnemonic, args, line);
        return;
      }
      if (mnemonic !== "subleq") {
        fail("unknown instruction '" + mnemonic + "'", line);
      }

      const operands = splitOperands(args, line);
      if (operands.length < 2 || operands.length > 3) {
        fail("subleq needs two or three operands", line);
      }
      if (operands.some((operand) => operand === "")) {
        fail("empty subleq operand", line);
      }

      const instructionAddress = bytes.length >>> 0;
      sourceMap.push({
        pc: instructionAddress,
        line: line,
        text: rawLine.trim()
      });
      emitWord(operands[0], line);
      emitWord(operands[1], line);
      if (operands.length === 3) {
        emitWord(operands[2], line);
      } else {
        emitWord((instructionAddress + 12) >>> 0, line);
      }
    });

    patches.forEach((patch) => {
      const value = evaluateExpression(patch.expression, symbols, patch.line);
      bytes[patch.position] = value & 0xff;
      bytes[patch.position + 1] = (value >>> 8) & 0xff;
      bytes[patch.position + 2] = (value >>> 16) & 0xff;
      bytes[patch.position + 3] = (value >>> 24) & 0xff;
    });

    if (entryExpression !== null) {
      const entry = evaluateExpression(entryExpression, symbols, entryLine);
      if (entry >= bytes.length && bytes.length !== 0) {
        fail("entry address is outside the image", entryLine);
      }
      symbols.__entry = entry;
    } else {
      symbols.__entry = 0;
    }

    if (bytes.length > memorySize) {
      fail("image is larger than configured memory");
    }

    const image = new Uint8Array(bytes);
    return {
      image: image,
      memorySize: memorySize,
      entry: symbols.__entry >>> 0,
      symbols: symbols,
      sourceMap: sourceMap,
      origin: origin
    };
  }

  class SubleqMachine {
    constructor(memorySize) {
      this.defaultMemorySize = memorySize || DEFAULT_MEMORY;
      this.memorySize = this.defaultMemorySize;
      this.memory = new Uint8Array(this.memorySize);
      this.program = null;
      this.pc = 0;
      this.steps = 0;
      this.halted = true;
      this.reason = "empty";
      this.exitCode = null;
      this.fault = null;
      this.outputBytes = [];
      this.inputBytes = [];
      this.inputCursor = 0;
      this.ir = this.emptyInstruction();
    }

    emptyInstruction() {
      return {
        a: null,
        b: null,
        c: null,
        va: null,
        vb: null,
        result: null,
        target: null,
        kind: "idle"
      };
    }

    load(program) {
      if (!program || !(program.image instanceof Uint8Array)) {
        throw new Error("load() needs an assembled program");
      }
      this.memorySize = program.memorySize || this.defaultMemorySize;
      this.memory = new Uint8Array(this.memorySize);
      this.memory.set(program.image.subarray(0, this.memorySize));
      this.program = {
        image: new Uint8Array(program.image),
        memorySize: this.memorySize,
        entry: program.entry >>> 0,
        symbols: program.symbols || Object.create(null),
        sourceMap: program.sourceMap || []
      };
      this.reset();
    }

    reset() {
      if (!this.program) {
        this.memory.fill(0);
        this.pc = 0;
        this.steps = 0;
        this.halted = true;
        this.reason = "empty";
        this.exitCode = null;
        this.fault = null;
        this.outputBytes = [];
        this.ir = this.emptyInstruction();
        return;
      }
      this.memory.fill(0);
      this.memory.set(this.program.image.subarray(0, this.memory.length));
      this.pc = this.program.entry >>> 0;
      this.steps = 0;
      this.halted = false;
      this.reason = "ready";
      this.exitCode = null;
      this.fault = null;
      this.outputBytes = [];
      this.inputCursor = 0;
      this.ir = this.emptyInstruction();
    }

    setInput(input) {
      const text = String(input == null ? "" : input);
      if (typeof TextEncoder !== "undefined") {
        this.inputBytes = Array.from(new TextEncoder().encode(text));
      } else {
        const bytes = [];
        for (let i = 0; i < text.length; i += 1) {
          const code = text.charCodeAt(i);
          if (code < 0x80) {
            bytes.push(code);
          } else if (code < 0x800) {
            bytes.push(0xc0 | (code >> 6), 0x80 | (code & 0x3f));
          } else {
            bytes.push(0xe0 | (code >> 12), 0x80 | ((code >> 6) & 0x3f), 0x80 | (code & 0x3f));
          }
        }
        this.inputBytes = bytes;
      }
      this.inputCursor = 0;
    }

    nextInputByte() {
      if (this.inputCursor >= this.inputBytes.length) {
        return 0;
      }
      const value = this.inputBytes[this.inputCursor];
      this.inputCursor += 1;
      return value;
    }

    readWord(address) {
      const offset = address >>> 0;
      if (offset + 4 > this.memory.length) {
        throw new RangeError("word read outside memory at 0x" + hex32(offset));
      }
      return (
        this.memory[offset] |
        (this.memory[offset + 1] << 8) |
        (this.memory[offset + 2] << 16) |
        (this.memory[offset + 3] << 24)
      ) >>> 0;
    }

    writeWord(address, value) {
      const offset = address >>> 0;
      if (offset + 4 > this.memory.length) {
        throw new RangeError("word write outside memory at 0x" + hex32(offset));
      }
      const word = value >>> 0;
      this.memory[offset] = word & 0xff;
      this.memory[offset + 1] = (word >>> 8) & 0xff;
      this.memory[offset + 2] = (word >>> 16) & 0xff;
      this.memory[offset + 3] = (word >>> 24) & 0xff;
    }

    stop(reason, extra) {
      this.halted = true;
      this.reason = reason;
      if (extra && Object.prototype.hasOwnProperty.call(extra, "exitCode")) {
        this.exitCode = extra.exitCode;
      }
      if (extra && extra.fault) {
        this.fault = extra.fault;
        this.reason = "fault";
      }
    }

    step() {
      if (this.halted) {
        return false;
      }

      const pc = this.pc >>> 0;
      if (pc === IO_INPUT) {
        this.stop("halt");
        return true;
      }
      if (pc + 12 > this.memory.length) {
        this.stop("fault", {
          fault: "PC 0x" + hex32(pc) + " is outside the 12-byte fetch window"
        });
        return true;
      }

      let a;
      let b;
      let c;
      try {
        a = this.readWord(pc);
        b = this.readWord(pc + 4);
        c = this.readWord(pc + 8);
      } catch (error) {
        this.stop("fault", { fault: error.message });
        return true;
      }

      this.ir = {
        pc: pc,
        a: a,
        b: b,
        c: c,
        va: null,
        vb: null,
        result: null,
        target: null,
        kind: "subleq"
      };

      try {
        if (a === IO_INPUT) {
          this.writeWord(b, this.nextInputByte());
          this.pc = (pc + 12) >>> 0;
          this.ir.kind = "input";
          this.ir.target = this.pc;
        } else if (b === IO_OUTPUT) {
          const value = this.readWord(a);
          const output = value & 0xff;
          this.outputBytes.push(output);
          this.pc = (pc + 12) >>> 0;
          this.ir.va = value;
          this.ir.result = output;
          this.ir.kind = "output";
          this.ir.target = this.pc;
        } else if (b === IO_EXIT) {
          const value = this.readWord(a);
          this.exitCode = value & 0xff;
          this.ir.va = value;
          this.ir.result = this.exitCode;
          this.ir.kind = "exit";
          this.ir.target = IO_INPUT;
          this.steps += 1;
          this.stop("exit", { exitCode: this.exitCode });
          return true;
        } else {
          const va = this.readWord(a);
          const vb = this.readWord(b);
          const result = (vb - va) >>> 0;
          this.writeWord(b, result);
          this.ir.va = va;
          this.ir.vb = vb;
          this.ir.result = result;
          if ((result | 0) <= 0) {
            if ((c & 0x80000000) !== 0) {
              this.ir.target = c;
              this.steps += 1;
              this.stop("halt");
              return true;
            }
            this.pc = c;
          } else {
            this.pc = (pc + 12) >>> 0;
          }
          this.ir.target = this.pc;
        }
      } catch (error) {
        this.stop("fault", { fault: error.message });
        return true;
      }

      this.steps += 1;
      return true;
    }

    run(limit) {
      const maximum = Number.isFinite(limit) ? Math.max(0, limit) : Infinity;
      let executed = 0;
      while (!this.halted && executed < maximum) {
        this.step();
        executed += 1;
      }
      return executed;
    }

    outputText() {
      return this.outputBytes.map((byte) => String.fromCharCode(byte)).join("");
    }

    status() {
      if (this.fault) {
        return "FAULT";
      }
      if (!this.halted) {
        return this.steps === 0 ? "READY" : "PAUSED";
      }
      if (this.reason === "exit") {
        return "EXIT " + this.exitCode;
      }
      if (this.reason === "halt") {
        return "HALTED";
      }
      if (this.reason === "empty") {
        return "EMPTY";
      }
      return this.reason.toUpperCase();
    }

    disassembleAround(pc, before, after) {
      const center = pc >>> 0;
      const prior = before == null ? 4 : before;
      const following = after == null ? 8 : after;
      const rows = [];
      const start = Math.max(0, center - prior * 12);

      for (let i = 0; i < prior + following; i += 1) {
        const address = start + i * 12;
        if (address + 12 > this.memory.length) {
          break;
        }
        const a = this.readWord(address);
        const b = this.readWord(address + 4);
        const c = this.readWord(address + 8);
        rows.push({
          address: address >>> 0,
          a: a,
          b: b,
          c: c,
          current: (address >>> 0) === center
        });
      }
      return rows;
    }

    memoryWords(start, count) {
      const rows = [];
      const base = start >>> 0;
      for (let i = 0; i < count; i += 1) {
        const address = base + i * 4;
        if (address + 4 > this.memory.length) {
          break;
        }
        const word = this.readWord(address);
        rows.push({
          address: address >>> 0,
          word: word,
          byte0: this.memory[address],
          byte1: this.memory[address + 1],
          byte2: this.memory[address + 2],
          byte3: this.memory[address + 3]
        });
      }
      return rows;
    }
  }

  function hex32(value) {
    return (value >>> 0).toString(16).padStart(8, "0").toUpperCase();
  }

  function hexByte(value) {
    return (value & 0xff).toString(16).padStart(2, "0").toUpperCase();
  }

  function printableByte(byte) {
    return byte >= 32 && byte <= 126 ? String.fromCharCode(byte) : ".";
  }

  return {
    DEFAULT_MEMORY: DEFAULT_MEMORY,
    IO_INPUT: IO_INPUT,
    IO_OUTPUT: IO_OUTPUT,
    IO_EXIT: IO_EXIT,
    AssemblyError: AssemblyError,
    SubleqMachine: SubleqMachine,
    assemble: assemble,
    evaluateExpression: evaluateExpression,
    hex32: hex32,
    hexByte: hexByte,
    printableByte: printableByte
  };
});
