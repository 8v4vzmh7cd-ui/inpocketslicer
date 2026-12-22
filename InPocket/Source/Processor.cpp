#include "Processor.h"
#include "Editor.h"
using namespace juce;

double Processor::gridBeats (int i, double bar)
{
    switch (i) { case 0: return bar * 2; case 1: return bar; case 2: return 2; case 3: return 1; case 4: return 0.5;
                 case 5: return 1.0 / 3; case 6: return 0.25; case 7: return 0.125; default: return 0.25; }
}

AudioProcessorValueTreeState::ParameterLayout Processor::layout()
{
    AudioProcessorValueTreeState::ParameterLayout l;
    auto choice = [&] (const char* id, const char* n, StringArray c, int d) { l.add (std::make_unique<AudioParameterChoice> (ParameterID { id, 1 }, n, c, d)); };
    choice ("mode", "Mode", { "Full vocal", "Slices" }, 0);
    choice ("grid", "Grid", { "2 bars", "1 bar", "1/2", "1/4", "1/8", "1/8T", "1/16", "1/32" }, 6);
    choice ("sliceby", "Slice at", { "Grid", "Every word" }, 0);
    choice ("playfrom", "Play full vocal from", { "Song", "Keys" }, 0);
    choice ("engine", "Sound", { "Vocal", "Music" }, 0);
    choice ("hold", "Key press", { "Play to end", "While held" }, 0);
    choice ("overlap", "Overlap", { "One at a time", "Layer" }, 0);
    choice ("keysnap", "Key timing", { "As played", "1/8", "1/16", "1/32" }, 0);
    l.add (std::make_unique<AudioParameterInt> (ParameterID { "songpos", 1 }, "Song start (16ths)", 0, 6400, 0));
    l.add (std::make_unique<AudioParameterInt> (ParameterID { "root", 1 }, "First key", 0, 96, 36));
    l.add (std::make_unique<AudioParameterFloat> (ParameterID { "tighten", 1 }, "Tighten", NormalisableRange<float> (0, 100, 1), 100.0f));
    l.add (std::make_unique<AudioParameterFloat> (ParameterID { "pitch", 1 }, "Pitch", NormalisableRange<float> (-12, 12, 1), 0.0f));
    l.add (std::make_unique<AudioParameterFloat> (ParameterID { "gain", 1 }, "Volume", NormalisableRange<float> (-36, 12, 0.1f), 0.0f));
    return l;
}
static const char* renderParams[] = { "mode", "grid", "sliceby", "engine", "tighten", "pitch" };

Processor::Processor()
    : AudioProcessor (BusesProperties().withOutput ("Output", AudioChannelSet::stereo(), true)), Thread ("InPocket fit"),
      apvts (*this, nullptr, "InPocket", layout())
{
    for (auto* p : renderParams) apvts.addParameterListener (p, this);
    startThread();
}
Processor::~Processor()
{
    for (auto* p : renderParams) apvts.removeParameterListener (p, this);
    signalThreadShouldExit(); notify(); stopThread (8000);
}

void Processor::parameterChanged (const String& id, float)
{
    if (id == "mode" || id == "sliceby" || id == "grid")
    {
        const ScopedLock l (lock);
        if (id == "grid") edit.pins.clear();
        else { edit.useCustom = false; edit.custom.clear(); }
    }
    ++dirty; notify();
}
void Processor::prepareToPlay (double rate, int)
{
    if (std::abs (rate - sr.load()) > 0.5) { sr = rate; ++dirty; notify(); }
    for (auto& v : voices) v.on = false;
    nextSongPos = -1e18;
}

// ------------------------------------------------------------------ loading
void Processor::loadFile (const File& f)
{
    { const ScopedLock l (lock); req.want = true; req.keepEdit = false; req.file = f; req.packed.reset(); req.name = {}; error = {}; }
    working = true; notify();
}

