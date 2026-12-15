function result = run(casePath, varargin)
%HARMONY.RUN Run a Harmony JSON case with the command-line executable.
%   R = harmony.run(CASEPATH) runs the case and returns a struct with fields
%       ok, status, output, workdir, command, outputs (struct: name -> CSV path)
%   Harmony writes its CSV files to <workdir>/files; every CSV created or
%   changed by the run is listed in R.outputs. Load one with
%   harmony.readResult(R.outputs.R1).
%
%   Options (name/value):
%     'Set'     cell array of overrides, e.g. {'R_ohm=12', '/simulation/frequency_range/points=400'}
%               or a struct, e.g. struct('R_ohm', 12)
%     'WorkDir' folder to run in (default: <repo>/runs/<case>_<timestamp>)
%     'Exe'     path to Harmony / Harmony.exe (default: harmony.findExe())
%     'Plot'    true to allow Harmony plot windows (default false)
%     'Verbose' true for --verbose (default false)
%
%   Example:
%     r = harmony.run('src/examples/json/passives_rlc.json', 'Set', {'R_ohm=12'});
%     y = harmony.readResult(r.outputs.R1);
%     semilogx(y.f, 20*log10(abs(squeeze(y.Y(1,1,:)))))

p = inputParser;
p.addParameter('Set', {});
p.addParameter('WorkDir', '');
p.addParameter('Exe', '');
p.addParameter('Plot', false);
p.addParameter('Verbose', false);
p.parse(varargin{:});
opt = p.Results;

exe = harmony.findExe(opt.Exe);
casePath = char(casePath);
if ~isfile(casePath)
    error('harmony:caseNotFound', 'Case file not found: %s', casePath);
end
casePath = absolutePath(casePath);
[~, caseName] = fileparts(casePath);

workdir = char(opt.WorkDir);
if isempty(workdir)
    workdir = fullfile(harmony.repoRoot(), 'runs', ...
        sprintf('%s_%s', caseName, datestr(now, 'yyyymmdd-HHMMSS-FFF'))); %#ok<TNOW1,DATST>
end
if ~isfolder(fullfile(workdir, 'files'))
    mkdir(fullfile(workdir, 'files'));
end
workdir = absolutePath(workdir);

args = {'--json', casePath};
if ~opt.Plot,    args{end+1} = '--no-plot'; end
if opt.Verbose,  args{end+1} = '--verbose'; end
sets = harmony.formatOverrides(opt.Set);
for k = 1:numel(sets)
    args = [args, {'--set', sets{k}}]; %#ok<AGROW>
end

before = csvSnapshot(workdir);
command = [quoteArg(exe), sprintf(' %s', strjoin(cellfun(@quoteArg, args, 'UniformOutput', false), ' '))];
% Run inside the work folder without changing MATLAB's current folder
% (cd would break relative entries on the MATLAB path).
if ispc
    shellCommand = sprintf('cd /d %s && %s', quoteArg(workdir), command);
else
    shellCommand = sprintf('cd %s && %s', quoteArg(workdir), command);
end
[status, output] = system([shellCommand, ' 2>&1']);
after = csvSnapshot(workdir);

outputs = struct();
names = fieldnames(after);
for k = 1:numel(names)
    n = names{k};
    if ~isfield(before, n) || before.(n).datenum ~= after.(n).datenum
        outputs.(n) = after.(n).path;
    end
end

result = struct('ok', status == 0, 'status', status, 'output', output, ...
    'workdir', workdir, 'command', command, 'outputs', outputs);
end


function snap = csvSnapshot(folder)
snap = struct();
% Harmony writes to <workdir>/files; also look at the run folder itself.
files = [dir(fullfile(folder, '*.csv')); dir(fullfile(folder, 'files', '*.csv'))];
for k = 1:numel(files)
    [~, stem] = fileparts(files(k).name);
    key = matlab.lang.makeValidName(stem);
    snap.(key) = struct('path', fullfile(files(k).folder, files(k).name), ...
                        'datenum', files(k).datenum);
end
end


function s = quoteArg(s)
s = char(s);
if ispc
    s = ['"', strrep(s, '"', '\"'), '"'];
else
    s = ['''', strrep(s, '''', '''\'''''), ''''];
end
end


function p = absolutePath(p)
p = char(p);
isAbs = startsWith(p, '/') || startsWith(p, '\\') || ...
    (numel(p) > 1 && p(2) == ':');
if ~isAbs
    p = fullfile(pwd, p);
end
end
