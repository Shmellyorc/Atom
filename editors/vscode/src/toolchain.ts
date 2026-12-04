import { access, realpath, stat } from 'node:fs/promises';
import { constants } from 'node:fs';
import { execFile } from 'node:child_process';
import { homedir } from 'node:os';
import * as path from 'node:path';
import { promisify } from 'node:util';
import * as vscode from 'vscode';

const execute = promisify(execFile);
const binary = (name: string) => name + (process.platform === 'win32' ? '.exe' : '');

export interface Toolchain {
    server?: string;
    runtime?: string;
    serverVersion?: string;
    runtimeVersion?: string;
    help?: string;
    problem?: string;
}

function configured(value: string | undefined, folder: vscode.WorkspaceFolder | undefined): string | undefined {
    if (!value) return undefined;
    const resolved = value.replace(/^~(?=[/\\])/, homedir());
    if (path.isAbsolute(resolved)) return resolved;
    return folder && path.resolve(folder.uri.fsPath, resolved);
}

async function executable(file: string): Promise<string | undefined> {
    try {
        await access(file, process.platform === 'win32' ? constants.F_OK : constants.X_OK);
        if ((await stat(file)).isFile()) return await realpath(file);
    } catch {
        return undefined;
    }
    return undefined;
}

function installDirectories(): string[] {
    const home = homedir();
    const env = process.env;
    const dirs = [path.join(home, '.local', 'bin'), path.join(home, '.atom-lang', 'bin')];
    if (process.platform === 'win32') {
        for (const root of [env.LOCALAPPDATA, env.ProgramW6432, env.ProgramFiles, env['ProgramFiles(x86)']]) {
            if (root) dirs.push(path.join(root, 'Atom', 'bin'), path.join(root, 'Atom'));
        }
        if (env.LOCALAPPDATA) dirs.push(path.join(env.LOCALAPPDATA, 'Programs', 'Atom', 'bin'));
    } else {
        dirs.push('/usr/local/bin', '/usr/bin', '/opt/atom/bin');
        if (process.platform === 'darwin') dirs.unshift('/opt/homebrew/bin', path.join(home, 'Applications', 'Atom', 'bin'));
    }
    return dirs;
}

async function probe(file: string, argument: string): Promise<string | undefined> {
    try {
        const result = await execute(file, [argument], { timeout: 2500, windowsHide: true, cwd: path.dirname(file) });
        return result.stdout.trim();
    } catch {
        return undefined;
    }
}

export async function discover(folder?: vscode.WorkspaceFolder): Promise<Toolchain> {
    const config = vscode.workspace.getConfiguration('atom', folder?.uri);
    const toolchain = configured(config.get<string>('toolchainPath'), folder);
    const serverPath = configured(config.get<string>('languageServerPath'), folder);
    const runtimePath = configured(config.get<string>('runtimePath'), folder);
    const configuredServer = config.get<string>('languageServerPath');
    const configuredRuntime = config.get<string>('runtimePath');
    const directories = [
        toolchain && path.join(toolchain, 'bin'), toolchain,
        process.env.ATOM_HOME && path.join(process.env.ATOM_HOME, 'bin'), process.env.ATOM_HOME,
        ...(process.env.PATH || '').split(path.delimiter),
        ...installDirectories()
    ].filter((dir): dir is string => !!dir && path.isAbsolute(dir));
    const candidateServers = serverPath ? [serverPath] :
        [...new Set(directories)].map(dir => path.join(dir, binary('atomls')));
    const result: Toolchain = {};
    if (configuredServer && !serverPath) result.problem = 'Use an absolute Atom language server path outside a workspace.';
    else for (const candidate of candidateServers) {
        const candidateFile = await executable(candidate);
        if (!candidateFile) continue;
        const version = await probe(candidateFile, '--version');
        const match = /^atomls (\S+) \(tooling API (\d+)\)$/.exec(version || '');
        if (match && match[2] === '1') {
            result.server = candidateFile;
            result.serverVersion = version;
            result.problem = undefined;
            break;
        }
        result.problem = 'Incompatible Atom language server at ' + candidateFile +
            '. Install a toolchain with tooling API 1 or update atom.languageServerPath.';
    }
    if (!result.server && !result.problem) {
        result.problem = 'AtomLS was not found. Install Atom on PATH or set atom.toolchainPath' +
            (configuredServer ? ' and check atom.languageServerPath.' : '.');
    }
    const runtimeDirs = [...new Set([result.server && path.dirname(result.server), ...directories])];
    const runtimeCandidates = runtimePath ? [runtimePath] : configuredRuntime ? [] :
        runtimeDirs.filter((dir): dir is string => !!dir).map(dir => path.join(dir, binary('atom')));
    for (const candidate of runtimeCandidates) {
        const file = await executable(candidate);
        const version = file && await probe(file, '--version');
        if (file && version && /^Atom \d+\.\d+\.\d+\S*$/.test(version)) {
            result.runtime = file;
            result.runtimeVersion = version;
            result.help = await probe(file, '--help');
            break;
        }
    }
    return result;
}
