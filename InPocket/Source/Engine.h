// InPocket timing engine: finds words, works out tempo, fits audio to the project grid.
// No plugin-framework code in here, so it can be tested on its own.
#pragma once
#include <algorithm>
#include <cmath>
#include <complex>
#include <functional>
#include <map>
#include <numeric>
#include <vector>
#include "signalsmith-stretch.h"

namespace ip {

constexpr double kPi = 3.14159265358979323846;

struct Audio
{
    std::vector<std::vector<float>> ch;
    double sr = 44100;
    int size() const { return ch.empty() ? 0 : (int) ch[0].size(); }
    double seconds() const { return size() / sr; }
};

// ---------------------------------------------------------------- resampling
inline std::vector<float> resample (const std::vector<float>& in, double step, int outN)
{
    // step = input samples per output sample
    std::vector<float> out ((size_t) std::max (0, outN), 0.0f);
    const int n = (int) in.size();
    if (n == 0) return out;
    if (std::abs (step - 1.0) < 1e-9)
    {
        std::copy (in.begin(), in.begin() + std::min (n, outN), out.begin());
        return out;
    }
    const double cut = std::min (1.0, 1.0 / step) * 0.97;
    const int half = (int) std::ceil (16 * std::max (1.0, step));
    const int phases = 512, taps = 2 * half;
    std::vector<float> tab ((size_t) ((phases + 1) * taps));
    for (int p = 0; p <= phases; ++p)
        for (int k = 0; k < taps; ++k)
        {
            double x = (k - half + 1) - (double) p / phases;
            double w = 0.5 + 0.5 * std::cos (kPi * std::clamp (x / half, -1.0, 1.0));
            double a = kPi * x * cut;
            tab[(size_t) (p * taps + k)] = (float) (w * cut * (std::abs (a) < 1e-9 ? 1.0 : std::sin (a) / a));
        }
    for (int i = 0; i < outN; ++i)
    {
        double pos = i * step;
        int ip0 = (int) std::floor (pos);
        double ph = (pos - ip0) * phases;
        int p = (int) ph;
        float f = (float) (ph - p);
        const float* a = &tab[(size_t) (p * taps)];
        const float* b = a + taps;
        int first = ip0 - half + 1;
        float acc = 0;
        int k0 = std::max (0, -first), k1 = std::min (taps, n - first);
        for (int k = k0; k < k1; ++k)
            acc += in[(size_t) (first + k)] * (a[k] + f * (b[k] - a[k]));
        out[(size_t) i] = acc;
    }
    return out;
}

inline Audio toRate (const Audio& a, double sr)
{
    Audio r; r.sr = sr;
    const double step = a.sr / sr;
    for (auto& c : a.ch) r.ch.push_back (resample (c, step, (int) std::ceil (a.size() / step)));
    return r;
}

inline std::vector<float> monoOf (const Audio& a)
{
    std::vector<float> m ((size_t) a.size(), 0.0f);
    for (auto& c : a.ch) for (size_t i = 0; i < m.size(); ++i) m[i] += c[i] / (float) a.ch.size();
    return m;
}

// ---------------------------------------------------------------- analysis
struct Onset  { double time; float strength; };
struct Phrase { double segStart, onset, segEnd; };

struct Analysis
{
    std::vector<Onset>  onsets;    // every word / hit
    std::vector<Phrase> phrases;   // blocks of singing separated by gaps
    double firstSound = 0, lastSound = 0;
    std::vector<float> flux; double fluxRate = 1;
};

inline void fft (std::vector<std::complex<float>>& a)
{
    const size_t n = a.size();
    for (size_t i = 1, j = 0; i < n; ++i)
    {
        size_t bit = n >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) std::swap (a[i], a[j]);
    }
    for (size_t len = 2; len <= n; len <<= 1)
    {
        const std::complex<double> wl = std::polar (1.0, -2 * kPi / (double) len);
        for (size_t i = 0; i < n; i += len)
        {
            std::complex<double> w = 1;
            for (size_t k = 0; k < len / 2; ++k)
            {
                auto u = a[i + k], v = a[i + k + len / 2] * std::complex<float> (w);
                a[i + k] = u + v; a[i + k + len / 2] = u - v; w *= wl;
            }
        }
    }
}

