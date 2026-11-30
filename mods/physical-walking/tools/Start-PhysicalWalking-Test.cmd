@echo off
setlocal
cd /d "%~dp0.."
".venv-gpu\Scripts\python.exe" -m locomotion.walk_modes --test-only
if errorlevel 1 pause
