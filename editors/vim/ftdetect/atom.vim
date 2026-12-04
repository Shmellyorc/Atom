augroup atom_source
    autocmd!
    autocmd BufRead,BufNewFile *.atom if getline(nextnonblank(1)) !~# '^\s*<\%(?xml\|feed\>\)' |
        \ setlocal filetype=atom |
        \ endif
augroup END
