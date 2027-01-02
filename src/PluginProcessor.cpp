#include "PluginProcessor.h"
#include "PluginEditor.h"

using namespace looper;

static juce::AudioProcessorValueTreeState::ParameterLayout makeLayout()
{
    using namespace juce;
    AudioProcessorValueTreeState::ParameterLayout l;
    auto knob = [&] (String id, String name, float def) { l.add (std::make_unique<AudioParameterFloat> (ParameterID (id, 1), name, NormalisableRange<float> (0, 100), def)); };
    auto button = [&] (String id, String name) { l.add (std::make_unique<AudioParameterBool> (ParameterID (id, 1), name, false)); };
    for (int t = 1; t <= kMinTracks; ++t) knob ("level" + String (t), "Track " + String (t) + " Level", 100);
    knob ("output", "Output Level", 100);
    knob ("infx", "Input FX Knob", 60);
    knob ("trfx", "Track FX Knob", 45);
    const char* names[][2] = { { "play", "Rec/Play" }, { "stop", "Stop" }, { "undo", "Undo/Redo" }, { "clear", "Clear" } };
    for (auto& n : names) for (int t = 1; t <= kMinTracks; ++t) button (String (n[0]) + String (t), "Track " + String (t) + " " + n[1]);
    button ("all", "All Start/Stop");
    button ("rhythm", "Rhythm Start/Stop");
    // Tracks 6-9 were added later. They go last so hosts that number parameters keep their existing links.
    for (int t = kMinTracks + 1; t <= kTracks; ++t) knob ("level" + String (t), "Track " + String (t) + " Level", 100);
    for (auto& n : names) for (int t = kMinTracks + 1; t <= kTracks; ++t) button (String (n[0]) + String (t), "Track " + String (t) + " " + n[1]);
    for (int t = 1; t <= kTracks; ++t) button ("fx" + String (t), "Track " + String (t) + " FX On/Off");
    for (int i = 0; i < kSlots; ++i) button ("infxon" + String (i + 1), "Input FX " + String::charToString ("ABCD"[i]) + " On/Off");
    for (int i = 0; i < kSlots; ++i) button ("trfxon" + String (i + 1), "Track FX " + String::charToString ("ABCD"[i]) + " On/Off");
    button ("tap", "Tap Tempo");
    return l;
}

LooperProcessor::LooperProcessor()
    : AudioProcessor (BusesProperties().withInput ("Input", juce::AudioChannelSet::stereo()).withOutput ("Output", juce::AudioChannelSet::stereo())),
      params (*this, nullptr, "PARAMS", makeLayout())
{
    for (int t = 0; t < kTracks; ++t)
    {
        faders[t] = params.getRawParameterValue ("level" + juce::String (t + 1));
        stops[t] = params.getRawParameterValue ("stop" + juce::String (t + 1));
    }
    output = params.getRawParameterValue ("output");
    fxKnob[0] = params.getRawParameterValue ("infx");
    fxKnob[1] = params.getRawParameterValue ("trfx");
    auto on = [this] (const juce::String& id, std::function<void()> fire) { triggers.push_back ({ params.getRawParameterValue (id), std::move (fire) }); };
    const std::pair<const char*, Cmd> b[] = { { "play", Cmd::Play }, { "stop", Cmd::Stop }, { "undo", Cmd::Undo }, { "clear", Cmd::Clear } };
    for (auto& x : b) for (int t = 0; t < kTracks; ++t)
        on (juce::String (x.first) + juce::String (t + 1), [this, cmd = x.second, t]
        {
            engine.postFromAudioThread (cmd, t);
            if (cmd == Cmd::Stop) stopHeld[t] = 0.001f;        // the hold starts now
        });
    on ("all", [this] { engine.postFromAudioThread (Cmd::AllStartStop, 0); });
    on ("rhythm", [this] { engine.postFromAudioThread (Cmd::Rhythm, 0); });
    on ("tap", [this] { tapped = juce::Time::getMillisecondCounterHiRes(); });
    for (int t = 0; t < kTracks; ++t) on ("fx" + juce::String (t + 1), [this, t] { settings.toggle (trackId (t, T_FX)); });
    for (int s = 0; s < 2; ++s) for (int i = 0; i < kSlots; ++i)
        on ((s ? "trfxon" : "infxon") + juce::String (i + 1), [this, s, i] { if (switchFx (s, i)) fxSwitched[s] = true; });
    startTimerHz (20);
}

