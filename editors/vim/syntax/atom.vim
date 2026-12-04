if exists("b:current_syntax")
    finish
endif

syntax keyword atomStatement const func return pass use as export break continue yield
syntax keyword atomConditional if elif else
syntax keyword atomRepeat while for in
syntax keyword atomException try catch finally throw
syntax keyword atomOperator and or not
syntax keyword atomConstant null true false
syntax keyword atomType i8 i16 i32 i64 u8 u16 u32 u64 f32 f64 bool char string
syntax keyword atomType array dict table function range packed layout module ptr cstring void coroutine library file task channel socket process database
syntax keyword atomBuiltin get set add remove find count copy clear create convert type read write print assert
syntax match atomNumber /\<0[xX][0-9a-fA-F]\+\|\<0[bB][01]\+\|\<\d\+\%(\.\d\+\)\?\%([eE][+-]\?\d\+\)\?/
syntax match atomEscape /\\\%([nrt0\\'{}]\|u{[0-9a-fA-F]\+}\)/ contained
syntax region atomInterpolation start=/{/ end=/}/ contains=TOP,atomBraces contained
syntax region atomBraces start=/{/ end=/}/ contains=TOP,atomBraces contained
syntax region atomString start=/'/ skip=/\\./ end=/'/ oneline contains=atomEscape,atomInterpolation
syntax region atomString start=/'''/ skip=/\\./ end=/'''/ contains=atomEscape,atomInterpolation
syntax match atomCharacter /'\%([^'\\{}]\|\\\%([nrt0\\'{}]\|u{[0-9a-fA-F]\+}\)\)'/
syntax match atomFunction /\<func\s\+\zs[A-Za-z_][A-Za-z0-9_]*/
syntax match atomComment /\/\/.*/
syntax region atomComment start=/\/\*/ end=/\*\// contains=atomComment

highlight default link atomStatement Statement
highlight default link atomConditional Conditional
highlight default link atomRepeat Repeat
highlight default link atomException Exception
highlight default link atomOperator Operator
highlight default link atomConstant Constant
highlight default link atomType Type
highlight default link atomBuiltin Function
highlight default link atomNumber Number
highlight default link atomEscape SpecialChar
highlight default link atomInterpolation Special
highlight default link atomString String
highlight default link atomCharacter Character
highlight default link atomFunction Function
highlight default link atomComment Comment

let b:current_syntax = "atom"
