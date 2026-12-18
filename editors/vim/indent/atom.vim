if exists('b:did_indent')
    finish
endif
let b:did_indent = 1
setlocal indentexpr=AtomIndent()
setlocal indentkeys=o,O,0],0},0),!^F
let b:undo_indent = 'setlocal indentexpr< indentkeys<'

function! AtomIndent() abort
    let previous = prevnonblank(v:lnum - 1)
    if !previous
        return 0
    endif
    let text = getline(previous)
    let width = indent(previous)
    if synIDattr(synID(previous, max([1, strlen(text)]), 1), 'name') =~# 'String'
        return width
    endif
    let text = substitute(text, '\s*//.*$', '', '')
    let block = text =~# '^\s*\%(\%(export\s\+\)\?func\|if\|elif\|else\|while\|for\|try\|catch\|finally\)\>.*:\s*$'
    let opens = text =~# '[[{(]\s*$'
    let closes = getline(v:lnum) =~# '^\s*[]})]'

    if closes && !opens
        return max([0, width - shiftwidth()])
    endif
    if !closes && (block || opens)
        return width + shiftwidth()
    endif
    return width
endfunction