// Walk back from a loud point to where the attack really begins.
struct FineEnv
{
    std::vector<float> e; double rate = 2000;   // 0.5 ms steps, 2 ms window
    FineEnv (const std::vector<float>& m, double sr)
    {
        const int hop = std::max (1, (int) std::lround (sr / 2000)); rate = sr / hop;
        const int win = hop * 4, n = (int) m.size();
        e.resize ((size_t) (n / hop + 1), 0.0f);
        for (size_t i = 0; i < e.size(); ++i)
        {
            int c = (int) i * hop; double s = 0;
            for (int k = std::max (0, c - win / 2); k < std::min (n, c + win / 2); ++k) s += m[(size_t) k] * m[(size_t) k];
            e[i] = (float) std::sqrt (s / win);
        }
        // hold peaks over ~8 ms so pitch periods don't look like gaps
        std::vector<float> h (e); const int r = (int) (0.004 * rate);
        for (int i = 0; i < (int) e.size(); ++i)
            for (int k = std::max (0, i); k <= std::min ((int) e.size() - 1, i + 2 * r); ++k)
                h[(size_t) i] = std::max (h[(size_t) i], e[(size_t) k]);
        held = h;
    }
    std::vector<float> held;
    double foot (double around, double back, double ahead, float frac) const
    {
        const int n = (int) e.size();
        int lo = std::clamp ((int) ((around - back) * rate), 0, n - 1), hi = std::clamp ((int) ((around + ahead) * rate), 0, n - 1);
        int pk = lo; float floorV = 1e9f;
        for (int i = lo; i <= hi; ++i) if (e[(size_t) i] > e[(size_t) pk]) pk = i;
        for (int i = lo; i <= pk; ++i) floorV = std::min (floorV, e[(size_t) i]);
        const float th = floorV + frac * (e[(size_t) pk] - floorV);
        int i = pk; while (i > lo && e[(size_t) i] > th) --i;
        // allow short dips (pitch periods)
        int look = i, end = std::max (lo, i - (int) (0.010 * rate));
        while (look > end) { --look; if (e[(size_t) look] > th * 1.3f) { i = look; end = std::max (lo, i - (int) (0.010 * rate)); } }
        while (i > lo && e[(size_t) i] > th) --i;
        return i / rate;
    }
};

