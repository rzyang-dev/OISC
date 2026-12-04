(function (root, factory) {
  if (typeof module === "object" && module.exports) {
    module.exports = factory();
  } else {
    root.OISCStreamTraceLab = factory();
  }
})(typeof globalThis !== "undefined" ? globalThis : this, function () {
  "use strict";

  const FORMAT = "oisc-stream-trace-v1";
  const EVENT_TYPES = new Set([
    "step",
    "wait",
    "wake",
    "transfer",
    "halt",
    "exit",
    "error",
    "deadlock-wait",
    "deadlock"
  ]);
  const QUEUE_EVENT_TYPES = new Set(["wait", "wake", "transfer", "deadlock-wait"]);
  const MAX_EVENTS = 100000;
  const MAX_STREAMS = 64;
  const BASE_INTERVAL = 860;

  class TraceError extends Error {
    constructor(message, line) {
      super(line ? "line " + line + ": " + message : message);
      this.name = "TraceError";
      this.line = line || null;
    }
  }

  function fail(message, line) {
    throw new TraceError(message, line);
  }

  function isInteger(value) {
    return typeof value === "number" && Number.isSafeInteger(value);
  }

  function assertInteger(value, label, line, minimum) {
    if (!isInteger(value) || value < minimum) {
      fail(label + " must be an integer >= " + minimum, line);
    }
  }

  function assertDirection(event, line) {
    if (event.direction !== "send" && event.direction !== "recv") {
      fail("direction must be \"send\" or \"recv\"", line);
    }
  }

  function normalizeLink(link, streamCount, line) {
    if (!link || typeof link !== "object" || Array.isArray(link)) {
      fail("link must be an object", line);
    }
    assertInteger(link.source, "link.source", line, 0);
    assertInteger(link.target, "link.target", line, 0);
    assertInteger(link.channel, "link.channel", line, 0);
    assertInteger(link.capacity, "link.capacity", line, 1);
    if (link.source >= streamCount || link.target >= streamCount) {
      fail("link stream index is out of range", line);
    }
    return {
      source: link.source,
      target: link.target,
      channel: link.channel,
      capacity: link.capacity
    };
  }

  function channelKey(source, target, channel) {
    return String(source) + "-" + String(target) + "-" + String(channel);
  }

  function eventFlow(event) {
    if (!event || !QUEUE_EVENT_TYPES.has(event.type)) {
      return null;
    }
    const sending = event.direction === "send";
    return {
      source: sending ? event.stream : event.peer,
      target: sending ? event.peer : event.stream,
      channel: event.channel
    };
  }

  function collectChannels(meta, events) {
    const channels = new Map();

    function add(source, target, channel, capacity) {
      const key = channelKey(source, target, channel);
      const existing = channels.get(key);
      if (existing) {
        existing.capacity = Math.max(existing.capacity, capacity);
        return;
      }
      channels.set(key, {
        key: key,
        source: source,
        target: target,
        channel: channel,
        capacity: capacity,
        initialDepth: 0
      });
    }

    meta.links.forEach(function (link) {
      add(link.source, link.target, link.channel, link.capacity);
    });

    events.forEach(function (event) {
      const flow = eventFlow(event);
      if (!flow) {
        return;
      }
      const capacity = isInteger(event.capacity) && event.capacity > 0 ?
        event.capacity : 1;
      add(flow.source, flow.target, flow.channel, capacity);
    });

    return Array.from(channels.values()).sort(function (left, right) {
      return left.channel - right.channel ||
        left.source - right.source ||
        left.target - right.target;
    });
  }

  function validateEvent(event, streamCount, expectedSeq, line) {
    if (!event || typeof event !== "object" || Array.isArray(event)) {
      fail("event must be an object", line);
    }
    if (event.type === "meta") {
      fail("meta is only allowed on the first line", line);
    }
    if (!EVENT_TYPES.has(event.type)) {
      fail("unknown event type \"" + String(event.type) + "\"", line);
    }
    if (event.seq !== expectedSeq) {
      fail("expected seq " + expectedSeq + ", got " + String(event.seq), line);
    }
    if (event.stream != null) {
      assertInteger(event.stream, "stream", line, 0);
      if (event.stream >= streamCount) {
        fail("stream " + event.stream + " is out of range", line);
      }
    }
    if (event.peer != null) {
      assertInteger(event.peer, "peer", line, 0);
      if (event.peer >= streamCount) {
        fail("peer " + event.peer + " is out of range", line);
      }
    }
    if (event.retired != null) {
      assertInteger(event.retired, "retired", line, 0);
    }
    if (event.channel != null) {
      assertInteger(event.channel, "channel", line, 0);
    }
    if (event.capacity != null) {
      assertInteger(event.capacity, "capacity", line, 1);
    }
    if (event.queue_depth != null) {
      assertInteger(event.queue_depth, "queue_depth", line, 0);
      if (event.capacity != null && event.queue_depth > event.capacity) {
        fail("queue_depth exceeds capacity", line);
      }
    }

    if (event.type === "step" || event.type === "halt" ||
        event.type === "exit" || event.type === "error" ||
        event.type === "deadlock-wait") {
      if (event.stream == null) {
        fail(event.type + " requires stream", line);
      }
    }
    if (QUEUE_EVENT_TYPES.has(event.type)) {
      if (event.peer == null || event.channel == null) {
        fail(event.type + " requires peer and channel", line);
      }
      assertDirection(event, line);
    }
    if (event.type === "exit" && event.code != null &&
        (!isInteger(event.code) || event.code < -2147483648 ||
         event.code > 2147483647)) {
      fail("exit code must be a 32-bit integer", line);
    }
    if (event.type === "error") {
      if (event.kind !== "runtime" && event.kind !== "undeclared-channel") {
        fail("error kind must be \"runtime\" or \"undeclared-channel\"", line);
      }
      if (typeof event.pc !== "string" || event.pc.length === 0) {
        fail("error requires a pc string", line);
      }
      if (typeof event.message !== "string" || event.message.trim().length === 0) {
        fail("error requires a non-empty message", line);
      }
    }
  }

  function parseTrace(text, label) {
    if (typeof text !== "string") {
      fail("trace text must be a string");
    }
    const lines = text.replace(/^\uFEFF/, "").split(/\r?\n/);
    const parsed = [];
    const numbers = [];

    for (let index = 0; index < lines.length; index += 1) {
      const raw = lines[index].trim();
      if (!raw) {
        continue;
      }
      try {
        parsed.push(JSON.parse(raw));
        numbers.push(index + 1);
      } catch (error) {
        fail("invalid JSON: " + error.message, index + 1);
      }
    }

    if (parsed.length === 0) {
      fail("trace is empty");
    }

    const meta = parsed[0];
    const metaLine = numbers[0];
    if (!meta || meta.type !== "meta") {
      fail("trace must begin with a meta event", metaLine);
    }
    if (meta.format !== FORMAT) {
      fail("unexpected format \"" + String(meta.format) + "\"", metaLine);
    }
    if (meta.model !== 3) {
      fail("trace must target Model 3", metaLine);
    }
    assertInteger(meta.streams, "meta.streams", metaLine, 1);
    if (meta.streams > MAX_STREAMS) {
      fail("meta.streams exceeds " + MAX_STREAMS, metaLine);
    }
    if (meta.links != null && !Array.isArray(meta.links)) {
      fail("meta.links must be an array", metaLine);
    }

    const links = (meta.links || []).map(function (link) {
      return normalizeLink(link, meta.streams, metaLine);
    });
    const events = [];
    let expectedSeq = 1;

    for (let index = 1; index < parsed.length; index += 1) {
      const event = parsed[index];
      const line = numbers[index];
      validateEvent(event, meta.streams, expectedSeq, line);
      if (event.type === "error" && index !== parsed.length - 1) {
        fail("error must be the final event", line);
      }
      events.push(event);
      expectedSeq += 1;
    }

    if (events.length === 0) {
      fail("trace has no events after meta", metaLine);
    }
    if (events.length > MAX_EVENTS) {
      fail("trace exceeds " + MAX_EVENTS + " events", metaLine);
    }

    const normalizedMeta = {
      format: meta.format,
      type: "meta",
      model: meta.model,
      streams: meta.streams,
      strictChannels: meta.strict_channels === true,
      links: links
    };

    return {
      label: label || "Trace",
      raw: text,
      meta: normalizedMeta,
      events: events,
      channels: collectChannels(normalizedMeta, events)
    };
  }

  function formatHex32(value) {
    if (!isInteger(value)) {
      return String(value);
    }
    return "0x" + (value >>> 0).toString(16).toUpperCase().padStart(8, "0");
  }

  function padStream(stream) {
    return "S" + String(stream).padStart(2, "0");
  }

  function padChannel(channel) {
    return "CH" + String(channel).padStart(2, "0");
  }

  function queueText(depth, capacity) {
    return String(depth) + " / " + String(capacity);
  }

  function eventTone(event) {
    if (!event) {
      return "ready";
    }
    if (event.type === "error") {
      return "error";
    }
    if (event.type === "deadlock" || event.type === "deadlock-wait") {
      return "deadlock";
    }
    if (event.type === "wait" || event.type === "wake") {
      return event.type === "wake" ? "wake" : "wait";
    }
    if (event.type === "halt" || event.type === "exit") {
      return event.type;
    }
    return event.type;
  }

  function eventSummary(event) {
    const flow = eventFlow(event);
    const queue = flow && isInteger(event.queue_depth) && isInteger(event.capacity) ?
      " / Q" + queueText(event.queue_depth, event.capacity) : "";
    switch (event.type) {
    case "step":
      return padStream(event.stream) + " FETCH " + String(event.pc) +
        " / R" + String(event.retired);
    case "wait":
      return padStream(event.stream) + " " + String(event.direction).toUpperCase() +
        " " + padStream(event.peer) + " / " + padChannel(event.channel) + queue;
    case "wake":
      return padStream(event.stream) + " WAKE " + String(event.value) +
        " / " + padChannel(event.channel);
    case "transfer":
      return padStream(event.stream) + " " + String(event.direction).toUpperCase() +
        " " + String(event.value) + " / " + padChannel(event.channel) + queue;
    case "halt":
      return padStream(event.stream) + " HALT " + String(event.pc) +
        " / R" + String(event.retired);
    case "exit":
      return padStream(event.stream) + " EXIT " + String(event.code) +
        " / R" + String(event.retired);
    case "error":
      return padStream(event.stream) + " ERROR " +
        String(event.kind).toUpperCase() + " / " + String(event.message);
    case "deadlock-wait":
      return padStream(event.stream) + " BLOCK " +
        String(event.direction).toUpperCase() + " " + padStream(event.peer) +
        " / " + padChannel(event.channel);
    case "deadlock":
      return "NO RUNNABLE STREAM";
    default:
      return event.type;
    }
  }

  function cloneStreams(streams) {
    return streams.map(function (stream) {
      return Object.assign({}, stream);
    });
  }

  function cloneChannels(channels) {
    return channels.map(function (channel) {
      return Object.assign({}, channel);
    });
  }

  function findChannelState(channels, flow) {
    if (!flow) {
      return null;
    }
    const key = channelKey(flow.source, flow.target, flow.channel);
    return channels.find(function (channel) {
      return channel.key === key;
    }) || null;
  }

  function deriveSnapshotStatus(event, streams, deadlock, exitCode,
                                errored, errorKind, errorMessage) {
    if (errored) {
      return {
        label: "ERROR",
        tone: "fault",
        reason: String(errorKind).toUpperCase() + " / " + String(errorMessage)
      };
    }
    if (deadlock) {
      return {
        label: "DEADLOCK",
        tone: "deadlock",
        reason: "ALL STREAMS BLOCKED"
      };
    }
    if (exitCode != null) {
      return {
        label: "EXIT " + exitCode,
        tone: "exit",
        reason: "MACHINE EXIT / CODE " + exitCode
      };
    }
    const allDone = streams.every(function (stream) {
      return stream.state === "HALTED" || stream.state === "EXITED";
    });
    if (allDone) {
      return {
        label: "COMPLETE",
        tone: "halted",
        reason: "ALL STREAMS STOPPED"
      };
    }
    if (event.type === "halt") {
      return {
        label: "HALT",
        tone: "halted",
        reason: padStream(event.stream) + " STOPPED / SCHEDULER CONTINUES"
      };
    }
    if (event.type === "wait" || event.type === "deadlock-wait") {
      return {
        label: "WAITING",
        tone: "waiting",
        reason: padStream(event.stream) + " " +
          String(event.direction).toUpperCase() + " / " +
          padStream(event.peer) + " / " + padChannel(event.channel)
      };
    }
    return {
      label: "RUNNING",
      tone: "running",
      reason: eventSummary(event)
    };
  }

  function applyEvent(target, event, sequence) {
    const stream = event.stream != null ? target.streams[event.stream] : null;
    const flow = eventFlow(event);
    const channel = findChannelState(target.channels, flow);
    const tone = eventTone(event);

    if (event.retired != null) {
      target.retired = event.retired;
    }

    if (channel) {
      if (isInteger(event.capacity)) {
        channel.capacity = event.capacity;
      }
      if (isInteger(event.queue_depth)) {
        channel.depth = event.queue_depth;
      }
    }

    if (stream && event.pc != null) {
      stream.pc = event.pc;
    }
    if (stream && event.retired != null) {
      stream.retired = event.retired;
    }

    switch (event.type) {
    case "step":
      stream.state = "RUNNING";
      stream.note = "FETCH " + String(event.pc) +
        " / A " + formatHex32(event.a) +
        " / B " + formatHex32(event.b) +
        " / C " + formatHex32(event.c);
      break;
    case "wait":
      stream.state = event.direction === "send" ? "SEND WAIT" : "RECV WAIT";
      stream.note = "BLOCKED " + String(event.direction).toUpperCase() +
        " / " + padStream(event.peer) +
        " / " + padChannel(event.channel) +
        " / Q" + queueText(event.queue_depth, event.capacity);
      break;
    case "wake":
      stream.state = "RUNNABLE";
      stream.note = "WAKE / VALUE " + String(event.value) +
        " / " + padStream(event.peer) +
        " / " + padChannel(event.channel);
      break;
    case "transfer":
      stream.state = "RUNNING";
      stream.note = String(event.direction).toUpperCase() +
        " " + String(event.value) +
        " / " + padStream(event.peer) +
        " / " + padChannel(event.channel) +
        " / Q" + queueText(event.queue_depth, event.capacity);
      break;
    case "halt":
      stream.state = "HALTED";
      stream.note = "STREAM HALT / " + String(event.pc);
      break;
    case "exit":
      stream.state = "EXITED";
      stream.exitCode = event.code;
      stream.note = "MACHINE EXIT / CODE " + String(event.code);
      break;
    case "error":
      target.errored = true;
      target.errorKind = event.kind;
      target.errorMessage = event.message;
      target.deadlock = false;
      stream.state = "FAULTED";
      stream.note = "MACHINE ERROR / " + String(event.kind).toUpperCase() +
        " / " + String(event.message);
      target.streams.forEach(function (item) {
        if (item.id !== stream.id &&
            item.state !== "HALTED" &&
            item.state !== "EXITED" &&
            item.state !== "FAULTED") {
          item.state = "STOPPED";
          item.note = "MACHINE TERMINATED / NO DEADLOCK";
        }
      });
      break;
    case "deadlock-wait":
      stream.state = "BLOCKED";
      stream.note = "DEADLOCK WAIT / " +
        String(event.direction).toUpperCase() +
        " / " + padStream(event.peer) +
        " / " + padChannel(event.channel);
      break;
    case "deadlock":
      target.deadlock = true;
      target.streams.forEach(function (item) {
        if (item.state === "BLOCKED" ||
            item.state === "SEND WAIT" ||
            item.state === "RECV WAIT") {
          item.state = "DEADLOCKED";
          item.note = "WAITING / NO PROGRESS";
        }
      });
      break;
    default:
      break;
    }

    if (event.type === "exit") {
      target.exitCode = event.code == null ? 0 : event.code;
    }

    if (event.type === "deadlock" && !target.errored) {
      target.deadlock = true;
    }

    const status = deriveSnapshotStatus(
      event,
      target.streams,
      target.deadlock,
      target.exitCode,
      target.errored,
      target.errorKind,
      target.errorMessage
    );

    return {
      index: sequence,
      event: event,
      eventTone: tone,
      retired: target.retired,
      streams: cloneStreams(target.streams),
      channels: cloneChannels(target.channels),
      flow: flow,
      deadlock: target.deadlock,
      errored: target.errored,
      exitCode: target.exitCode,
      status: status
    };
  }

  function buildSnapshots(trace) {
    const target = {
      streams: Array.from({ length: trace.meta.streams }, function (_, index) {
        return {
          id: index,
          state: "RUNNABLE",
          pc: "--",
          retired: 0,
          exitCode: null,
          note: "READY / NO EVENT"
        };
      }),
      channels: trace.channels.map(function (channel) {
        return {
          key: channel.key,
          source: channel.source,
          target: channel.target,
          channel: channel.channel,
          capacity: channel.capacity,
          depth: channel.initialDepth
        };
      }),
      retired: 0,
      deadlock: false,
      errored: false,
      errorKind: null,
      errorMessage: null,
      exitCode: null
    };

    return trace.events.map(function (event, index) {
      return applyEvent(target, event, index);
    });
  }

  function validateExamples(examples) {
    if (!Array.isArray(examples) || examples.length === 0) {
      throw new Error("No built-in trace examples were found.");
    }
    return examples.map(function (example) {
      if (!example || typeof example.id !== "string" ||
          typeof example.name !== "string" ||
          typeof example.ndjson !== "string") {
        throw new Error("A built-in trace example is malformed.");
      }
      return example;
    });
  }

  const api = {
    FORMAT: FORMAT,
    TraceError: TraceError,
    parseTrace: parseTrace,
    buildSnapshots: buildSnapshots,
    eventSummary: eventSummary,
    eventTone: eventTone,
    eventFlow: eventFlow,
    channelKey: channelKey,
    formatHex32: formatHex32,
    padStream: padStream,
    padChannel: padChannel,
    queueText: queueText
  };

  if (typeof document === "undefined") {
    return api;
  }

  const examples = validateExamples(
    (typeof globalThis !== "undefined" ? globalThis.OISC_TRACE_EXAMPLES : null) || []
  );
  const CUSTOM_TRACE = "__custom";
  const refs = {
    powerState: document.getElementById("powerState"),
    powerText: document.getElementById("powerText"),
    traceSelect: document.getElementById("traceSelect"),
    fileInput: document.getElementById("fileInput"),
    importButton: document.getElementById("importButton"),
    editButton: document.getElementById("editButton"),
    ndjsonPanel: document.getElementById("ndjsonPanel"),
    ndjsonEditor: document.getElementById("ndjsonEditor"),
    ndjsonStatus: document.getElementById("ndjsonStatus"),
    ndjsonError: document.getElementById("ndjsonError"),
    closeEditorButton: document.getElementById("closeEditorButton"),
    loadTraceButton: document.getElementById("loadTraceButton"),
    previousButton: document.getElementById("previousButton"),
    playButton: document.getElementById("playButton"),
    playText: document.getElementById("playText"),
    nextButton: document.getElementById("nextButton"),
    timelineRange: document.getElementById("timelineRange"),
    tracePosition: document.getElementById("tracePosition"),
    traceClock: document.getElementById("traceClock"),
    rateControl: document.getElementById("rateControl"),
    traceFormat: document.getElementById("traceFormat"),
    machineChip: document.getElementById("machineChip"),
    machineState: document.getElementById("machineState"),
    machineReason: document.getElementById("machineReason"),
    streamCount: document.getElementById("streamCount"),
    channelCount: document.getElementById("channelCount"),
    eventCount: document.getElementById("eventCount"),
    retiredCount: document.getElementById("retiredCount"),
    fabricStage: document.getElementById("fabricStage"),
    channelLayer: document.getElementById("channelLayer"),
    streamLayer: document.getElementById("streamLayer"),
    channelLabelLayer: document.getElementById("channelLabelLayer"),
    deadlockOverlay: document.getElementById("deadlockOverlay"),
    channelManifest: document.getElementById("channelManifest"),
    channelManifestMeta: document.getElementById("channelManifestMeta"),
    eventSequence: document.getElementById("eventSequence"),
    eventHero: document.getElementById("eventHero"),
    eventType: document.getElementById("eventType"),
    eventIndex: document.getElementById("eventIndex"),
    eventStream: document.getElementById("eventStream"),
    eventPc: document.getElementById("eventPc"),
    eventRetired: document.getElementById("eventRetired"),
    eventChannel: document.getElementById("eventChannel"),
    eventFlow: document.getElementById("eventFlow"),
    eventQueue: document.getElementById("eventQueue"),
    eventDetail: document.getElementById("eventDetail"),
    eventLog: document.getElementById("eventLog"),
    logCount: document.getElementById("logCount"),
    loadStatus: document.getElementById("loadStatus")
  };

  let currentTrace = null;
  let snapshots = [];
  let currentIndex = 0;
  let playing = false;
  let timerId = null;
  let playbackRate = 1;
  let streamRefs = [];
  let channelCardRefs = new Map();
  let channelEdgeRefs = new Map();
  let channelTagRefs = new Map();
  let layoutFrame = null;
  let customOption = null;
  let scrollLogOnRender = true;

  function createElement(tag, className, text) {
    const element = document.createElement(tag);
    if (className) {
      element.className = className;
    }
    if (text != null) {
      element.textContent = text;
    }
    return element;
  }

  function populateExamples() {
    const placeholder = createElement("option", "", "Built-in trace");
    placeholder.value = "";
    placeholder.disabled = true;
    refs.traceSelect.appendChild(placeholder);

    examples.forEach(function (example) {
      const option = createElement("option", "", example.name);
      option.value = example.id;
      refs.traceSelect.appendChild(option);
    });

    customOption = createElement("option", "", "Imported trace");
    customOption.value = CUSTOM_TRACE;
    customOption.hidden = true;
    refs.traceSelect.appendChild(customOption);
  }

  function selectExample(id) {
    const example = examples.find(function (item) {
      return item.id === id;
    });
    if (!example) {
      return;
    }
    loadTrace(example.ndjson, example.name, id);
  }

  function selectCustom(label) {
    customOption.hidden = false;
    customOption.textContent = label || "Imported trace";
    customOption.value = CUSTOM_TRACE;
    refs.traceSelect.value = CUSTOM_TRACE;
  }

  function loadTrace(text, label, exampleId) {
    pausePlayback();
    try {
      const trace = parseTrace(text, label);
      const nextSnapshots = buildSnapshots(trace);
      currentTrace = trace;
      snapshots = nextSnapshots;
      currentIndex = 0;
      refs.ndjsonError.textContent = "";
      refs.loadStatus.className = "";
      refs.loadStatus.textContent = trace.events.length + " EVENTS LOADED";
      refs.ndjsonEditor.value = text;
      if (exampleId) {
        refs.traceSelect.value = exampleId;
      } else {
        selectCustom(label);
      }
      renderTraceStructure();
      renderCurrent(false);
      return true;
    } catch (error) {
      const message = error && error.message ? error.message : String(error);
      refs.ndjsonError.textContent = message;
      refs.loadStatus.className = "error";
      refs.loadStatus.textContent = "TRACE ERROR";
      setPower("fault", "FAULT");
      return false;
    }
  }

  function renderTraceStructure() {
    const meta = currentTrace.meta;
    refs.streamCount.textContent = String(meta.streams);
    refs.channelCount.textContent = String(currentTrace.channels.length);
    refs.eventCount.textContent = String(currentTrace.events.length);
    refs.traceFormat.textContent = "MODEL 3 / " +
      (meta.strictChannels ? "STRICT TOPOLOGY" : "DYNAMIC TOPOLOGY");
    refs.channelManifestMeta.textContent =
      currentTrace.channels.length + " DIRECTED QUEUE" +
      (currentTrace.channels.length === 1 ? "" : "S");
    refs.logCount.textContent =
      String(currentTrace.events.length).padStart(3, "0") + " EVENTS";
    refs.timelineRange.min = "0";
    refs.timelineRange.max = String(currentTrace.events.length - 1);
    refs.timelineRange.value = "0";

    buildStreamNodes();
    buildChannelCards();
    buildEventLog();
    window.requestAnimationFrame(layoutFabric);
  }

  function buildStreamNodes() {
    refs.streamLayer.replaceChildren();
    streamRefs = [];

    for (let stream = 0; stream < currentTrace.meta.streams; stream += 1) {
      const node = createElement("article", "stream-node");
      node.dataset.stream = String(stream);

      const header = createElement("header", "stream-node-header");
      const id = createElement("strong", "stream-id", String(stream).padStart(2, "0"));
      const idLabel = createElement("span", "stream-id-label", "STREAM");
      const state = createElement("span", "stream-state", "RUNNABLE");
      header.append(id, idLabel, state);

      const body = createElement("div", "stream-body");
      const pcReadout = createElement("dl", "stream-readout");
      pcReadout.append(
        createElement("dt", "", "PC"),
        createElement("dd", "stream-pc", "--")
      );
      const retiredReadout = createElement("dl", "stream-readout");
      retiredReadout.append(
        createElement("dt", "", "RETIRED"),
        createElement("dd", "stream-retired", "0")
      );
      body.append(pcReadout, retiredReadout);

      const note = createElement("div", "stream-note", "READY / NO EVENT");
      node.append(header, body, note);
      refs.streamLayer.appendChild(node);
      streamRefs.push({
        node: node,
        state: state,
        pc: pcReadout.querySelector("dd"),
        retired: retiredReadout.querySelector("dd"),
        note: note
      });
    }
  }

  function queueCells(depth, capacity) {
    const container = createElement("span", "queue-cells");
    const visible = Math.min(capacity, 12);
    for (let index = 0; index < visible; index += 1) {
      const cell = document.createElement("i");
      if (index < Math.min(depth, visible)) {
        cell.className = "filled";
      }
      container.appendChild(cell);
    }
    return container;
  }

  function buildChannelCards() {
    refs.channelManifest.replaceChildren();
    channelCardRefs = new Map();

    if (currentTrace.channels.length === 0) {
      refs.channelManifest.appendChild(
        createElement("div", "channel-card", "NO DECLARED OR OBSERVED CHANNELS")
      );
      return;
    }

    currentTrace.channels.forEach(function (channel) {
      const card = createElement("div", "channel-card");
      card.dataset.channelKey = channel.key;
      const id = createElement("span", "channel-card-id",
        padChannel(channel.channel));
      const flow = createElement("span", "channel-card-flow");
      const arrow = createElement("span", "flow-arrow", " -> ");
      flow.append(
        document.createTextNode(padStream(channel.source)),
        arrow,
        document.createTextNode(padStream(channel.target))
      );
      const queue = createElement("span", "channel-card-queue");
      const queueLabel = createElement("span", "", "QUEUE");
      const queueValue = createElement("strong", "", "0 / " + channel.capacity);
      const cells = queueCells(0, channel.capacity);
      queue.append(queueLabel, queueValue, cells);
      card.append(id, flow, queue);
      refs.channelManifest.appendChild(card);
      channelCardRefs.set(channel.key, {
        card: card,
        flow: flow,
        queueValue: queueValue,
        cells: cells,
        lastDepth: -1,
        lastCapacity: -1
      });
    });
  }

  function buildEventLog() {
    refs.eventLog.replaceChildren();
    currentTrace.events.forEach(function (event, index) {
      const item = document.createElement("li");
      item.dataset.index = String(index);
      const button = createElement("button");
      button.type = "button";
      button.dataset.index = String(index);
      button.title = "Jump to seq " + event.seq;
      const seq = createElement("span", "log-seq",
        String(event.seq).padStart(2, "0"));
      const type = createElement("span", "log-type",
        String(event.type).toUpperCase());
      type.dataset.tone = eventTone(event);
      const summary = createElement("span", "log-summary", eventSummary(event));
      button.append(seq, type, summary);
      item.appendChild(button);
      refs.eventLog.appendChild(item);
    });
  }

  function setPower(state, text) {
    refs.powerState.dataset.state = state;
    refs.powerText.textContent = text;
  }

  function setMachineChip(label, tone) {
    refs.machineChip.textContent = label;
    refs.machineChip.dataset.tone = tone;
    refs.machineState.textContent = label;
    refs.machineState.dataset.tone = tone;
  }

  function streamDisplayState(state) {
    switch (state) {
    case "RUNNING":
    case "RUNNABLE":
      return state;
    case "SEND WAIT":
    case "RECV WAIT":
    case "BLOCKED":
    case "DEADLOCKED":
      return state;
    default:
      return state || "READY";
    }
  }

  function setQueueCells(container, depth, capacity) {
    container.replaceChildren();
    const visible = Math.min(capacity, 12);
    for (let index = 0; index < visible; index += 1) {
      const cell = document.createElement("i");
      if (index < Math.min(depth, visible)) {
        cell.className = "filled";
      }
      container.appendChild(cell);
    }
  }

  function eventDetailItems(event, snapshot) {
    const items = [];
    function add(label, value) {
      items.push({ label: label, value: String(value) });
    }

    switch (event.type) {
    case "step":
      add("A", formatHex32(event.a));
      add("B", formatHex32(event.b));
      add("C", formatHex32(event.c));
      add("PC", event.pc);
      break;
    case "wait":
    case "wake":
    case "transfer":
      add("DIRECTION", String(event.direction).toUpperCase());
      add("PEER", padStream(event.peer));
      add("VALUE", formatHex32(event.value) + " / " + String(event.value));
      add("QUEUE", queueText(event.queue_depth, event.capacity));
      break;
    case "halt":
      add("PC", event.pc);
      add("RETIRED", event.retired);
      break;
    case "exit":
      add("EXIT CODE", event.code);
      add("RETIRED", event.retired);
      break;
    case "deadlock-wait":
      add("DIRECTION", String(event.direction).toUpperCase());
      add("PEER", padStream(event.peer));
      add("CHANNEL", padChannel(event.channel));
      add("PC", event.pc);
      break;
    case "deadlock": {
      const blocked = snapshot.streams.filter(function (stream) {
        return stream.state === "DEADLOCKED";
      });
      add("BLOCKED STREAMS", blocked.length);
      add("RUNNABLE STREAMS", 0);
      break;
    }
    case "error":
      add("KIND", String(event.kind).toUpperCase());
      add("MESSAGE", event.message);
      add("PC", event.pc);
      break;
    default:
      add("TYPE", event.type);
      break;
    }
    return items;
  }

  function renderEventDetail(event, snapshot) {
    refs.eventDetail.replaceChildren();
    if (event.type === "error") {
      const alert = createElement("div", "event-detail-alert");
      alert.append(
        createElement("strong", "", String(event.kind).toUpperCase()),
        createElement("span", "", event.message)
      );
      refs.eventDetail.appendChild(alert);
      return;
    }
    if (event.type === "deadlock") {
      const alert = createElement("div", "event-detail-alert");
      alert.append(
        createElement("strong", "", "NO PROGRESS POSSIBLE"),
        createElement("span", "", "Every remaining stream is blocked. The trace is complete.")
      );
      refs.eventDetail.appendChild(alert);
      return;
    }

    eventDetailItems(event, snapshot).forEach(function (item) {
      const row = createElement("div", "event-detail-item");
      row.append(
        createElement("span", "", item.label),
        createElement("code", "", item.value)
      );
      refs.eventDetail.appendChild(row);
    });
  }

  function renderCurrent(scrollLog) {
    if (!currentTrace || snapshots.length === 0) {
      return;
    }
    const snapshot = snapshots[currentIndex];
    const event = snapshot.event;
    const tone = snapshot.eventTone;

    refs.timelineRange.value = String(currentIndex);
    refs.tracePosition.textContent = "SEQ " +
      String(event.seq).padStart(2, "0") + " / " +
      String(snapshots.length).padStart(2, "0");
    refs.traceClock.textContent = "EVENT " +
      String(currentIndex + 1).padStart(2, "0") + " / " +
      String(snapshots.length).padStart(2, "0");
    refs.previousButton.disabled = currentIndex <= 0;
    refs.nextButton.disabled = currentIndex >= snapshots.length - 1;
    refs.playButton.classList.toggle("active", playing);
    refs.playButton.setAttribute("aria-pressed", playing ? "true" : "false");
    refs.playText.textContent = playing ? "PAUSE" : "PLAY";

    refs.eventSequence.textContent = "SEQ " + String(event.seq).padStart(2, "0");
    refs.eventHero.dataset.tone = tone;
    refs.eventType.textContent = String(event.type).toUpperCase();
    refs.eventIndex.textContent =
      String(currentIndex + 1).padStart(2, "0") + " / " +
      String(snapshots.length).padStart(2, "0");
    refs.eventStream.textContent = event.stream != null ?
      padStream(event.stream) : "--";
    const eventStream = event.stream != null ?
      snapshot.streams[event.stream] : null;
    refs.eventPc.textContent = event.pc != null ? event.pc :
      (eventStream ? eventStream.pc : "--");
    refs.eventRetired.textContent = String(
      event.retired != null ? event.retired : snapshot.retired
    );
    refs.eventChannel.textContent = event.channel != null ?
      padChannel(event.channel) : "--";
    refs.eventFlow.textContent = snapshot.flow ?
      padStream(snapshot.flow.source) + " -> " + padStream(snapshot.flow.target) : "--";
    refs.eventQueue.textContent = snapshot.flow &&
      isInteger(event.queue_depth) && isInteger(event.capacity) ?
      queueText(event.queue_depth, event.capacity) : "--";

    refs.retiredCount.textContent = String(snapshot.retired);
    refs.machineReason.textContent = snapshot.status.reason;
    setMachineChip(snapshot.status.label, snapshot.status.tone);
    setPower(
      playing ? "playing" : snapshot.status.tone,
      playing ? "PLAYING" : snapshot.status.label
    );
    if (!playing && snapshot.status.tone === "deadlock") {
      setPower("deadlock", "DEADLOCK");
    }

    snapshot.streams.forEach(function (stream) {
      const view = streamRefs[stream.id];
      if (!view) {
        return;
      }
      view.node.classList.toggle("is-active", event.stream === stream.id);
      view.node.classList.toggle("is-waiting",
        stream.state === "SEND WAIT" || stream.state === "RECV WAIT");
      view.node.classList.toggle("is-halted", stream.state === "HALTED");
      view.node.classList.toggle("is-exited", stream.state === "EXITED");
      view.node.classList.toggle("is-deadlocked", stream.state === "DEADLOCKED");
      view.node.classList.toggle("is-faulted", stream.state === "FAULTED");
      view.node.classList.toggle("is-stopped", stream.state === "STOPPED");
      view.state.textContent = streamDisplayState(stream.state);
      view.pc.textContent = stream.pc || "--";
      view.retired.textContent = String(stream.retired);
      view.note.textContent = stream.note;
    });

    snapshot.channels.forEach(function (channel) {
      const card = channelCardRefs.get(channel.key);
      const active = snapshot.flow &&
        channelKey(snapshot.flow.source, snapshot.flow.target,
          snapshot.flow.channel) === channel.key;
      const deadlocked = snapshot.deadlock;
      if (card) {
        card.card.classList.toggle("is-active", Boolean(active));
        card.card.classList.toggle("is-deadlocked", deadlocked);
        card.queueValue.textContent = queueText(channel.depth, channel.capacity);
        if (card.lastDepth !== channel.depth ||
            card.lastCapacity !== channel.capacity) {
          setQueueCells(card.cells, channel.depth, channel.capacity);
          card.lastDepth = channel.depth;
          card.lastCapacity = channel.capacity;
        }
      }
      const edge = channelEdgeRefs.get(channel.key);
      if (edge) {
        edge.classList.toggle("is-active", Boolean(active));
        edge.classList.toggle("is-deadlocked", deadlocked);
      }
      const tag = channelTagRefs.get(channel.key);
      if (tag) {
        tag.classList.toggle("is-active", Boolean(active));
        tag.classList.toggle("is-deadlocked", deadlocked);
        const queue = tag.querySelector(".channel-tag-queue");
        if (queue) {
          queue.textContent = "Q " + queueText(channel.depth, channel.capacity);
        }
      }
    });

    refs.deadlockOverlay.hidden = !snapshot.deadlock;
    refs.fabricStage.classList.toggle("is-deadlocked", snapshot.deadlock);
    renderEventDetail(event, snapshot);
    markCurrentLog(scrollLog !== false);
  }

  function markCurrentLog(shouldScroll) {
    const entries = refs.eventLog.querySelectorAll("li");
    entries.forEach(function (entry) {
      entry.classList.toggle("current",
        Number(entry.dataset.index) === currentIndex);
    });
    if (shouldScroll && entries[currentIndex]) {
      entries[currentIndex].scrollIntoView({
        block: "nearest",
        inline: "nearest"
      });
    }
  }

  function setCurrentIndex(index, options) {
    if (!currentTrace || snapshots.length === 0) {
      return;
    }
    const settings = options || {};
    const next = Math.max(0, Math.min(snapshots.length - 1, index));
    if (settings.pause !== false) {
      pausePlayback();
    }
    currentIndex = next;
    scrollLogOnRender = settings.scroll !== false;
    renderCurrent(scrollLogOnRender);
  }

  function schedulePlayback() {
    window.clearTimeout(timerId);
    if (!playing) {
      return;
    }
    timerId = window.setTimeout(function () {
      if (!playing) {
        return;
      }
      if (currentIndex >= snapshots.length - 1) {
        pausePlayback();
        renderCurrent(true);
        return;
      }
      currentIndex += 1;
      renderCurrent(true);
      if (snapshots[currentIndex].event.type === "error") {
        pausePlayback();
        renderCurrent(true);
        return;
      }
      schedulePlayback();
    }, BASE_INTERVAL / playbackRate);
  }

  function startPlayback() {
    if (!currentTrace || snapshots.length === 0) {
      return;
    }
    if (currentIndex >= snapshots.length - 1) {
      currentIndex = 0;
    }
    playing = true;
    renderCurrent(true);
    schedulePlayback();
  }

  function pausePlayback() {
    playing = false;
    window.clearTimeout(timerId);
    timerId = null;
    refs.playButton.classList.remove("active");
    refs.playButton.setAttribute("aria-pressed", "false");
    refs.playText.textContent = "PLAY";
  }

  function togglePlayback() {
    if (playing) {
      pausePlayback();
      renderCurrent(false);
    } else {
      startPlayback();
    }
  }

  function stepEvent(delta) {
    pausePlayback();
    setCurrentIndex(currentIndex + delta, {
      pause: false,
      scroll: true
    });
  }

  function setRate(rate) {
    playbackRate = rate;
    refs.rateControl.querySelectorAll("button").forEach(function (button) {
      button.classList.toggle("active", Number(button.dataset.rate) === rate);
    });
    if (playing) {
      schedulePlayback();
    }
  }

  function streamCenter(geometry) {
    return {
      x: geometry.left + geometry.width / 2,
      y: geometry.top + geometry.height / 2
    };
  }

  function rectanglePort(from, to) {
    const source = streamCenter(from);
    const target = streamCenter(to);
    let dx = target.x - source.x;
    let dy = target.y - source.y;
    let length = Math.sqrt(dx * dx + dy * dy);
    if (length < 0.001) {
      return {
        source: { x: source.x, y: from.top },
        target: { x: target.x, y: target.top }
      };
    }
    dx /= length;
    dy /= length;
    const sourceDistance = Math.min(
      Math.abs(dx) > 0.001 ? (from.width / 2) / Math.abs(dx) : Infinity,
      Math.abs(dy) > 0.001 ? (from.height / 2) / Math.abs(dy) : Infinity
    );
    const targetDistance = Math.min(
      Math.abs(dx) > 0.001 ? (to.width / 2) / Math.abs(dx) : Infinity,
      Math.abs(dy) > 0.001 ? (to.height / 2) / Math.abs(dy) : Infinity
    );
    return {
      source: {
        x: source.x + dx * sourceDistance,
        y: source.y + dy * sourceDistance
      },
      target: {
        x: target.x - dx * targetDistance,
        y: target.y - dy * targetDistance
      }
    };
  }

  function desktopPath(sourceGeometry, targetGeometry, edgeIndex) {
    const sourceCenter = streamCenter(sourceGeometry);
    const targetCenter = streamCenter(targetGeometry);
    if (sourceGeometry === targetGeometry) {
      const top = Math.max(8, sourceGeometry.top - 42);
      return {
        d: "M " + (sourceGeometry.left + sourceGeometry.width * 0.32).toFixed(1) +
          " " + sourceGeometry.top.toFixed(1) +
          " C " + (sourceGeometry.left + 12).toFixed(1) + " " + top.toFixed(1) +
          ", " + (sourceGeometry.left + sourceGeometry.width - 12).toFixed(1) +
          " " + top.toFixed(1) +
          ", " + (sourceGeometry.left + sourceGeometry.width * 0.68).toFixed(1) +
          " " + sourceGeometry.top.toFixed(1),
        label: {
          x: sourceGeometry.left + sourceGeometry.width / 2,
          y: top
        }
      };
    }

    const ports = rectanglePort(sourceGeometry, targetGeometry);
    const dx = targetCenter.x - sourceCenter.x;
    const dy = targetCenter.y - sourceCenter.y;
    const length = Math.max(0.001, Math.sqrt(dx * dx + dy * dy));
    const nx = -dy / length;
    const ny = dx / length;
    const middleX = (ports.source.x + ports.target.x) / 2;
    const middleY = (ports.source.y + ports.target.y) / 2;
    const sign = sourceGeometry.id < targetGeometry.id ? 1 : -1;
    const bend = (20 + (edgeIndex % 3) * 13) * sign;
    const controlX = middleX + nx * bend;
    const controlY = middleY + ny * bend;
    return {
      d: "M " + ports.source.x.toFixed(1) + " " + ports.source.y.toFixed(1) +
        " Q " + controlX.toFixed(1) + " " + controlY.toFixed(1) +
        " " + ports.target.x.toFixed(1) + " " + ports.target.y.toFixed(1),
      label: {
        x: (ports.source.x + 2 * controlX + ports.target.x) / 4,
        y: (ports.source.y + 2 * controlY + ports.target.y) / 4
      }
    };
  }

  function mobilePath(sourceGeometry, targetGeometry, edgeIndex, stageWidth) {
    const sourceX = sourceGeometry.left + sourceGeometry.width - 2;
    const targetX = targetGeometry.left + targetGeometry.width - 2;
    const sourceY = sourceGeometry.top + sourceGeometry.height * 0.62;
    const targetY = targetGeometry.top + targetGeometry.height * 0.38;
    const channelOffset = Math.min(28, edgeIndex * 7);
    const laneX = stageWidth - 8 - channelOffset;
    return {
      d: "M " + sourceX.toFixed(1) + " " + sourceY.toFixed(1) +
        " C " + laneX.toFixed(1) + " " + sourceY.toFixed(1) +
        ", " + laneX.toFixed(1) + " " + targetY.toFixed(1) +
        ", " + targetX.toFixed(1) + " " + targetY.toFixed(1),
      label: {
        x: laneX,
        y: (sourceY + targetY) / 2
      }
    };
  }

  function layoutFabric() {
    if (!currentTrace) {
      return;
    }
    const width = Math.max(280, refs.fabricStage.clientWidth);
    const streamTotal = currentTrace.meta.streams;
    const mobile = width <= 620;
    const nodeHeight = mobile ? 172 : 176;
    const geometries = [];

    if (mobile) {
      const nodeWidth = width - 50;
      const gap = streamTotal <= 2 ? 112 : 78;
      for (let index = 0; index < streamTotal; index += 1) {
        geometries.push({
          id: index,
          left: 8,
          top: 16 + index * (nodeHeight + gap),
          width: nodeWidth,
          height: nodeHeight
        });
      }
      refs.fabricStage.style.height =
        String(16 + streamTotal * nodeHeight +
          Math.max(0, streamTotal - 1) * gap + 16) + "px";
    } else if (streamTotal <= 2) {
      const nodeWidth = Math.min(302, Math.max(230, width * 0.32));
      const top = 126;
      const positions = streamTotal === 1 ?
        [width / 2 - nodeWidth / 2] :
        [20, width - nodeWidth - 20];
      positions.forEach(function (left, index) {
        geometries.push({
          id: index,
          left: left,
          top: top,
          width: nodeWidth,
          height: nodeHeight
        });
      });
      refs.fabricStage.style.height = "430px";
    } else if (streamTotal <= 4) {
      const nodeWidth = Math.min(260, Math.max(210, (width - 90) / 2));
      const radiusX = Math.max(40, (width - nodeWidth - 60) / 2);
      const centerX = width / 2;
      const centerY = 270;
      const radiusY = 104;
      for (let index = 0; index < streamTotal; index += 1) {
        const angle = -Math.PI / 2 + index * (Math.PI * 2 / streamTotal);
        geometries.push({
          id: index,
          left: centerX + Math.cos(angle) * radiusX - nodeWidth / 2,
          top: centerY + Math.sin(angle) * radiusY - nodeHeight / 2,
          width: nodeWidth,
          height: nodeHeight
        });
      }
      refs.fabricStage.style.height = "540px";
    } else {
      const columns = streamTotal > 12 ? 4 : 3;
      const outer = 24;
      const hGap = 18;
      const vGap = 42;
      const nodeWidth = Math.min(258,
        (width - outer * 2 - (columns - 1) * hGap) / columns);
      const rows = Math.ceil(streamTotal / columns);
      for (let index = 0; index < streamTotal; index += 1) {
        const column = index % columns;
        const row = Math.floor(index / columns);
        geometries.push({
          id: index,
          left: outer + column * (nodeWidth + hGap),
          top: 26 + row * (nodeHeight + vGap),
          width: nodeWidth,
          height: nodeHeight
        });
      }
      refs.fabricStage.style.height =
        String(26 + rows * nodeHeight + Math.max(0, rows - 1) * vGap + 26) + "px";
    }

    geometries.forEach(function (geometry) {
      const node = streamRefs[geometry.id].node;
      node.style.left = geometry.left + "px";
      node.style.top = geometry.top + "px";
      node.style.width = geometry.width + "px";
      node.style.height = geometry.height + "px";
    });

    buildChannelEdges(geometries, width, mobile);
    if (snapshots.length > 0) {
      renderCurrent(false);
    }
  }

  function svgElement(tag, attributes) {
    const element = document.createElementNS("http://www.w3.org/2000/svg", tag);
    Object.keys(attributes).forEach(function (name) {
      element.setAttribute(name, String(attributes[name]));
    });
    return element;
  }

  function buildChannelEdges(geometries, width, mobile) {
    refs.channelLayer.replaceChildren();
    refs.channelLabelLayer.replaceChildren();
    channelEdgeRefs = new Map();
    channelTagRefs = new Map();

    const height = refs.fabricStage.clientHeight;
    refs.channelLayer.setAttribute("viewBox", "0 0 " + width + " " + height);
    refs.channelLayer.setAttribute("width", String(width));
    refs.channelLayer.setAttribute("height", String(height));

    const defs = svgElement("defs", {});
    [
      { id: "arrow", color: "#536b62" },
      { id: "arrow-active", color: "#67c7cf" },
      { id: "arrow-deadlock", color: "#ef776d" }
    ].forEach(function (definition) {
      const marker = svgElement("marker", {
        id: definition.id,
        viewBox: "0 0 8 8",
        refX: 7,
        refY: 4,
        markerWidth: 7,
        markerHeight: 7,
        orient: "auto-start-reverse",
        markerUnits: "strokeWidth"
      });
      const path = svgElement("path", {
        d: "M 0 0 L 8 4 L 0 8 z",
        fill: definition.color
      });
      marker.appendChild(path);
      defs.appendChild(marker);
    });
    refs.channelLayer.appendChild(defs);

    currentTrace.channels.forEach(function (channel, index) {
      const source = geometries[channel.source];
      const target = geometries[channel.target];
      const path = mobile ?
        mobilePath(source, target, index, width) :
        desktopPath(source, target, index);

      const group = svgElement("g", {
        "class": "channel-edge",
        "data-channel-key": channel.key
      });
      const base = svgElement("path", {
        "class": "channel-path",
        d: path.d
      });
      const pulse = svgElement("path", {
        "class": "channel-pulse",
        d: path.d
      });
      group.append(base, pulse);
      refs.channelLayer.appendChild(group);
      channelEdgeRefs.set(channel.key, group);

      if (!mobile) {
        const tag = createElement("div", "channel-tag");
        tag.dataset.channelKey = channel.key;
        const hasReverse = currentTrace.channels.some(function (candidate) {
          return candidate.channel === channel.channel &&
            candidate.source === channel.target &&
            candidate.target === channel.source;
        });
        const labelOffset = hasReverse ?
          (channel.source < channel.target ? -28 : 28) : 0;
        tag.style.left = path.label.x + "px";
        tag.style.top = (path.label.y + labelOffset) + "px";
        const title = createElement("strong", "", padChannel(channel.channel));
        const flow = createElement("span", "", padStream(channel.source) +
          " -> " + padStream(channel.target) + " / CAP " + channel.capacity);
        const queue = createElement("span", "channel-tag-queue", "Q 0 / " + channel.capacity);
        tag.append(title, flow, queue);
        refs.channelLabelLayer.appendChild(tag);
        channelTagRefs.set(channel.key, tag);
      }
    });
  }

  function scheduleLayout() {
    window.cancelAnimationFrame(layoutFrame);
    layoutFrame = window.requestAnimationFrame(layoutFabric);
  }

  function toggleEditor(force, preserveDraft) {
    const shouldOpen = force == null ? refs.ndjsonPanel.hidden : force;
    refs.ndjsonPanel.hidden = !shouldOpen;
    refs.editButton.setAttribute("aria-expanded", shouldOpen ? "true" : "false");
    if (shouldOpen) {
      if (!preserveDraft) {
        refs.ndjsonEditor.value = currentTrace ? currentTrace.raw : "";
      }
      refs.ndjsonStatus.textContent = currentTrace ?
        currentTrace.events.length + " EVENTS / " +
        currentTrace.meta.streams + " STREAMS" : "NO TRACE";
      refs.ndjsonError.textContent = "";
      refs.ndjsonEditor.focus();
    }
  }

  function importFile(file) {
    if (!file) {
      return;
    }
    const reader = new FileReader();
    reader.addEventListener("load", function () {
      const text = typeof reader.result === "string" ? reader.result : "";
      refs.ndjsonEditor.value = text;
      refs.ndjsonStatus.textContent = file.name;
      const loaded = loadTrace(text, file.name);
      if (loaded) {
        toggleEditor(false);
      } else {
        toggleEditor(true, true);
      }
    });
    reader.addEventListener("error", function () {
      refs.ndjsonError.textContent = "Unable to read " + file.name;
      refs.loadStatus.className = "error";
      refs.loadStatus.textContent = "IMPORT FAILED";
    });
    reader.readAsText(file);
  }

  function isFormControl(element) {
    if (!element) {
      return false;
    }
    return element.matches("input, textarea, select, button, a");
  }

  function handleKeyDown(event) {
    if (isFormControl(document.activeElement)) {
      return;
    }
    if (event.key === " ") {
      event.preventDefault();
      togglePlayback();
    } else if (event.key === "ArrowLeft") {
      event.preventDefault();
      stepEvent(-1);
    } else if (event.key === "ArrowRight") {
      event.preventDefault();
      stepEvent(1);
    } else if (event.key === "Home") {
      event.preventDefault();
      pausePlayback();
      setCurrentIndex(0, { pause: false });
    } else if (event.key === "End") {
      event.preventDefault();
      pausePlayback();
      setCurrentIndex(snapshots.length - 1, { pause: false });
    }
  }

  function bindEvents() {
    refs.traceSelect.addEventListener("change", function () {
      if (refs.traceSelect.value !== CUSTOM_TRACE) {
        selectExample(refs.traceSelect.value);
      }
    });
    refs.importButton.addEventListener("click", function () {
      refs.fileInput.click();
    });
    refs.fileInput.addEventListener("change", function () {
      importFile(refs.fileInput.files && refs.fileInput.files[0]);
      refs.fileInput.value = "";
    });
    refs.editButton.addEventListener("click", function () {
      toggleEditor();
    });
    refs.closeEditorButton.addEventListener("click", function () {
      toggleEditor(false);
    });
    refs.loadTraceButton.addEventListener("click", function () {
      const loaded = loadTrace(refs.ndjsonEditor.value, "Pasted trace");
      if (loaded) {
        toggleEditor(false);
      }
    });
    refs.previousButton.addEventListener("click", function () {
      stepEvent(-1);
    });
    refs.nextButton.addEventListener("click", function () {
      stepEvent(1);
    });
    refs.playButton.addEventListener("click", togglePlayback);
    refs.timelineRange.addEventListener("input", function () {
      pausePlayback();
      setCurrentIndex(Number(refs.timelineRange.value), {
        pause: false,
        scroll: true
      });
    });
    refs.rateControl.addEventListener("click", function (event) {
      const button = event.target.closest("button[data-rate]");
      if (button) {
        setRate(Number(button.dataset.rate));
      }
    });
    refs.eventLog.addEventListener("click", function (event) {
      const button = event.target.closest("button[data-index]");
      if (!button) {
        return;
      }
      pausePlayback();
      setCurrentIndex(Number(button.dataset.index), {
        pause: false,
        scroll: true
      });
    });
    document.addEventListener("keydown", handleKeyDown);
    window.addEventListener("resize", scheduleLayout);
    window.addEventListener("beforeunload", pausePlayback);
    if (typeof ResizeObserver === "function") {
      const observer = new ResizeObserver(scheduleLayout);
      observer.observe(refs.fabricStage);
    }
  }

  function init() {
    populateExamples();
    bindEvents();
    const first = examples.find(function (example) {
      return example.id === "fifo";
    }) || examples[0];
    refs.traceSelect.value = first.id;
    loadTrace(first.ndjson, first.name, first.id);
  }

  init();
  return api;
});
