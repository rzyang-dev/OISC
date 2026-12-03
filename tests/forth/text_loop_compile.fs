\ Compile while/repeat and until loops from text into runtime words.

here
48 , 32 , 53 , 32 , 98 , 101 , 103 , 105 , 110 , 32 , 100 , 117 , 112 , 32 ,
119 , 104 , 105 , 108 , 101 , 32 , 115 , 119 , 97 , 112 , 32 , 111 , 118 , 101 ,
114 , 32 , 43 , 32 , 115 , 119 , 97 , 112 , 32 , 49 , 32 , 45 , 32 , 114 , 101 ,
112 , 101 , 97 , 116 , 32 , 100 , 114 , 111 , 112 , 0 ,
constant source-while-pos

here
48 , 32 , 45 , 52 , 32 , 98 , 101 , 103 , 105 , 110 , 32 , 100 , 117 , 112 , 32 ,
119 , 104 , 105 , 108 , 101 , 32 , 115 , 119 , 97 , 112 , 32 , 111 , 118 , 101 ,
114 , 32 , 43 , 32 , 115 , 119 , 97 , 112 , 32 , 45 , 49 , 32 , 45 , 32 , 114 ,
101 , 112 , 101 , 97 , 116 , 32 , 100 , 114 , 111 , 112 , 0 ,
constant source-while-neg

here
48 , 32 , 52 , 32 , 98 , 101 , 103 , 105 , 110 , 32 , 115 , 119 , 97 , 112 , 32 ,
111 , 118 , 101 , 114 , 32 , 43 , 32 , 115 , 119 , 97 , 112 , 32 , 49 , 32 , 45 ,
32 , 100 , 117 , 112 , 32 , 48 , 61 , 32 , 117 , 110 , 116 , 105 , 108 , 32 ,
100 , 114 , 111 , 112 , 0 ,
constant source-until-pos

here
48 , 32 , 45 , 51 , 32 , 98 , 101 , 103 , 105 , 110 , 32 , 115 , 119 , 97 , 112 ,
32 , 111 , 118 , 101 , 114 , 32 , 43 , 32 , 115 , 119 , 97 , 112 , 32 , 45 , 49 ,
32 , 45 , 32 , 100 , 117 , 112 , 32 , 48 , 61 , 32 , 117 , 110 , 116 , 105 , 108 ,
32 , 100 , 114 , 111 , 112 , 0 ,
constant source-until-neg

here 16 allot constant token-buffer
here 2 allot constant target-name

variable src
variable pos
variable ch
variable token-len
variable token-index
variable is-number
variable sign
variable target
variable loop-start
variable while-patch
variable end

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

: make-target ( first-char -- word-id )
    target-name !
    0 target-name cell+ !
    target-name 1 new-word ;

: token-is ( length first-char -- flag )
    swap token-len @ =
    swap token-buffer @ =
    & ;

: compile-begin
    target @ code-length loop-start ! ;

: compile-while
    target @ 3 compile-op
    target @ code-length while-patch !
    target @ 0 compile-value ;

: compile-repeat
    target @ 4 compile-op
    target @ loop-start @ compile-value
    target @ code-length end !
    target @ while-patch @ end @ patch-code ;

: compile-until
    target @ 3 compile-op
    target @ loop-start @ compile-value ;

: compile-known
    5 98 token-is if
        compile-begin
        -1
    else
        5 119 token-is if
            compile-while
            -1
        else
            6 114 token-is if
                compile-repeat
                -1
            else
                5 117 token-is if
                    compile-until
                    -1
                else
                    0
                then
            then
        then
    then ;

: compile-token
    number-token? if
        parse-number target @ swap compile-lit
    else
        compile-known
        if
        else
            target @ token-buffer token-len @ search-name
            if compile-xt else drop then
        then
    then ;

: compile-text ( source target -- )
    target !
    src !
    0 pos !
    next-token
    begin token-len @ while
        compile-token
        next-token
    repeat ;

\ Use one-character names in a reusable name buffer.
97 make-target constant target-while-pos
98 make-target constant target-while-neg
99 make-target constant target-until-pos
100 make-target constant target-until-neg

source-while-pos target-while-pos compile-text
source-while-neg target-while-neg compile-text
source-until-pos target-until-pos compile-text
source-until-neg target-until-neg compile-text

target-while-pos execute print cr
target-while-neg execute print cr
target-until-pos execute print cr
target-until-neg execute print cr
bye