inline Analysis analyse (const Audio& a)
{
    Analysis r;
    auto m = monoOf (a);
    const double sr = a.sr; const int n = (int) m.size();
    if (n < 64) { r.lastSound = n / sr; return r; }

    // ---- band-wise onset strength
    const int N = sr > 60000 ? 2048 : 1024, hop = N / 4, bands = 24;
    const int frames = std::max (1, n / hop);
    std::vector<float> win ((size_t) N);
    for (int i = 0; i < N; ++i) win[(size_t) i] = (float) (0.5 - 0.5 * std::cos (2 * kPi * i / N));
    std::vector<int> edge ((size_t) bands + 1);
    for (int b = 0; b <= bands; ++b)
        edge[(size_t) b] = std::clamp ((int) (100 * std::pow (std::min (12000.0, sr * 0.45) / 100, (double) b / bands) / sr * N), 1 + b, N / 2);
    r.flux.assign ((size_t) frames, 0.0f); r.fluxRate = sr / hop;
    std::vector<float> prev ((size_t) bands, 0.0f), level ((size_t) frames, 0.0f);
    std::vector<std::vector<float>> hist;
    std::vector<std::complex<float>> buf ((size_t) N);
    float peak = 1e-6f; for (float x : m) peak = std::max (peak, std::abs (x));
    for (int f = 0; f < frames; ++f)
    {
        int s = f * hop - N / 2; double en = 0;
        for (int i = 0; i < N; ++i)
        {
            float x = (s + i >= 0 && s + i < n) ? m[(size_t) (s + i)] / peak : 0.0f;
            en += x * x; buf[(size_t) i] = x * win[(size_t) i];
        }
        level[(size_t) f] = (float) std::sqrt (en / N);
        fft (buf);
        std::vector<float> cur ((size_t) bands);
        float flux = 0;
        for (int b = 0; b < bands; ++b)
        {
            double e = 0; for (int k = edge[(size_t) b]; k < std::max (edge[(size_t) b] + 1, edge[(size_t) b + 1]); ++k) e += std::norm (buf[(size_t) k]);
            cur[(size_t) b] = (float) std::log1p (30.0 * std::sqrt (e) / N * 4);
            float ref = hist.size() >= 2 ? hist[hist.size() - 2][(size_t) b] : 0.0f;
            flux += std::max (0.0f, cur[(size_t) b] - ref);
        }
        hist.push_back (cur); if (hist.size() > 4) hist.erase (hist.begin());
        r.flux[(size_t) f] = flux / bands;
    }
    std::vector<float> sorted (level); std::sort (sorted.begin(), sorted.end());
    const float loud = std::max (1e-5f, sorted[(size_t) ((sorted.size() - 1) * 0.95)]);
    const float quiet = sorted[(size_t) ((sorted.size() - 1) * 0.05)];
    const float gate = std::min (loud * 0.25f, std::max (loud * 0.018f, quiet * 2.5f));

    FineEnv env (m, sr);
    const double fr = r.fluxRate;

    // ---- words / hits
    float fmax = *std::max_element (r.flux.begin(), r.flux.end());
    const int w = (int) (0.25 * fr), mn = std::max (1, (int) (0.045 * fr));
    for (int f = 0; f < frames; ++f)
    {
        float v = r.flux[(size_t) f];
        if (v < 0.10f * fmax) continue;
        bool isPeak = true;
        for (int k = std::max (0, f - mn); k <= std::min (frames - 1, f + mn) && isPeak; ++k)
            if (r.flux[(size_t) k] > v || (r.flux[(size_t) k] == v && k < f)) isPeak = false;
        if (! isPeak) continue;
        double mean = 0; int c = 0;
        for (int k = std::max (0, f - w); k <= std::min (frames - 1, f + w); ++k) { mean += r.flux[(size_t) k]; ++c; }
        mean /= c;
        if (v < 1.5 * mean + 0.03f * fmax) continue;
        float after = 0; for (int k = f; k <= std::min (frames - 1, f + (int) (0.06 * fr)); ++k) after = std::max (after, level[(size_t) k]);
        if (after < loud * 0.10f) continue;
        double t = env.foot (f / fr, 0.035, 0.030, 0.12f);
        t = std::max (0.0, t - 0.002);
        if (! r.onsets.empty() && t - r.onsets.back().time < 0.07)
        {
            if (v > r.onsets.back().strength) r.onsets.back().strength = v;
            continue;
        }
        r.onsets.push_back ({ t, v });
    }

    // ---- phrases
    const int minGap = std::max (1, (int) (0.16 * fr));
    int f = 0;
    while (f < frames)
    {
        while (f < frames && level[(size_t) f] <= gate) ++f;
        if (f >= frames) break;
        int s = f, last = f;
        while (f < frames && f - last <= minGap) { if (level[(size_t) f] > gate) last = f; ++f; }
        float pk = 0; for (int k = s; k <= last; ++k) pk = std::max (pk, level[(size_t) k]);
        if (pk < loud * 0.12f || last - s < (int) (0.03 * fr)) continue;
        // skip a breath: the first properly loud moment is the first word
        int st = s; while (st < last && level[(size_t) st] < std::min (pk, loud) * 0.22f) ++st;
        double on = env.foot (st / fr + 0.01, 0.12, 0.03, 0.10f);
        on = std::max (0.0, on - 0.002);
        // keep a soft leading consonant (the t in "take"), but not a long breath
        {
            const float th = std::max (quiet * 4.0f, loud * 0.03f); const int i0 = std::clamp ((int) (on * env.rate), 0, (int) env.e.size() - 1);
            const int lim = std::max (0, i0 - (int) (0.09 * env.rate)), hole = (int) (0.035 * env.rate); int far = i0;
            for (int i = i0; i >= lim && far - i <= hole; --i) if (env.e[(size_t) i] > th) far = i;
            if (far < i0 && far > lim + (int) (0.004 * env.rate)) on = std::max (0.0, far / env.rate - 0.003);
        }
        // agree with the word detector when it saw the same attack
        for (auto& o : r.onsets) if (std::abs (o.time - on) < 0.03) { on = std::min (on, o.time); o.time = on; }
        Phrase p { std::min (on, std::max (0.0, s / fr - 0.01)), on, std::min (n / sr, last / fr + 0.03) };
        r.phrases.push_back (p);
    }
    if (r.phrases.empty()) r.phrases.push_back ({ 0, 0, n / sr });
    for (auto& p : r.phrases)
    {
        bool have = false; for (auto& o : r.onsets) if (std::abs (o.time - p.onset) < 0.05) have = true;
        if (! have) r.onsets.push_back ({ p.onset, fmax * 0.5f });
    }
    std::sort (r.onsets.begin(), r.onsets.end(), [] (auto& x, auto& y) { return x.time < y.time; });
    r.firstSound = r.phrases.front().onset;
    r.lastSound  = r.phrases.back().segEnd;
    return r;
}

