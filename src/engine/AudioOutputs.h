// AudioOutputs — the Media Kit nodes the DAW can send its output to (M5.3).
//
// Haiku mixes every application through the system Audio Mixer, and the mixer
// holds the machine's default output device. So "the system default" is the
// mixer, and a NAMED device can only be used when its node still has a free
// raw-audio input: an output the mixer already drives cannot be connected to a
// second producer (measured on the dev VM: "Audio Mixer" found=1, "HD Audio"
// found=0, and a BSoundPlayer on HD Audio fails InitCheck). `available` is that
// question answered, so a picker can name a device that is in use instead of
// offering a choice that cannot open.
//
// Haiku-only (Media Kit). Device enumeration cannot be exercised on the host;
// what a machine offers is on the hardware click list (docs/PLAN_1.0.md M5.4),
// the VM's own list is in the M5.3 record.
#pragma once

#include <MediaDefs.h>
#include <MediaNode.h>
#include <MediaRoster.h>

#include <cstring>
#include <string>
#include <vector>

namespace daw {

// One output device. `name` is the node's name — the durable identifier the
// settings store, exactly like a track's input device — and `available` says
// whether the node can take a connection right now.
struct AudioOutputNode {
    std::string name;
    media_node  node{};
    int         channels = 0;     // 0 = the node did not say
    bool        available = false;
};

// Every live physical output device, in the roster's order. The system mixer is
// not a device (it is the "system default" row) and neither is a node that
// produces only. Cheap enough for the UI to build a menu with, and never
// called from the RT thread.
inline std::vector<AudioOutputNode> EnumerateAudioOutputs(BMediaRoster* roster) {
    std::vector<AudioOutputNode> out;
    if (roster == nullptr) return out;

    media_format raw;
    memset(&raw, 0, sizeof(raw));
    raw.type = B_MEDIA_RAW_AUDIO;
    raw.u.raw_audio = media_raw_audio_format::wildcard;

    live_node_info info[32];
    int32 count = 32;
    // An output device CONSUMES the stream: the raw-audio connection is its
    // input (the mirror of AudioInputs.h, which asks for an output).
    if (roster->GetLiveNodes(info, &count, &raw, NULL, NULL, 0) != B_OK)
        return out;
    if (count > 32) count = 32;

    for (int32 i = 0; i < count; i++) {
        const uint32 kind = info[i].node.kind;
        if ((kind & B_PHYSICAL_OUTPUT) == 0) continue;   // not a device
        if ((kind & B_SYSTEM_MIXER) != 0) continue;      // the mixer, not a device
        if (info[i].name[0] == '\0') continue;           // no name to store

        AudioOutputNode n;
        n.name = info[i].name;
        n.node = info[i].node;
        media_input input;
        int32 found = 0;
        if (roster->GetFreeInputsFor(info[i].node, &input, 1, &found,
                                     B_MEDIA_RAW_AUDIO) == B_OK && found > 0) {
            n.available = true;
            n.channels = (int)input.format.u.raw_audio.channel_count;
        }
        out.push_back(n);
    }
    return out;
}

// The live output device called `name`, or false when it is not there (or is
// not connectable) right now. The media_node is a descriptor from the roster's
// live list, which is what BSoundPlayer's node constructor takes.
inline bool FindAudioOutputNode(BMediaRoster* roster, const std::string& name,
                                media_node* out) {
    if (roster == nullptr || out == nullptr || name.empty()) return false;
    for (const AudioOutputNode& n : EnumerateAudioOutputs(roster))
        if (n.name == name && n.available) {
            *out = n.node;
            return true;
        }
    return false;
}

} // namespace daw
