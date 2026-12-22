#include "Editor.h"
using namespace juce;

static String keyName (int n) { return MidiMessage::getMidiNoteName (n, true, true, 3); }

Look::Look()
{
    setColour (Label::textColourId, col::ink); setColour (TooltipWindow::backgroundColourId, col::ink); setColour (TooltipWindow::textColourId, col::text);
    setColour (TextEditor::backgroundColourId, Colours::white); setColour (TextEditor::textColourId, col::ink); setColour (TextEditor::highlightColourId, col::amber); setColour (TextEditor::focusedOutlineColourId, col::ink);
    setColour (Label::textWhenEditingColourId, col::ink); setColour (CaretComponent::caretColourId, col::ink); setColour (ScrollBar::thumbColourId, col::waveDim.brighter (0.3f));
    setColour (Slider::textBoxTextColourId, col::ink); setColour (Slider::textBoxOutlineColourId, Colours::transparentBlack); setColour (TextButton::textColourOffId, col::ink); setColour (TextButton::textColourOnId, col::ink);
}
Typeface::Ptr Look::getTypefaceForFont (const Font& f)
{
    Font g (f);
    if (g.getTypefaceName() == Font::getDefaultSansSerifFontName())
       #if JUCE_WINDOWS
        g.setTypefaceName ("Segoe UI");
       #elif JUCE_MAC
        g.setTypefaceName ("Helvetica Neue");
       #endif
    return LookAndFeel_V4::getTypefaceForFont (g);
}
void Look::drawButtonBackground (Graphics& g, Button& b, const Colour&, bool over, bool down)
{
    auto r = b.getLocalBounds().toFloat().reduced (0.5f); g.setColour (down ? col::line : over ? Colours::white : col::raised); g.fillRoundedRectangle (r, 3); g.setColour (col::line); g.drawRoundedRectangle (r, 3, 1);
}
void Look::drawLinearSlider (Graphics& g, int x, int y, int w, int h, float pos, float, float, Slider::SliderStyle, Slider& s)
{
    auto r = Rectangle<float> ((float) x, (float) y + h * 0.5f - 2, (float) w, 4); g.setColour (col::line); g.fillRoundedRectangle (r, 2);
    const float zero = s.getMinimum() < 0 && s.getMaximum() > 0 ? s.getPositionOfValue (0) : (float) x;
    g.setColour (col::ink); g.fillRoundedRectangle (Rectangle<float>::leftTopRightBottom (jmin (zero, pos), r.getY(), jmax (zero, pos), r.getBottom()), 2);
    g.fillEllipse (pos - 6.5f, y + h * 0.5f - 6.5f, 13, 13); g.setColour (col::amber); g.fillEllipse (pos - 2.5f, y + h * 0.5f - 2.5f, 5, 5);
}

// ------------------------------------------------------------------ option rows
Choice::Choice (Processor& pr, const char* i, StringArray n) : p (pr), id (i), names (std::move (n)) { p.apvts.addParameterListener (id, this); setMouseCursor (MouseCursor::PointingHandCursor); }
Choice::~Choice() { p.apvts.removeParameterListener (id, this); cancelPendingUpdate(); }
void Choice::paint (Graphics& g)
{
    auto r = getLocalBounds().toFloat().reduced (0.5f); g.setColour (col::raised); g.fillRoundedRectangle (r, 3);
    const float w = r.getWidth() / (float) names.size(); const int v = value();
    for (int i = 0; i < names.size(); ++i)
    {
        auto c = Rectangle<float> (r.getX() + i * w, r.getY(), w, r.getHeight());
        if (i == v) { g.setColour (col::ink); g.fillRoundedRectangle (c, 3); } else if (i > 0 && i - 1 != v) { g.setColour (col::line); g.fillRect (c.getX(), c.getY() + 5, 1.0f, c.getHeight() - 10); }
        g.setColour (i == v ? col::amber : col::ink); g.setFont (Font (big ? 16.0f : 13.0f, big ? Font::bold : Font::plain)); g.drawFittedText (names[i], c.toNearestInt().reduced (3, 0), Justification::centred, 1, 0.8f);
    }
    g.setColour (col::line); g.drawRoundedRectangle (r, 3, 1);
}
void Choice::mouseDown (const MouseEvent& e)
{
    const int i = jlimit (0, names.size() - 1, e.x * names.size() / jmax (1, getWidth())); auto* q = p.apvts.getParameter (id);
    q->beginChangeGesture(); q->setValueNotifyingHost (q->convertTo0to1 ((float) i)); q->endChangeGesture(); repaint();
}

