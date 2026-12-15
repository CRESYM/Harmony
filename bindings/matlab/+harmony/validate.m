function [ok, message] = validate(casePath, varargin)
%HARMONY.VALIDATE Check a case with "Harmony --validate" (no simulation is run).
%   [OK, MESSAGE] = harmony.validate(CASEPATH)
%   [OK, MESSAGE] = harmony.validate(CASEPATH, 'Set', {'R_ohm=12'}, 'Exe', exe)
p = inputParser;
p.addParameter('Set', {});
p.addParameter('Exe', '');
p.parse(varargin{:});
exe = harmony.findExe(p.Results.Exe);
cmd = sprintf('"%s" --validate "%s"', exe, char(casePath));
sets = harmony.formatOverrides(p.Results.Set);
for k = 1:numel(sets)
    cmd = sprintf('%s --set "%s"', cmd, sets{k});
end
[status, message] = system([cmd, ' 2>&1']);
ok = status == 0;
message = strtrim(message);
end
