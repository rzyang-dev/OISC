\ Compile multi-line control flow read directly from key.

here 16 allot constant token-buffer
here 2 allot constant target-name
here 16 allot constant control-stack
here 16 allot constant control-kind
here 16 allot constant control-extra

here 98 , 101 , 103 , 105 , 110 , 0 , constant begin-name
here 119 , 104 , 105 , 108 , 101 , 0 , constant while-name
here 114 , 101 , 112 , 101 , 97 , 116 , 0 , constant repeat-name
here 117 , 110 , 116 , 105 , 108 , 0 , constant until-name
here 114 , 101 , 99 , 117 , 114 , 115 , 101 , 0 , constant recurse-name
here 58 , 0 , constant colon-name
here 59 , 0 , constant semicolon-name
here 118 , 97 , 114 , 105 , 97 , 98 , 108 , 101 , 0 ,
constant variable-name
here 99 , 111 , 110 , 115 , 116 , 97 , 110 , 116 , 0 ,
constant constant-name
here 105 , 102 , 0 , constant if-name
here 101 , 108 , 115 , 101 , 0 , constant else-name
here 116 , 104 , 101 , 110 , 0 , constant then-name

variable stream-done
variable ch
variable stop-char
variable saw-stop
variable token-len
variable token-index
variable is-number
variable sign
variable target
variable control-depth
variable in-definition
variable current-word
variable patch
variable current
variable marker-begin
variable marker-while
variable marker-repeat
variable marker-until
variable marker-recurse
variable marker-colon
variable marker-semicolon
variable marker-variable
variable marker-constant
variable marker-if
variable marker-else
variable marker-then

: whitespace? ( char -- flag )
    dup 32 =
    swap dup 10 =
    swap dup 13 =
    swap 9 =
    | | | ;

: next-token
    key ch !
    begin
        ch @ whitespace?
        ch @ 92 =
        |
        ch @ 40 =
        |
    while
        ch @ 92 = if
            key ch !
            begin ch @ 0 <> ch @ 10 <> & while
                key ch !
            repeat
        else
            ch @ 40 = if
                key ch !
                begin ch @ 0 <> ch @ 41 <> & while
                    key ch !
                repeat
                ch @ 0 = if abort then
            then
        then
        key ch !
    repeat
    0 token-len !
    ch @ stop-char @ = if
        -1 saw-stop !
        -1 stream-done !
    else
        begin
            ch @ whitespace? 0=
            ch @ stop-char @ <> &
            ch @ 0 <> &
        while
            token-len @ 15 >= if abort then
            ch @ token-buffer token-len @ cells + !
            token-len @ 1 + token-len !
            key ch !
        repeat
        ch @ stop-char @ = if
            -1 saw-stop !
            -1 stream-done !
        then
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

: push-control ( kind value extra -- )
    control-depth @ 16 >= if abort then
    control-extra control-depth @ cells + !
    control-stack control-depth @ cells + !
    control-kind control-depth @ cells + !
    control-depth @ 1 + control-depth ! ;

: top-kind
    control-depth @ 0= if abort then
    control-kind control-depth @ 1 - cells + @ ;

: top-value
    control-depth @ 0= if abort then
    control-stack control-depth @ 1 - cells + @ ;

: top-extra
    control-depth @ 0= if abort then
    control-extra control-depth @ 1 - cells + @ ;

: set-top-kind ( kind -- )
    control-depth @ 0= if abort then
    control-kind control-depth @ 1 - cells + ! ;

: set-top-value ( value -- )
    control-depth @ 0= if abort then
    control-stack control-depth @ 1 - cells + ! ;

: set-top-extra ( value -- )
    control-depth @ 0= if abort then
    control-extra control-depth @ 1 - cells + ! ;

: compile-if
    target @ 3 compile-op
    target @ code-length patch !
    target @ 0 compile-value
    1 patch @ 0 push-control ;

: compile-else
    top-kind 1 = 0= if abort then
    target @ 4 compile-op
    target @ code-length patch !
    target @ 0 compile-value
    target @ code-length current !
    target @ top-value current @ patch-code
    2 set-top-kind
    patch @ set-top-value ;

: compile-then
    top-kind 1 =
    top-kind 2 =
    |
    0= if abort then
    target @ code-length current !
    target @ top-value current @ patch-code
    control-depth @ 1 - control-depth ! ;

: compile-begin
    3 target @ code-length 0 push-control ;

: compile-while
    top-kind 3 = 0= if abort then
    target @ 3 compile-op
    target @ code-length patch !
    target @ 0 compile-value
    4 set-top-kind
    patch @ set-top-extra ;

