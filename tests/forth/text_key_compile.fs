\ Compile text read directly from key into a runtime word.

here 16 allot constant token-buffer
here 2 allot constant target-name

variable stream-done
variable ch
variable token-len
variable token-index
variable is-number
variable sign
variable target

: whitespace? ( char -- flag )
    dup 32 =
    swap dup 10 =
    swap dup 13 =
    swap 9 =
    | | | ;

: next-token
    key ch !
    begin ch @ whitespace? while
        key ch !
    repeat
    0 token-len !
    ch @ 59 = if
        -1 stream-done !
    else
        begin
            ch @ whitespace? 0=
            ch @ 59 <> &
            ch @ 0 <> &
        while
            ch @ token-buffer token-len @ cells + !
            token-len @ 1 + token-len !
            key ch !
        repeat
        ch @ 59 = if -1 stream-done ! then
        ch @ 10 = if -1 stream-done ! then
        ch @ 0 = if -1 stream-done ! then
    then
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

: compile-token
    number-token? if
        parse-number target @ swap compile-lit
    else
        target @ token-buffer token-len @ search-name
        if compile-xt else drop then
    then ;

: compile-key-stream ( target -- )
    target !
    0 stream-done !
    next-token
    begin stream-done @ 0= while
        compile-token
        next-token
    repeat ;

107 make-target constant streamed
streamed compile-key-stream
2 3 + 4 * ;
streamed execute print cr
bye
