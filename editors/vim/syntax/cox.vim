if exists("b:current_syntax")
    finish
endif

syntax case match
syntax keyword coxDeclaration export fn let var enum struct const test
syntax keyword coxImport use
syntax keyword coxConditional if else match or
syntax keyword coxRepeat for in while break continue
syntax keyword coxReturn return
syntax keyword coxLiteral none true false
syntax keyword coxType bool str unit map
syntax match coxType '\<\%(float\|int\)\>'
syntax match coxFunction '\<[a-z_][A-Za-z0-9_]*\>\ze\s*('
syntax match coxBuiltin '\<\%(print\|println\|assert\|len\|slice\|text\|repeat\|push\|get\|has\|keys\|values\|remove\|some\|int\|float\|parse_float\|parse_int\|csv_parse\|csv_encode\|read\|line\|args\|split\|trim\|contains\|join\|chr\|range\|flush\)\>\ze\s*('
syntax match coxNamespace '\<\%(math\|stats\|lists\|strings\|utf8\|path\)\>\ze\s*\.\s*[a-z_][A-Za-z0-9_]*\s*('
syntax match coxType '\<[A-Z][a-zA-Z0-9_]*\>'
syntax match coxConstant '\<[A-Z][0-9A-Z_]*\>'
syntax match coxNumber '\<\d\+\%(_\d\+\)*\>'
syntax match coxNumber '\<0[xX]\x\+\%(_\x\+\)*\>'
syntax match coxFloat '\v<\d(_?\d)*(\.\d(_?\d)*([eE][+-]?\d(_?\d)*)?|[eE][+-]?\d(_?\d)*)>'
syntax match coxOperator '|>\|\.\.\|=>\|->\|&&\|||\|[!<>=+*/%-]=\=\|?'

syntax keyword coxTodo TODO FIXME XXX NOTE contained
syntax match coxComment '//.*$' contains=coxTodo,@Spell
syntax region coxBlockComment start='/\*' end='\*/' contains=coxBlockComment,coxTodo,@Spell
syntax region coxString start=+"+ skip=+\\\\\|\\"+ end=+"+ oneline contains=coxEscape
syntax match coxEscape '\\\%([ntr0"\\]\|x\x\x\)' contained

highlight default link coxDeclaration Keyword
highlight default link coxImport Include
highlight default link coxConditional Conditional
highlight default link coxRepeat Repeat
highlight default link coxReturn Statement
highlight default link coxLiteral Constant
highlight default link coxType Type
highlight default link coxFunction Function
highlight default link coxBuiltin Function
highlight default link coxConstant Constant
highlight default link coxNumber Number
highlight default link coxFloat Float
highlight default link coxNamespace Include
highlight default link coxOperator Operator
highlight default link coxTodo Todo
highlight default link coxComment Comment
highlight default link coxBlockComment Comment
highlight default link coxString String
highlight default link coxEscape SpecialChar

let b:current_syntax = "cox"
