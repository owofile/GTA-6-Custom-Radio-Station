@echo off
rem Radio Tool: edits radios.json in the game's data folder, then the game picks it up (1-2 s).
rem Double-click this to start; it opens the editor in your browser.
setlocal
set "GTA6_RADIO_DIR=D:\game\shinen-amd\bin\plugins\gta6-custom-radio"
set "DENO=%GTA6_RADIO_DIR%\tools\deno.exe"
if not exist "%DENO%" set "DENO=deno"
start "" "http://127.0.0.1:8787"
"%DENO%" run --allow-net --allow-read --allow-write --allow-run --allow-env "%~dp0package\radio-tool\server.js"
pause
