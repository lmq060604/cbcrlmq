@echo off
cd /d "%~dp0"
if not defined INGEST_KEY (
    echo INGEST_KEY environment variable must be set before starting the server.
    pause
    exit /b 1
)
if not defined GEMINI_API_KEY (
    echo GEMINI_API_KEY is not set; AI features will be unavailable.
)
node server.js
pause