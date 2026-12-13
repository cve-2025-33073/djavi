@echo off
REM ==========================================================================
REM  Djavi - compilacao no Windows (MinGW-w64 / MSYS2)
REM  Autor: JavaNunes Rosenberg <javanunes@gmail.com> - 05/12/2026 - GPLv2
REM
REM  Requer g++ e ld (MinGW-w64) no PATH. Gera djavi.exe estatico com as
REM  maquinas virtuais Djavi dinamica e estatica embutidas. Os programas
REM  gerados pelo djavi.exe NAO chamam g++: recebem a VM escolhida e o
REM  bytecode anexado. Sem --static usa a VM dinamica; com --static a estatica.
REM ==========================================================================

setlocal
if not exist build mkdir build

echo [1/4] Compilando as maquinas virtuais Djavi...
g++ -std=c++17 -O2 -Wall -Wextra -Isrc vm\vm_main.cpp -o build\djavi-vm.exe -lws2_32
if errorlevel 1 (
    echo.
    echo Falha ao compilar a maquina virtual dinamica.
    exit /b 1
)
g++ -std=c++17 -O2 -Wall -Wextra -Isrc vm\vm_main.cpp -o build\djavi-vm-static.exe -static -lws2_32
if errorlevel 1 (
    echo.
    echo Falha ao compilar a maquina virtual estatica.
    exit /b 1
)

echo [2/4] Incorporando a VM dinamica ao compilador...
copy /Y build\djavi-vm.exe build\djavi-vm >nul
pushd build
ld -r -b binary djavi-vm -o vm_dynamic_blob.o
if errorlevel 1 (
    popd
    echo.
    echo Falha ao gerar o blob da maquina virtual dinamica com o ld.
    exit /b 1
)
popd

echo [3/4] Incorporando a VM estatica ao compilador...
copy /Y build\djavi-vm-static.exe build\djavi-vm-static >nul
pushd build
ld -r -b binary djavi-vm-static -o vm_static_blob.o
if errorlevel 1 (
    popd
    echo.
    echo Falha ao gerar o blob da maquina virtual estatica com o ld.
    exit /b 1
)
popd

echo [4/4] Compilando o compilador Djavi (com o nucleo da VM para --web)...
g++ -std=c++17 -O2 -Wall -Wextra -Isrc -DDJAVI_VM_NO_MAIN src\bytegen.cpp src\lexer.cpp src\parser.cpp src\web.cpp src\main.cpp vm\vm_main.cpp build\vm_dynamic_blob.o build\vm_static_blob.o -o djavi.exe -static -pthread -lws2_32
if errorlevel 1 (
    echo.
    echo Falha ao compilar o Djavi. Verifique o g++ do MinGW-w64.
    exit /b 1
)

echo.
echo Pronto! Compilador criado: djavi.exe
