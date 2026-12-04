(function (root, factory) {
  if (typeof module === "object" && module.exports) {
    module.exports = factory();
  } else {
    root.OISC_TRACE_EXAMPLES = factory();
  }
})(typeof globalThis !== "undefined" ? globalThis : this, function () {
  "use strict";
  return [
    {
      id: "fifo",
      name: "FIFO handshake / exit 42",
      description: "Two streams rendezvous through a capacity-3 channel.",
      source: "web/traces/fifo.ndjson",
      ndjson: [
        "{\"format\":\"oisc-stream-trace-v1\",\"type\":\"meta\",\"model\":3,\"streams\":2,\"strict_channels\":false,\"links\":[{\"source\":1,\"target\":0,\"channel\":3,\"capacity\":3}]}",
        "{\"seq\":1,\"type\":\"step\",\"stream\":0,\"retired\":0,\"pc\":\"00:000000\",\"a\":4278190273,\"b\":24,\"c\":12}",
        "{\"seq\":2,\"type\":\"wait\",\"direction\":\"recv\",\"stream\":0,\"peer\":1,\"channel\":3,\"value\":0,\"queue_depth\":0,\"capacity\":3,\"retired\":0,\"pc\":\"00:000000\"}",
        "{\"seq\":3,\"type\":\"step\",\"stream\":1,\"retired\":0,\"pc\":\"01:000000\",\"a\":16777244,\"b\":4278190272,\"c\":16777228}",
        "{\"seq\":4,\"type\":\"transfer\",\"direction\":\"send\",\"stream\":1,\"peer\":0,\"channel\":3,\"value\":42,\"queue_depth\":1,\"capacity\":3,\"retired\":1,\"pc\":\"01:000000\"}",
        "{\"seq\":5,\"type\":\"wake\",\"direction\":\"recv\",\"stream\":0,\"peer\":1,\"channel\":3,\"value\":42,\"queue_depth\":0,\"capacity\":3,\"retired\":2,\"pc\":\"00:000000\"}",
        "{\"seq\":6,\"type\":\"transfer\",\"direction\":\"recv\",\"stream\":0,\"peer\":1,\"channel\":3,\"value\":42,\"queue_depth\":0,\"capacity\":3,\"retired\":2,\"pc\":\"00:000000\"}",
        "{\"seq\":7,\"type\":\"step\",\"stream\":1,\"retired\":2,\"pc\":\"01:00000c\",\"a\":16777240,\"b\":16777240,\"c\":4294967295}",
        "{\"seq\":8,\"type\":\"halt\",\"stream\":1,\"retired\":3,\"pc\":\"01:00000c\"}",
        "{\"seq\":9,\"type\":\"step\",\"stream\":0,\"retired\":3,\"pc\":\"00:00000c\",\"a\":24,\"b\":4294967294,\"c\":24}",
        "{\"seq\":10,\"type\":\"exit\",\"stream\":0,\"code\":42,\"retired\":4}",
      ].join("\n")
    },
    {
      id: "deadlock",
      name: "Deadlock / opposing receives",
      description: "Both streams wait for the other; the scheduler reports deadlock.",
      source: "web/traces/deadlock.ndjson",
      ndjson: [
        "{\"format\":\"oisc-stream-trace-v1\",\"type\":\"meta\",\"model\":3,\"streams\":2,\"strict_channels\":false,\"links\":[]}",
        "{\"seq\":1,\"type\":\"step\",\"stream\":0,\"retired\":0,\"pc\":\"00:000000\",\"a\":4278190081,\"b\":24,\"c\":4294967295}",
        "{\"seq\":2,\"type\":\"wait\",\"direction\":\"recv\",\"stream\":0,\"peer\":1,\"channel\":0,\"value\":0,\"queue_depth\":0,\"capacity\":1,\"retired\":0,\"pc\":\"00:000000\"}",
        "{\"seq\":3,\"type\":\"step\",\"stream\":1,\"retired\":0,\"pc\":\"00:00000c\",\"a\":4278190080,\"b\":24,\"c\":4294967295}",
        "{\"seq\":4,\"type\":\"wait\",\"direction\":\"recv\",\"stream\":1,\"peer\":0,\"channel\":0,\"value\":0,\"queue_depth\":0,\"capacity\":1,\"retired\":0,\"pc\":\"00:00000c\"}",
        "{\"seq\":5,\"type\":\"deadlock-wait\",\"direction\":\"recv\",\"stream\":0,\"peer\":1,\"channel\":0,\"pc\":\"00:000000\"}",
        "{\"seq\":6,\"type\":\"deadlock-wait\",\"direction\":\"recv\",\"stream\":1,\"peer\":0,\"channel\":0,\"pc\":\"00:00000c\"}",
        "{\"seq\":7,\"type\":\"deadlock\"}",
      ].join("\n")
    },
    {
      id: "error",
      name: "Strict topology / rejected recv",
      description: "An undeclared receive fails before a mailbox can be created.",
      source: "web/traces/error.ndjson",
      ndjson: [
        "{\"format\":\"oisc-stream-trace-v1\",\"type\":\"meta\",\"model\":3,\"streams\":2,\"strict_channels\":true,\"links\":[]}",
        "{\"seq\":1,\"type\":\"step\",\"stream\":0,\"retired\":0,\"pc\":\"00:000000\",\"a\":4278190081,\"b\":24,\"c\":12}",
        "{\"seq\":2,\"type\":\"error\",\"kind\":\"undeclared-channel\",\"stream\":0,\"pc\":\"00:000000\",\"message\":\"strict channels: undeclared recv stream=0 peer=1 channel=0\"}",
      ].join("\n")
    },
  ];
});
