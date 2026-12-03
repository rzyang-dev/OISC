\ Tokenize and compile a text source into a new Forth word.

here
50 , 32 , 51 , 32 , 43 , 32 , 52 , 32 , 42 , 0 ,
constant source

here
99 , 111 , 109 , 112 , 105 , 108 , 101 , 100 , 0 ,
constant compiled-name
compiled-name 8 new-word constant compiled-id

here 32 allot constant token-buffer

variable src
variable pos
variable ch
variable token-len
variable target
variable token-index
variable is-number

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
    0 token-index !
    begin
        token-index @ token-len @ <
    while
        token-buffer token-index @ cells + @
        dup 48 >= swap 57 <= &
        if else 0 is-number ! then
        token-index @ 1 + token-index !
    repeat
    token-len @ 0 = if 0 is-number ! then
    is-number @ ;

: parse-number
    0
    0 token-index !
    begin
        token-index @ token-len @ <
    while
        10 * token-buffer token-index @ cells + @ 48 - +
        token-index @ 1 + token-index !
    repeat ;

: compile-token
    number-token? if
        parse-number target @ swap compile-lit
    else
        target @ token-buffer token-len @ search-name
        if compile-xt else drop drop then
    then ;

: compile-text
    0 pos !
    next-token
    begin token-len @ while
        compile-token
        next-token
    repeat ;

source src !
compiled-id target !
compile-text
compiled-id execute print cr
bye
