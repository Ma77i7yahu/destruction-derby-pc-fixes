@echo off
rem Builds the installer. AYAPI.DLL + ayapi.ini + hdmenus.pak here = the tested build (..\build.sh -> build\AYAPI.DLL).
cd /d "%~dp0"
if not exist dist mkdir dist
C:\Windows\Microsoft.NET\Framework64\v4.0.30319\csc.exe /nologo /target:winexe /optimize /out:dist\DestructionDerbyFixSetup.exe /r:System.Windows.Forms.dll /r:System.Drawing.dll /resource:AYAPI.DLL,AYAPI.DLL /resource:ayapi.ini,ayapi.ini /resource:hdmenus.pak,hdmenus.pak Installer.cs || exit /b 1
