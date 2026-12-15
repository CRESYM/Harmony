function r = readResult(csvPath)
%HARMONY.READRESULT Read a CSV file written by Harmony.
%   Frequency-domain files (Y-matrix, TF, Zin): one row per frequency,
%   "f, Y11, Y12, ..., Ynn," with entries written as re+1i*(im).
%     R.kind = 'frequency', R.f (F x 1), R.Y (n x n x F complex), R.name
%   Time-domain files (time_domain with "csv_file"): header row "t, ...".
%     R.kind = 'time', R.t (N x 1), R.signals (struct of N x 1 vectors), R.name
%
%   Example:
%     y = harmony.readResult('files/R1.csv');
%     semilogx(y.f, 20*log10(abs(squeeze(y.Y(1,1,:)))))

csvPath = char(csvPath);
[~, name] = fileparts(csvPath);
text = fileread(csvPath);
lines = regexp(text, '\r?\n', 'split');
lines = lines(~cellfun(@(l) isempty(strtrim(l)), lines));
if isempty(lines)
    error('harmony:emptyCsv', '%s has no data rows', csvPath);
end

first = strtrim(strsplit(lines{1}, ','));
if isnan(str2double(first{1}))
    % ---------------- time domain: header + numeric matrix
    header = first(~cellfun(@isempty, first));
    data = zeros(numel(lines) - 1, numel(header));
    for k = 2:numel(lines)
        vals = str2double(strsplit(lines{k}, ','));
        data(k - 1, :) = vals(1:numel(header));
    end
    r.kind = 'time';
    r.name = name;
    r.t = data(:, 1);
    r.signals = struct();
    for c = 2:numel(header)
        r.signals.(matlab.lang.makeValidName(header{c})) = data(:, c);
    end
    return
end

% -------------------- frequency domain: f, re+1i*(im), ...
F = numel(lines);
f = zeros(F, 1);
Y = [];
for k = 1:F
    cells = strtrim(strsplit(lines{k}, ','));
    cells = cells(~cellfun(@isempty, cells));
    f(k) = str2double(cells{1});
    vals = zeros(1, numel(cells) - 1);
    for c = 2:numel(cells)
        cell_ = cells{c};
        at = strfind(cell_, '+1i*(');
        if isempty(at)
            vals(c - 1) = str2double(cell_);
        else
            re = str2double(cell_(1:at(1) - 1));
            im = str2double(cell_(at(1) + 5:end - 1));   % strip "+1i*(" and ")"
            vals(c - 1) = complex(re, im);
        end
    end
    n = round(sqrt(numel(vals)));
    if n * n ~= numel(vals)
        error('harmony:badCsv', '%s row %d: expected n*n entries, got %d', csvPath, k, numel(vals));
    end
    if isempty(Y)
        Y = zeros(n, n, F);
    end
    Y(:, :, k) = reshape(vals, n, n).';   % rows are written row-major
end
r.kind = 'frequency';
r.name = name;
r.f = f;
r.Y = Y;
end
