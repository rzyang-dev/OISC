\ Build a threaded program at runtime and execute it.

: square dup * ;
: show . cr ;

here
' square ,
' show ,
-1 ,
constant program

variable ip

: run-code
    program ip !
    begin
        ip @ @ dup -1 <>
    while
        execute
        ip @ cell+ ip !
    repeat
    drop ;

9 run-code
bye
