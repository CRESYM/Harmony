function runs = sweep(casePath, parameter, values, varargin)
%HARMONY.SWEEP Run a case once per value of a parameter.
%   RUNS = harmony.sweep(CASEPATH, 'R_ohm', [5 10 20]) returns a struct array
%   with fields value and run (the harmony.run result). PARAMETER is a root
%   parameter name or a /json/pointer. Extra name/value options are passed to
%   harmony.run; 'WorkDir' is used as the parent folder of the runs.
%
%   Example: magnitude of Y11 at the first frequency for each R
%     runs = harmony.sweep('src/examples/json/passives_rlc.json', 'R_ohm', [5 10 20]);
%     for k = 1:numel(runs)
%         y = harmony.readResult(runs(k).run.outputs.R1);
%         fprintf('R = %g  |Y11| = %g\n', runs(k).value, abs(y.Y(1,1,1)));
%     end

p = inputParser;
p.KeepUnmatched = true;
p.addParameter('WorkDir', '');
p.parse(varargin{:});
extra = namedArgs(p.Unmatched);

base = char(p.Results.WorkDir);
if isempty(base)
    [~, caseName] = fileparts(char(casePath));
    base = fullfile(harmony.repoRoot(), 'runs', sprintf('%s_sweep_%s_%s', caseName, ...
        regexprep(parameter, '[^A-Za-z0-9_]', '_'), datestr(now, 'yyyymmdd-HHMMSS'))); %#ok<TNOW1,DATST>
end

runs = struct('value', {}, 'run', {});
for k = 1:numel(values)
    v = values(k);
    if parameter(1) == '/'
        expr = sprintf('%s=%s', parameter, jsonencode(v));
    else
        expr = sprintf('%s=%.17g', parameter, v);
    end
    sub = fullfile(base, sprintf('%03d', k - 1));
    runs(k).value = v; %#ok<AGROW>
    runs(k).run = harmony.run(casePath, 'Set', {expr}, 'WorkDir', sub, extra{:}); %#ok<AGROW>
end
end


function c = namedArgs(s)
names = fieldnames(s);
c = cell(1, 2 * numel(names));
for k = 1:numel(names)
    c{2 * k - 1} = names{k};
    c{2 * k} = s.(names{k});
end
end
