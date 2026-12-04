"use strict";

const fs = require("fs");
const path = require("path");
const Streams = require("./streams.js");
const examples = require("./trace-examples.js");

function assert(condition, message) {
  if (!condition) {
    throw new Error(message);
  }
}

function snapshotsFor(source) {
  const trace = Streams.parseTrace(source, "self-test");
  return {
    trace: trace,
    snapshots: Streams.buildSnapshots(trace)
  };
}

examples.forEach((example) => {
  const source = fs.readFileSync(
    path.join(__dirname, "..", example.source),
    "utf8"
  ).trimEnd();
  assert(
    example.ndjson === source,
    `${example.id}: embedded trace differs from ${example.source}`
  );
});

const fifo = snapshotsFor(
  examples.find((example) => example.id === "fifo").ndjson
);
assert(fifo.trace.meta.streams === 2, "FIFO trace stream count mismatch");
assert(fifo.snapshots.length === 10, "FIFO snapshot count mismatch");
assert(fifo.snapshots.at(-1).exitCode === 42, "FIFO did not exit 42");
assert(!fifo.snapshots.at(-1).deadlock, "FIFO falsely reported deadlock");

const deadlock = snapshotsFor(
  examples.find((example) => example.id === "deadlock").ndjson
);
assert(deadlock.snapshots.at(-1).deadlock, "deadlock trace was not detected");

const errorSource = fs.readFileSync(
  path.join(__dirname, "traces", "error.ndjson"),
  "utf8"
);
const error = snapshotsFor(errorSource);
assert(error.snapshots.at(-1).errored, "error trace was not detected");
assert(
  error.snapshots.at(-1).status.reason.startsWith("UNDECLARED-CHANNEL /"),
  "error kind mismatch"
);

console.log("PASS stream trace parser");
console.log("PASS generated trace examples");
console.log("PASS FIFO playback snapshots");
console.log("PASS deadlock snapshots");
console.log("PASS strict topology error snapshots");
console.log("5 passed, 0 failed");
