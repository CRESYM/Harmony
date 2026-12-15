function exe = findExe(exe)
%HARMONY.FINDEXE Locate the Harmony command-line executable.
%   EXE = harmony.findExe() searches, in order: the HARMONY_EXE environment
%   variable, the system PATH, and build/Release, build under the repository
%   root (HARMONY_ROOT or the checkout that contains this package).
%   EXE = harmony.findExe(PATH) checks PATH and returns it.

if nargin >= 1 && ~isempty(exe)
    exe = char(exe);
    if ~isfile(exe)
        error('harmony:exeNotFound', 'Harmony executable not found: %s', exe);
    end
    return
end

env = getenv('HARMONY_EXE');
if ~isempty(env)
    if isfile(env)
        exe = env;
        return
    end
    error('harmony:exeNotFound', 'HARMONY_EXE points to a missing file: %s', env);
end

if ispc
    names = {'Harmony.exe'};
    [status, out] = system('where Harmony.exe');
else
    names = {'Harmony'};
    [status, out] = system('command -v Harmony');
end
if status == 0
    lines = strtrim(strsplit(strtrim(out), newline));
    if ~isempty(lines{1}) && isfile(lines{1})
        exe = lines{1};
        return
    end
end

root = harmony.repoRoot();
subs = {fullfile('build', 'Release'), 'build', fullfile('build', 'Debug')};
for s = 1:numel(subs)
    for n = 1:numel(names)
        candidate = fullfile(root, subs{s}, names{n});
        if isfile(candidate)
            exe = candidate;
            return
        end
    end
end
error('harmony:exeNotFound', ...
    ['Harmony executable not found. Build it (cmake --build build --config Release) ' ...
     'or set HARMONY_EXE, e.g. setenv(''HARMONY_EXE'', ''C:\\Harmony\\build\\Release\\Harmony.exe'').']);
end
