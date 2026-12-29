PROFILE ?= release
PREFIX ?= /usr
DESTDIR ?=

CC ?= gcc
CXX ?= g++
AR ?= ar
PKG_CONFIG ?= pkg-config

# Portable Qt6 moc discovery across Arch/CachyOS, Fedora, Debian, and Ubuntu
QT_LIBEXEC := $(shell $(PKG_CONFIG) --variable=libexecdir Qt6Core 2>/dev/null)
MOC ?= $(firstword $(wildcard $(QT_LIBEXEC)/moc /usr/lib/qt6/moc /usr/lib64/qt6/libexec/moc /usr/lib/x86_64-linux-gnu/qt6/libexec/moc) $(shell command -v moc 2>/dev/null))

BUILD_DIR := build
OBJ_DIR := $(BUILD_DIR)/obj
MOC_DIR := $(BUILD_DIR)/moc

HAS_RNNOISE := $(shell $(PKG_CONFIG) --exists rnnoise && echo 1 || echo 0)
RNNOISE_CFLAGS := $(if $(filter 1,$(HAS_RNNOISE)),-DRESOUND_HAVE_RNNOISE=1 $(shell $(PKG_CONFIG) --cflags rnnoise),-DRESOUND_HAVE_RNNOISE=0)
RNNOISE_LIBS := $(if $(filter 1,$(HAS_RNNOISE)),$(shell $(PKG_CONFIG) --libs rnnoise),)

ifeq ($(PROFILE),cachyos)
    OPT_FLAGS := -O3 -march=native -mtune=native -flto=auto -fno-plt -DNDEBUG
    LDFLAGS_PROFILE := -flto=auto
else ifeq ($(PROFILE),v3)
    OPT_FLAGS := -O3 -march=x86-64-v3 -flto=auto -DNDEBUG
    LDFLAGS_PROFILE := -flto=auto
else ifeq ($(PROFILE),debug)
    OPT_FLAGS := -O0 -g3 -fsanitize=address,undefined -fno-omit-frame-pointer -D_GLIBCXX_ASSERTIONS
    LDFLAGS_PROFILE := -fsanitize=address,undefined
else
    OPT_FLAGS := -O3 -flto=auto -DNDEBUG
    LDFLAGS_PROFILE := -flto=auto
endif

CFLAGS_COMMON := -std=c11 -Wall -Wextra -fPIC $(OPT_FLAGS) $(CFLAGS)
CXXFLAGS_COMMON := -std=c++20 -Wall -Wextra -Wpedantic -fPIC $(OPT_FLAGS) $(CXXFLAGS)
INCLUDES := -Icore/include -Ilinux/audio

CORE_PKG_CFLAGS := $(shell $(PKG_CONFIG) --cflags opus libsodium) $(RNNOISE_CFLAGS)
CORE_PKG_LIBS := $(shell $(PKG_CONFIG) --libs opus libsodium) $(RNNOISE_LIBS) -pthread

AUDIO_PKG_CFLAGS := $(shell $(PKG_CONFIG) --cflags libpipewire-0.3 libpulse)
AUDIO_PKG_LIBS := $(shell $(PKG_CONFIG) --libs libpipewire-0.3 libpulse)

QR_CFLAGS := $(shell $(PKG_CONFIG) --cflags libqrencode)
QR_LIBS := $(shell $(PKG_CONFIG) --libs libqrencode)

QT_CFLAGS := $(shell $(PKG_CONFIG) --cflags Qt6Widgets Qt6Gui Qt6Core) -fPIC
QT_LIBS := $(shell $(PKG_CONFIG) --libs Qt6Widgets Qt6Gui Qt6Core)

CORE_SRCS := \
	core/src/lan_guard.cpp \
	core/src/protocol.cpp \
	core/src/crypto.cpp \
	core/src/codec.cpp \
	core/src/jitter_buffer.cpp \
	core/src/denoiser.cpp \
	core/src/pairing.cpp \
	core/src/transport.cpp \
	core/src/engine.cpp

