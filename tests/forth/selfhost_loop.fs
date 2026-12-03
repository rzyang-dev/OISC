\ Compile and execute a backward-branching loop entirely in Forth.

\ -1=+, -2=*, -3=dup, -4=drop, -5==, -6=-,
\ -10=swap, -11=begin, -12=until, 999=end.
here
1 , 4 , -11 , -10 , 2 , -2 , -10 , 1 , -6 ,
-3 , 0 , -5 , -12 , -4 , 999 ,
constant source

variable compile-src
variable compile-out
variable loop-start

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
            dup -10 = if
                drop 10 ,
            else
                dup -11 = if
                    drop
                    here loop-start !
                else
                    dup -12 = if
                        drop
                        8 ,
                        loop-start @ ,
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

source compile-source constant code

variable ip

: fetch-cell
    ip @ @
    ip @ cell+ ip ! ;

: run-code ( code-address -- )
    ip !
    begin
        fetch-cell dup 0 <>
    while
        dup 1 = if drop fetch-cell
        else dup 2 = if drop +
        else dup 3 = if drop *
        else dup 4 = if drop dup
        else dup 5 = if drop drop
        else dup 6 = if drop =
        else dup 7 = if drop -
        else dup 8 = if
            drop
            fetch-cell
            swap
            if drop else ip ! then
        else dup 10 = if drop swap
        else drop
        then then then then then then then then then
    repeat
    drop ;

code run-code print cr
bye
