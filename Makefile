# ============================================================================
#  Djavi - Makefile
#  Autor: JavaNunes Rosenberg <javanunes@gmail.com> - 05/12/2026 - GPLv2
#
#  O compilador djavi e construido como executavel ESTATICO por padrao.
#  Ele embute DUAS maquinas virtuais: uma dinamica (saida padrao) e uma
#  estatica (usada com --static). Depois de pronto, o djavi NAO chama nenhum
#  compilador externo: ele copia a VM escolhida e anexa o bytecode.
#  Se o seu sistema nao tiver as bibliotecas estaticas, rode:
#      make STATIC= VM_STATIC=
# ============================================================================

CXX      ?= g++
CXXFLAGS ?= -std=c++17 -O2 -Wall -Wextra -Isrc
STATIC    ?= -static
VM_STATIC ?= -static
LDFLAGS   ?=
TARGET    := djavi
VM_DYN    := build/djavi-vm
VM_STAT   := build/djavi-vm-static
BLOB_DYN  := build/vm_dynamic_blob.o
BLOB_STAT := build/vm_static_blob.o
VM_CORE   := build/vm_core.o

SRC := $(wildcard src/*.cpp)
OBJ := $(SRC:.cpp=.o)
HDR := $(wildcard src/*.hpp)

.PHONY: all clean install test uninstall

all: $(TARGET)

$(TARGET): $(OBJ) $(BLOB_DYN) $(BLOB_STAT) $(VM_CORE)
	$(CXX) $(CXXFLAGS) $(STATIC) -pthread -o $@ $(OBJ) $(BLOB_DYN) $(BLOB_STAT) $(VM_CORE) $(LDFLAGS) -Wl,-z,noexecstack

$(VM_CORE): vm/vm_main.cpp src/bytecode.hpp src/webapi.hpp
	mkdir -p build
	$(CXX) $(CXXFLAGS) -pthread -DDJAVI_VM_NO_MAIN -c -o $@ vm/vm_main.cpp

$(VM_DYN): vm/vm_main.cpp src/bytecode.hpp
	mkdir -p build
	$(CXX) $(CXXFLAGS) -o $@ vm/vm_main.cpp $(LDFLAGS)

$(VM_STAT): vm/vm_main.cpp src/bytecode.hpp
	mkdir -p build
	$(CXX) $(CXXFLAGS) $(VM_STATIC) -o $@ vm/vm_main.cpp $(LDFLAGS)

$(BLOB_DYN): $(VM_DYN)
	cd build && ld -r -b binary djavi-vm -o vm_dynamic_blob.o

$(BLOB_STAT): $(VM_STAT)
	cd build && ld -r -b binary djavi-vm-static -o vm_static_blob.o

src/%.o: src/%.cpp $(HDR)
	$(CXX) $(CXXFLAGS) -c $< -o $@

install: $(TARGET)
	install -d $(DESTDIR)/usr/local/bin
	install -m 0755 $(TARGET) $(DESTDIR)/usr/local/bin/djavi

uninstall:
	rm -f $(DESTDIR)/usr/local/bin/djavi

test: $(TARGET)
	./tests/run_tests.sh

clean:
	rm -f $(OBJ) $(TARGET)
	rm -rf build
	rm -f tests/out/*