void LooperProcessor::timerCallback()
{
    engine.refill();
    for (int s = 0; s < 2; ++s) if (fxSwitched[s].exchange (false)) syncFxKnob (s);
    if (const double at = tapped.exchange (0); at > 0) tapTempo (at);
}

void LooperProcessor::prepareToPlay (double rate, int block) { engine.prepare (rate, block); engine.refill(); }

bool LooperProcessor::isBusesLayoutSupported (const BusesLayout& l) const
{
    auto in = l.getMainInputChannelSet(), out = l.getMainOutputChannelSet();
    return out == juce::AudioChannelSet::stereo() && (in == juce::AudioChannelSet::stereo() || in == juce::AudioChannelSet::mono());
}

void LooperProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
{
    juce::ScopedNoDenormals noDenormals;

    host.playing = false;
    if (auto* ph = getPlayHead())
        if (auto pos = ph->getPosition())
        {
            if (auto bpm = pos->getBpm()) host.bpm = *bpm;
            if (auto sig = pos->getTimeSignature(); sig && sig->numerator > 0 && sig->denominator > 0) { host.num = sig->numerator; host.den = sig->denominator; }
            if (auto ppq = pos->getPpqPosition())
            {
                host.playing = pos->getIsPlaying();
                host.ppq = *ppq;
                const double bar = host.num * 4.0 / host.den;
                host.barStart = pos->getPpqPositionOfLastBarStart().orFallback (std::floor (*ppq / bar) * bar);
            }
        }

    // Host-automated buttons fire when they go from off to on.
    const bool baseline = resync.exchange (false);
    for (auto& t : triggers)
    {
        const bool now = t.value->load() > 0.5f;
        if (now && ! t.last && ! baseline) t.fire();
        t.last = now;
    }
    const double blockMs = getSampleRate() > 0 ? buffer.getNumSamples() * 1000.0 / getSampleRate() : 0.0;
    for (int t = 0; t < kTracks; ++t)
    {
        float held = stopHeld[t];
        if (held <= 0) continue;
        held = baseline || stops[t]->load() <= 0.5f ? 0.0f : held + (float) blockMs;
        if (held > kClearHold) { engine.postFromAudioThread (Cmd::Clear, t); holdCleared = t; held = 0; }
        stopHeld[t] = held;
    }
    for (int s = 0; s < 2; ++s)
    {
        const float v = fxKnob[s]->load();
        if (v != lastKnob[s] && ! baseline)
            settings.set (fxId (s, settings.geti (s ? G_TRBANK : G_INBANK), settings.geti (s ? G_TRTARGET : G_INTARGET), F_P1), v);
        lastKnob[s] = v;
    }

    // MIDI notes: C2(36)+ rec/play 1-5, stop 1-5, undo 1-5, then all start/stop and rhythm,
    // then rec/play 6-9, stop 6-9, undo 6-9.
    for (const auto m : midi)
    {
        const auto msg = m.getMessage();
        if (! msg.isNoteOn()) continue;
        const int n = msg.getNoteNumber() - 36;
        if (n >= 0 && n < 5) engine.postFromAudioThread (Cmd::Play, n);
        else if (n >= 5 && n < 10) engine.postFromAudioThread (Cmd::Stop, n - 5);
        else if (n >= 10 && n < 15) engine.postFromAudioThread (Cmd::Undo, n - 10);
        else if (n == 15) engine.postFromAudioThread (Cmd::AllStartStop, 0);
        else if (n == 16) engine.postFromAudioThread (Cmd::Rhythm, 0);
        else if (n >= 17 && n < 21) engine.postFromAudioThread (Cmd::Play, n - 17 + 5);
        else if (n >= 21 && n < 25) engine.postFromAudioThread (Cmd::Stop, n - 21 + 5);
        else if (n >= 25 && n < 29) engine.postFromAudioThread (Cmd::Undo, n - 25 + 5);
    }
    midi.clear();

    for (int t = 0; t < kTracks; ++t) engine.controls.fader[t] = faders[t]->load() * 0.01f;
    const float o = output->load() * 0.01f;
    engine.controls.output = o * o;

    const int ins = getTotalNumInputChannels();
    if (buffer.getNumChannels() < 2 || ins < 1) { buffer.clear(); return; }
    auto* l = buffer.getWritePointer (0);
    auto* r = buffer.getWritePointer (1);
    engine.process (l, ins > 1 ? r : l, l, r, buffer.getNumSamples(), host);
}

