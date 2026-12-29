#pragma once

#include "resound/audio_backend.hpp"

#include <memory>
#include <string_view>

namespace resound {

// preferred: "auto" (PipeWire first, PulseAudio fallback), "pipewire", "pulse", or "null"
std::shared_ptr<AudioBackend> create_linux_audio_backend(std::string_view preferred = "auto");

bool is_pipewire_available();
bool is_pulseaudio_available();

} // namespace resound
