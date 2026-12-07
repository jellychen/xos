/**
 * @file audio-devices.cc
 * @brief Reads headphone and microphone connector state from the local PulseAudio server.
 */

#include "commands.h"
#include "../../backend-internal.h"
#include "../../peripheral-native.h"
#include "../../../../../common/json/codec.h"

namespace XOS::Platform::Internal {
namespace {

/**
 * @brief Borrows a string property when the audio server supplies it.
 * @param value Record to inspect.
 * @param key JSON property name.
 * @return String contents or an empty view.
 */
std::string_view Text(const XOS::Common::Value& value, std::string_view key) {
    const auto* property = value.Find(key);
    const auto* text     = property ? property->GetScalar<std::string>() : nullptr;
    return text ? std::string_view(*text) : std::string_view{};
}

/**
 * @brief Maps one typed connector without inferring jack state from the active audio profile.
 * @param snapshot Destination inventory.
 * @param card Stable card name supplied by the audio server.
 * @param name Native connector name.
 * @param port Connector descriptor from the card's port list.
 */
void AppendPort(
    AudioDevicesStatus&       snapshot,
    std::string_view          card,
    std::string_view          name,
    const XOS::Common::Value& port) {
    const auto type = Text(port, "type");
    if (name.empty() ||
        (type != "Headphones" && type != "Headset" && type != "Mic" && type != "Speaker")) {
        return;
    }
    const bool microphone =
        type == "Mic" || (type == "Headset" && name.find("input") != std::string_view::npos);
    const auto  availability = Text(port, "availability");
    AudioDevice endpoint{
        .id_   = std::string(card) + "/" + std::string(name),
        .kind_ = microphone          ? AudioDeviceKind::MICROPHONE
                 : type == "Speaker" ? AudioDeviceKind::SPEAKER
                                     : AudioDeviceKind::HEADPHONES};
    if (availability == "available" || availability == "yes") {
        endpoint.connected_ = true;
    } else if (availability == "not available" || availability == "no") {
        endpoint.connected_ = false;
    }
    if (microphone) {
        if (name.find("internal-mic") != std::string_view::npos) {
            endpoint.built_in_  = true;
            endpoint.connected_ = true;
        } else if (
            name.find("headset-mic") != std::string_view::npos ||
            name.find("external-mic") != std::string_view::npos) {
            endpoint.built_in_ = false;
        }
    }
    snapshot.devices_.push_back(std::move(endpoint));
}

}  // namespace

/**
 * @brief Reads typed card ports through PulseAudio or a PipeWire PulseAudio-compatible server.
 * @return Headphone and microphone ports or a provider error.
 */
Result<AudioDevicesStatus> ReadNativeAudioDevices() {
    if (!HasLinuxCommand("pactl")) {
        return Unavailable("pactl is required to inspect audio connector state");
    }
    const auto  result = RunLinuxCommand("pactl", {"--format=json", "list", "cards"});
    const auto* output = std::get_if<std::string>(&result);
    if (!output) {
        return Unavailable("Could not contact the local PulseAudio-compatible server");
    }
    const auto  json  = XOS::Common::ParseJson(*output);
    const auto* cards = json ? json.GetValue().GetArray() : nullptr;
    if (!cards) {
        return Unavailable("The audio server did not provide a readable card inventory");
    }
    AudioDevicesStatus snapshot;
    for (const auto& card : *cards) {
        const auto name = Text(card, "name");
        if (name.empty()) {
            continue;
        }
        if (const auto* ports = card.Find("ports")) {
            if (const auto* entries = ports->GetObject()) {
                for (const auto& [portName, port] : entries->entries_) {
                    AppendPort(snapshot, name, portName, port);
                }
            }
        }
    }
    return snapshot;
}

}  // namespace XOS::Platform::Internal
