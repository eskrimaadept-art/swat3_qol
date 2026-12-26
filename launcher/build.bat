@echo off
rem Builds build\SWAT3Launcher.exe with the C# compiler that comes with Windows.
cd /d "%~dp0"
if not exist build mkdir build
set N=%WINDIR%\Microsoft.NET\Framework64\v4.0.30319
"%N%\csc.exe" /nologo /target:winexe /platform:anycpu /optimize+ /out:build\SWAT3Launcher.exe /win32icon:launcher.ico /win32manifest:launcher.manifest ^
 /resource:ui.xaml,ui.xaml /r:"%N%\WPF\PresentationCore.dll" /r:"%N%\WPF\PresentationFramework.dll" /r:"%N%\WPF\WindowsBase.dll" /r:"%N%\System.Xaml.dll" ^
 /r:Microsoft.VisualBasic.dll /r:System.IO.Compression.dll /r:System.IO.Compression.FileSystem.dll launcher.cs
if errorlevel 1 exit /b 1
echo built build\SWAT3Launcher.exe