// ---------------------------------------------------------------- tempo
struct Tempo { double bpm = 0; double confidence = 0; };

inline Tempo detectTempo (const Analysis& a, double fileSeconds, double hostBpm)
{
    Tempo out;
    const int n = (int) a.flux.size(); const double fr = a.fluxRate;
    if (n < fr * 1.5) return out;
    double mean = std::accumulate (a.flux.begin(), a.flux.end(), 0.0) / n;
    std::vector<double> x ((size_t) n); for (int i = 0; i < n; ++i) x[(size_t) i] = a.flux[(size_t) i] - mean;
    const int maxLag = std::min (n * 3 / 4, (int) (fr * 20));
    std::vector<double> ac ((size_t) maxLag + 2, 0.0);
    for (int l = 0; l <= maxLag; ++l)
    {
        double s = 0; for (int i = 0; i + l < n; ++i) s += x[(size_t) i] * x[(size_t) (i + l)];
        ac[(size_t) l] = s / (n - l);
    }
    const double z = std::max (1e-12, ac[0]);
    auto at = [&] (double lag) -> double
    {
        if (lag >= maxLag - 1) return -9;
        int i = (int) lag; double f = lag - i;
        return (ac[(size_t) i] * (1 - f) + ac[(size_t) i + 1] * f) / z;
    };
    auto raw = [&] (double bpm)
    {
        double beat = 60.0 / bpm * fr, s = 0, w = 0;
        for (int k = 1; k <= 16; k = k < 4 ? k + 1 : k * 2)
        {
            double v = -9, tol = 1.0;
            for (double d = -tol; d <= tol; d += 0.5) v = std::max (v, at (k * beat + d));
            if (v < -5) break;
            double g = k == 4 ? 1.2 : 1.0; s += g * v; w += g;
        }
        return w > 0 ? s / w : -1.0;
    };
    auto score = [&] (double bpm)
    {
        const double c = hostBpm > 0 ? hostBpm : 115.0;
        double o = std::log2 (bpm / c), s = raw (bpm) * std::exp (-0.5 * o * o / 0.36);
        double beats = fileSeconds * bpm / 60.0, bars = std::round (beats / 4);
        if (bars >= 1 && bars <= 64 && std::abs (beats - bars * 4) < 0.02) s += 0.12;   // file is an exact loop
        return s;
    };
    double best = -1, bb = 0;
    for (double b = 60; b <= 200; b += 0.25) { double s = score (b); if (s > best) { best = s; bb = b; } }
    // refine using the longest repeat we can see
    double beat = 60.0 / bb * fr; int k = 1; while (k * 2 * beat < maxLag - 2 && k < 32) k *= 2;
    double pk = -1, pl = k * beat;
    for (double l = k * beat * 0.992; l <= k * beat * 1.008; l += 0.1) if (at (l) > pk) { pk = at (l); pl = l; }
    if (pk > 0.1) bb = 60.0 * fr * k / pl;
    double beats = fileSeconds * bb / 60.0, bars = std::round (beats / 4);
    if (bars >= 1 && std::abs (beats / (bars * 4) - 1) < 0.006) { double e = bars * 240 / fileSeconds; if (std::abs (e - std::round (e)) < 0.06) bb = e; }
    if (std::abs (bb - std::round (bb)) < 0.35) bb = std::round (bb);
    out.bpm = bb; out.confidence = raw (bb);
    if (hostBpm > 0 && raw (hostBpm) > 0.8 * out.confidence && out.confidence > 0) out.bpm = hostBpm;
    return out;
}

// ---------------------------------------------------------------- fitting plan
enum class Mode { Full, Slices };
enum class SliceBy { Grid, Words };

struct Settings
{
    double start = 0, end = 0, srcBpm = 120, hostBpm = 120, beatsPerBar = 4, gridBeats = 0.25;
    Mode mode = Mode::Full; SliceBy sliceBy = SliceBy::Grid;
    double tighten = 1.0;
    bool useCustom = false;
    std::vector<double> custom;        // hand-placed markers (Full / Words)
    std::map<int, double> pins;        // hand-placed markers (Grid): line number -> seconds in the sample
    int maxSlices = 92;
};

struct Anchor { double s, b; bool pinned = false; };   // seconds in the sample -> beats on the grid

