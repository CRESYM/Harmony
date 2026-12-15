function test_harmony()
%TEST_HARMONY Smoke tests for the MATLAB bindings (also runs in GNU Octave 7+).
%   Requires a built Harmony; set HARMONY_EXE if it is not in build/Release.
%     addpath('bindings/matlab'); addpath('bindings/matlab/tests'); test_harmony

addpath(fullfile(fileparts(mfilename('fullpath')), '..'));
root = harmony.repoRoot();
casePath = fullfile(root, 'src', 'examples', 'json', 'passives_rlc.json');
work = fullfile(tempdir, sprintf('harmony_matlab_test_%d', round(rand * 1e9)));

% readResult on a bundled frequency CSV
y = harmony.readResult(fullfile(root, 'files', 'R1.csv'));
assert(strcmp(y.kind, 'frequency'));
assert(size(y.Y, 1) == size(y.Y, 2) && size(y.Y, 3) == numel(y.f));

% formatOverrides
s = harmony.formatOverrides(struct('R_ohm', 12));
assert(strcmp(s{1}, 'R_ohm=12'));

% validate: good and bad override
[ok, msg] = harmony.validate(casePath);
assert(ok, '%s', msg);
[ok, msg] = harmony.validate(casePath, 'Set', {'R_ohm=abc'});
assert(~ok && ~isempty(strfind(msg, 'numeric')), '%s', msg);

% run with an override: R = 20 ohm -> Y11 = 0.05 S
r = harmony.run(casePath, 'Set', {'R_ohm=20'}, 'WorkDir', fullfile(work, 'a'));
assert(r.ok, r.output);
y = harmony.readResult(r.outputs.R1);
assert(abs(real(y.Y(1, 1, 1)) - 0.05) < 1e-9);
assert(abs(real(y.Y(1, 2, 1)) + 0.05) < 1e-9);

% sweep
runs = harmony.sweep(casePath, 'R_ohm', [5 50], 'WorkDir', fullfile(work, 's'));
y1 = harmony.readResult(runs(1).run.outputs.R1);
y2 = harmony.readResult(runs(2).run.outputs.R1);
assert(abs(real(y1.Y(1, 1, 1)) - 0.2) < 1e-9 && abs(real(y2.Y(1, 1, 1)) - 0.02) < 1e-9);

% read / modify / write a case, then validate it with Harmony
doc = harmony.readCase(fullfile(root, 'src', 'examples', 'json', 'stability_check.json'));
doc.simulation.title = 'from_matlab';
out = fullfile(work, 'from_matlab.json');
harmony.writeCase(doc, out);
[ok, msg] = harmony.validate(out);
assert(ok, '%s', msg);

doc = harmony.readCase(fullfile(root, 'src', 'examples', 'json', 'cable.json'));
out = fullfile(work, 'cable_from_matlab.json');
harmony.writeCase(doc, out);
[ok, msg] = harmony.validate(out);
assert(ok, '%s', msg);

fprintf('test_harmony: all checks passed\n');
end
