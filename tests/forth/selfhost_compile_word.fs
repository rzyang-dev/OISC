\ Compile a new dictionary word from a token array, in Forth.

' + constant xt-add
' * constant xt-mul

here
2 , 3 , xt-add , 4 , xt-mul , 999 ,
constant source

here
99 , 111 , 109 , 112 , 105 , 108 , 101 , 100 , 0 ,
constant compiled-name
compiled-name 8 new-word constant compiled-id

variable src
variable target-word

: compile-source ( source word-id -- )
    target-word !
    src !
    begin
        src @ @ dup 999 <>
    while
        dup 0 >= if
            target-word @ swap compile-lit
        else
            target-word @ swap compile-xt
        then
        src @ cell+ src !
    repeat
    drop ;

source compiled-id compile-source
compiled-id execute print cr
bye
