@echo off
rem Run the rest of the command line inside the Visual Studio developer
rem environment, which Ninja builds need (cl.exe on PATH). The installation is
rem located with vswhere, so no version or edition is hard-coded.
rem Keep this file ASCII-only: cmd.exe reads batch files in the OEM code page.
rem   tools\msvc-env.cmd cmake --build --preset windows-release
for /f "usebackq tokens=*" %%i in (`"%PROGRAMFILES(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do call "%%i\VC\Auxiliary\Build\vcvars64.bat"
if errorlevel 1 exit /b 1
%*
