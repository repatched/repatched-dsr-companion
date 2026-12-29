@echo off
cd /d "%~dp0"
if not exist dinput8.dll (echo dinput8.dll must be next to this script & pause & exit /b 1)
py -3.13 -m pip install --upgrade pyinstaller soulstruct || goto failed
py -3.13 -m PyInstaller --noconfirm --clean --onefile --windowed --name Repatched_Companion_Launcher ^
  --add-data "dinput8.dll;." --collect-all soulstruct repatched_launcher.py || goto failed
echo.
echo Built: dist\Repatched_Companion_Launcher.exe
pause
exit /b 0
:failed
echo Build failed. Python 3.13 is required (python.org).
pause
exit /b 1
