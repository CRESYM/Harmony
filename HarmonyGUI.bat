@echo off
rem ---------------------------------------------------------------------------
rem  HarmonyGUI.bat - double-click to start the Harmony web GUI.
rem  Needs: the "harmony" conda environment (conda env create -f environment.yml)
rem         and a built Harmony (build\Release\Harmony.exe).
rem  Extra options are passed on, e.g.  HarmonyGUI.bat --port 8770
rem ---------------------------------------------------------------------------
setlocal
cd /d "%~dp0"

rem 1. Activate the harmony conda environment (unless it is already active).
if /i "%CONDA_DEFAULT_ENV%"=="harmony" goto :activated
call conda activate harmony >nul 2>&1
if /i "%CONDA_DEFAULT_ENV%"=="harmony" goto :activated
for %%D in ("%USERPROFILE%\miniconda3" "%USERPROFILE%\anaconda3" "%LOCALAPPDATA%\miniconda3" "%ProgramData%\miniconda3" "%ProgramData%\anaconda3") do (
    if exist "%%~D\condabin\conda.bat" call "%%~D\condabin\conda.bat" activate harmony >nul 2>&1
)
if /i "%CONDA_DEFAULT_ENV%"=="harmony" goto :activated
echo Could not activate the "harmony" conda environment.
echo Create it once with:  conda env create -f environment.yml
pause
exit /b 1

:activated
rem 2. Install the Python package the first time (environment.yml normally does this).
python -c "import harmony" >nul 2>&1 || python -m pip install -e "bindings\python[schema]"

rem 3. Remind the user to build Harmony if the executable is missing.
if not defined HARMONY_EXE if not exist "build\Release\Harmony.exe" (
    echo build\Release\Harmony.exe not found - build the "Harmony" target in Visual Studio first.
    echo The GUI will start, but it cannot run studies until Harmony is built.
)

rem 4. Start the server and open the browser (close this window to stop it).
python -m harmony gui %*
if errorlevel 1 pause