static double bpmFromName (const String& n)
{
    // "Vox_140bpm", "140 BPM Dm", then any lone number that looks like a tempo
    auto s = n.toLowerCase(); int at = s.indexOf ("bpm");
    if (at >= 0)
    {
        auto before = s.substring (0, at).trimCharactersAtEnd (" _-"); auto num = before.getLastCharacters (6);
        int k = num.length(); while (k > 0 && String ("0123456789.").containsChar (num[k - 1])) --k;
        double v = num.substring (k).getDoubleValue(); if (v >= 50 && v <= 220) return v;
        auto after = s.substring (at + 3).trimCharactersAtStart (" _-"); v = after.getDoubleValue(); if (v >= 50 && v <= 220) return v;
    }
    for (auto& t : StringArray::fromTokens (s, " _-()[]", "")) if (t.containsOnly ("0123456789") && t.length() >= 2 && t.length() <= 3)
        { double v = t.getDoubleValue(); if (v >= 70 && v <= 190) return v; }
    return 0;
}

void Processor::doLoad (const File& f, MemoryBlock packed, String name, bool keepEdit)
{
    AudioFormatManager fm; fm.registerBasicFormats();
    std::unique_ptr<AudioFormatReader> rd;
    if (packed.getSize() > 0) rd.reset (fm.createReaderFor (std::make_unique<MemoryInputStream> (packed, false)));
    if (rd == nullptr && f != File()) rd.reset (fm.createReaderFor (f));
    auto fail = [&] (String m) { const ScopedLock l (lock); error = m; ++version; };
    if (rd == nullptr || rd->lengthInSamples < 64 || rd->sampleRate < 1000) return fail (f.existsAsFile() || packed.getSize() ? "Can't read that file. Use WAV, AIFF, FLAC, MP3 or OGG." : "Can't find the sample file: " + f.getFullPathName());
    if (rd->lengthInSamples / rd->sampleRate > 900) return fail ("That file is over 15 minutes. Trim it first.");

    auto L = std::make_shared<Loaded>(); const int n = (int) rd->lengthInSamples, ch = jlimit (1, 2, (int) rd->numChannels);
    AudioBuffer<float> b (ch, n); rd->read (&b, 0, n, 0, true, ch > 1);
    L->audio.sr = rd->sampleRate;
    for (int c = 0; c < ch; ++c) L->audio.ch.emplace_back (b.getReadPointer (c), b.getReadPointer (c) + n);
    L->name = name.isNotEmpty() ? name : f.getFileNameWithoutExtension(); L->path = f.getFullPathName();
    L->nameBpm = bpmFromName (L->name);
    L->an = ip::analyse (L->audio); L->tempo = ip::detectTempo (L->an, L->audio.seconds(), bpmKnown ? bpm.load() : 0.0);
    for (int i = 0; i < n; i += L->peakStep) { auto r = b.findMinMax (0, i, jmin (L->peakStep, n - i)); L->peaks.push_back ({ r.getStart(), r.getEnd() }); }
    if (packed.getSize() > 0) L->packed = std::move (packed);
    else
    {
        FlacAudioFormat fl; auto mo = std::make_unique<MemoryOutputStream> (L->packed, false);
        auto rate = L->audio.sr; if (! fl.getPossibleSampleRates().contains ((int) rate)) rate = 48000;
        AudioBuffer<float> safe (b); for (int c = 0; c < ch; ++c) FloatVectorOperations::clip (safe.getWritePointer (c), safe.getReadPointer (c), -1.0f, 0.999999f, n);
        std::unique_ptr<AudioFormatWriter> w (rate == L->audio.sr ? fl.createWriterFor (mo.get(), rate, (unsigned) ch, 24, {}, 5) : nullptr);
        if (w) { mo.release(); w->writeFromAudioSampleBuffer (safe, 0, n); }
    }
    const ScopedLock l (lock);
    loaded = L; error = {};
    if (! keepEdit) { Edit e; defaultEdit (e, *L); edit = e; }
    ++version;
}

void Processor::defaultEdit (Edit& e, const Loaded& L) const
{
    const double h = bpm.load();
    if (L.nameBpm > 0) { e.srcBpm = L.nameBpm; e.bpmFrom = "from the file name"; }
    else if (L.tempo.confidence > 0.35) { e.srcBpm = L.tempo.bpm; e.bpmFrom = std::abs (L.tempo.bpm - h) < 0.01 ? "matches your project" : "detected, check it"; }
    else { e.srcBpm = h; e.bpmFrom = "assumed same as project"; }
    e.start = L.an.firstSound; e.end = L.an.lastSound;
    // round the length up to whole bars, so loops loop
    const double bar = beatsPerBar.load() * 60.0 / e.srcBpm, bars = std::ceil ((e.end - e.start) / bar - 0.05);
    e.end = jmin (L.audio.seconds(), e.start + jmax (1.0, bars) * bar);
}