// ------------------------------------------------------------------ waveform
WaveView::WaveView (Processor& pr) : p (pr) { addAndMakeVisible (bar); bar.setAutoHide (false); bar.addListener (this); }
void WaveView::resized() { auto r = getLocalBounds(); bar.setBounds (r.removeFromBottom (10)); plot = r; }
float WaveView::xOf (double s) const { return (float) (plot.getX() + (s - from) / len * plot.getWidth()); }
double WaveView::sOf (float x) const { return from + (x - plot.getX()) / jmax (1, plot.getWidth()) * len; }
void WaveView::showAll() { from = 0; len = jmax (0.05, seconds()); syncBar(); repaint(); }
void WaveView::syncBar() { bar.setRangeLimits (0, seconds(), dontSendNotification); bar.setCurrentRange (from, len, dontSendNotification); }
void WaveView::scrollBarMoved (ScrollBar*, double v) { from = v; repaint(); }
void WaveView::zoom (double f, double at) { const double n = jlimit (0.05, jmax (0.05, seconds()), len * f), k = (at - from) / len; len = n; from = jlimit (0.0, jmax (0.0, seconds() - len), at - k * len); syncBar(); repaint(); }
void WaveView::mouseWheelMove (const MouseEvent& m, const MouseWheelDetails& w)
{
    if (! L) return;
    if (std::abs (w.deltaX) > std::abs (w.deltaY) || m.mods.isShiftDown()) { const float d = std::abs (w.deltaX) > std::abs (w.deltaY) ? w.deltaX : w.deltaY; from = jlimit (0.0, jmax (0.0, seconds() - len), from - d * len * 0.6); syncBar(); repaint(); }
    else zoom (std::pow (2.0, -w.deltaY * 1.6), sOf (m.position.x));
}
void WaveView::mouseMagnify (const MouseEvent& m, float f) { if (L) zoom (1.0 / f, sOf (m.position.x)); }
void WaveView::refresh()
{
    auto was = L; L = p.getLoaded(); R = p.getRendered(); if (! dragging) e = p.getEdit();
    if (L != was) showAll(); repaint();
}
WaveView::Target WaveView::hit (Point<float> q) const
{
    if (! L || ! plot.toFloat().contains (q)) return {};
    if (std::abs (q.x - xOf (e.start)) < 7) return { Hit::Start, 0 };
    if (std::abs (q.x - xOf (e.end)) < 7) return { Hit::End, 0 };
    if (R) { int best = -1; float bd = 6; for (int i = 1; i < (int) R->plan.slices.size(); ++i) { float d = std::abs (q.x - xOf (R->plan.slices[(size_t) i].src)); if (d < bd) { bd = d; best = i; } } if (best > 0) return { Hit::Marker, best }; }
    return {};
}
void WaveView::useCustom (Edit& x) const
{   // first hand edit: take over the markers that were found
    if (x.useCustom || ! R) return; x.useCustom = true; x.custom.clear();
    auto s = p.settings (x); s.useCustom = false; s.maxSlices = 100000; auto pl = ip::makePlan (L->an, s); for (size_t i = 1; i < pl.slices.size(); ++i) x.custom.push_back (pl.slices[i].src);
}
static bool gridMode (Processor& p) { return p.param ("mode") > 0.5f && p.param ("sliceby") < 0.5f; }
void WaveView::mouseMove (const MouseEvent& m) { auto t = hit (m.position); setMouseCursor (t.h == Hit::None ? MouseCursor::NormalCursor : MouseCursor::LeftRightResizeCursor); if (t.i != over.i || t.h != over.h) { over = t; repaint(); } }
void WaveView::mouseDown (const MouseEvent& m)
{
    if (! L) return; e = p.getEdit(); drag = hit (m.position); moved = false;
    if (drag.h == Hit::Marker && m.mods.isPopupMenu())
    {
        auto& s = R->plan.slices[(size_t) drag.i]; if (gridMode (p)) e.pins.erase (s.line); else { useCustom (e); e.custom.erase (std::remove_if (e.custom.begin(), e.custom.end(), [&] (double d) { return std::abs (d - s.src) < 1e-4; }), e.custom.end()); }
        p.setEdit (e); drag = {}; return;
    }
    if (drag.h == Hit::Marker && ! gridMode (p)) { useCustom (e); int k = -1; double bd = 0.002; for (int i = 0; i < (int) e.custom.size(); ++i) if (double d = std::abs (e.custom[(size_t) i] - R->plan.slices[(size_t) drag.i].src); d < bd) { bd = d; k = i; } if (k < 0) { drag = {}; return; } drag.i = k; }
    else if (drag.h == Hit::Marker) drag.i = R->plan.slices[(size_t) drag.i].line;
    dragging = drag.h != Hit::None;
    if (! dragging && R && ! m.mods.isPopupMenu())
    {   // hear the slice under the mouse
        const double s = sOf (m.position.x); int k = -1; for (int i = 0; i < (int) R->plan.slices.size(); ++i) if (s >= R->plan.slices[(size_t) i].src) k = i;
        if (k >= 0 && s < e.end) p.preview (k);
    }
}
void WaveView::mouseDrag (const MouseEvent& m)
{
    if (! dragging) return; moved = true; const double s = jlimit (0.0, seconds(), sOf (m.position.x));
    if (drag.h == Hit::Start) { e.start = jmin (s, e.end - 0.05); e.pins.clear(); }
    else if (drag.h == Hit::End) e.end = jmax (s, e.start + 0.05);
    else if (gridMode (p))
    {   // stay between the neighbouring markers
        double lo = e.start + 0.02, hi = e.end - 0.02; if (R) for (auto& x : R->plan.slices) { if (x.line == drag.i - 1) lo = x.src + 0.02; if (x.line == drag.i + 1) hi = x.src - 0.02; }
        e.pins[drag.i] = jlimit (lo, jmax (lo, hi), s);
    }
    else { double lo = drag.i > 0 ? e.custom[(size_t) drag.i - 1] + 0.03 : e.start + 0.04, hi = drag.i + 1 < (int) e.custom.size() ? e.custom[(size_t) drag.i + 1] - 0.03 : e.end - 0.03; e.custom[(size_t) drag.i] = jlimit (lo, jmax (lo, hi), s); }
    p.setEdit (e); repaint();
}
void WaveView::mouseUp (const MouseEvent&) { dragging = false; drag = {}; }
void WaveView::mouseDoubleClick (const MouseEvent& m)
{
    if (! L || gridMode (p) || hit (m.position).h != Hit::None) return; const double s = sOf (m.position.x); if (s <= e.start + 0.04 || s >= e.end - 0.03) return;
    e = p.getEdit(); useCustom (e); e.custom.push_back (s); std::sort (e.custom.begin(), e.custom.end()); p.stopPreview(); p.setEdit (e);
}
void WaveView::paint (Graphics& g)
{
    g.setColour (col::screen); g.fillRect (getLocalBounds());
    if (! L)
    {
        auto r = plot.reduced (18).toFloat(); Path b; b.addRoundedRectangle (r, 6); Path d; const float da[] = { 7, 6 }; PathStrokeType (1.5f).createDashedStroke (d, b, da, 2);
        g.setColour (dropping ? col::amber : col::waveDim.brighter (0.3f)); g.fillPath (d);
        g.setColour (dropping ? col::amber : col::text); g.setFont (Font (22.0f, Font::bold)); g.drawText (p.busy() ? "Listening..." : "Drop a vocal or sample here", plot.withTrimmedBottom (24), Justification::centred);
        g.setColour (col::wave); g.setFont (Font (14.0f)); g.drawText (p.getError().isNotEmpty() ? p.getError() : "WAV, AIFF, FLAC, MP3 or OGG", plot.withTrimmedTop (30), Justification::centred); return;
    }
    g.saveState(); g.reduceClipRegion (plot);
    const int top = plot.getY() + 34, bot = plot.getBottom() - 6; const float mid = (top + bot) * 0.5f, hh = (bot - top) * 0.5f;
    // slices as alternating bands
    if (R)
    {
        auto& S = R->plan.slices; const bool full = p.param ("mode") < 0.5f; const int act = p.activeSlice.load(); const int root = (int) p.param ("root");
        for (int i = 0; i < (int) S.size(); ++i)
        {
            const double e1 = i + 1 < (int) S.size() ? S[(size_t) i + 1].src : (R->plan.unmapped ? S[(size_t) i].src + (S[(size_t) i].beat1 - S[(size_t) i].beat0) / R->plan.map.beatsPerSec : e.end);
            const float x0 = xOf (S[(size_t) i].src), x1 = xOf (e1); if (x1 < plot.getX() || x0 > plot.getRight()) continue;
            const bool lit = act >= 0 && (full ? (playS >= S[(size_t) i].src && playS < e1) : i == act);
            g.setColour (lit ? col::amber.withAlpha (0.28f) : (i & 1) ? col::text.withAlpha (0.075f) : col::text.withAlpha (0.03f)); g.fillRect (Rectangle<float>::leftTopRightBottom (x0, (float) plot.getY() + 16, x1, (float) plot.getBottom()));
            if (x1 - x0 > 24) { g.setColour (lit ? col::amber : col::text); g.setFont (Font (12.0f)); g.drawText (keyName (root + i), Rectangle<float> (x0 + 5, (float) plot.getY() + 17, x1 - x0 - 6, 15), Justification::centredLeft, false); }
        }
        // bar numbers along the top
        const double bar = p.settings (e).beatsPerBar; int step = 1; while (bar * step / R->plan.map.beatsPerSec / len * plot.getWidth() < 34) step *= 2;
        g.setFont (Font (11.0f)); for (int k = 0; k * bar < R->plan.beats; k += step) { const float x = xOf (R->plan.map.srcAt (k * bar)); g.setColour (col::wave.withAlpha (0.5f)); g.fillRect (x, (float) plot.getY(), 1.0f, 15.0f); g.setColour (col::wave); g.drawText (String (k + 1), Rectangle<float> (x + 4, (float) plot.getY(), 40, 15), Justification::centredLeft); }
    }
    // waveform
    const double spp = len * L->audio.sr / plot.getWidth(); float mx = 0.02f; for (auto& k : L->peaks) mx = jmax (mx, -k.first, k.second); const int n = L->audio.size();
    for (int x = plot.getX(); x < plot.getRight(); ++x)
    {
        const double a = sOf ((float) x) * L->audio.sr; float lo = 0, hi = 0;
        if (spp > L->peakStep) { for (int k = jmax (0, (int) (a / L->peakStep)); k <= (int) ((a + spp) / L->peakStep) && k < (int) L->peaks.size(); ++k) { lo = jmin (lo, L->peaks[(size_t) k].first); hi = jmax (hi, L->peaks[(size_t) k].second); } }
        else { auto& c = L->audio.ch[0]; for (int k = jmax (0, (int) a); k <= (int) (a + spp) && k < n; ++k) { lo = jmin (lo, c[(size_t) k]); hi = jmax (hi, c[(size_t) k]); } }
        const double s = sOf ((float) x); g.setColour (s >= e.start && s <= e.end ? col::wave : col::waveDim); const float y0 = mid - hi / mx * hh, y1 = mid - lo / mx * hh; g.fillRect ((float) x, y0, 1.0f, jmax (1.0f, y1 - y0));
    }
    if (R) for (int i = 1; i < (int) R->plan.slices.size(); ++i)
    {
        auto& s = R->plan.slices[(size_t) i]; const float x = xOf (s.src); const bool o = over.h == Hit::Marker && over.i == i, hand = gridMode (p) ? e.pins.count (s.line) > 0 : e.useCustom;
        g.setColour (o ? Colours::white : hand ? col::amber : col::text.withAlpha (0.55f)); g.fillRect (x - (o ? 1.0f : 0.5f), (float) plot.getY() + 16, o ? 2.0f : 1.0f, (float) plot.getHeight());
    }
    auto handle = [&] (double s, bool st) { const float x = xOf (s); g.setColour (col::red); g.fillRect (x - 1, (float) plot.getY(), 2.0f, (float) plot.getHeight()); Path t; const float d = st ? 11.0f : -11.0f, y = (float) plot.getBottom(); t.addTriangle (x, y - 16, x + d, y, x, y); g.fillPath (t); };
    handle (e.start, true); handle (e.end, false);
    if (playS >= 0) { g.setColour (Colours::white); g.fillRect (xOf (playS), (float) plot.getY(), 1.5f, (float) plot.getHeight()); }
    if (dropping) { g.setColour (col::amber.withAlpha (0.25f)); g.fillRect (plot); g.setColour (Colours::white); g.setFont (Font (22.0f, Font::bold)); g.drawText ("Drop to replace this sample", plot, Justification::centred); }
    g.restoreState();
}

