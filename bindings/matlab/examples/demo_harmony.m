%DEMO_HARMONY Script Harmony from MATLAB: run, override, sweep and plot.
%   Run from the repository root after building Harmony, e.g.
%     addpath('bindings/matlab'); demo_harmony
%   Set HARMONY_EXE first if Harmony is not in build/Release or build/.

addpath(fullfile(fileparts(mfilename('fullpath')), '..'));
root = harmony.repoRoot();
casePath = fullfile(root, 'src', 'examples', 'json', 'passives_rlc.json');

% 1. Validate (no simulation)
[ok, msg] = harmony.validate(casePath);
fprintf('%s\n', msg);
assert(ok);

% 2. Run once with R_ohm changed on the command line
r = harmony.run(casePath, 'Set', {'R_ohm=12'});
assert(r.ok, r.output);
disp(fieldnames(r.outputs)');
y = harmony.readResult(r.outputs.R1);

% 3. Sweep R_ohm and compare |Y11|
runs = harmony.sweep(casePath, 'R_ohm', [5 10 20]);
figure; hold on
for k = 1:numel(runs)
    yk = harmony.readResult(runs(k).run.outputs.R1);
    semilogx(yk.f, 20*log10(abs(squeeze(yk.Y(1, 1, :)))), ...
        'DisplayName', sprintf('R = %g \\Omega', runs(k).value));
end
set(gca, 'XScale', 'log'); grid on; legend show
xlabel('Frequency (Hz)'); ylabel('|Y_{11}| (dB S)'); title('Harmony sweep from MATLAB');

% 4. Edit a case as a struct and save it
doc = harmony.readCase(casePath);
doc.simulation.title = 'passives_rlc_matlab';
doc.parameters.R_ohm = 33;
harmony.writeCase(doc, fullfile(tempdir, 'rlc_from_matlab.json'));
[ok, msg] = harmony.validate(fullfile(tempdir, 'rlc_from_matlab.json'));
fprintf('%s\n', msg);
