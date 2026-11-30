@echo off
rem Doble clic: sube la ultima version empaquetada a la Switch (DBI en modo MTP) y trae los logs.
rem Opciones: subir-a-switch.cmd -Build        (compila en WSL y sube esa compilacion)
rem           subir-a-switch.cmd -Version 0.8.6 (sube una version concreta)
rem           subir-a-switch.cmd -NoUpload      (solo trae los logs, con -PullLogs ya incluido)
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0scripts\deploy-switch.ps1" -PullLogs %*
echo.
pause
