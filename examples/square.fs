\ Target-side Forth: compile a word, then execute it.
: square
    dup *
;

7 square . cr
bye
