(function (root, factory) {
  if (typeof module === "object" && module.exports) {
    module.exports = factory();
  } else {
    root.SUBLEQ_EXAMPLES = factory();
  }
})(typeof globalThis !== "undefined" ? globalThis : this, function () {
  "use strict";

  return [
    {
      id: "return42",
      name: "Return 42",
      note: "One instruction exits through the repository's -2 port.",
      source: [
        "; Exit status is the low byte of ANSWER.",
        ".entry start",
        "",
        "start:",
        "    subleq ANSWER, -2",
        "",
        "ANSWER:",
        "    .word 42"
      ].join("\n")
    },
    {
      id: "hello",
      name: "Hello / output",
      note: "Writes a byte string through output port -1, then halts.",
      source: [
        "; Output port -1 emits mem[a] & 0xff.",
        ".entry start",
        "",
        "start:",
        "    subleq H, -1",
        "    subleq E, -1",
        "    subleq L, -1",
        "    subleq L2, -1",
        "    subleq O, -1",
        "    subleq NL, -1",
        "    subleq ZERO, ZERO, -1",
        "",
        "ZERO: .word 0",
        "H:    .byte 72, 0, 0, 0",
        "E:    .byte 69, 0, 0, 0",
        "L:    .byte 76, 0, 0, 0",
        "L2:   .byte 76, 0, 0, 0",
        "O:    .byte 79, 0, 0, 0",
        "NL:   .byte 10, 0, 0, 0"
      ].join("\n")
    },
    {
      id: "countdown",
      name: "Countdown loop",
      note: "A real branch loop decrements a counter and emits 321.",
      source: [
        "; Subtraction drives both the loop and the byte update.",
        ".entry start",
        "",
        "start:",
        "    subleq CHAR, -1",
        "    subleq ONE, COUNT, finish",
        "    subleq ONE, CHAR",
        "    subleq ZERO, ZERO, start",
        "",
        "finish:",
        "    subleq NL, -1",
        "    subleq ZERO, ZERO, -1",
        "",
        "COUNT: .word 3",
        "CHAR:  .word 51",
        "ONE:   .word 1",
        "ZERO:  .word 0",
        "NL:    .byte 10, 0, 0, 0"
      ].join("\n")
    }
  ];
});
