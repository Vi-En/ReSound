cmake_minimum_required(VERSION 3.20)
project(resound VERSION 1.0.0 LANGUAGES C CXX)

set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)

find_package(PkgConfig REQUIRED)
find_package(Threads REQUIRED)
find_package(Qt6 COMPONENTS Widgets Gui Core)

pkg_check_modules(OPUS REQUIRED opus)
pkg_check_modules(SODIUM REQUIRED libsodium)
pkg_check_modules(PIPEWIRE REQUIRED libpipewire-0.3)
pkg_check_modules(PULSE REQUIRED libpulse)
pkg_check_modules(QRENCODE REQUIRED libqrencode)
pkg_check_modules(RNNOISE rnnoise)

add_library(resound_core STATIC
    core/src/lan_guard.cpp
    core/src/protocol.cpp
    core/src/crypto.cpp
    core/src/codec.cpp
    core/src/jitter_buffer.cpp
    core/src/denoiser.cpp
    core/src/pairing.cpp
    core/src/transport.cpp
    core/src/engine.cpp
)
target_include_directories(resound_core PUBLIC core/include ${OPUS_INCLUDE_DIRS} ${SODIUM_INCLUDE_DIRS})
target_link_libraries(resound_core PUBLIC ${OPUS_LIBRARIES} ${SODIUM_LIBRARIES} Threads::Threads)
if(RNNOISE_FOUND)
    target_compile_definitions(resound_core PUBLIC RESOUND_HAVE_RNNOISE=1)
    target_include_directories(resound_core PUBLIC ${RNNOISE_INCLUDE_DIRS})
    target_link_libraries(resound_core PUBLIC ${RNNOISE_LIBRARIES})
else()
    target_compile_definitions(resound_core PUBLIC RESOUND_HAVE_RNNOISE=0)
endif()

add_library(resound_linux_audio STATIC
    linux/audio/pipewire_backend.c
    linux/audio/pulse_backend.c
    linux/audio/linux_audio_factory.cpp
)
target_include_directories(resound_linux_audio PUBLIC linux/audio core/include ${PIPEWIRE_INCLUDE_DIRS} ${PULSE_INCLUDE_DIRS})
target_link_libraries(resound_linux_audio PUBLIC resound_core ${PIPEWIRE_LIBRARIES} ${PULSE_LIBRARIES})

add_executable(resound-cli linux/cli/main.cpp)
target_include_directories(resound-cli PRIVATE ${QRENCODE_INCLUDE_DIRS})
target_link_libraries(resound-cli PRIVATE resound_linux_audio ${QRENCODE_LIBRARIES})

if(Qt6_FOUND)
    add_executable(resound-gui
        linux/gui/spring.hpp
        linux/gui/segmented_control.hpp
        linux/gui/segmented_control.cpp
        linux/gui/toggle_switch.hpp
        linux/gui/toggle_switch.cpp
        linux/gui/sidebar_nav.hpp
        linux/gui/sidebar_nav.cpp
        linux/gui/smooth_stack.hpp
        linux/gui/smooth_stack.cpp
        linux/gui/status_orb_widget.hpp
        linux/gui/status_orb_widget.cpp
        linux/gui/audio_meter_widget.hpp
        linux/gui/audio_meter_widget.cpp
        linux/gui/latency_graph_widget.hpp
        linux/gui/latency_graph_widget.cpp
        linux/gui/qr_widget.hpp
        linux/gui/qr_widget.cpp
        linux/gui/main_window.hpp
        linux/gui/main_window.cpp
        linux/gui/main.cpp
    )
    target_include_directories(resound-gui PRIVATE ${QRENCODE_INCLUDE_DIRS})
    target_link_libraries(resound-gui PRIVATE resound_linux_audio Qt6::Widgets Qt6::Gui Qt6::Core ${QRENCODE_LIBRARIES})
endif()

enable_testing()
foreach(test_name lan_guard crypto ring_buffer codec_jitter e2e_loopback)
    add_executable(test_${test_name} tests/test_${test_name}.cpp)
    target_link_libraries(test_${test_name} PRIVATE resound_core)
    add_test(NAME test_${test_name} COMMAND test_${test_name})
endforeach()
