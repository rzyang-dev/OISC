\ A recursive-descent expression interpreter implemented in Forth.

here
49 , 50 , 43 , 40 , 51 , 42 , 52 , 41 , 45 , 53 , 0 ,
constant source
here
45 , 51 , 43 , 49 , 48 , 0 ,
constant source2

variable pos
variable ch
variable term-op
variable expr-op
variable expr-xt

: peek pos @ @ ;
: advance pos @ cell+ pos ! ;
: skip-spaces begin peek 32 = while advance repeat ;

: digit?
    ch @ 48 >=
    ch @ 57 <=
    & ;

: parse-number
    0
    begin
        peek ch !
        digit?
    while
        10 * ch @ 48 - +
        advance
    repeat ;

: factor
    skip-spaces
    peek ch !
    ch @ 45 = if
        advance
        recurse negate
    else
        ch @ 40 = if
            advance
            expr-xt @ execute
            skip-spaces
            advance
        else
            parse-number
        then
    then ;

: term
    factor
    begin
        skip-spaces peek ch !
        ch @ 42 = ch @ 47 = |
    while
        ch @ term-op !
        advance
        factor
        term-op @ 42 = if * else / then
    repeat ;

: expr
    term
    begin
        skip-spaces peek ch !
        ch @ 43 = ch @ 45 = |
    while
        ch @ expr-op !
        advance
        term
        expr-op @ 43 = if + else - then
    repeat ;

' expr expr-xt !
source pos !
expr print cr
source2 pos !
expr print cr
bye
