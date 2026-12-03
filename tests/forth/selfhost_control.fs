\ Compile a tiny VM with control flow entirely in Forth.

\ -1=+, -2=*, -3=dup, -4=drop, -5==, -6=<,
\ -7=if, -8=else, -9=then, 999=end.
here
0 , 5 , -6 , -7 , 42 , -8 , 7 , -9 , 999 ,
constant source1
here
0 , 0 , -6 , -7 , 42 , -8 , 7 , -9 , 999 ,
constant source2

here
0 , 0 , 0 , 0 , 0 , 0 , 0 , 0 ,
0 , 0 , 0 , 0 , 0 , 0 , 0 , 0 ,
constant control-stack

variable compile-src
variable compile-out
variable patch-address
variable control-depth

: compile-source ( source -- code-address )
    compile-src !
    here compile-out !
    0 control-depth !
    begin
        compile-src @ @ dup 999 <>
    while
        dup 0 >= if
            1 ,
            ,
        else
            dup -7 = if
                drop
                8 ,
                here patch-address !
                0 ,
                patch-address @
                control-stack control-depth @ cells + !
                control-depth @ 1 + control-depth !
            else
                dup -8 = if
                    drop
                    9 ,
                    here patch-address !
                    0 ,
                    here
                    control-stack control-depth @ 1 - cells + @ !
                    patch-address @
                    control-stack control-depth @ 1 - cells + !
                else
                    dup -9 = if
                        drop
                        here
                        control-stack control-depth @ 1 - cells + @ !
                        control-depth @ 1 - control-depth !
                    else
                        negate 1 + ,
                    then
                then
            then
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
            dup 2 = if drop +
            else dup 3 = if drop *
            else dup 4 = if drop dup
            else dup 5 = if drop drop
            else dup 6 = if drop =
            else dup 7 = if drop <
            else dup 8 = if
                drop
                fetch-cell
                swap if drop else ip ! then
            else dup 9 = if
                drop
                fetch-cell ip !
            else drop
            then then then then then then then then then
    repeat
    drop ;

code1 run-code print cr
code2 run-code print cr
bye