// ------------------------------------------------------------------ drag out
void DragOut::paint (Graphics& g)
{
    auto r = getLocalBounds().toFloat().reduced (0.5f); g.setColour (busy ? col::amber.darker (0.1f) : col::amber); g.fillRoundedRectangle (r, 3); g.setColour (col::ink); g.setFont (Font (13.0f));
    for (int i = 0; i < 6; ++i) g.fillEllipse (r.getX() + 9 + (float) (i % 2) * 5, r.getCentreY() - 7 + (float) (i / 2) * 5, 2.4f, 2.4f);
    g.drawText (text, getLocalBounds().withTrimmedLeft (24), Justification::centredLeft);
}
void DragOut::mouseDrag (const MouseEvent& m)
{
    if (busy || m.getDistanceFromDragStart() < 6) return; busy = true; repaint(); auto f = make(); if (f == File()) return;
    DragAndDropContainer::performExternalDragDropOfFiles ({ f.getFullPathName() }, false, this, [s = Component::SafePointer<DragOut> (this)] { if (s) { s->busy = false; s->repaint(); } });
}

// ------------------------------------------------------------------ window
Editor::Editor (Processor& pr) : AudioProcessorEditor (pr), p (pr), wave (pr),
    mode (pr, "mode", { "Full vocal", "Slices" }), grid (pr, "grid", { "2 bars", "1 bar", "1/2", "1/4", "1/8", "1/8T", "1/16", "1/32" }), sliceBy (pr, "sliceby", { "Grid", "Every word" }),
    playFrom (pr, "playfrom", { "Song", "Keys" }), engine (pr, "engine", { "Vocal", "Music" }), hold (pr, "hold", { "Play to end", "While held" }), overlap (pr, "overlap", { "One at a time", "Layer" }), keySnap (pr, "keysnap", { "As played", "1/8", "1/16", "1/32" }),
    dragAudio ("Drag audio out", [this] { return p.exportAudio (-1); }), dragMidi ("Drag MIDI out", [this] { return p.exportMidi(); })
{
    setLookAndFeel (&look); mode.big = true;
    for (Component* c : std::initializer_list<Component*> { &wave, &mode, &grid, &sliceBy, &playFrom, &engine, &hold, &overlap, &keySnap, &load, &half, &twice, &same, &autoFit, &fileStart, &reset, &play, &stop, &fit, &bpm, &tighten, &pitch, &gain, &root, &songPos, &dragAudio, &dragMidi }) addAndMakeVisible (c);
    auto sl = [&] (Slider& s, const char* id, int box) { s.setSliderStyle (Slider::LinearHorizontal); s.setTextBoxStyle (Slider::TextBoxRight, false, box, 20); atts.push_back (std::make_unique<SA> (p.apvts, id, s)); };
    sl (tighten, "tighten", 44); sl (pitch, "pitch", 44); sl (gain, "gain", 56);
    auto inc = [&] (Slider& s, const char* id) { s.setSliderStyle (Slider::LinearHorizontal); s.setTextBoxStyle (Slider::TextBoxRight, false, 56, 20); atts.push_back (std::make_unique<SA> (p.apvts, id, s)); };
    inc (root, "root"); inc (songPos, "songpos"); songPos.setSkewFactor (0.35);
    tighten.textFromValueFunction = [] (double v) { return String ((int) v) + "%"; }; pitch.textFromValueFunction = [] (double v) { return (v > 0 ? "+" : "") + String ((int) v); }; gain.textFromValueFunction = [] (double v) { return String (v, 1) + " dB"; };
    root.textFromValueFunction = [] (double v) { return keyName ((int) v); };
    songPos.textFromValueFunction = [this] (double v) { const int per = jmax (1, (int) std::lround (p.settings (p.getEdit()).beatsPerBar * 4)), i = (int) v; return String (i / per + 1) + "." + String ((i % per) / 4 + 1) + "." + String ((i % per) % 4 + 1); };
    songPos.valueFromTextFunction = [this] (const String& t) { const int per = jmax (1, (int) std::lround (p.settings (p.getEdit()).beatsPerBar * 4)); auto a = StringArray::fromTokens (t, ".", ""); return (double) jmax (0, (a[0].getIntValue() - 1) * per + jmax (0, a[1].getIntValue() - 1) * 4 + jmax (0, a[2].getIntValue() - 1)); };
    for (auto* s : { &tighten, &pitch, &gain, &root, &songPos }) s->updateText();
    bpm.setFont (Font (24.0f, Font::bold)); bpm.setEditable (true); bpm.setJustificationType (Justification::centredLeft); bpm.setBorderSize ({ 0, 2, 0, 0 });
    bpm.onTextChange = [this] { const double v = bpm.getText().getDoubleValue(); if (v >= 30 && v <= 300) setBpm (v, "set by you"); seen = -1; };
    half.onClick = [this] { setBpm (p.getEdit().srcBpm / 2, "set by you"); }; twice.onClick = [this] { setBpm (p.getEdit().srcBpm * 2, "set by you"); }; same.onClick = [this] { setBpm (p.hostBpm(), "same as project"); };
    autoFit.onClick = [this] { p.autoStartEnd(); }; fileStart.onClick = [this] { p.fileStart(); }; fit.onClick = [this] { wave.showAll(); };
    reset.onClick = [this] { auto e = p.getEdit(); e.useCustom = false; e.custom.clear(); e.pins.clear(); p.setEdit (e); };
    play.onClick = [this] { p.preview (0); }; stop.onClick = [this] { p.stopPreview(); };
    load.onClick = [this] { chooser = std::make_unique<FileChooser> ("Choose a sample", File(), "*.wav;*.aif;*.aiff;*.flac;*.mp3;*.ogg"); chooser->launchAsync (FileBrowserComponent::openMode | FileBrowserComponent::canSelectFiles, [this] (const FileChooser& c) { if (c.getResult().existsAsFile()) p.loadFile (c.getResult()); }); };
    mode.onChange = sliceBy.onChange = playFrom.onChange = [this] { layoutMode(); };

    grid.setTooltip ("Slices: how long each slice is. Full vocal: what each phrase is lined up to."); sliceBy.setTooltip ("Grid cuts at even lengths, moved to the nearest word. Every word cuts wherever a word starts.");
    tighten.setTooltip ("How firmly late or early words are pulled onto the grid. 0% keeps the original feel."); playFrom.setTooltip ("Song: plays by itself with your project. Keys: plays when you hit the first key.");
    songPos.setTooltip ("Where in the song the vocal comes in: bar.beat.sixteenth"); fileStart.setTooltip ("For stems exported from bar 1: keeps the silence at the front.");
    keySnap.setTooltip ("Pulls the notes you play onto the grid while the project is playing."); engine.setTooltip ("Vocal is sharpest for voices and drums. Music is smoother for chords and full mixes.");
    dragAudio.setTooltip ("Drag onto a track in your project. The audio is already in time."); dragMidi.setTooltip ("Drag onto this instrument's track: plays the slices back in order.");
    same.setTooltip ("Use this when the sample is already at your project's tempo."); bpm.setTooltip ("Tempo of the sample. Click to type it in.");
    setResizable (true, true); setResizeLimits (820, 560, 1800, 1100); setSize (940, 610); layoutMode(); startTimerHz (30);
}
Editor::~Editor() { setLookAndFeel (nullptr); }

