@echo off
call "C:\BuildTools\VC\Auxiliary\Build\vcvars64.bat" > /dev/null
cl /utf-8 /DUNICODE /D_UNICODE -MD -O2 -W4 -Iinclude -I"C:\Program Files (x86)\Windows Kits\10\Include\10.0.26100.0\winrt" /std:c++20 /EHsc -c -FoD:/Code/brite/obj/OSDWindow.obj D:/Code/brite/src/OSDWindow.cpp