void Processor::setEdit (const Edit& e) { { const ScopedLock l (lock); edit = e; } ++dirty; notify(); }
void Processor::autoStartEnd()
{
    { const ScopedLock l (lock); if (! loaded) return; Edit e; defaultEdit (e, *loaded); e.srcBpm = edit.srcBpm; e.bpmFrom = edit.bpmFrom; edit = e; }
    ++dirty; notify();
}
void Processor::fileStart()
{
    { const ScopedLock l (lock); if (! loaded) return; edit.start = 0; edit.pins.clear(); }
    ++dirty; notify();
}

ip::Settings Processor::settings (const Edit& e) const
{
    ip::Settings s; s.start = e.start; s.end = e.end; s.srcBpm = e.srcBpm; s.hostBpm = bpm.load(); s.beatsPerBar = beatsPerBar.load();
    s.mode = param ("mode") > 0.5f ? ip::Mode::Slices : ip::Mode::Full;
    s.gridBeats = gridBeats ((int) param ("grid"), s.beatsPerBar);
    s.sliceBy = param ("sliceby") > 0.5f ? ip::SliceBy::Words : ip::SliceBy::Grid;
    s.tighten = param ("tighten") / 100.0; s.useCustom = e.useCustom; s.custom = e.custom; s.pins = e.pins; return s;
}

void Processor::doRender()
{
    const int want = dirty.load();
    std::shared_ptr<const Loaded> L; Edit e; { const ScopedLock l (lock); L = loaded; e = edit; }
    if (! L) { done = want; return; }
    auto r = std::make_shared<Rendered>(); r->sr = sr.load(); auto s = settings (e); r->hostBpm = s.hostBpm;
    r->plan = ip::makePlan (L->an, s);
    static thread_local ip::Audio conv; static thread_local std::weak_ptr<const Loaded> convOf;
    const ip::Audio* src = &L->audio;
    if (std::abs (L->audio.sr - r->sr) > 0.5)
    {
        if (convOf.lock() != L || std::abs (conv.sr - r->sr) > 0.5) { conv = ip::toRate (L->audio, r->sr); convOf = L; }
        src = &conv;
    }
    auto y = ip::render (*src, L->an, r->plan, r->hostBpm, param ("engine") < 0.5f, param ("pitch"), [&] { return dirty.load() != want || threadShouldExit(); });
    if (dirty.load() != want || y.empty() || y[0].empty()) return;
    r->audio.setSize (2, (int) y[0].size());
    for (int c = 0; c < 2; ++c) r->audio.copyFrom (c, 0, y[(size_t) jmin (c, (int) y.size() - 1)].data(), (int) y[0].size());
    keepAlive.push_back (r);
    { const SpinLock::ScopedLockType l (swap); rendered = r; }
    done = want; ++version;
}

void Processor::run()
{
    while (! threadShouldExit())
    {
        Req q; { const ScopedLock l (lock); if (req.want) { q = req; req = {}; } }
        if (q.want) { working = true; doLoad (q.file, std::move (q.packed), q.name, q.keepEdit); ++dirty; }
        if (dirty.load() != done.load())
        {
            working = true; const int d = dirty.load();
            if (! q.want && ! isNonRealtime()) wait (40);          // let a drag settle
            if (dirty.load() == d) doRender();
            continue;
        }
        { const ScopedLock l (lock); if (! req.want) working = false; }
        keepAlive.erase (std::remove_if (keepAlive.begin(), keepAlive.end(), [] (auto& p) { return p.use_count() == 1; }), keepAlive.end());
        wait (keepAlive.size() > 1 ? 500 : -1);
    }
}

// ------------------------------------------------------------------ playing
void Processor::startVoice (const std::shared_ptr<const Rendered>& r, int slice, int note, float vel, int delay, double skip, bool song, double songPos)
{
    const double spb = r->samplesPerBeat(); const int total = r->audio.getNumSamples();
    double a, b;
    if (song) { a = songPos; b = r->plan.beats * spb; }
    else { if (! isPositiveAndBelow (slice, (int) r->plan.slices.size())) return; auto& s = r->plan.slices[(size_t) slice]; a = s.beat0 * spb + skip; b = s.beat1 * spb; }
    if (a >= jmin (b, (double) total)) return;
    Voice* v = nullptr; for (auto& x : voices) if (! x.on) { v = &x; break; }
    if (v == nullptr) v = &voices[0];
    v->r = r; v->pos = std::floor (a + 0.5); v->end = jmin (b, (double) total); v->delay = delay; v->note = note; v->slice = slice; v->vel = vel;
    v->gain = 0; v->releasing = false; v->song = song; v->on = true;
}

