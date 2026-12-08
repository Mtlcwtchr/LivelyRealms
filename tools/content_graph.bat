@echo off
rem content_graph.bat - 3D graph editor of data-driven content (LR-264): records with id are nodes,
rem references are edges; edit fields/records/links, pinpoint JSON writes, validate_content.py after each write.
rem   tools\content_graph.bat [--port 8765] [--root path\content] [--no-browser] [--no-validate]
cd /d "%~dp0.."
where py >nul 2>nul
if %errorlevel%==0 (py -3 tools\content_graph %*) else (python tools\content_graph %*)
