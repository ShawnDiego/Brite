@echo off
set "VCTools=C:\BuildTools\VC\Tools\MSVC\14.44.35207"
set "VCToolsBin=%VCTools%\bin\Hostx64\x64"
set "WindowsSDK=C:\Program Files (x86)\Windows Kits\10\Include\10.0.22621.0"

call "C:\BuildTools\VC\Auxiliary\Build\vcvarsall.bat" x64

"%VCToolsBin%\cl.exe" /utf-8 /DUNICODE /D_UNICODE -MD -O2 -W4 -Iinclude /std:c++20 /EHsc -c -FoD:/Code/brite/obj/OSDWindow.obj D:/Code/brite/src/OSDWindow.cpp
"%VCToolsBin%\cl.exe" /utf-8 /DUNICODE /D_UNICODE -MD -O2 -W4 -Iinclude /std:c++20 /EHsc -c -FoD:/Code/brite/obj/SettingsWindow.obj D:/Code/brite/src/SettingsWindow.cpp
"%VCToolsBin%\cl.exe" /utf-8 /DUNICODE /D_UNICODE -MD -O2 -W4 -Iinclude /std:c++20 /EHsc -c -FoD:/Code/brite/obj/main.obj D:/Code/brite/src/main.cpp

"%VCToolsBin%\cl.exe" -FeD:/Code/brite/bin/studio-brightness-plusplus.exe D:/Code/brite/obj/main.obj D:/Code/brite/obj/hid.obj D:/Code/brite/obj/Settings.obj D:/Code/brite/obj/OSDWindow.obj D:/Code/brite/obj/TrayPopup.obj D:/Code/brite/obj/Log.obj D:/Code/brite/obj/LogWindow.obj D:/Code/brite/obj/SettingsWindow.obj D:/Code/brite/obj/studio-brightness-plusplus.res -link /MANIFEST:EMBED /MANIFESTINPUT:D:/Code/brite/studio-brightness-plusplus.manifest hid.lib setupapi.lib shlwapi.lib wbemuuid.lib comctl32.lib User32.lib Shell32.lib Gdi32.lib sensorsapi.lib ole32.lib Advapi32.lib gdiplus.lib PortableDeviceGuids.lib