void Processor::renderVoices (AudioBuffer<float>& out, int from, int n)
{
    const float up = (float) (1.0 / (0.0015 * sr.load())), down = (float) (1.0 / (0.004 * sr.load()));
    const double tail = 0.004 * sr.load();
    auto *L = out.getWritePointer (0), *R = out.getWritePointer (1);
    for (auto& v : voices)
    {
        if (! v.on) continue;
        auto *a = v.r->audio.getReadPointer (0), *b = v.r->audio.getReadPointer (1);
        for (int i = 0; i < n; ++i)
        {
            if (v.delay > 0) { --v.delay; if (v.releasing && v.gain <= 0) { v.on = false; break; } continue; }
            if (v.pos >= v.end) { v.on = false; break; }
            v.gain = v.releasing ? v.gain - down : jmin (1.0f, v.gain + up);
            if (v.gain <= 0) { v.on = false; break; }
            const float g = v.vel * v.gain * (float) jmin (1.0, (v.end - v.pos) / tail);
            L[from + i] += g * a[(int) v.pos]; R[from + i] += g * b[(int) v.pos]; v.pos += 1;
        }
    }
}

void Processor::processBlock (AudioBuffer<float>& out, MidiBuffer& midi)
{
    ScopedNoDenormals nd; const int n = out.getNumSamples(); out.clear(); if (out.getNumChannels() < 2 || n == 0) return;
    bool playing = false; double ppq = -1e9;
    if (auto* ph = getPlayHead()) if (auto p = ph->getPosition())
    {
        if (auto b = p->getBpm(); b && *b > 20 && *b < 400)
        {
            if (std::abs (*b - bpm.load()) > 0.005 || ! bpmKnown)
            {
                const bool first = ! bpmKnown.load(); const double old = bpm.load(); bpm = *b; bpmKnown = true;
                if (first && std::abs (old - *b) > 0.005)   // sample was dropped before the project tempo was known
                    if (const ScopedTryLock l (lock); l.isLocked() && loaded && edit.bpmFrom == "assumed same as project") edit.srcBpm = *b;
                if (std::abs (old - *b) > 0.005) { ++dirty; notify(); }
            }
        }
        if (auto t = p->getTimeSignature()) { double q = t->numerator * 4.0 / jmax (1, t->denominator); if (q > 0 && std::abs (q - beatsPerBar.load()) > 1e-6) { beatsPerBar = q; ++dirty; notify(); } }
        playing = p->getIsPlaying(); if (auto q = p->getPpqPosition()) ppq = *q; else playing = false;
    }
    if (isNonRealtime()) for (int i = 0; i < 2000 && (dirty.load() != done.load() || working.load()); ++i) { notify(); Thread::sleep (5); }   // exports always use the finished fit

    std::shared_ptr<const Rendered> r; { const SpinLock::ScopedTryLockType l (swap); if (l.isLocked()) r = rendered; }
    if (r == nullptr) { for (auto& v : voices) if (v.on) { r = v.r; break; } if (r == nullptr) return; }
    const double beatsPerSample = bpm.load() / 60.0 / sr.load();
    const bool full = param ("mode") < 0.5f, songMode = full && param ("playfrom") < 0.5f;
    const bool gate = param ("hold") > 0.5f, layer = param ("overlap") > 0.5f; const int root = (int) param ("root");
    static const double snaps[] = { 0, 0.5, 0.25, 0.125 }; const double snap = snaps[jlimit (0, 3, (int) param ("keysnap"))];

    auto release = [&] (auto pred) { for (auto& v : voices) if (v.on && pred (v)) v.releasing = true; };

    // ---- full vocal locked to the song position
    if (songMode && playing)
    {
        const double at0 = (ppq - param ("songpos") * 0.25) * r->samplesPerBeat(), len = r->plan.beats * r->samplesPerBeat();
        const bool jumped = nextSongPos < -1e17 || std::abs (at0 - nextSongPos) > 0.004 * sr.load() || songSource != r.get();
        if (jumped) { release ([] (Voice& v) { return v.song; }); if (at0 >= 0 && at0 < len) startVoice (r, 0, -1, 1.0f, 0, 0, true, at0); }
        if (at0 < 0 && at0 + n > 0) startVoice (r, 0, -1, 1.0f, (int) std::lround (-at0), 0, true, 0);
        nextSongPos = at0 + n * beatsPerSample * r->samplesPerBeat(); songSource = r.get();
    }
    else { if (wasPlaying || ! songMode) release ([] (Voice& v) { return v.song; }); nextSongPos = -1e18; songSource = nullptr; }
    wasPlaying = playing;

    if (int q = previewReq.exchange (-1); q != -1) { release ([] (Voice& v) { return ! v.song; }); if (q >= 0) startVoice (r, q, -1, 1.0f, 0, 0, false, 0); }

    int cursor = 0;
    for (const auto m : midi)
    {
        const auto msg = m.getMessage(); const int at = jlimit (0, n - 1, m.samplePosition);
        if (at > cursor) { renderVoices (out, cursor, at - cursor); cursor = at; }
        if (msg.isNoteOn() && ! (songMode && playing))
        {
            const int s = msg.getNoteNumber() - root; if (! isPositiveAndBelow (s, (int) r->plan.slices.size())) continue;
            int delay = 0; double skip = 0;
            if (snap > 0 && playing)
            {
                const double p = ppq + at * beatsPerSample, d = (p - std::round (p / snap) * snap) / beatsPerSample;
                if (d < 0) delay = (int) std::lround (-d); else skip = d;   // early: wait for the grid. late: jump in so it lines up.
            }
            if (full || ! layer) { for (auto& v : voices) if (v.on && ! v.song) { if (delay > 0) v.end = jmin (v.end, v.pos + delay + 0.004 * sr.load()); else v.releasing = true; } }
            startVoice (r, s, msg.getNoteNumber(), 0.35f + 0.65f * msg.getFloatVelocity(), delay, skip, false, 0);
        }
        else if (msg.isNoteOff()) { if (gate) { const int note = msg.getNoteNumber(); release ([note] (Voice& v) { return v.note == note; }); } }
        else if (msg.isAllNotesOff() || msg.isAllSoundOff()) release ([] (Voice&) { return true; });
    }
    renderVoices (out, cursor, n - cursor);
    out.applyGain (Decibels::decibelsToGain (param ("gain")));

    double pb = -1; int act = -1;
    for (auto& v : voices) if (v.on && ! v.releasing && v.delay == 0) { pb = v.pos / v.r->samplesPerBeat(); act = v.slice; }
    playBeat = pb; activeSlice = act;
}

