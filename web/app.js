(function () {
  "use strict";

  const Subleq = window.SubleqLab;
  const examples = window.SUBLEQ_EXAMPLES || [];
  const machine = new Subleq.SubleqMachine();
  const OUTPUT_LIMIT = 128 * 1024;
  const WATCH_WORDS = 24;
  const CUSTOM_SOURCE = "__custom";

  const refs = {
    powerState: document.getElementById("powerState"),
    powerText: document.getElementById("powerText"),
    exampleSelect: document.getElementById("exampleSelect"),
    exampleNote: document.getElementById("exampleNote"),
    sourceEditor: document.getElementById("sourceEditor"),
    lineGutter: document.getElementById("lineGutter"),
    assemblyState: document.getElementById("assemblyState"),
    sourceMeta: document.getElementById("sourceMeta"),
    assembleButton: document.getElementById("assembleButton"),
    resetButton: document.getElementById("resetButton"),
    stepButton: document.getElementById("stepButton"),
    runButton: document.getElementById("runButton"),
    speedControl: document.getElementById("speedControl"),
    machineState: document.getElementById("machineState"),
    stateReason: document.getElementById("stateReason"),
    pcValue: document.getElementById("pcValue"),
    stepValue: document.getElementById("stepValue"),
    exitValue: document.getElementById("exitValue"),
    memoryValue: document.getElementById("memoryValue"),
    branchState: document.getElementById("branchState"),
    latchA: document.getElementById("latchA"),
    latchB: document.getElementById("latchB"),
    latchC: document.getElementById("latchC"),
    latchVA: document.getElementById("latchVA"),
    latchVB: document.getElementById("latchVB"),
    latchResult: document.getElementById("latchResult"),
    outputText: document.getElementById("outputText"),
    emptyOutput: document.getElementById("emptyOutput"),
    clearOutputButton: document.getElementById("clearOutputButton"),
    inputBuffer: document.getElementById("inputBuffer"),
    loadInputButton: document.getElementById("loadInputButton"),
    watchAddress: document.getElementById("watchAddress"),
    watchButton: document.getElementById("watchButton"),
    codeRange: document.getElementById("codeRange"),
    codeBody: document.getElementById("codeBody"),
    watchRange: document.getElementById("watchRange"),
    memoryBody: document.getElementById("memoryBody"),
    diagnosticResult: document.getElementById("diagnosticResult"),
    selfTestButton: document.getElementById("selfTestButton")
  };

  let assembledProgram = null;
  let sourceDirty = true;
  let running = false;
  let animationId = null;
  let speed = 20;
  let watchStart = 0;
  let lastOutputSignature = "";
  let lastFrameTime = 0;

  function init() {
    examples.forEach((example) => {
      const option = document.createElement("option");
      option.value = example.id;
      option.textContent = example.name;
      refs.exampleSelect.appendChild(option);
    });
    const customOption = document.createElement("option");
    customOption.value = CUSTOM_SOURCE;
    customOption.textContent = "Custom source";
    refs.exampleSelect.appendChild(customOption);

    refs.exampleSelect.addEventListener("change", function () {
      if (refs.exampleSelect.value !== CUSTOM_SOURCE) {
        loadExample(refs.exampleSelect.value);
      }
    });
    refs.sourceEditor.addEventListener("input", handleSourceInput);
    refs.sourceEditor.addEventListener("scroll", syncEditorScroll);
    refs.sourceEditor.addEventListener("keydown", handleEditorKeyDown);
    refs.assembleButton.addEventListener("click", function () {
      assembleSource(true);
    });
    refs.resetButton.addEventListener("click", resetMachine);
    refs.stepButton.addEventListener("click", stepMachine);
    refs.runButton.addEventListener("click", toggleRun);
    refs.speedControl.addEventListener("click", handleSpeedChange);
    refs.clearOutputButton.addEventListener("click", clearOutput);
    refs.loadInputButton.addEventListener("click", loadInput);
    refs.inputBuffer.addEventListener("keydown", function (event) {
      if (event.key === "Enter") {
        loadInput();
      }
    });
    refs.watchButton.addEventListener("click", applyWatchAddress);
    refs.watchAddress.addEventListener("keydown", function (event) {
      if (event.key === "Enter") {
        applyWatchAddress();
      }
    });
    refs.selfTestButton.addEventListener("click", runDiagnostics);
    document.addEventListener("keydown", handleGlobalKeyDown);
    window.addEventListener("beforeunload", stopAnimation);

    const initialExample = examples.find((example) => example.id === "hello") || examples[0];
    if (initialExample) {
      loadExample(initialExample.id);
    } else {
      updateLineGutter();
      render();
    }
  }

  function loadExample(id) {
    if (id === CUSTOM_SOURCE) {
      return;
    }
    const example = examples.find((item) => item.id === id) || examples[0];
    if (!example) {
      return;
    }
    pauseRun();
    refs.exampleSelect.value = example.id;
    refs.exampleNote.textContent = example.note || "";
    refs.sourceEditor.value = example.source;
    refs.watchAddress.value = "00000000";
    updateLineGutter();
    assembleSource(false);
  }

  function handleSourceInput() {
    pauseRun();
    sourceDirty = true;
    refs.exampleSelect.value = CUSTOM_SOURCE;
    refs.exampleNote.textContent = "User-authored assembly";
    updateLineGutter();
    setAssemblyState("SOURCE CHANGED", "dirty");
    refs.assemblyState.classList.remove("error");
    refs.assemblyState.classList.add("dirty");
    setPower("dirty", "EDIT");
    render();
  }

  function handleEditorKeyDown(event) {
    if (event.key !== "Tab") {
      return;
    }
    event.preventDefault();
    const editor = refs.sourceEditor;
    const start = editor.selectionStart;
    const end = editor.selectionEnd;
    editor.setRangeText("    ", start, end, "end");
    editor.dispatchEvent(new Event("input", { bubbles: true }));
  }

  function handleGlobalKeyDown(event) {
    if ((event.ctrlKey || event.metaKey) && event.key === "Enter") {
      event.preventDefault();
      assembleSource(true);
      return;
    }
    if (event.key === "Escape" && running) {
      pauseRun();
      render();
    }
  }

  function updateLineGutter() {
    const count = Math.max(1, refs.sourceEditor.value.split("\n").length);
    const lines = [];
    for (let i = 1; i <= count; i += 1) {
      lines.push(i);
    }
    refs.lineGutter.textContent = lines.join("\n");
    syncEditorScroll();
  }

  function syncEditorScroll() {
    refs.lineGutter.scrollTop = refs.sourceEditor.scrollTop;
  }

  function assembleSource(announce) {
    pauseRun();
    try {
      const program = Subleq.assemble(refs.sourceEditor.value);
      machine.load(program);
      machine.setInput(refs.inputBuffer.value);
      assembledProgram = program;
      sourceDirty = false;
      watchStart = findInitialWatchAddress(program);
      refs.watchAddress.value = Subleq.hex32(watchStart);
      refs.exampleNote.textContent = currentExampleNote();
      setAssemblyState("ASSEMBLED", "");
      setPower("ready", "READY");
      if (announce) {
        refs.stateReason.textContent = "ASSEMBLY OK / " + program.sourceMap.length + " INSTRUCTIONS";
      }
      lastOutputSignature = "";
      render();
      return true;
    } catch (error) {
      assembledProgram = null;
      running = false;
      setAssemblyState(error.message || "ASSEMBLY FAILED", "error");
      setPower("fault", "FAULT");
      refs.machineState.textContent = "ASSEMBLY";
      refs.machineState.className = "fault";
      refs.stateReason.textContent = error.message || "ASSEMBLY FAILED";
      refs.exitValue.textContent = "--";
      renderTables();
      return false;
    }
  }

  function currentExampleNote() {
    if (refs.exampleSelect.value === CUSTOM_SOURCE) {
      return "User-authored assembly";
    }
    const example = examples.find((item) => item.id === refs.exampleSelect.value);
    return example ? example.note || "" : "";
  }

  function findInitialWatchAddress(program) {
    const codeEnd = program.sourceMap.reduce(function (maximum, item) {
      return Math.max(maximum, item.pc + 12);
    }, 0);
    const candidates = Object.keys(program.symbols)
      .filter((name) => name !== "__entry")
      .map((name) => program.symbols[name])
      .filter((address) => address >= codeEnd && address < program.memorySize)
      .sort(function (left, right) {
        return left - right;
      });
    const address = candidates.length > 0 ? candidates[0] : 0;
    return address - (address % 16);
  }

  function setAssemblyState(text, className) {
    refs.assemblyState.textContent = text;
    refs.assemblyState.className = className || "";
  }

  function setPower(state, text) {
    refs.powerState.dataset.state = state;
    refs.powerText.textContent = text;
  }

  function resetMachine() {
    pauseRun();
    if (sourceDirty && !assembleSource(false)) {
      return;
    }
    machine.reset();
    machine.setInput(refs.inputBuffer.value);
    setAssemblyState("ASSEMBLED", "");
    setPower("ready", "READY");
    lastOutputSignature = "";
    render();
  }

  function stepMachine() {
    pauseRun();
    if (sourceDirty && !assembleSource(false)) {
      return;
    }
    if (machine.halted) {
      machine.reset();
      machine.setInput(refs.inputBuffer.value);
    }
    machine.step();
    setPower(machine.halted ? "halted" : "paused", machine.halted ? "HALT" : "STEP");
    render();
  }

  function toggleRun() {
    if (running) {
      pauseRun();
      render();
      return;
    }
    if (sourceDirty && !assembleSource(false)) {
      return;
    }
    if (machine.halted) {
      machine.reset();
    }
    machine.setInput(refs.inputBuffer.value);
    running = true;
    lastFrameTime = performance.now();
    refs.runButton.textContent = "PAUSE";
    refs.runButton.classList.add("active");
    refs.runButton.setAttribute("aria-pressed", "true");
    setPower("running", "RUNNING");
    animationId = requestAnimationFrame(runFrame);
    render();
  }

  function pauseRun() {
    running = false;
    stopAnimation();
    refs.runButton.textContent = "RUN";
    refs.runButton.classList.remove("active");
    refs.runButton.setAttribute("aria-pressed", "false");
  }

  function stopAnimation() {
    if (animationId !== null) {
      cancelAnimationFrame(animationId);
      animationId = null;
    }
  }

  function runFrame(timestamp) {
    if (!running) {
      return;
    }
    const elapsed = Math.min(40, Math.max(0, timestamp - lastFrameTime));
    lastFrameTime = timestamp;

    if (speed === "max") {
      const deadline = performance.now() + 8;
      let executed = 0;
      while (!machine.halted && performance.now() < deadline && executed < 100000) {
        machine.step();
        executed += 1;
        if (machine.outputBytes.length > OUTPUT_LIMIT) {
          machine.stop("fault", { fault: "Serial output exceeded 128 KiB safety limit" });
          break;
        }
      }
    } else {
      const rate = speed === 1 ? 1 : speed === 20 ? 24 : 420;
      const frames = Math.max(1, Math.round(elapsed / (1000 / 60)));
      const budget = Math.min(rate * frames, 1600);
      machine.run(budget);
      if (machine.outputBytes.length > OUTPUT_LIMIT) {
        machine.stop("fault", { fault: "Serial output exceeded 128 KiB safety limit" });
      }
    }

    render();
    if (machine.halted) {
      pauseRun();
      setPower(machine.fault ? "fault" : "halted", machine.fault ? "FAULT" : "HALT");
      render();
      return;
    }
    animationId = requestAnimationFrame(runFrame);
  }

  function handleSpeedChange(event) {
    const button = event.target.closest("button[data-speed]");
    if (!button) {
      return;
    }
    Array.from(refs.speedControl.querySelectorAll("button")).forEach(function (item) {
      item.classList.toggle("active", item === button);
    });
    const value = button.dataset.speed;
    speed = value === "max" ? "max" : Number(value);
  }

  function loadInput() {
    pauseRun();
    machine.setInput(refs.inputBuffer.value);
    render();
  }

  function clearOutput() {
    machine.outputBytes = [];
    lastOutputSignature = "";
    renderOutput();
    renderControls();
  }

  function applyWatchAddress() {
    const text = refs.watchAddress.value.trim();
    let value;
    if (/^0x[0-9a-f]+$/i.test(text)) {
      value = parseInt(text.slice(2), 16);
    } else if (/^[0-9a-f]+$/i.test(text)) {
      value = parseInt(text, 16);
    } else {
      value = Number(text);
    }
    if (!Number.isFinite(value)) {
      refs.watchAddress.select();
      return;
    }
    watchStart = Math.max(0, Math.min(machine.memorySize - 4, Math.floor(value / 4) * 4));
    refs.watchAddress.value = Subleq.hex32(watchStart);
    renderTables();
  }

  function runDiagnostics() {
    const summary = window.runSubleqSelfTests();
    refs.diagnosticResult.className = summary.failed === 0 ? "pass" : "fail";
    refs.diagnosticResult.textContent = summary.passed + " / " + (summary.passed + summary.failed) + " TESTS PASS";
    if (summary.failed > 0) {
      const firstFailure = summary.results.find((result) => !result.ok);
      refs.stateReason.textContent = "SELF-TEST / " + firstFailure.name + " / " + firstFailure.detail;
    }
  }

  function render() {
    renderMachine();
    renderOutput();
    renderTables();
    renderControls();
  }

  function renderMachine() {
    const state = machine.status();
    refs.machineState.textContent = state;
    refs.machineState.className = machine.fault ? "fault" : machine.reason === "exit" ? "exit" : "";

    if (machine.fault) {
      refs.stateReason.textContent = machine.fault;
    } else if (machine.reason === "exit") {
      refs.stateReason.textContent = "EXIT PORT -2 / CODE " + machine.exitCode;
    } else if (machine.reason === "halt") {
      refs.stateReason.textContent = "C < 0 / MACHINE STOPPED";
    } else if (sourceDirty) {
      refs.stateReason.textContent = "SOURCE CHANGED";
    } else if (machine.steps === 0) {
      refs.stateReason.textContent = "PROGRAM LOADED";
    } else {
      refs.stateReason.textContent = "NEXT FETCH 0x" + Subleq.hex32(machine.pc);
    }

    refs.pcValue.textContent = "0x" + Subleq.hex32(machine.pc);
    refs.stepValue.textContent = Number(machine.steps).toLocaleString("en-US");
    refs.exitValue.textContent = machine.exitCode === null
      ? "--"
      : machine.exitCode + " / 0x" + machine.exitCode.toString(16).toUpperCase().padStart(2, "0");
    const totalMemory = formatMemory(machine.memorySize);
    const compactMemory = totalMemory.replace(" MiB", "M").replace(" KiB", "K");
    refs.memoryValue.textContent = assembledProgram
      ? assembledProgram.image.length + "B / " + compactMemory
      : compactMemory;
    refs.memoryValue.title = assembledProgram
      ? assembledProgram.image.length + " byte image / " + totalMemory
      : totalMemory;

    refs.latchA.textContent = formatLatch(machine.ir.a);
    refs.latchB.textContent = formatLatch(machine.ir.b);
    refs.latchC.textContent = formatLatch(machine.ir.c);
    refs.latchVA.textContent = formatLatch(machine.ir.va);
    refs.latchVB.textContent = formatLatch(machine.ir.vb);
    refs.latchResult.textContent = formatLatch(machine.ir.result);
    refs.branchState.textContent = branchLabel(machine.ir);

    refs.sourceMeta.textContent = assembledProgram
      ? assembledProgram.image.length + " B / " + assembledProgram.sourceMap.length + " INSTRUCTIONS"
      : "NO IMAGE";

    if (!running) {
      if (machine.fault) {
        setPower("fault", "FAULT");
      } else if (sourceDirty) {
        setPower("dirty", "EDIT");
      } else if (machine.reason === "exit" || machine.reason === "halt") {
        setPower("halted", "HALT");
      } else if (machine.steps > 0) {
        setPower("paused", "PAUSED");
      } else {
        setPower("ready", "READY");
      }
    }
  }

  function branchLabel(ir) {
    if (ir.kind === "idle") {
      return "IDLE";
    }
    if (ir.kind === "input") {
      return "INPUT / NEXT 0x" + Subleq.hex32(ir.target);
    }
    if (ir.kind === "output") {
      return "OUTPUT / NEXT 0x" + Subleq.hex32(ir.target);
    }
    if (ir.kind === "exit") {
      return "EXIT";
    }
    if (ir.result !== null && (ir.result | 0) <= 0) {
      return (ir.c & 0x80000000)
        ? "BRANCH / HALT"
        : "BRANCH / 0x" + Subleq.hex32(ir.target);
    }
    return "FALL THROUGH / 0x" + Subleq.hex32(ir.target);
  }

  function renderOutput() {
    const signature = machine.outputBytes.length + ":" + machine.outputBytes.slice(-24).join(",");
    if (signature !== lastOutputSignature) {
      refs.outputText.textContent = formatOutput(machine.outputBytes);
      refs.emptyOutput.classList.toggle("hidden", machine.outputBytes.length > 0);
      lastOutputSignature = signature;
    }
  }

  function formatOutput(bytes) {
    let text = "";
    for (let i = 0; i < bytes.length; i += 1) {
      const byte = bytes[i];
      if (byte === 10) {
        text += "\n";
      } else if (byte === 13) {
        text += "\r";
      } else if (byte === 9) {
        text += "\t";
      } else if (byte >= 32 && byte <= 126) {
        text += String.fromCharCode(byte);
      } else if (byte === 0) {
        text += "\\0";
      } else {
        text += "\\x" + Subleq.hexByte(byte);
      }
    }
    return text;
  }

  function renderTables() {
    renderCodeTable();
    renderMemoryTable();
  }

  function renderCodeTable() {
    const rows = machine.disassembleAround(machine.pc, 4, 8);
    refs.codeBody.replaceChildren();
    if (rows.length === 0) {
      appendEmptyRow(refs.codeBody, 4, "NO FETCH WINDOW");
      refs.codeRange.textContent = "OUT OF RANGE";
      return;
    }

    rows.forEach(function (row) {
      const tr = document.createElement("tr");
      if (row.current) {
        tr.className = "current";
      }
      appendCell(tr, "0x" + Subleq.hex32(row.address), "address");
      appendCell(tr, formatOperand(row.a), "a-operand");
      appendCell(tr, formatOperand(row.b), "b-operand");
      appendCell(tr, formatOperand(row.c), "c-operand");
      refs.codeBody.appendChild(tr);
    });

    refs.codeRange.textContent =
      "0x" + Subleq.hex32(rows[0].address) + "..0x" + Subleq.hex32(rows[rows.length - 1].address + 11);
  }

  function renderMemoryTable() {
    const rows = machine.memoryWords(watchStart, WATCH_WORDS);
    refs.memoryBody.replaceChildren();
    if (rows.length === 0) {
      appendEmptyRow(refs.memoryBody, 4, "NO MEMORY WINDOW");
      refs.watchRange.textContent = "OUT OF RANGE";
      return;
    }

    rows.forEach(function (row) {
      const tr = document.createElement("tr");
      appendCell(tr, "0x" + Subleq.hex32(row.address), "address");
      appendCell(tr, "0x" + Subleq.hex32(row.word), "word");
      appendCell(
        tr,
        Subleq.hexByte(row.byte0) + " " +
          Subleq.hexByte(row.byte1) + " " +
          Subleq.hexByte(row.byte2) + " " +
          Subleq.hexByte(row.byte3),
        "bytes"
      );
      appendCell(
        tr,
        Subleq.printableByte(row.byte0) +
          Subleq.printableByte(row.byte1) +
          Subleq.printableByte(row.byte2) +
          Subleq.printableByte(row.byte3),
        "ascii"
      );
      refs.memoryBody.appendChild(tr);
    });

    const end = rows[rows.length - 1].address + 3;
    refs.watchRange.textContent =
      "0x" + Subleq.hex32(watchStart) + "..0x" + Subleq.hex32(end);
  }

  function appendCell(row, text, className) {
    const cell = document.createElement("td");
    cell.textContent = text;
    if (className) {
      cell.className = className;
    }
    row.appendChild(cell);
  }

  function appendEmptyRow(body, columns, text) {
    const row = document.createElement("tr");
    const cell = document.createElement("td");
    cell.colSpan = columns;
    cell.textContent = text;
    cell.className = "address";
    row.appendChild(cell);
    body.appendChild(row);
  }

  function renderControls() {
    refs.runButton.textContent = running ? "PAUSE" : "RUN";
    refs.runButton.classList.toggle("active", running);
    refs.runButton.setAttribute("aria-pressed", running ? "true" : "false");
    refs.clearOutputButton.disabled = machine.outputBytes.length === 0;
  }

  function formatLatch(value) {
    if (value === null || value === undefined) {
      return "--------";
    }
    return "0x" + Subleq.hex32(value);
  }

  function formatOperand(value) {
    if (value === Subleq.IO_INPUT) {
      return "-1";
    }
    if (value === Subleq.IO_EXIT) {
      return "-2";
    }
    return Subleq.hex32(value);
  }

  function formatMemory(value) {
    if (value >= 1024 * 1024) {
      const mib = value / (1024 * 1024);
      return (Number.isInteger(mib) ? mib : mib.toFixed(1)) + " MiB";
    }
    if (value >= 1024) {
      const kib = value / 1024;
      return (Number.isInteger(kib) ? kib : kib.toFixed(1)) + " KiB";
    }
    return value + " B";
  }

  init();
})();
