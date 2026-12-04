local root = assert(vim.env.ATOM_TEST_ROOT)
vim.opt.runtimepath:prepend(root .. '/editors/vim')
vim.opt.runtimepath:prepend(root .. '/editors/neovim')
vim.cmd('filetype plugin indent on')
vim.cmd('syntax enable')
vim.lsp.enable('atomls')

local file = vim.fn.tempname() .. '.atom'
vim.fn.writefile({
  'use math',
  'player = { name = \'Bob\', health = 100 }',
  'print(math.clamp(10, 0, 100))',
  'player.',
}, file)

local function run()
  vim.cmd.edit(file)
  assert(vim.bo.filetype == 'atom')
  assert(vim.bo.commentstring == '// %s')
  assert(vim.bo.indentexpr == 'AtomIndent()')
  assert(vim.wait(5000, function()
    local client = vim.lsp.get_clients({ name = 'atomls', bufnr = 0 })[1]
    return client and client.initialized
  end), 'AtomLS did not attach')
  local client = vim.lsp.get_clients({ name = 'atomls', bufnr = 0 })[1]
  assert(client:supports_method('textDocument/rename'))
  assert(client:supports_method('textDocument/formatting'))
  local params = { textDocument = { uri = vim.uri_from_bufnr(0) }, position = { line = 3, character = 7 } }
  local reply = assert(client:request_sync('textDocument/completion', params, 5000, 0))
  assert(vim.iter(reply.result):any(function(item) return item.label == 'health' end))
  assert(vim.wait(5000, function()
    return #vim.diagnostic.get(0) > 0
  end), 'AtomLS did not publish diagnostics')
  params.position = { line = 2, character = 13 }
  assert(client:request_sync('textDocument/hover', params, 5000, 0).result.contents.value:find('clamp'))
  local definition = client:request_sync('textDocument/definition',
    { textDocument = params.textDocument, position = { line = 3, character = 2 } }, 5000, 0)
  assert(definition.result.range.start.line == 1)
  vim.api.nvim_buf_set_lines(0, 3, 4, false, { 'health=player.health' })
  vim.wait(200, function() return #vim.diagnostic.get(0) == 0 end)
  vim.lsp.buf.format({ timeout_ms = 5000 })
  assert(vim.api.nvim_buf_get_lines(0, 3, 4, false)[1] == 'health = player.health')
  client:stop()
end

local success, reason = xpcall(run, debug.traceback)
vim.fn.delete(file)
if not success then
  vim.api.nvim_err_writeln(reason)
  vim.cmd('cquit 1')
end
print('Neovim AtomLS integration passed.')
vim.cmd('qa!')