// ------------------------------------------------------------------ project save / load
void Processor::getStateInformation (MemoryBlock& mb)
{
    auto t = apvts.copyState(); std::shared_ptr<const Loaded> L;
    ValueTree x ("Sample");
    {
        const ScopedLock l (lock); L = loaded;
        x.setProperty ("start", edit.start, nullptr); x.setProperty ("end", edit.end, nullptr); x.setProperty ("bpm", edit.srcBpm, nullptr); x.setProperty ("from", edit.bpmFrom, nullptr);
        StringArray c, p; for (double d : edit.custom) c.add (String (d, 6)); for (auto& k : edit.pins) p.add (String (k.first) + ":" + String (k.second, 6));
        x.setProperty ("useCustom", edit.useCustom, nullptr); x.setProperty ("custom", c.joinIntoString (" "), nullptr); x.setProperty ("pins", p.joinIntoString (" "), nullptr);
    }
    if (L) { x.setProperty ("path", L->path, nullptr); x.setProperty ("name", L->name, nullptr); }
    if (auto old = t.getChildWithName ("Sample"); old.isValid()) t.removeChild (old, nullptr);
    t.appendChild (x, nullptr);
    MemoryOutputStream o (mb, false); o.writeInt (0x31504e49); t.writeToStream (o);
    const auto size = L ? L->packed.getSize() : 0; o.writeInt64 ((int64) size); if (size) o.write (L->packed.getData(), size);
}
void Processor::setStateInformation (const void* d, int n)
{
    MemoryInputStream in (d, (size_t) n, false); if (n < 8 || in.readInt() != 0x31504e49) return;
    auto t = ValueTree::readFromStream (in); if (! t.isValid()) return;
    auto x = t.getChildWithName ("Sample"); if (x.isValid()) t.removeChild (x, nullptr);
    apvts.replaceState (t);
    const auto size = in.readInt64(); MemoryBlock b; if (size > 0 && size <= in.getNumBytesRemaining()) in.readIntoMemoryBlock (b, (ssize_t) size);
    if (! x.isValid() || ! x.hasProperty ("path")) return;
    {
        const ScopedLock l (lock); Edit e; e.start = x["start"]; e.end = x["end"]; e.srcBpm = jlimit (30.0, 300.0, (double) x["bpm"]); e.bpmFrom = x["from"].toString(); e.useCustom = x["useCustom"];
        for (auto& s : StringArray::fromTokens (x["custom"].toString(), " ", "")) if (s.isNotEmpty()) e.custom.push_back (s.getDoubleValue());
        for (auto& s : StringArray::fromTokens (x["pins"].toString(), " ", "")) if (s.contains (":")) e.pins[s.upToFirstOccurrenceOf (":", false, false).getIntValue()] = s.fromFirstOccurrenceOf (":", false, false).getDoubleValue();
        edit = e; const String path = x["path"].toString();
        req.want = true; req.keepEdit = x.hasProperty ("start"); req.packed = b; req.name = x["name"].toString(); req.file = File::isAbsolutePath (path) ? File (path) : File();
    }
    working = true; notify();
}

