\ Test dictionary, recursion, execution tokens and data allocation.

: countdown
    begin
        dup while
        dup . 1 -
    repeat
    drop cr ;
5 countdown

: sumdown
    dup 0= if
        drop 0
    else
        dup 1 - recurse +
    then ;
7 sumdown . cr

: square dup * ;
' square 9 swap execute . cr

here 42 , here swap - . cr
here 3 allot here swap - . cr

10 constant ten
ten . cr

bye