CORE_OBJS := $(patsubst core/src/%.cpp,$(OBJ_DIR)/core_%.o,$(CORE_SRCS))

LINUX_AUDIO_C_SRCS := \
	linux/audio/pipewire_backend.c \
	linux/audio/pulse_backend.c

LINUX_AUDIO_C_OBJS := $(patsubst linux/audio/%.c,$(OBJ_DIR)/audio_%.o,$(LINUX_AUDIO_C_SRCS))
LINUX_AUDIO_CPP_OBJ := $(OBJ_DIR)/audio_linux_audio_factory.o

CLI_BIN := $(BUILD_DIR)/resound-cli
GUI_BIN := $(BUILD_DIR)/resound-gui
CORE_LIB := $(BUILD_DIR)/libresound.a

GUI_HEADERS_MOC := \
	linux/gui/segmented_control.hpp \
	linux/gui/toggle_switch.hpp \
	linux/gui/sidebar_nav.hpp \
	linux/gui/smooth_stack.hpp \
	linux/gui/status_orb_widget.hpp \
	linux/gui/audio_meter_widget.hpp \
	linux/gui/latency_graph_widget.hpp \
	linux/gui/qr_widget.hpp \
	linux/gui/main_window.hpp

GUI_MOC_SRCS := $(patsubst linux/gui/%.hpp,$(MOC_DIR)/moc_%.cpp,$(GUI_HEADERS_MOC))
GUI_MOC_OBJS := $(patsubst $(MOC_DIR)/%.cpp,$(OBJ_DIR)/%.o,$(GUI_MOC_SRCS))

GUI_SRCS := \
	linux/gui/segmented_control.cpp \
	linux/gui/toggle_switch.cpp \
	linux/gui/sidebar_nav.cpp \
	linux/gui/smooth_stack.cpp \
	linux/gui/status_orb_widget.cpp \
	linux/gui/audio_meter_widget.cpp \
	linux/gui/latency_graph_widget.cpp \
	linux/gui/qr_widget.cpp \
	linux/gui/main_window.cpp \
	linux/gui/main.cpp

GUI_OBJS := $(patsubst linux/gui/%.cpp,$(OBJ_DIR)/gui_%.o,$(GUI_SRCS))

TEST_BINS := \
	$(BUILD_DIR)/test_lan_guard \
	$(BUILD_DIR)/test_crypto \
	$(BUILD_DIR)/test_ring_buffer \
	$(BUILD_DIR)/test_codec_jitter \
	$(BUILD_DIR)/test_e2e_loopback

.PHONY: all cli gui test install uninstall clean dirs

all: dirs $(CORE_LIB) $(CLI_BIN) $(GUI_BIN)

cli: dirs $(CORE_LIB) $(CLI_BIN)

gui: dirs $(CORE_LIB) $(GUI_BIN)

dirs:
	@mkdir -p $(BUILD_DIR) $(OBJ_DIR) $(MOC_DIR)

$(OBJ_DIR)/core_%.o: core/src/%.cpp | dirs
	$(CXX) $(CXXFLAGS_COMMON) $(INCLUDES) $(CORE_PKG_CFLAGS) -c $< -o $@

$(CORE_LIB): $(CORE_OBJS) | dirs
	$(AR) rcs $@ $^

$(OBJ_DIR)/audio_%.o: linux/audio/%.c | dirs
	$(CC) $(CFLAGS_COMMON) $(INCLUDES) $(AUDIO_PKG_CFLAGS) -c $< -o $@

$(LINUX_AUDIO_CPP_OBJ): linux/audio/linux_audio_factory.cpp | dirs
	$(CXX) $(CXXFLAGS_COMMON) $(INCLUDES) -c $< -o $@