: compile-repeat
    top-kind 4 = 0= if abort then
    target @ 4 compile-op
    target @ top-value compile-value
    target @ code-length current !
    target @ top-extra current @ patch-code
    control-depth @ 1 - control-depth ! ;

: compile-until
    top-kind 3 = 0= if abort then
    target @ 3 compile-op
    target @ top-value compile-value
    control-depth @ 1 - control-depth ! ;

: compile-recurse
    target @ target @ compile-xt ;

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
                dup marker-begin @ = if
                    drop compile-begin
                else
                    dup marker-while @ = if
                        drop compile-while
                    else
                        dup marker-repeat @ = if
                            drop compile-repeat
                        else
                            dup marker-until @ = if
                                drop compile-until
                            else
                                dup marker-recurse @ = if
                                    drop compile-recurse
                                else
                                    target @ swap compile-xt
                                then
                            then
                        then
                    then
                then
            then
        then
    then ;

: compile-token
    number-token? if
        parse-number target @ swap compile-lit
    else
        token-buffer token-len @ search-name
        if compile-known else drop abort then
    then ;

: compile-key-stream ( target -- )
    target !
    59 stop-char !
    0 stream-done !
    0 saw-stop !
    0 control-depth !
    next-token
    begin
        stream-done @ 0=
        token-len @ 0= not
        &
    while
        compile-token
        stream-done @ if
            0 token-len !
        else
            next-token
        then
    repeat
    saw-stop @ 0= if abort then
    control-depth @ 0= not if abort then ;

: begin-definition
    in-definition @ if abort then
    next-token
    token-len @ 0= if abort then
    token-buffer token-len @ search-name
    if drop abort then
    token-buffer token-len @ new-word current-word !
    current-word @ target !
    0 control-depth !
    -1 in-definition ! ;

: make-variable
    in-definition @ if abort then
    next-token
    token-len @ 0= if abort then
    token-buffer token-len @ search-name
    if drop abort then
    token-buffer token-len @ new-word current-word !
    current-word @ here compile-lit
    1 allot ;

: make-constant
    in-definition @ if abort then
    next-token
    token-len @ 0= if abort then
    token-buffer token-len @ search-name
    if drop abort then
    token-buffer token-len @ new-word current-word !
    next-token
    number-token? 0= if abort then
    parse-number current-word @ swap compile-lit ;

: end-definition
    in-definition @ 0= if abort then
    control-depth @ 0= not if abort then
    0 in-definition ! ;

: program-token
    token-buffer token-len @ search-name
    if
        dup marker-colon @ = if
            drop begin-definition
        else
            dup marker-semicolon @ = if
                drop end-definition
            else
                dup marker-variable @ = if
                    drop make-variable
                else
                    dup marker-constant @ = if
                        drop make-constant
                    else
                        in-definition @ if
                            compile-known
                        else
                            drop abort
                        then
                    then
                then
            then
        then
    else
        in-definition @ 0= if abort then
        compile-token
    then ;

: compile-program
    125 stop-char !
    0 stream-done !
    0 saw-stop !
    0 in-definition !
    next-token
    begin
        stream-done @ 0=
        token-len @ 0= not
        &
    while
        program-token
        next-token
    repeat
    saw-stop @ 0= if abort then
    in-definition @ if abort then ;

\ Create control markers after all compiler words are defined.
begin-name 5 new-word marker-begin !
while-name 5 new-word marker-while !
repeat-name 6 new-word marker-repeat !
until-name 5 new-word marker-until !
recurse-name 7 new-word marker-recurse !
colon-name 1 new-word marker-colon !
semicolon-name 1 new-word marker-semicolon !
variable-name 8 new-word marker-variable !
constant-name 8 new-word marker-constant !
if-name 2 new-word marker-if !
else-name 4 new-word marker-else !
then-name 4 new-word marker-then !
\ END KEY COMPILER

107 make-target constant streamed
streamed compile-key-stream
1 if
0 5 begin dup while swap over + swap 1 - repeat drop print cr
else
99 print cr
then
\ Ignore a line comment inside the compiled source.
( Parenthesized words are ignored too. )
0 -4 begin dup while swap over + swap -1 - repeat drop print cr
0 4 begin swap over + swap 1 - dup 0= until drop print cr
0 -3 begin swap over + swap -1 - dup 0= until drop print cr
2 3 + 4 * ;
streamed execute print cr

108 make-target constant recursive
recursive compile-key-stream
dup if 1 - recurse 10 + else drop 42 then ;
3 recursive execute print cr

compile-program
: twice 2 * ;
: answer 21 twice ;
variable counter
: init-counter 5 counter ! ;
: bump counter @ 1 + dup counter ! ;
constant base 35
: add-base base + ;
}
answer print cr
init-counter bump bump counter @ print cr
7 add-base print cr
bye
