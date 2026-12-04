local function server_command()
  local name = vim.fn.has('win32') == 1 and 'atomls.exe' or 'atomls'
  local paths = {}
  local function add(root, ...)
    if root and root ~= '' then
      table.insert(paths, vim.fs.joinpath(root, ...))
    end
  end

  if vim.env.ATOMLS and vim.env.ATOMLS ~= '' then
    table.insert(paths, vim.fn.expand(vim.env.ATOMLS))
  end
  add(vim.env.ATOM_HOME, 'bin', name)
  add(vim.env.ATOM_HOME, name)
  table.insert(paths, vim.fn.exepath(name))
  if vim.fn.has('win32') == 1 then
    add(vim.env.LOCALAPPDATA, 'Programs', 'Atom', 'bin', name)
    for _, variable in ipairs({ 'ProgramW6432', 'ProgramFiles', 'ProgramFiles(x86)' }) do
      add(vim.env[variable], 'Atom', 'bin', name)
    end
  else
    add(vim.env.HOME, '.local', 'bin', name)
    add(vim.env.HOME, '.atom-lang', 'bin', name)
    if vim.fn.has('mac') == 1 then
      add('/opt/homebrew', 'bin', name)
      add(vim.env.HOME, 'Applications', 'Atom', 'bin', name)
    end
    add('/usr/local', 'bin', name)
    add('/opt/atom', 'bin', name)
  end
  for _, file in ipairs(paths) do
    if file ~= '' and vim.fn.executable(file) == 1 then
      return { file, '--stdio' }
    end
  end
  return { name, '--stdio' }
end

return {
  cmd = server_command(),
  filetypes = { 'atom' },
  root_dir = function(buf, on_dir)
    local name = vim.api.nvim_buf_get_name(buf)
    if name ~= '' then
      on_dir(vim.fs.root(buf, 'atom.project') or vim.fs.root(buf, '.git') or vim.fs.dirname(name))
    end
  end,
  settings = { atom = {} },
}
