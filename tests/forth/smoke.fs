\ Tiny Forth smoke test.

: square dup * ;
5 square . cr

1 2 3 + + . cr
65 emit cr

variable counter
42 counter ! counter @ . cr

: magnitude dup 0< if negate then ;
-7 magnitude . cr

: countdown
    begin
        dup . 1 - dup 0=
    until
    drop ;
3 countdown cr

bye
