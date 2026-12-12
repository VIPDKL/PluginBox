# PluginBox 构建脚本，支持 64 位与 32 位
CC64   := x86_64-w64-mingw32-gcc
CXX64  := x86_64-w64-mingw32-g++
RC64   := x86_64-w64-mingw32-windres
CC32   := i686-w64-mingw32-gcc
CXX32  := i686-w64-mingw32-g++
RC32   := i686-w64-mingw32-windres

C_SRC   := $(wildcard src/core/*.c) $(wildcard src/net/*.c) $(wildcard src/pack/*.c) \
           $(wildcard src/ui/*.c) $(wildcard src/app/*.c) src/main.c
CXX_SRC := src/ui/gfx.cpp
RC_SRC  := src/res/app.rc

INC      := -Isrc -Isrc/core -Isrc/ui -Isrc/net -Isrc/pack -Isrc/app
CFLAGS   := -std=c11 -O2 -pipe -Wall -Wextra -Wno-unused-parameter -DUNICODE -D_UNICODE -MMD -MP $(INC)
CXXFLAGS := -std=c++17 -O2 -pipe -Wall -Wextra -Wno-unused-parameter -DUNICODE -D_UNICODE -MMD -MP $(INC)
LIBS     := -mwindows -static -static-libgcc -static-libstdc++ \
            -lcomctl32 -lgdiplus -lshell32 -lole32 -lcomdlg32 -lshlwapi -lwinhttp \
            -luxtheme -lgdi32 -luser32 -ladvapi32 -lmsimg32 -ldwmapi
LDFLAGS  := -Wl,-O1,--gc-sections -s -municode

OBJ64 := $(patsubst %.c,build/x64/%.o,$(C_SRC)) $(patsubst %.cpp,build/x64/%.o,$(CXX_SRC)) build/x64/res/app.res.o
OBJ32 := $(patsubst %.c,build/x86/%.o,$(C_SRC)) $(patsubst %.cpp,build/x86/%.o,$(CXX_SRC)) build/x86/res/app.res.o

.PHONY: all x64 x86 clean dirs icon

all: x64 x86

dirs:
	@mkdir -p dist build/x64/src build/x86/src

icon:
	@python3 tools/make_icon.py src/res/icon.ico

x64: dirs x64bin
x86: dirs x86bin

x64bin: dist/PluginBox64.exe
x86bin: dist/PluginBox32.exe

build/x64/%.o: %.c
	@mkdir -p $(dir $@)
	$(CC64) $(CFLAGS) -c $< -o $@

build/x64/%.o: %.cpp
	@mkdir -p $(dir $@)
	$(CXX64) $(CXXFLAGS) -c $< -o $@

build/x64/res/app.res.o: src/res/app.rc src/res/app.manifest src/res/icon.ico
	@mkdir -p $(dir $@)
	$(RC64) --codepage=65001 -I src/res -O coff $< $@

dist/PluginBox64.exe: $(OBJ64)
	$(CXX64) -o $@ $(OBJ64) $(LIBS) $(LDFLAGS)
	@ls -lh $@

build/x86/%.o: %.c
	@mkdir -p $(dir $@)
	$(CC32) $(CFLAGS) -c $< -o $@

build/x86/%.o: %.cpp
	@mkdir -p $(dir $@)
	$(CXX32) $(CXXFLAGS) -c $< -o $@

build/x86/res/app.res.o: src/res/app.rc src/res/app.manifest src/res/icon.ico
	@mkdir -p $(dir $@)
	$(RC32) --codepage=65001 -I src/res -O coff $< $@

dist/PluginBox32.exe: $(OBJ32)
	$(CXX32) -o $@ $(OBJ32) $(LIBS) $(LDFLAGS)
	@ls -lh $@

-include $(OBJ64:.o=.d) $(OBJ32:.o=.d)

clean:
	rm -rf build dist/*.exe