//==============================================================================
void LooperProcessor::syncFxKnob (int s)
{
    const float v = settings.get (fxId (s, settings.geti (s ? G_TRBANK : G_INBANK), settings.geti (s ? G_TRTARGET : G_INTARGET), F_P1));
    auto& p = param (s ? "trfx" : "infx");
    p.setValueNotifyingHost (p.convertTo0to1 (v));
}

void LooperProcessor::selectFx (int s, int slot) { settings.set (s ? G_TRTARGET : G_INTARGET, (float) slot); syncFxKnob (s); }

bool LooperProcessor::switchFx (int s, int slot)
{
    const int b = settings.geti (s ? G_TRBANK : G_INBANK), id = fxId (s, b, slot, F_ON);
    const bool on = ! settings.on (id);
    if (on && settings.geti (s ? G_TRMODE : G_INMODE) == 0) for (int i = 0; i < kSlots; ++i) settings.set (fxId (s, b, i, F_ON), 0);
    settings.set (id, on ? 1.0f : 0.0f);
    if (on) settings.set (s ? G_TRTARGET : G_INTARGET, (float) slot);
    return on;
}

bool LooperProcessor::tapTempo (double now)
{
    if (engine.tempoLocked.load() || settings.geti (G_SYNCSRC) == 1) { taps.clear(); return false; }
    if (! taps.isEmpty() && now - taps.getLast() > 2000.0) taps.clear();
    taps.add (now);
    if (taps.size() > 5) taps.remove (0);
    if (taps.size() > 1) settings.set (G_TEMPO, (float) (60000.0 * (taps.size() - 1) / (taps.getLast() - taps.getFirst())));
    return true;
}

//==============================================================================
static constexpr int kMagic = 0x35504c42, kVersion = 1;

void LooperProcessor::getStateInformation (juce::MemoryBlock& dest)
{
    std::lock_guard<std::mutex> guard (stateMutex);
    juce::MemoryOutputStream out (dest, false);
    auto tree = params.copyState();
    juce::ValueTree s ("SETTINGS");
    for (int i = 0; i < kSettings; ++i) s.setProperty (juce::Identifier (juce::String (descs()[(size_t) i].key)), settings.get (i), nullptr);
    tree.removeChild (tree.getChildWithName ("SETTINGS"), nullptr);
    tree.addChild (s, -1, nullptr);

    const auto clock = engine.clock();
    out.writeInt (kMagic); out.writeInt (kVersion);
    out.writeString (tree.toXmlString());
    out.writeDouble (clock.sampleRate); out.writeDouble (clock.measureLen); out.writeBool (clock.host);

    for (int t = 0; t < kTracks; ++t)
    {
        const auto rev = engine.revision (t);
        const auto snap = engine.snapshot (t);
        auto& c = saved[t];
        if (snap.len > 0 && (c.rev != rev || c.rate != clock.sampleRate || c.length != snap.len))
        {
            juce::AudioBuffer<float> b (2, snap.len);
            for (int i = 0; i < snap.len; i += kChunk)
                for (int ch = 0; ch < 2; ++ch)
                    if (auto* k = snap.chunks[(size_t) (i / kChunk)]) b.copyFrom (ch, i, k->s[ch], juce::jmin (kChunk, snap.len - i));
                    else b.clear (ch, i, juce::jmin (kChunk, snap.len - i));
            c.scale = juce::jmax (1.0f, b.getMagnitude (0, snap.len));    // FLAC is integer: keep peaks above 0 dB intact
            b.applyGain (1.0f / c.scale);
            c.audio.reset();
            std::unique_ptr<juce::OutputStream> stream = std::make_unique<juce::MemoryOutputStream> (c.audio, false);
            juce::FlacAudioFormat flac;
            if (auto w = flac.createWriterFor (stream, juce::AudioFormatWriterOptions().withSampleRate (clock.sampleRate).withNumChannels (2).withBitsPerSample (24)))
                w->writeFromAudioSampleBuffer (b, 0, snap.len);
            c.rev = rev; c.length = snap.len; c.rate = clock.sampleRate;
        }
        engine.unpin();

        out.writeInt (snap.len);
        if (snap.len <= 0) continue;
        out.writeDouble (snap.lenExact); out.writeInt (snap.off); out.writeInt (snap.measures); out.writeBool (snap.synced);
        out.writeFloat (c.scale); out.writeInt64 ((juce::int64) c.audio.getSize()); out.write (c.audio.getData(), c.audio.getSize());
    }
}

