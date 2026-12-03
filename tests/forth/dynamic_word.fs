\ Create and compile dictionary words at runtime.

here 116 , 119 , 105 , 99 , 101 , 0 ,
constant twice-name
twice-name 5 new-word constant twice-id

' dup constant xt-dup
' + constant xt-add
twice-id xt-dup compile-xt
twice-id xt-add compile-xt
21 twice-id execute print cr

here 97 , 110 , 115 , 119 , 101 , 114 , 0 ,
constant answer-name
answer-name 6 new-word constant answer-id
answer-id 42 compile-lit
answer-id execute print cr

word-count print cr
bye