struct TimeMap
{
    std::vector<Anchor> a; double beatsPerSec = 2;
    double beatAt (double s) const
    {
        if (a.empty()) return s * beatsPerSec;
        if (s <= a.front().s) return a.front().b + (s - a.front().s) * beatsPerSec;
        if (s >= a.back().s)  return a.back().b + (s - a.back().s) * beatsPerSec;
        size_t i = (size_t) (std::upper_bound (a.begin(), a.end(), s, [] (double v, const Anchor& x) { return v < x.s; }) - a.begin());
        return a[i-1].b + (s - a[i-1].s) * (a[i].b - a[i-1].b) / (a[i].s - a[i-1].s);
    }
    double srcAt (double b) const
    {
        if (a.empty()) return b / beatsPerSec;
        if (b <= a.front().b) return a.front().s + (b - a.front().b) / beatsPerSec;
        if (b >= a.back().b)  return a.back().s + (b - a.back().b) / beatsPerSec;
        size_t i = (size_t) (std::upper_bound (a.begin(), a.end(), b, [] (double v, const Anchor& x) { return v < x.b; }) - a.begin());
        return a[i-1].s + (b - a[i-1].b) * (a[i].s - a[i-1].s) / (a[i].b - a[i-1].b);
    }
};

struct Slice { double beat0, beat1, src; int line; };

struct Plan
{
    TimeMap map; std::vector<Slice> slices; double beats = 4; int unmapped = 0;
};

