\ Compile source tokens into Forth execution tokens and run them.

' + constant xt-add
' * constant xt-mul
' dup constant xt-dup

\ Source tokens: positive=literal, -1=+, -2=*, -3=dup.
here
2 , 3 , -1 , 4 , -2 , 999 ,
constant source1
here
7 , -3 , -2 , 999 ,
constant source2

variable src
variable out

: compile-source ( source -- code-address )
    src !
    here out !
    begin
        src @ @ dup 999 <>
    while
        dup 0 >= if
            0 ,
            ,
        else
            dup -1 = if
                drop xt-add ,
            else
                dup -2 = if
                    drop xt-mul ,
                else
                    dup -3 = if
                        drop xt-dup ,
                    else
                        drop
                    then
                then
            then
        then
        src @ cell+ src !
    repeat
    drop
    999 ,
    out @ ;

source1 compile-source constant code1
source2 compile-source constant code2

variable ip

: fetch-cell
    ip @ @
    ip @ cell+ ip ! ;

: run-code ( code-address -- )
    ip !
    begin
        fetch-cell dup 999 <>
    while
        dup 0 = if
            drop fetch-cell
        else
            execute
        then
    repeat
    drop ;

code1 run-code print cr
code2 run-code print cr
bye
