@echo off
rem Run from "x64 Native Tools Command Prompt for VS"
cl /nologo /LD /O2 /EHsc /std:c++17 /MT /DNOMINMAX src\proxy.cpp src\companion.cpp user32.lib /Fe:dinput8.dll /link /DEF:dinput8.def
