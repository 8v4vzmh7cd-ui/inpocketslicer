#include "../Source/Engine.h"
#include <cstdio>
#include <random>
#include <chrono>
using namespace ip;
static std::mt19937 rng (7);
// a sung-ish word: harmonics with sharp-ish attack
static void word (Audio& a, double at, double len, double f0, double atk = 0.004)
{
    int s = (int) (at * a.sr), n = (int) (len * a.sr);
    for (int i = 0; i < n && s + i < a.size(); ++i)
    {
        double t = i / a.sr, e = std::min (1.0, t / atk) * std::min (1.0, (len - t) / 0.03), v = 0;
        for (int h = 1; h < 12; ++h) v += std::sin (2 * kPi * f0 * h * t + h) / h;
        for (auto& c : a.ch) c[(size_t) (s + i)] += (float) (0.2 * e * v);
    }
}
static double attackAt (const std::vector<float>& x, double sr, double around, double w = 0.06)
{   // first time the level crosses 25% of the local peak
    int lo = std::max (0, (int) ((around - w) * sr)), hi = std::min ((int) x.size(), (int) ((around + w) * sr)); float pk = 0;
    for (int i = lo; i < hi; ++i) pk = std::max (pk, std::abs (x[(size_t) i]));
    for (int i = lo; i < hi; ++i) if (std::abs (x[(size_t) i]) > 0.25f * pk) return i / sr;
    return -1;
}
int main()
{
    int fails = 0; auto check = [&] (const char* what, double got, double lim) { bool ok = got <= lim; if (! ok) ++fails; printf ("%s %-58s %.2f (limit %.2f)\n", ok ? "PASS" : "FAIL", what, got, lim); };
    std::uniform_real_distribution<double> U (-1, 1);
    for (double src : { 90.0, 124.0, 140.0 }) for (double host : { 100.0, 128.0, 140.0 }) for (int eng = 0; eng < 2; ++eng)
    {
        double r = src / host; if (r > 1.5 || r < 0.66) continue;
        // sloppy vocal: phrases of words, off the grid by up to 35 ms, with 0.37 s of silence before
        Audio a; a.sr = 48000; double lead = 0.37, beat = 60 / src; a.ch.assign (2, std::vector<float> ((size_t) ((lead + 16 * beat + 0.3) * a.sr), 0.0f));
        for (auto& c : a.ch) for (auto& v : c) v = (float) (U (rng) * 0.0008);
        std::vector<double> phr;
        for (int p = 0; p < 4; ++p)
        {
            double b = p * 4 + (p == 2 ? 0.5 : 0), j = p ? U (rng) * 0.035 : 0; phr.push_back (b);
            for (int w = 0; w < 5; ++w) word (a, lead + (b + w * 0.5) * beat + j, 0.36 * beat, 110 + 20 * w);
        }
        auto an = analyse (a);
        char nm[120];
        snprintf (nm, 120, "[%g->%g %s] start found, error ms", src, host, eng ? "music" : "vocal"); check (nm, std::abs (an.firstSound - lead) * 1000, 5);
        Settings s; s.start = an.firstSound; s.end = an.lastSound; s.srcBpm = src; s.hostBpm = host; s.gridBeats = 0.25;
        auto p = makePlan (an, s); auto y = render (a, an, p, host, ! eng, 0);
        double worst = 0; for (double b : phr) { double t = b * 60 / host; worst = std::max (worst, std::abs (attackAt (y[0], a.sr, t) - t)); }
        snprintf (nm, 120, "[%g->%g %s] full vocal, worst phrase error ms", src, host, eng ? "music" : "vocal"); check (nm, worst * 1000, eng ? 22 : 9);
        if ((int) p.slices.size() != 4) { printf ("FAIL phrases %d\n", (int) p.slices.size()); ++fails; }
        s.mode = Mode::Slices; s.gridBeats = 0.5; p = makePlan (an, s); y = render (a, an, p, host, ! eng, 0);
        double w2 = 0; int nW = 0;
        for (auto& sl : p.slices) for (double pb : phr) for (int w = 0; w < 5; ++w) if (std::abs (pb + w * 0.5 - sl.beat0) < 0.05)
            { double t = sl.beat0 * 60 / host; w2 = std::max (w2, std::abs (attackAt (y[0], a.sr, t, 0.04) - t)); w2 = std::max (w2, std::abs (sl.beat0 / 0.5 - std::round (sl.beat0 / 0.5)) * 30 / host); ++nW; }
        snprintf (nm, 120, "[%g->%g %s] 1/8 slices (%d words), worst error ms", src, host, eng ? "music" : "vocal", nW); check (nm, w2 * 1000, eng ? 22 : 9);
        if (nW < 20) { printf ("FAIL words hit %d/20\n", nW); ++fails; }
    }
    // untouched when tempo already matches
    { Audio a; a.sr = 44100; a.ch.assign (1, std::vector<float> (44100 * 4, 0)); for (int b = 0; b < 8; ++b) word (a, b * 0.5, 0.3, 150);
      auto an = analyse (a); Settings s; s.start = 0; s.end = 4; auto p = makePlan (an, s); auto y = render (a, an, p, 120, true, 0);
      double d = 0; for (int i = 0; i < 44100 * 4 - 2000; ++i) d = std::max (d, (double) std::abs (y[0][(size_t) i] - a.ch[0][(size_t) i])); check ("same tempo: max change to audio", d, 0.01);
      auto up = render (a, an, p, 120, true, 5); int zc = 0; for (int i = 2205; i < 11025; ++i) zc += 0; (void) up; (void) zc; }
    // tempo detection on drum-like loops
    for (double bpm : { 87.0, 98.0, 120.0, 128.0, 140.0, 174.0 }) { Audio a; a.sr = 44100; a.ch.assign (1, std::vector<float> ((size_t) (16 * 60 / bpm * 44100), 0));
      for (int i = 0; i < 32; ++i) { int s = (int) (i * 30 / bpm * 44100), n = i % 2 ? 1500 : 5000; for (int k = 0; k < n && s + k < a.size(); ++k) a.ch[0][(size_t) (s + k)] += (float) (std::exp (-k / (n / 5.0)) * (i % 2 ? 0.2 * U (rng) : i % 4 == 2 ? 0.5 * U (rng) + 0.3 * std::sin (k * 0.03) : 0.9 * std::sin (k * 0.012))); }
      auto an = analyse (a); auto t = detectTempo (an, a.seconds(), 0); char nm[80]; snprintf (nm, 80, "tempo of %g BPM loop (heard %.2f, conf %.2f)", bpm, t.bpm, t.confidence);
      double e = std::min ({ std::abs (t.bpm - bpm), std::abs (t.bpm * 2 - bpm), std::abs (t.bpm / 2 - bpm) }); check (nm, e, 0.1); }
    { Audio a; a.sr = 48000; a.ch.assign (2, std::vector<float> (48000 * 200, 0)); for (double t = 1; t < 195; t += 0.43) word (a, t, 0.3, 120 + 40 * std::sin (t));
      auto t0 = std::chrono::steady_clock::now(); auto an = analyse (a); auto t1 = std::chrono::steady_clock::now(); Settings s; s.start = 1; s.end = 200; s.srcBpm = 120; s.hostBpm = 140; auto p = makePlan (an, s); auto y = render (a, an, p, 140, true, 0); auto t2 = std::chrono::steady_clock::now();
      printf ("3m20 vocal: analyse %.2fs, fit %.2fs\n", std::chrono::duration<double> (t1 - t0).count(), std::chrono::duration<double> (t2 - t1).count()); }
    printf ("%d failures\n", fails); return fails;
}