void Editor::setBpm (double v, String from)
{
    auto e = p.getEdit(); v = jlimit (30.0, 300.0, v); auto L = p.getLoaded(); if (! L) return;
    e.srcBpm = v; e.bpmFrom = from; e.pins.clear(); p.setEdit (e);
}
bool Editor::isInterestedInFileDrag (const StringArray& f) { for (auto& x : f) if (File (x).hasFileExtension ("wav;aif;aiff;flac;mp3;ogg")) return true; return false; }
void Editor::filesDropped (const StringArray& f, int, int) { wave.dropping = false; for (auto& x : f) if (File (x).hasFileExtension ("wav;aif;aiff;flac;mp3;ogg")) { p.loadFile (File (x)); break; } }
void Editor::fileDragEnter (const StringArray&, int, int) { wave.dropping = true; wave.repaint(); }
void Editor::fileDragExit (const StringArray&) { wave.dropping = false; wave.repaint(); }

void Editor::timerCallback()
{
    const double pb = p.playBeat.load(); auto R = wave.R; const double s = pb >= 0 && R ? R->plan.map.srcAt (pb) : -1;
    if (s != wave.playS) { wave.playS = s; wave.repaint(); }
    const int v = p.version.load(); String st; auto L = p.getLoaded(); auto e = p.getEdit(); auto r = p.getRendered();
    if (v != seen) { seen = v; wave.refresh(); repaint(); }
    if (! bpm.isBeingEdited()) bpm.setText (L ? String (e.srcBpm, std::abs (e.srcBpm - std::round (e.srcBpm)) < 0.005 ? 0 : 2) : String ("--"), dontSendNotification);
    if (p.getError().isNotEmpty()) st = p.getError();
    else if (p.busy()) st = L ? "Fitting to the grid..." : "Listening...";
    else if (L && r)
    {
        const int n = (int) r->plan.slices.size(), root = (int) p.param ("root"); const bool full = p.param ("mode") < 0.5f; const double bars = r->plan.beats / jmax (1.0, p.settings (e).beatsPerBar);
        const String barText = String (bars, std::abs (bars - std::round (bars)) < 0.01 ? 0 : 2) + (std::abs (bars - 1) < 0.01 ? " bar" : " bars");
        if (full && p.param ("playfrom") < 0.5f) st = barText + ", in time. Press play in your project and it comes in at " + songPos.getTextFromValue (songPos.getValue()) + ".";
        else if (full) st = barText + ", in time. " + keyName (root) + " plays all of it" + (n > 1 ? ", " + keyName (root + 1) + " to " + keyName (root + n - 1) + " start from later phrases." : ".");
        else st = String (n) + " slices on " + keyName (root) + " to " + keyName (root + n - 1) + "." + (r->plan.unmapped ? " " + String (r->plan.unmapped) + " more don't fit on the keys: move the start marker or use a longer grid." : "");
        const double ratio = e.srcBpm / r->hostBpm; if (ratio > 1.35 || ratio < 0.72) st += " Big tempo change: check the sample BPM.";
    }
    st = (L ? String ("Sample BPM ") + e.bpmFrom + ".  " : String()) + st;
    if (st != status) { status = st; repaint(); }
    static thread_local double lastH = -1; if (lastH != p.hostBpm()) { lastH = p.hostBpm(); repaint(); }
}

