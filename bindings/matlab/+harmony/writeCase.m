function writeCase(doc, casePath)
%HARMONY.WRITECASE Save a struct as a Harmony JSON case.
%   harmony.writeCase(DOC, 'case.json')
%
%   MATLAB's jsonencode writes a 1-element vector as a plain number and a
%   1-element struct array as an object. Harmony expects arrays for keys such
%   as "values", "buses" or "connected_buses", so this
%   function wraps those keys before encoding. Any other field can be forced
%   to an array by storing it as a cell, e.g. comp.values = {0.1}.

arrayKeys = {'buses', 'components', 'computations', 'connected_buses', 'values', ...
    'complex', 'state', 'earth', 'positions', 'conductors', ...
    'insulators', 'number_bundles', 'geometry', 'output_bus_ids', ...
    'switch_on_resistance', 'switch_off_resistance', 'switch_types', 'frequencies'};
doc = fixArrays(doc, arrayKeys);
text = jsonencode(doc, 'PrettyPrint', true);
fid = fopen(char(casePath), 'w');
if fid < 0
    error('harmony:cannotWrite', 'Cannot write %s', casePath);
end
cleanup = onCleanup(@() fclose(fid));
fwrite(fid, text, 'char');
end


function v = fixArrays(v, keys)
if iscell(v)
    for k = 1:numel(v)
        v{k} = fixArrays(v{k}, keys);
    end
elseif isstruct(v)
    if numel(v) > 1
        v = num2cell(v);
        v = fixArrays(v, keys);
        return
    end
    names = fieldnames(v);
    for k = 1:numel(names)
        name = names{k};
        val = fixArrays(v.(name), keys);
        if any(strcmp(name, keys)) && ~iscell(val) && ~ischar(val) && ~isstring(val)
            if isstruct(val) && strcmp(name, 'values')
                % transformer "values" is an object, keep it
            elseif (isnumeric(val) || islogical(val)) && ~isvector(val) && ~isempty(val)
                rows = cell(1, size(val, 1));          % e.g. "positions": [[x, y], ...]
                for r = 1:size(val, 1)
                    rows{r} = num2cell(val(r, :));
                end
                val = rows;
            elseif isnumeric(val) || islogical(val)
                val = num2cell(val(:)');
            elseif isstruct(val)
                val = {val};
            end
        end
        v.(name) = val;
    end
end
end
