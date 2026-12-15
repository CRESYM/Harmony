function root = repoRoot()
%HARMONY.REPOROOT Harmony repository root (HARMONY_ROOT or this checkout).
root = getenv('HARMONY_ROOT');
if ~isempty(root)
    return
end
here = fileparts(mfilename('fullpath'));     % .../bindings/matlab/+harmony
root = fileparts(fileparts(fileparts(here))); % repository root
end
