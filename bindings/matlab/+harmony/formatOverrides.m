function sets = formatOverrides(overrides)
%HARMONY.FORMATOVERRIDES Convert overrides to Harmony --set expressions.
%   SETS = harmony.formatOverrides({'R_ohm=12'}) returns the cell unchanged.
%   SETS = harmony.formatOverrides(struct('R_ohm', 12, 'L_H', 1e-3)) returns
%   {'R_ohm=12', 'L_H=0.001'}. Struct fields are root parameter names; use the
%   cell form for /json/pointer overrides.
if isempty(overrides)
    sets = {};
elseif ischar(overrides) || isstring(overrides)
    sets = cellstr(overrides);
elseif iscell(overrides)
    sets = cellfun(@char, overrides, 'UniformOutput', false);
elseif isstruct(overrides)
    names = fieldnames(overrides);
    sets = cell(1, numel(names));
    for k = 1:numel(names)
        sets{k} = sprintf('%s=%.17g', names{k}, overrides.(names{k}));
    end
else
    error('harmony:badOverrides', 'Overrides must be a cell array of strings or a struct.');
end
end
