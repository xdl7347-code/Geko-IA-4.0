@echo off
cd /d "%~dp0"
if not exist config.json copy config.ejemplo.json config.json
py -m pip install -q -r requirements.txt
py geko_pc.py
pause