inline Plan makePlan (const Analysis& an, const Settings& st)
{
    Plan p; p.map.beatsPerSec = st.srcBpm / 60.0;
    const double bps = p.map.beatsPerSec, g = std::max (0.03125, st.gridBeats);
    auto beatOf = [&] (double s) { return (s - st.start) * bps; };
    const double raw = std::max (0.05, beatOf (st.end));
    p.beats = std::max (g, std::ceil (raw / g - 0.02) * g);
    const double maxShift = std::min (0.5 * g, 0.25) + 1e-9;
    std::vector<Anchor> anc { { st.start, 0, true } };
    const double tight = std::clamp (st.tighten, 0.0, 1.0);
    // Already within 2.5 ms? Then it is in time: leave the audio exactly as recorded.
    auto pull = [&] (double line, double b) { double d = line - b; return std::abs (d) < 0.0025 * st.hostBpm / 60.0 ? 0.0 : tight * d; };
    std::vector<double> marks;

    if (st.mode == Mode::Full)
    {
        std::vector<Phrase> ph;
        if (st.useCustom)
        {
            for (size_t i = 0; i < st.custom.size(); ++i)
            {
                Phrase q { st.custom[i], st.custom[i], i + 1 < st.custom.size() ? st.custom[i + 1] : st.end };
                // keep the real end of the singing before this marker's neighbour if we know it
                for (auto& o : an.phrases) if (o.segEnd > q.onset + 0.05 && o.segEnd < q.segEnd) q.segEnd = o.segEnd;
                ph.push_back (q);
            }
        }
        else ph = an.phrases;

        double prevShift = 0, prevEnd = -1;
        for (auto& q : ph)
        {
            if (q.onset >= st.end - 0.01) break;
            if (q.onset < st.start + (st.useCustom ? 0.03 : 0.08))
            {
                if (q.segEnd > st.start) prevEnd = std::min (q.segEnd, st.end);
                continue;
            }
            const double b = beatOf (q.onset), line = std::round (b / g) * g;
            double shift = std::abs (line - b) <= maxShift ? pull (line, b) : 0.0;
            // Each phrase moves as one block; the gap before it takes up the slack.
            const double seg = std::max (q.segStart, st.start);
            if (prevEnd > 0 && prevEnd > anc.back().s + 0.02 && prevEnd < seg - 0.02)
            {
                const double gap = (seg - prevEnd) * bps;
                if (gap + shift - prevShift > 0.3 * gap)
                {
                    anc.push_back ({ prevEnd, beatOf (prevEnd) + prevShift });
                    if (seg < q.onset - 0.01) anc.push_back ({ seg, beatOf (seg) + shift });
                }
            }
            anc.push_back ({ q.onset, b + shift });
            marks.push_back (q.onset);
            prevShift = shift; prevEnd = std::min (q.segEnd, st.end);
        }
    }
    else
    {
        std::vector<Onset> on;
        if (st.sliceBy == SliceBy::Words && st.useCustom) for (double c : st.custom) on.push_back ({ c, 1.0f });
        else on = an.onsets;
        on.erase (std::remove_if (on.begin(), on.end(), [&] (auto& o) { return o.time < st.start + (st.useCustom ? 0.03 : 0.06) || o.time > st.end - 0.02; }), on.end());

        const int lines = (int) std::lround (p.beats / g);
        for (int i = 1; i < lines; ++i)
        {
            auto pin = st.pins.find (i);
            if (st.sliceBy == SliceBy::Grid && pin != st.pins.end()) { anc.push_back ({ pin->second, i * g, true }); continue; }
            const Onset* best = nullptr; double bs = 0;
            const double at = st.start + i * g / bps, tol = (st.sliceBy == SliceBy::Grid ? std::min (maxShift, 0.42 * g) : maxShift) / bps;
            for (auto& o : on)
            {
                double d = std::abs (o.time - at); if (d > tol) continue;
                double s = o.strength * (1.0 - 0.7 * d / tol); if (s > bs) { bs = s; best = &o; }
            }
            if (best) { double b = beatOf (best->time); anc.push_back ({ best->time, b + pull (i * g, b) }); }
        }
        if (st.sliceBy == SliceBy::Words) for (auto& o : on) marks.push_back (o.time);
    }

    // Keep the stretch sensible: drop automatic anchors that would squash or smear the audio.
    std::stable_sort (anc.begin(), anc.end(), [] (auto& x, auto& y) { return x.s < y.s; });
    std::vector<Anchor> ok;
    for (auto& x : anc)
    {
        while (! ok.empty())
        {
            const double ds = (x.s - ok.back().s) * bps, db = x.b - ok.back().b;
            const bool good = ds > 1e-4 && db > 1e-4 && db / ds > 0.5 && db / ds < 2.0;
            if (good || (x.pinned && ok.back().pinned && ds > 1e-4 && db > 1e-4)) { ok.push_back (x); break; }
            const bool gapPiece = st.mode == Mode::Full && ds > 1e-4 && db > 1e-4 && db / ds > 0.25 && db / ds < 4.0;
            if (gapPiece) { ok.push_back (x); break; }
            if (x.pinned && ! ok.back().pinned) { ok.pop_back(); continue; }
            break;
        }
        if (ok.empty()) ok.push_back (x);
    }
    p.map.a = ok;

    // ---- key map
    auto add = [&] (double b, double s, int line)
    {
        if (! p.slices.empty()) p.slices.back().beat1 = b;
        p.slices.push_back ({ b, p.beats, s, line });
    };
    add (0, st.start, 0);
    if (st.mode == Mode::Slices && st.sliceBy == SliceBy::Grid)
    {
        const int lines = (int) std::lround (p.beats / g);
        for (int i = 1; i < lines; ++i)
        {
            double b = i * g, s = p.map.srcAt (b);
            for (auto& x : ok) if (std::abs (x.b - b) < 0.45 * g && ! (x.s <= st.start)
                                   && (x.pinned ? std::abs (x.b - b) < 1e-6 : true)) { b = x.b; s = x.s; break; }
            add (b, s, i);
        }
    }
    else
    {
        int i = 1;
        for (double s : marks) { double b = p.map.beatAt (s); if (b > p.slices.back().beat0 + 0.01) add (b, s, i++); }
        if (st.mode == Mode::Full) for (auto& s : p.slices) s.beat1 = p.beats;   // each key plays on to the end
    }
    if ((int) p.slices.size() > st.maxSlices) { p.unmapped = (int) p.slices.size() - st.maxSlices; p.slices.resize ((size_t) st.maxSlices); }
    return p;
}

// ---------------------------------------------------------------- rendering
using Cancel = std::function<bool()>;

struct LockedMap
{
    // like TimeMap but in samples, with every attack kept at natural speed so it stays crisp
    std::vector<double> t, s; std::vector<std::pair<double, double>> locks; double slope = 1;
    double src (double x) const
    {
        if (x <= t.front()) return s.front() + (x - t.front()) * slope;
        if (x >= t.back())  return s.back() + (x - t.back()) * slope;
        size_t i = (size_t) (std::upper_bound (t.begin(), t.end(), x) - t.begin());
        return s[i-1] + (x - t[i-1]) * (s[i] - s[i-1]) / (t[i] - t[i-1]);
    }
    bool locked (double x) const
    {
        auto it = std::upper_bound (locks.begin(), locks.end(), std::make_pair (x, 1e300));
        return it != locks.begin() && x <= std::prev (it)->second;
    }
};

