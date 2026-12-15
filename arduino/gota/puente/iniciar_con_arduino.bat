@echo off
cd /d "%~dp0"
where py >nul 2>nul && (set PY=py) || (set PY=python)
%PY% -m pip install --quiet pyserial
start "" http://localhost:8000
%PY% gota.py %1
pause
