\ A recursive-descent expression interpreter implemented in Forth.

here
49 , 50 , 43 , 51 , 42 , 52 , 45 , 53 , 0 ,
constant source

variable pos
variable ch
variable term-op
variable expr-op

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
    parse-number ;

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

source pos !
expr . cr
bye
