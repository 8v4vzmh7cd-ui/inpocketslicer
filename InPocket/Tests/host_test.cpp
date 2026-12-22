// Loads the finished plugin like a DAW would, with a fake transport, and measures where the audio lands.
#include <juce_audio_utils/juce_audio_utils.h>
#include <iostream>
using namespace juce;
struct Head : AudioPlayHead { double bpm = 128, ppq = 0; bool play = false;
    Optional<PositionInfo> getPosition() const override { PositionInfo i; i.setBpm (bpm); i.setPpqPosition (ppq); i.setIsPlaying (play); i.setTimeSignature (TimeSignature { 4, 4 }); return i; } };
static int fails = 0; static void check (const String& w, bool ok, const String& d) { if (! ok) ++fails; std::cout << (ok ? "PASS " : "FAIL ") << w << "  " << d << std::endl; }
struct Win : DocumentWindow { Win() : DocumentWindow ("t", Colours::black, 0) {} };
int main (int argc, char** argv)
{
    ScopedJuceInitialiser_GUI gui; String plug (argv[1]); File wav (File::getCurrentWorkingDirectory().getChildFile (argv[2])); String shots = argc > 3 ? argv[3] : "";
    AudioPluginFormatManager fm; fm.addDefaultFormats(); OwnedArray<PluginDescription> d; VST3PluginFormat v3; v3.findAllTypesForFile (d, plug);
    check ("plugin is recognised", d.size() == 1, d.size() ? d[0]->name + " / " + d[0]->category : ""); if (d.isEmpty()) return 1;
    const double sr = 48000; const int B = 512; String err; auto pi = fm.createPluginInstance (*d[0], sr, B, err); check ("plugin loads", pi != nullptr, err); if (! pi) return 1;
    Head h; pi->setPlayHead (&h); pi->setPlayConfigDetails (0, 2, sr, B); pi->prepareToPlay (sr, B);
    auto run = [&] (double secs, std::vector<std::pair<double, MidiMessage>> ev = {}) { AudioBuffer<float> all (2, (int) (secs * sr / B) * B), b (2, B); all.clear(); for (int p = 0; p + B <= all.getNumSamples(); p += B) { MidiBuffer m; for (auto& e : ev) { int s = (int) std::lround (e.first * sr) - p; if (s >= 0 && s < B) m.addEvent (e.second, s); } b.clear(); pi->processBlock (b, m); for (int c = 0; c < 2; ++c) all.copyFrom (c, p, b, c, 0, B); if (h.play) h.ppq += B / sr * h.bpm / 60; } return all; };
    run (0.05); auto set = [&] (const String& n, float v) { for (auto* p : pi->getParameters()) if (p->getName (64) == n) { p->setValue (v); return; } check ("param " + n, false, ""); };
    auto settle = [&] (int ms) { for (int i = 0; i < ms / 20; ++i) { MessageManager::getInstance()->runDispatchLoopUntil (20); run (0.011); } };
    std::unique_ptr<AudioProcessorEditor> ed (pi->createEditor()); check ("window opens", ed != nullptr, ""); auto win = std::make_unique<Win>(); win->setUsingNativeTitleBar (true); win->setContentNonOwned (ed.get(), true); win->setTopLeftPosition (0, 0); win->setVisible (true); settle (600);
    auto snap = [&] (const String& n) { settle (500); if (shots.isNotEmpty()) { std::system (("import -window root " + shots + "/" + n + ".png").toRawUTF8()); } };
    snap ("empty");
    // Load by project state (the same path a saved session takes)
    { MemoryBlock inner; MemoryOutputStream o (inner, false); ValueTree t ("InPocket"), x ("Sample"); x.setProperty ("path", wav.getFullPathName(), nullptr); x.setProperty ("name", wav.getFileNameWithoutExtension(), nullptr); t.appendChild (x, nullptr); o.writeInt (0x31504e49); t.writeToStream (o); o.writeInt64 (0); o.flush();
      // wrap the way the VST3 host wrapper stores it
      MemoryBlock cur; pi->getStateInformation (cur); auto xml = AudioProcessor::getXmlFromBinary (cur.getData(), (int) cur.getSize()); check ("state readable", xml != nullptr, ""); if (! xml) return 1;
      for (auto* c : xml->getChildIterator()) if (c->hasTagName ("IComponent")) { c->deleteAllTextElements(); c->addTextElement (inner.toBase64Encoding()); }
      MemoryBlock nb; AudioProcessor::copyXmlToBinary (*xml, nb); pi->setStateInformation (nb.getData(), (int) nb.getSize()); }
    settle (2500); snap ("full");
    auto first = [&] (AudioBuffer<float>& a, double from) { float pk = 0; int s0 = (int) (from * sr); for (int i = s0; i < jmin (a.getNumSamples(), s0 + (int) (0.35 * sr)); ++i) pk = jmax (pk, std::abs (a.getSample (0, i))); if (pk < 0.001f) return -1.0; for (int i = s0; i < a.getNumSamples(); ++i) if (std::abs (a.getSample (0, i)) > 0.05f * pk) return i / sr; return -1.0; };
    const double beat = 60 / h.bpm;
    h.play = true; h.ppq = -1; auto a = run (4); double t = first (a, beat - 0.1); check ("song mode: first word lands on bar 1", std::abs (t - beat) < 0.02, String ((t - beat) * 1000, 1) + " ms");
    h.ppq = 4; auto a2 = run (1); check ("song mode: plays when started from the middle", a2.getMagnitude (0, a2.getNumSamples()) > 0.01f, "");
    h.play = false; auto a3 = run (0.3); check ("stops with the project", a3.getMagnitude (0, (int) (0.1 * sr), (int) (0.1 * sr)) == 0, "");
    set ("Play full vocal from", 1); settle (300); snap ("keys"); a = run (2, { { 0.5, MidiMessage::noteOn (1, 36, (uint8) 127) } }); t = first (a, 0.4); check ("full vocal on first key", std::abs (t - 0.5) < 0.02, String ((t - 0.5) * 1000, 1) + " ms");
    set ("Mode", 1); set ("Grid", 4 / 7.0f); settle (1500); snap ("slices");
    set ("Slice at", 1); settle (1200); snap ("words");
    double worst = 0; int heard = 0; for (int i = 0; i < 8; ++i) { auto q = run (0.5, { { 0.1, MidiMessage::noteOn (1, 36 + i, (uint8) 127) } }); double x = first (q, 0); if (x > 0) { ++heard; worst = jmax (worst, std::abs (x - 0.1)); } settle (40); run (1); }
    check ("slices speak as soon as the key is hit", heard == 8 && worst < 0.05, String (heard) + "/8 sounded, slowest " + String (worst * 1000, 1) + " ms");
    h.bpm = 140; run (0.05); settle (1500); snap ("tempo140"); MemoryBlock s; pi->getStateInformation (s); check ("sample saved inside project", s.getSize() > 20000, String ((int) s.getSize() / 1024) + " KB");
    { auto p2 = fm.createPluginInstance (*d[0], sr, B, err); Head h2; p2->setPlayHead (&h2); p2->prepareToPlay (sr, B); p2->setStateInformation (s.getData(), (int) s.getSize()); p2->setNonRealtime (true); AudioBuffer<float> b (2, B); double m = 0; for (int i = 0; i < 100; ++i) { MidiBuffer mm; if (i == 1) mm.addEvent (MidiMessage::noteOn (1, 36, (uint8) 127), 0); b.clear(); p2->processBlock (b, mm); m = jmax (m, (double) b.getMagnitude (0, B)); } check ("reopened project plays on export", m > 0.01, String (m, 2)); }
    win->clearContentComponent(); win.reset(); ed.reset(); pi->releaseResources(); pi.reset(); std::cout << fails << " failures" << std::endl; return fails;
}