$(CLI_BIN): linux/cli/main.cpp $(LINUX_AUDIO_C_OBJS) $(LINUX_AUDIO_CPP_OBJ) $(CORE_LIB) | dirs
	$(CXX) $(CXXFLAGS_COMMON) $(INCLUDES) $(CORE_PKG_CFLAGS) $(QR_CFLAGS) \
		linux/cli/main.cpp $(LINUX_AUDIO_C_OBJS) $(LINUX_AUDIO_CPP_OBJ) $(CORE_LIB) \
		-o $@ $(LDFLAGS_PROFILE) $(LDFLAGS) $(AUDIO_PKG_LIBS) $(QR_LIBS) $(CORE_PKG_LIBS)

$(MOC_DIR)/moc_%.cpp: linux/gui/%.hpp | dirs
	@test -n "$(MOC)" || (echo "Error: Qt6 moc not found. Install qt6-base / qt6-base-dev / qt6-qtbase-devel." && exit 1)
	$(MOC) $< -o $@

$(OBJ_DIR)/moc_%.o: $(MOC_DIR)/moc_%.cpp | dirs
	$(CXX) $(CXXFLAGS_COMMON) $(INCLUDES) $(QT_CFLAGS) -c $< -o $@

$(OBJ_DIR)/gui_%.o: linux/gui/%.cpp | dirs
	$(CXX) $(CXXFLAGS_COMMON) $(INCLUDES) $(QT_CFLAGS) $(QR_CFLAGS) -c $< -o $@

$(GUI_BIN): $(GUI_OBJS) $(GUI_MOC_OBJS) $(LINUX_AUDIO_C_OBJS) $(LINUX_AUDIO_CPP_OBJ) $(CORE_LIB) | dirs
	$(CXX) $(GUI_OBJS) $(GUI_MOC_OBJS) $(LINUX_AUDIO_C_OBJS) $(LINUX_AUDIO_CPP_OBJ) $(CORE_LIB) \
		-o $@ -pie $(LDFLAGS_PROFILE) $(LDFLAGS) $(QT_LIBS) $(QR_LIBS) $(AUDIO_PKG_LIBS) $(CORE_PKG_LIBS)

$(BUILD_DIR)/test_%: tests/test_%.cpp $(CORE_LIB) | dirs
	$(CXX) $(CXXFLAGS_COMMON) $(INCLUDES) $(CORE_PKG_CFLAGS) $< $(CORE_LIB) \
		-o $@ $(LDFLAGS_PROFILE) $(LDFLAGS) $(CORE_PKG_LIBS)

test: dirs $(CORE_LIB) $(TEST_BINS)
	@for t in $(TEST_BINS); do \
		echo "--- $$t ---"; \
		$$t || exit 1; \
	done
	@echo "=== ALL TESTS PASSED ==="

install: all
	install -Dm755 $(CLI_BIN) $(DESTDIR)$(PREFIX)/bin/resound-cli
	install -Dm755 $(GUI_BIN) $(DESTDIR)$(PREFIX)/bin/resound-gui
	install -Dm755 scripts/usb-connect.sh $(DESTDIR)$(PREFIX)/bin/resound-usb-connect
	install -Dm644 packaging/resound.desktop $(DESTDIR)$(PREFIX)/share/applications/resound.desktop
	install -Dm644 packaging/resound.svg $(DESTDIR)$(PREFIX)/share/icons/hicolor/scalable/apps/resound.svg
	install -Dm644 packaging/resound.service $(DESTDIR)$(PREFIX)/lib/systemd/user/resound.service

uninstall:
	rm -f $(DESTDIR)$(PREFIX)/bin/resound-cli
	rm -f $(DESTDIR)$(PREFIX)/bin/resound-gui
	rm -f $(DESTDIR)$(PREFIX)/bin/resound-usb-connect
	rm -f $(DESTDIR)$(PREFIX)/share/applications/resound.desktop
	rm -f $(DESTDIR)$(PREFIX)/share/icons/hicolor/scalable/apps/resound.svg
	rm -f $(DESTDIR)$(PREFIX)/lib/systemd/user/resound.service

clean:
	rm -rf $(BUILD_DIR)
