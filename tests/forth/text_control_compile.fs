\ Compile text with negative literals and if/else/then in Forth.

here
48 , 32 , 53 , 32 , 60 , 32 , 105 , 102 , 32 , 52 , 50 , 32 ,
101 , 108 , 115 , 101 , 32 , 55 , 32 , 116 , 104 , 101 , 110 , 0 ,
constant source1

here
48 , 32 , 48 , 32 , 60 , 32 , 105 , 102 , 32 , 45 , 51 , 32 ,
101 , 108 , 115 , 101 , 32 , 45 , 55 , 32 , 116 , 104 , 101 , 110 , 0 ,
constant source2

here
49 , 32 , 105 , 102 , 32 , 48 , 32 , 105 , 102 , 32 , 49 , 48 , 32 ,
101 , 108 , 115 , 101 , 32 , 52 , 50 , 32 , 116 , 104 , 101 , 110 , 32 ,
101 , 108 , 115 , 101 , 32 , 55 , 32 , 116 , 104 , 101 , 110 , 0 ,
constant source3

here 99 , 111 , 110 , 116 , 114 , 111 , 108 , 49 , 0 ,
constant target1-name
here 99 , 111 , 110 , 116 , 114 , 111 , 108 , 50 , 0 ,
constant target2-name
here 110 , 101 , 115 , 116 , 101 , 100 , 0 ,
constant target3-name
here 105 , 102 , 0 ,
constant if-name
here 101 , 108 , 115 , 101 , 0 ,
constant else-name
here 116 , 104 , 101 , 110 , 0 ,
constant then-name

here 32 allot constant token-buffer
here 16 allot constant control-stack
here 16 allot constant control-kind

variable src
variable pos
variable ch
variable token-len
variable token-index
variable is-number
variable sign
variable target
variable control-depth
variable patch-index
variable current-len
variable marker-if
variable marker-else
variable marker-then

: source-char
    src @ pos @ cells + @ ;

: next-token
    begin
        source-char ch !
        ch @ 32 =
    while
        pos @ 1 + pos !
    repeat
    0 token-len !
    begin
        source-char ch !
        ch @ 0 <>
        ch @ 32 <>
        &
    while
        ch @ token-buffer token-len @ cells + !
        token-len @ 1 + token-len !
        pos @ 1 + pos !
    repeat
    token-buffer token-len @ cells + 0 swap ! ;

: number-token?
    -1 is-number !
    1 sign !
    0 token-index !
    token-buffer @ 45 = if
        -1 sign !
        1 token-index !
    then
    token-index @ token-len @ >= if 0 is-number ! then
    begin
        token-index @ token-len @ <
    while
        token-buffer token-index @ cells + @
        dup 48 >= swap 57 <= &
        if else 0 is-number ! then
        token-index @ 1 + token-index !
    repeat
    is-number @ ;

: parse-number
    0
    0 token-index !
    sign @ -1 = if 1 token-index ! then
    begin
        token-index @ token-len @ <
    while
        10 * token-buffer token-index @ cells + @ 48 - +
        token-index @ 1 + token-index !
    repeat
    sign @ * ;

: push-control
    swap dup control-stack control-depth @ cells + !
    control-kind control-depth @ cells + !
    control-depth @ 1 + control-depth ! ;

: top-control
    control-stack control-depth @ 1 - cells + @ ;

: compile-if
    target @ 3 compile-op
    target @ code-length patch-index !
    target @ 0 compile-value
    patch-index @ 1 push-control ;

: compile-else
    target @ 4 compile-op
    target @ code-length patch-index !
    target @ 0 compile-value
    target @ code-length current-len !
    target @ top-control current-len @ patch-code
    patch-index @ control-stack control-depth @ 1 - cells + ! ;

: compile-then
    target @ code-length current-len !
    target @ top-control current-len @ patch-code
    control-depth @ 1 - control-depth ! ;

: compile-known
    dup marker-if @ = if
        drop compile-if
    else
        dup marker-else @ = if
            drop compile-else
        else
            dup marker-then @ = if
                drop compile-then
            else
                target @ swap compile-xt
            then
        then
    then ;

: compile-token
    number-token? if
        parse-number target @ swap compile-lit
    else
        token-buffer token-len @ search-name
        if compile-known else drop then
    then ;

: compile-text ( source target -- )
    target !
    src !
    0 pos !
    0 control-depth !
    next-token
    begin token-len @ while
        compile-token
        next-token
    repeat ;

\ Create control markers only after all compiler words are defined.
if-name 2 new-word marker-if !
else-name 4 new-word marker-else !
then-name 4 new-word marker-then !
target1-name 8 new-word constant target1
target2-name 8 new-word constant target2
target3-name 6 new-word constant target3

source1 target1 compile-text
target1 execute print cr
source2 target2 compile-text
target2 execute print cr
source3 target3 compile-text
target3 execute print cr
bye