void LooperProcessor::setStateInformation (const void* data, int size)
{
    std::lock_guard<std::mutex> guard (stateMutex);
    juce::MemoryInputStream in (data, (size_t) juce::jmax (0, size), false);
    if (in.readInt() != kMagic || in.readInt() != kVersion) return;
    auto tree = juce::ValueTree::fromXml (in.readString());
    if (! tree.isValid()) return;
    if (auto s = tree.getChildWithName ("SETTINGS"); s.isValid())
        for (int i = 0; i < kSettings; ++i)
        {
            const auto& d = descs()[(size_t) i];       // projects saved by older versions lack the newer settings
            settings.set (i, (float) s.getProperty (juce::Identifier (juce::String (d.key)), d.def));
        }
    params.replaceState (tree);
    resync = true;

    const double rate = in.readDouble(), measureLen = in.readDouble();
    const bool hostSource = in.readBool();
    if (! (rate > 1000.0 && rate < 1.0e6)) return;
    const double here = getSampleRate() > 0 ? getSampleRate() : rate;
    engine.prepare (here, 512);
    const double ratio = here / rate;

    for (int t = 0; t < kTracks; ++t)
    {
        LooperEngine::Loaded d;
        const int len = in.readInt();              // reads 0 (empty) past the end of an older, five-track save
        if (len > 0)
        {
            d.lenExact = in.readDouble(); d.off = in.readInt(); d.measures = in.readInt(); d.synced = in.readBool();
            const float scale = in.readFloat();
            const auto bytes = in.readInt64();
            if (bytes < 0 || bytes > in.getNumBytesRemaining()) return;
            juce::MemoryBlock audio;
            in.readIntoMemoryBlock (audio, (juce::ssize_t) bytes);
            juce::FlacAudioFormat flac;
            std::unique_ptr<juce::AudioFormatReader> reader (flac.createReaderFor (new juce::MemoryInputStream (audio, false), true));
            if (reader != nullptr && reader->numChannels == 2 && reader->lengthInSamples == len)
            {
                juce::AudioBuffer<float> b (2, len);
                reader->read (&b, 0, len, 0, true, true);
                d.lenExact *= ratio; d.off = juce::roundToInt (d.off * ratio);
                const int n = ratio == 1.0 ? len : (int) d.lenExact;
                d.l.resize ((size_t) n); d.r.resize ((size_t) n);
                for (int i = 0; i < n; ++i)
                {
                    const double p = i / ratio; const int a = juce::jmin ((int) p, len - 1), z = (a + 1) % len; const float f = (float) (p - (int) p);
                    d.l[(size_t) i] = scale * (b.getSample (0, a) * (1 - f) + b.getSample (0, z) * f);
                    d.r[(size_t) i] = scale * (b.getSample (1, a) * (1 - f) + b.getSample (1, z) * f);
                }
            }
        }
        engine.load (t, d);
    }
    engine.setClock (measureLen * ratio, hostSource);
}

juce::AudioProcessorEditor* LooperProcessor::createEditor() { return new LooperEditor (*this); }
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new LooperProcessor(); }
