\ Compile and execute a tiny stack VM entirely in Forth.

\ Source tokens: positive = literal, -1 = +, -2 = *,
\ -3 = dup, -4 = drop, 999 = end.
here
2 , 3 , -1 , 4 , -2 , 999 ,
constant source1
here
7 , -3 , -2 , 999 ,
constant source2

variable compile-src
variable compile-out

: compile-source ( source -- code-address )
    compile-src !
    here compile-out !
    begin
        compile-src @ @ dup 999 <>
    while
        dup 0 >= if
            1 ,
            ,
        else
            negate 1 + ,
        then
        compile-src @ cell+ compile-src !
    repeat
    drop
    0 ,
    compile-out @ ;

source1 compile-source constant code1
source2 compile-source constant code2

variable ip

: fetch-cell
    ip @ @
    ip @ cell+ ip ! ;

: run-code ( code-address -- )
    ip !
    begin
        fetch-cell dup 0 <>
    while
        dup 1 = if
            drop fetch-cell
        else
            dup 2 = if
                drop +
            else
                dup 3 = if
                    drop *
                else
                    dup 4 = if
                        drop dup
                    else
                        dup 5 = if
                            drop drop
                        else
                            drop
                        then
                    then
                then
            then
        then
    repeat
    drop ;

code1 run-code print cr
code2 run-code print cr
bye
