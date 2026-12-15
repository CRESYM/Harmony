function doc = readCase(casePath)
%HARMONY.READCASE Load a Harmony JSON case into a MATLAB struct.
%   DOC = harmony.readCase('case.json')
%   Components are returned as a cell array (they have different fields).
%   Change values and save with harmony.writeCase(DOC, 'new.json'). For a
%   one-off parameter change it is simpler to keep the file and use
%   harmony.run(..., 'Set', {'NAME=VALUE'}).
doc = jsondecode(fileread(char(casePath)));
for f = {'buses', 'components', 'computations'}
    key = f{1};
    if isfield(doc, key) && isstruct(doc.(key))
        doc.(key) = num2cell(doc.(key));
    end
end
end