// ------------------------------------------------------------------ drag out to the project
static File outDir() { auto d = File::getSpecialLocation (File::userDocumentsDirectory).getChildFile ("InPocket"); d.createDirectory(); return d; }
File Processor::exportAudio (int slice)
{
    auto r = getRendered(); auto L = getLoaded(); if (! r || ! L) return {};
    double b0 = 0, b1 = r->plan.beats; String tag = " in time";
    if (isPositiveAndBelow (slice, (int) r->plan.slices.size())) { b0 = r->plan.slices[(size_t) slice].beat0; b1 = r->plan.slices[(size_t) slice].beat1; tag = " slice " + String (slice + 1); }
    const int a = (int) (b0 * r->samplesPerBeat()), len = jmin (r->audio.getNumSamples() - a, (int) ((b1 - b0) * r->samplesPerBeat()));
    auto f = outDir().getNonexistentChildFile (File::createLegalFileName (L->name + tag + " " + String (r->hostBpm, std::abs (r->hostBpm - std::round (r->hostBpm)) < 0.005 ? 0 : 2) + "bpm"), ".wav", false);
    if (len <= 0) return {};
    AudioBuffer<float> b (2, len); const float g = Decibels::decibelsToGain (param ("gain")); const int fd = jmin (len, (int) (0.004 * r->sr));
    for (int c = 0; c < 2; ++c) { b.copyFrom (c, 0, r->audio, c, a, len); b.applyGain (c, 0, len, g); b.applyGainRamp (c, len - fd, fd, 1, 0); }
    auto os = f.createOutputStream(); if (! os) return {};
    WavAudioFormat w; std::unique_ptr<AudioFormatWriter> wr (w.createWriterFor (os.get(), r->sr, 2, 24, {}, 0)); if (! wr) return {}; os.release();
    wr->writeFromAudioSampleBuffer (b, 0, len); return f;
}
File Processor::exportMidi()
{
    auto r = getRendered(); auto L = getLoaded(); if (! r || ! L) return {};
    MidiMessageSequence q; const int root = (int) param ("root"); const bool full = param ("mode") < 0.5f;
    for (size_t i = 0; i < (full ? 1 : r->plan.slices.size()); ++i)
    {
        auto& s = r->plan.slices[i]; if (root + (int) i > 127) break;
        q.addEvent (MidiMessage::noteOn (1, root + (int) i, (uint8) 127), std::round (s.beat0 * 960)); q.addEvent (MidiMessage::noteOff (1, root + (int) i), std::round (s.beat1 * 960) - 1);
    }
    q.updateMatchedPairs(); MidiFile mf; mf.setTicksPerQuarterNote (960); mf.addTrack (q);
    auto f = outDir().getNonexistentChildFile (File::createLegalFileName (L->name + " pattern"), ".mid", false);
    FileOutputStream o (f); if (! o.openedOk()) return {}; mf.writeTo (o); return f;
}

AudioProcessorEditor* Processor::createEditor() { return new Editor (*this); }
AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new Processor(); }
