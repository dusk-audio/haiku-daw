// The model-aware half of MIDI learn: target validation, pruning and the
// insert-index reconciliation a chain edit needs. Kept out of the header so
// Project.h can include MidiLearn.h without a cycle.
#include "MidiLearn.h"

#include "Project.h"

namespace daw {

bool ValidMidiLearnTarget(const Project& p, const MidiBinding& b) {
    if (!MidiBindingValid(b)) return false;
    switch (b.target) {
        case MidiTarget::MasterGain:
            return true;
        case MidiTarget::TrackGain:
        case MidiTarget::TrackPan:
            return p.FindTrack(b.track) != nullptr;
        case MidiTarget::FxParam: {
            const Track* t = p.FindTrack(b.track);
            if (!t) return false;
            if (b.fxIndex < 0 || b.fxIndex >= (int)t->fx.size()) return false;
            // A slot past the descriptor's stored params cannot address a
            // parameter. An empty params vector is allowed (a plugin whose
            // metadata populated the editor but whose descriptor has no
            // stored values yet); there is nothing to range-check it against.
            const std::vector<float>& params = t->fx[(size_t)b.fxIndex].params;
            return params.empty() || b.slot < (int)params.size();
        }
    }
    return false;
}

void PruneMidiBindings(Project& p) {
    for (size_t i = p.midiLearn.size(); i > 0; --i)
        if (!ValidMidiLearnTarget(p, p.midiLearn[i - 1]))
            p.midiLearn.erase(p.midiLearn.begin() + (std::ptrdiff_t)(i - 1));
}

namespace {

// An insert's identity for reconciliation: its type and, for plugin-backed
// effects, the plugin name (the same pair FxIdentity uses for the engine).
bool SameInsert(const EffectDesc& a, const EffectDesc& b) {
    return a.type == b.type && a.pluginName == b.pluginName;
}

} // namespace

void ReconcileFxMidiBindings(Project& p, TrackId track,
                             const std::vector<EffectDesc>& oldChain,
                             const std::vector<EffectDesc>& newChain) {
    for (size_t i = p.midiLearn.size(); i > 0; --i) {
        MidiBinding& b = p.midiLearn[i - 1];
        if (b.target != MidiTarget::FxParam || b.track != track) continue;
        if (b.fxIndex < 0 || b.fxIndex >= (int)oldChain.size()
            || b.fxIndex >= (int)newChain.size()) {
            p.midiLearn.erase(p.midiLearn.begin() + (std::ptrdiff_t)(i - 1));
            continue;
        }
        const EffectDesc& oldDesc = oldChain[(size_t)b.fxIndex];
        if (SameInsert(oldDesc, newChain[(size_t)b.fxIndex])) continue;
        // The insert at this index changed. Follow the identity only when it
        // names exactly one insert in each chain; with duplicates there is no
        // honest answer, so drop the binding rather than silently driving the
        // wrong insert.
        int oldCopies = 0, newCopies = 0, newIndex = -1;
        for (size_t k = 0; k < oldChain.size(); k++)
            if (SameInsert(oldChain[k], oldDesc)) oldCopies++;
        for (size_t k = 0; k < newChain.size(); k++)
            if (SameInsert(newChain[k], oldDesc)) {
                newCopies++;
                newIndex = (int)k;
            }
        if (oldCopies == 1 && newCopies == 1 && newIndex >= 0) {
            b.fxIndex = newIndex;
        } else {
            p.midiLearn.erase(p.midiLearn.begin() + (std::ptrdiff_t)(i - 1));
        }
    }
}

} // namespace daw