void Editor::layoutMode() { const bool full = p.param ("mode") < 0.5f, song = p.param ("playfrom") < 0.5f; sliceBy.setVisible (! full); playFrom.setVisible (full); songPos.setVisible (full && song); root.setVisible (! (full && song)); overlap.setVisible (! full); hold.setVisible (! (full && song)); keySnap.setVisible (! (full && song)); dragMidi.setVisible (! (full && song)); resized(); repaint(); }

void Editor::resized()
{
    labels.clear(); auto r = getLocalBounds().reduced (14, 10); const bool full = p.param ("mode") < 0.5f, song = full && p.param ("playfrom") < 0.5f;
    auto head = r.removeFromTop (54); mode.setBounds (head.removeFromLeft (236).withSizeKeepingCentre (236, 38)); head.removeFromLeft (20);
    auto b = head.removeFromLeft (74); labels.push_back ({ "Sample BPM", b.removeFromTop (18) }); bpm.setBounds (b.withHeight (30));
    auto bt = head.removeFromLeft (190).withTrimmedTop (21).withHeight (26); half.setBounds (bt.removeFromLeft (30)); bt.removeFromLeft (4); twice.setBounds (bt.removeFromLeft (30)); bt.removeFromLeft (4); same.setBounds (bt);
    head.removeFromLeft (20); labels.push_back ({ "Project BPM", head.removeFromLeft (84).removeFromTop (18) });
    load.setBounds (head.removeFromRight (64).withTrimmedTop (21).withHeight (26)); r.removeFromTop (8);

    auto foot = r.removeFromBottom (22); labels.push_back ({ "*", foot }); r.removeFromBottom (6);
    auto low = r.removeFromBottom (154), tools = r.removeFromBottom (40).withTrimmedTop (7).withTrimmedBottom (7);
    wave.setBounds (r);
    auto put = [&] (Component& c, int w) { c.setBounds (tools.removeFromLeft (w)); tools.removeFromLeft (6); };
    put (play, 54); put (stop, 54); tools.removeFromLeft (8); put (autoFit, 134); put (fileStart, 104); put (reset, 104); put (fit, 80);
    dragAudio.setBounds (tools.removeFromRight (126)); tools.removeFromRight (6); dragMidi.setBounds (tools.removeFromRight (120));

    auto rowA = low.removeFromTop (48), rowB = low.withTrimmedTop (4).removeFromTop (48), rowC = low.withTrimmedTop (54).removeFromTop (48);
    auto cell = [&] (Rectangle<int>& row, Component& c, String t, int w) { auto x = row.removeFromLeft (w); row.removeFromLeft (14); labels.push_back ({ t, x.removeFromTop (18) }); c.setBounds (x.withHeight (26)); };
    const int W = rowA.getWidth();
    cell (rowA, grid, full ? "Line phrases up to" : "Slice length", (int) (W * 0.46)); if (full) cell (rowA, playFrom, "Play from", (int) (W * 0.17)); else cell (rowA, sliceBy, "Cut at", (int) (W * 0.17));
    cell (rowA, tighten, "Tighten", rowA.getWidth());
    if (song) cell (rowB, songPos, "Comes in at (bar.beat.16th)", (int) (W * 0.63));
    else
    {
        cell (rowB, root, "First key", (int) (W * 0.21)); cell (rowB, hold, "Key press", (int) (W * 0.21)); if (! full) cell (rowB, overlap, "Overlap", (int) (W * 0.21));
        cell (rowB, keySnap, "Key timing", full ? (int) (W * 0.3) : rowB.getWidth());
    }
    cell (rowC, engine, "Sound", (int) (W * 0.21)); cell (rowC, pitch, "Pitch", rowC.getWidth() / 2 - 7); cell (rowC, gain, "Volume", rowC.getWidth());
}
void Editor::paint (Graphics& g)
{
    g.fillAll (col::panel);
    for (auto& l : labels)
    {
        g.setFont (Font (13.0f));
        if (l.t == "*") { g.setColour (col::ink); g.drawFittedText (status.isEmpty() ? "Works out the tempo, start and end for you. Everything can be changed by hand." : status, l.r, Justification::centredLeft, 1, 0.8f); continue; }
        g.setColour (col::soft); g.drawText (l.t, l.r, Justification::centredLeft);
        if (l.t == "Project BPM") { const double h = p.hostBpm(); g.setColour (col::ink); g.setFont (Font (24.0f, Font::bold)); g.drawText (p.hostKnown() ? String (h, std::abs (h - std::round (h)) < 0.005 ? 0 : 2) : "--", l.r.translated (0, 18).withHeight (30), Justification::centredLeft); 
            if (auto L = p.getLoaded()) { g.setFont (Font (13.0f)); auto t = Rectangle<int>::leftTopRightBottom (l.r.getRight() + 8, l.r.getY() + 21, load.getX() - 10, l.r.getY() + 47); g.setColour (col::ink); g.drawFittedText (L->name, t, Justification::centredRight, 1, 0.9f); } }
    }
}