inline LockedMap makeLocked (const Plan& p, const Analysis& an, double hostBpm, double sr, double lenScale, bool lockAttacks)
{
    LockedMap m; const double spb = 60.0 / hostBpm * sr * lenScale;
    m.slope = sr / (p.map.beatsPerSec * spb);
    struct P { double t, s; };
    std::vector<P> pts; for (auto& a : p.map.a) pts.push_back ({ a.b * spb, a.s * sr });
    if (lockAttacks)
    {
        std::vector<double> on; const double s0 = p.map.a.front().s;
        for (auto& o : an.onsets) if (o.time >= s0) on.push_back (o.time);
        for (auto& a : p.map.a) if (a.pinned) on.push_back (a.s);
        std::sort (on.begin(), on.end());
        on.erase (std::unique (on.begin(), on.end(), [] (double x, double y) { return y - x < 0.02; }), on.end());
        std::vector<P> extra; double lastT = -1e18, lastS = -1e18;
        for (size_t i = 0; i < on.size(); ++i)
        {
            const double T = p.map.beatAt (on[i]) * spb, S = on[i] * sr;
            const double gapL = i ? (T - p.map.beatAt (on[i-1]) * spb) : 1e9, gapR = i + 1 < on.size() ? (p.map.beatAt (on[i+1]) * spb - T) : 1e9;
            const double sL = i ? S - on[i-1] * sr : 1e9, sR = i + 1 < on.size() ? on[i+1] * sr - S : 1e9;
            const double L = std::min ({ 0.030 * sr, 0.3 * gapL, 0.3 * sL }), R = std::min ({ 0.035 * sr, 0.35 * gapR, 0.35 * sR });
            if (T - L <= lastT || S - L <= lastS) continue;
            extra.push_back ({ T - L, S - L }); extra.push_back ({ T, S }); extra.push_back ({ T + R, S + R });
            m.locks.push_back ({ T - L, T + R }); lastT = T + R; lastS = S + R;
        }
        std::vector<P> all (extra);
        for (auto& q : pts) if (! m.locked (q.t) ) all.push_back (q);
        std::sort (all.begin(), all.end(), [] (auto& x, auto& y) { return x.t < y.t; });
        pts.clear();
        for (auto& q : all) if (pts.empty() || (q.t > pts.back().t + 1 && q.s > pts.back().s + 1)) pts.push_back (q);
    }
    for (auto& q : pts) { m.t.push_back (q.t); m.s.push_back (q.s); }
    return m;
}

// Vocal engine: overlaps matching pitch periods, so voices keep their tone and attacks stay sharp.
inline std::vector<std::vector<float>> stretchVocal (const Audio& in, const LockedMap& map, int outN, const Cancel& cancel)
{
    const int H = (int) (0.015 * in.sr), S = (int) (0.010 * in.sr), n = in.size(), dec = 4;
    auto mono = monoOf (in);
    std::vector<float> lo ((size_t) (n / dec + 1), 0.0f);
    for (int i = 0; i < n / dec; ++i) { float a = 0; for (int k = 0; k < dec; ++k) a += mono[(size_t) (i * dec + k)]; lo[(size_t) i] = a / dec; }
    auto L = [&] (int i) { return i >= 0 && i < (int) lo.size() ? lo[(size_t) i] : 0.0f; };
    auto M = [&] (int i) { return i >= 0 && i < n ? mono[(size_t) i] : 0.0f; };
    std::vector<float> w ((size_t) (2 * H)); for (int i = 0; i < 2 * H; ++i) w[(size_t) i] = (float) (0.5 - 0.5 * std::cos (kPi * i / H));
    std::vector<std::vector<float>> out (in.ch.size(), std::vector<float> ((size_t) outN, 0.0f));
    const int HD = H / dec, SD = S / dec;
    std::vector<float> ref ((size_t) HD), cand ((size_t) (HD + 2 * SD + 2));
    int prev = 0; bool first = true;
    for (int t = -H; t < outN; t += H)
    {
        if (cancel && cancel()) return {};
        const double c = t + H;                           // frame centre
        const int want = (int) std::lround (map.src (c)) - H;
        int pos = want;
        if (! first && ! map.locked (c))
        {
            const int cont = prev + H;
            if (std::abs (cont - want) <= 2) pos = cont;
            else
            {
                double er = 1e-9; for (int i = 0; i < HD; ++i) { ref[(size_t) i] = L (cont / dec + i); er += ref[(size_t) i] * ref[(size_t) i]; }
                const int base = want / dec - SD;
                for (int i = 0; i < (int) cand.size(); ++i) cand[(size_t) i] = L (base + i);
                double e = 1e-9; for (int i = 0; i < HD; ++i) e += cand[(size_t) i] * cand[(size_t) i];
                double bestV = -1e9; int bd = 0;
                for (int d = 0; d <= 2 * SD; ++d)
                {
                    float x = 0; const float* q = &cand[(size_t) d];
                    for (int i = 0; i < HD; ++i) x += ref[(size_t) i] * q[i];
                    double v = x / std::sqrt (er * std::max (1e-9, e)) - 0.05 * std::abs (d - SD) / (double) SD;
                    if (v > bestV) { bestV = v; bd = d; }
                    e += cand[(size_t) (d + HD)] * cand[(size_t) (d + HD)] - q[0] * q[0];
                }
                const int rough = want + (bd - SD) * dec; bestV = -1e18; pos = rough;
                for (int d = -dec; d <= dec; ++d)
                {
                    double x = 0, y = 1e-9; for (int i = 0; i < H; ++i) { float b = M (rough + d + i); x += M (cont + i) * b; y += b * b; }
                    double v = x / std::sqrt (y); if (v > bestV) { bestV = v; pos = rough + d; }
                }
            }
        }
        for (size_t ch = 0; ch < out.size(); ++ch)
        {
            auto& o = out[ch]; auto& x = in.ch[ch];
            const int a = std::max ({ 0, -t, -pos }), b = std::min ({ 2 * H, outN - t, n - pos });
            for (int i = a; i < b; ++i) o[(size_t) (t + i)] += w[(size_t) i] * x[(size_t) (pos + i)];
        }
        prev = pos; first = false;
    }
    return out;
}

