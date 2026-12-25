@echo off
rem Wrapper: tools\build.bat [all^|native^|overlay^|package^|source^|check^|test] [--ndk PATH] [--sdk PATH]
python "%~dp0build.py" %*
