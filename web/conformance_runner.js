"use strict";

const Subleq = require("./engine.js");
const examples = require("./examples.js");

const cases = examples.map((example) => {
  const program = Subleq.assemble(example.source);
  const machine = new Subleq.SubleqMachine(program.memorySize);
  machine.load(program);
  machine.setInput("");
  machine.run(1000000);
  return {
    id: example.id,
    source: example.source,
    image: Buffer.from(program.image).toString("base64"),
    memorySize: program.memorySize,
    entry: program.entry,
    output: Buffer.from(machine.outputBytes).toString("base64"),
    exitCode: machine.exitCode,
    reason: machine.reason,
    steps: machine.steps
  };
});

process.stdout.write(JSON.stringify(cases));