// Music engine: spectral stretch, better for chords and full mixes.
inline std::vector<std::vector<float>> stretchMusic (const Audio& in, const LockedMap& map, int outN, double semis, const Cancel& cancel)
{
    const int C = (int) in.ch.size(), n = in.size();
    signalsmith::stretch::SignalsmithStretch<float> st (1234);
    st.presetDefault (C, (float) in.sr); st.setTransposeSemitones ((float) semis, (float) (8000 / in.sr));
    const int il = st.inputLatency(), ol = st.outputLatency(), B = 256;
    std::vector<std::vector<float>> out ((size_t) C, std::vector<float> ((size_t) (outN + ol + B), 0.0f));
    std::vector<std::vector<float>> ib ((size_t) C); std::vector<float*> ip ((size_t) C), op ((size_t) C);
    auto fill = [&] (int from, int len)
    {
        for (int c = 0; c < C; ++c)
        {
            ib[(size_t) c].assign ((size_t) std::max (1, len), 0.0f);
            for (int i = 0; i < len; ++i) if (from + i >= 0 && from + i < n) ib[(size_t) c][(size_t) i] = in.ch[(size_t) c][(size_t) (from + i)];
            ip[(size_t) c] = ib[(size_t) c].data();
        }
    };
    int fed = (int) std::lround (map.src (0)) + il;
    const int pre = st.blockSamples() + st.intervalSamples();
    fill (fed - pre, pre); st.seek (ip, pre, map.slope);
    for (int t = 0; t < outN + ol; t += B)
    {
        if (cancel && cancel()) return {};
        const int to = std::max (fed, (int) std::lround (map.src (t + B)) + il);
        fill (fed, to - fed);
        for (int c = 0; c < C; ++c) op[(size_t) c] = out[(size_t) c].data() + t;
        st.process (ip, to - fed, op, std::min (B, outN + ol + B - t)); fed = to;
    }
    for (auto& o : out) { o.erase (o.begin(), o.begin() + ol); o.resize ((size_t) outN); }
    return out;
}

inline std::vector<std::vector<float>> render (const Audio& in, const Analysis& an, const Plan& p, double hostBpm,
                                               bool vocal, double semis, const Cancel& cancel = {})
{
    const int outN = (int) std::ceil (p.beats * 60.0 / hostBpm * in.sr) + 1;
    if (! vocal) return stretchMusic (in, makeLocked (p, an, hostBpm, in.sr, 1.0, false), outN, semis, cancel);
    const double R = std::pow (2.0, semis / 12.0);
    auto y = stretchVocal (in, makeLocked (p, an, hostBpm, in.sr, R, true), (int) std::ceil (outN * R) + 64, cancel);
    if (std::abs (semis) > 1e-6) for (auto& c : y) c = resample (c, R, outN);
    else for (auto& c : y) c.resize ((size_t) outN);
    return y;
}

} // namespace ip
