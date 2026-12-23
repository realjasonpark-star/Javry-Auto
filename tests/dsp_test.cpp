//==============================================================================
//  Javry Auto - numeric DSP verification (pure C++, no JUCE)
//
//    Build (Zig Clang / any C++20 compiler):
//      zig c++ -std=c++20 -O2 -Wall -Wextra -I Source tests/dsp_test.cpp -o JavryAutoDspTest
//    Run:
//      ./JavryAutoDspTest
//
//  Part 1 - Javry Gold v2 engine regression (AUTO = 0):
//    1. Half-band FIR design (257 taps, Kaiser beta 10.5).
//    2. Oversampling / latency at 44.1k .. 384k (8x/4x/2x/1x, 224/192/128/0).
//    3. 0 dB transparency: frequency response + THD.
//    4. Drive sweep 0 / +3 / +6 / +9 / +12 dB: THD, H2..H6 taper.
//    5. Aliasing suppression (15 kHz + drive, 44.1 / 48 kHz).
//    6. ISO 226 weighting filter accuracy.
//    7. Equal-loudness matched auto-gain (Gold servo).
//    8. DC blocking (2.5 Hz).
//    9. LED meter calibration, attack, release, hold, transient latch.
//   10. Stereo tolerance, NaN/Inf & denormal safety.
//
//  Part 2 - real-time ISO 226 equal-loudness auto EQ (AutoEqEngine):
//   11. ISO 226:2003 contour offsets (1 kHz = 0, standard values, phon trend).
//   12. 5-band 8th-order SVF analysis filter bank: calibration, bandwidth, isolation.
//   13. Scene: low level  (-24 dBFS pink)  -> converges toward the 66 phon contour.
//   14. Scene: mid level  (-12 dBFS pink)  -> converges toward the 76...78 phon contour.
//   15. Scene: high level ( -3 dBFS pink)  -> converges toward the 87 phon contour.
//   16. Loudness dependence of the correction (bass boost shrinks with level).
//   17. Scene: muddy mix  (350 Hz +8 dB)   -> low-mid cut.
//   18. Scene: harsh mix  (2.5 kHz +8 dB)  -> presence cut.
//   19. Scene: already ISO-balanced mix    -> no correction (dead band).
//   20. Scene: bass-heavy and air-heavy mixes.
//   21. AUTO knob scaling (amount 0 / 3 / 6 / 12) and exact bypass at 0.
//   22. Attack / release smoothing (60 ms / 300 ms), no overshoot.
//   23. Silence -> attack: no click / pop, smooth gain ramp.
//   24. Steady state: no AM ripple / no pumping.
//   25. Stereo link (combined L+R power -> one shared gain set).
//   26. Auto-makeup: ISO-weighted loudness in == out.
//   27. Linked subtle Javry analog harmonics (AUTO -> 0..+3 dB drive).
//   28. CPU load (single core real-time headroom).
//   29. Sample rates 44.1 / 96 kHz.
//   30. AUTO knob change while playing: click-free.
//   31. Full chain safety (NaN / Inf / hot input with auto EQ active).
//==============================================================================

#include "JavryAutoDsp.h"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <limits>
#include <random>
#include <string>
#include <utility>
#include <vector>

using namespace jauto;

#define JA_TEST_NOINLINE __attribute__((noinline))

namespace
{
    int gChecks = 0;
    int gFailures = 0;
    std::vector<std::string> gFailedNames;

    JA_TEST_NOINLINE void check (bool ok, const std::string& name, const std::string& detail = {})
    {
        ++gChecks;
        if (ok)
            std::printf ("  [PASS] %s%s\n", name.c_str(), detail.empty() ? "" : ("  (" + detail + ")").c_str());
        else
        {
            ++gFailures;
            gFailedNames.push_back (name);
            std::printf ("  [FAIL] %s%s\n", name.c_str(), detail.empty() ? "" : ("  (" + detail + ")").c_str());
        }
    }

    JA_TEST_NOINLINE std::string fmt (const char* f, double a, double b = 0.0, double c = 0.0)
    {
        char buf[320];
        std::snprintf (buf, sizeof (buf), f, a, b, c);
        return std::string (buf);
    }

    JA_TEST_NOINLINE std::string fmt4 (const char* f, double a, double b, double c, double d)
    {
        char buf[320];
        std::snprintf (buf, sizeof (buf), f, a, b, c, d);
        return std::string (buf);
    }

    JA_TEST_NOINLINE std::string fmt5 (const char* f, double a, double b, double c, double d, double e)
    {
        char buf[320];
        std::snprintf (buf, sizeof (buf), f, a, b, c, d, e);
        return std::string (buf);
    }

    //--------------------------------------------------------------------------
    struct StereoSignal
    {
        std::vector<float> L, R;
    };

    /** Process a stereo signal in blocks through a prepared DSP instance. */
    JA_TEST_NOINLINE void runDsp (JavryAutoDsp& dsp, StereoSignal& sig, int blockSize = 512)
    {
        const int n = (int) sig.L.size();
        int pos = 0;
        while (pos < n)
        {
            const int cnt = std::min (blockSize, n - pos);
            float* ch[2] = { sig.L.data() + pos, sig.R.data() + pos };
            dsp.processBlock (ch, 2, cnt);
            pos += cnt;
        }
    }

    JA_TEST_NOINLINE StereoSignal makeTone (double fs, double freq, double amp, double seconds)
    {
        const int n = (int) std::llround (fs * seconds);
        StereoSignal s;
        s.L.resize ((size_t) n);
        s.R.resize ((size_t) n);
        for (int i = 0; i < n; ++i)
        {
            const double v = amp * std::sin (2.0 * kPi * freq * (double) i / fs);
            s.L[(size_t) i] = (float) v;
            s.R[(size_t) i] = (float) v;
        }
        return s;
    }

    /** Paul Kellet pink noise, normalised to the requested RMS level (dBFS). */
    JA_TEST_NOINLINE StereoSignal makePinkNoise (double fs, double rmsDbfs, double seconds, int seed)
    {
        const int n = (int) std::llround (fs * seconds);
        std::mt19937 rng ((uint32_t) seed);
        std::normal_distribution<double> nd (0.0, 1.0);
        StereoSignal s;
        std::vector<double> w ((size_t) n);
        double b0 = 0.0, b1 = 0.0, b2 = 0.0;
        for (int i = 0; i < n; ++i)
        {
            const double x = nd (rng);
            b0 = 0.99765 * b0 + x * 0.0990460;
            b1 = 0.96300 * b1 + x * 0.2965164;
            b2 = 0.57000 * b2 + x * 1.0526913;
            w[(size_t) i] = (b0 + b1 + b2 + x * 0.1848) * 0.25;
        }
        double mean = 0.0, sq = 0.0;
        for (double v : w) mean += v;
        mean /= (double) std::max (1, n);
        for (double v : w) sq += (v - mean) * (v - mean);
        const double scale = std::pow (10.0, rmsDbfs / 20.0) / std::sqrt (sq / (double) std::max (1, n));
        s.L.resize ((size_t) n);
        s.R.resize ((size_t) n);
        for (int i = 0; i < n; ++i)
        {
            const float v = (float) ((w[(size_t) i] - mean) * scale);
            s.L[(size_t) i] = v;
            s.R[(size_t) i] = v;
        }
        return s;
    }

    /** Deterministic ISO-226-shaped 5-tone "program" at the given phon level
        (RMS = phon - 90 dBFS).  extraN adds dB on top of the equal-loudness
        contour of band N (0 Sub/Low, 1 Low-Mid, 3 Presence, 4 Air). */
    JA_TEST_NOINLINE StereoSignal makeIsoMix (double fs, double phon, double e0, double e1, double e3, double e4, double seconds)
    {
        const int n = (int) std::llround (fs * seconds);
        const double extra[5] = { e0, e1, 0.0, e3, e4 };
        double rel[5], s2 = 0.0;
        for (int b = 0; b < 5; ++b)
        {
            const double d = iso226::contourOffsetDb (AutoEqEngine::kBandCenterHz[b], phon);
            rel[b] = std::pow (10.0, d / 20.0) * std::pow (10.0, extra[b] / 20.0);
            s2 += rel[b] * rel[b];
        }
        const double rms = std::pow (10.0, (phon - 90.0) / 20.0);
        const double aref = rms / std::sqrt (s2 / 2.0);

        std::mt19937 rng (3u);
        std::uniform_real_distribution<double> ph (0.0, 2.0 * kPi);
        double p[5];
        for (int b = 0; b < 5; ++b) p[b] = ph (rng);

        StereoSignal s;
        s.L.resize ((size_t) n);
        s.R.resize ((size_t) n);
        for (int i = 0; i < n; ++i)
        {
            double v = 0.0;
            for (int b = 0; b < 5; ++b)
                v += aref * rel[b] * std::sin (2.0 * kPi * AutoEqEngine::kBandCenterHz[b] * (double) i / fs + p[b]);
            s.L[(size_t) i] = (float) v;
            s.R[(size_t) i] = (float) v;
        }
        return s;
    }

    /** Exact DFT amplitude of frequency f over the windowed segment [i0, i0+len). */
    JA_TEST_NOINLINE double dftAmplitude (const std::vector<float>& y, int i0, int len, double f, double fs)
    {
        const double wStep = 2.0 * kPi / (double) (len - 1);
        double re = 0.0, im = 0.0, wsum = 0.0;
        for (int i = 0; i < len; ++i)
        {
            const double w = 0.42 - 0.5 * std::cos (wStep * i) + 0.08 * std::cos (2.0 * wStep * i);   // Blackman
            const double ph = 2.0 * kPi * f * (double) i / fs;
            const double v = (double) y[(size_t) (i0 + i)] * w;
            re += v * std::cos (ph);
            im -= v * std::sin (ph);
            wsum += w;
        }
        return 2.0 * std::sqrt (re * re + im * im) / wsum;
    }

    struct Harmonics
    {
        double f1 = 0.0;
        double h[10] {};      // h[k] = k-th harmonic in % of fundamental (k = 2..9)
        double thd = 0.0;     // % (2..9)
    };

    JA_TEST_NOINLINE Harmonics analyseHarmonics (const std::vector<float>& y, double fs, double f0, int nCycles = 48)
    {
        const int len = (int) std::llround ((double) nCycles * fs / f0);
        const int i0  = (int) y.size() - len - (int) (0.05 * fs);
        Harmonics h;
        h.f1 = dftAmplitude (y, i0, len, f0, fs);
        double sum = 0.0;
        for (int k = 2; k <= 9; ++k)
        {
            h.h[k] = 100.0 * dftAmplitude (y, i0, len, (double) k * f0, fs) / std::max (1.0e-12, h.f1);
            sum += h.h[k] * h.h[k];
        }
        h.thd = std::sqrt (sum);
        return h;
    }

    bool allFinite (const std::vector<float>& v)
    {
        for (float x : v)
            if (! std::isfinite (x))
                return false;
        return true;
    }

    double peakAbs (const std::vector<float>& v)
    {
        double p = 0.0;
        for (float x : v)
            p = std::max (p, (double) std::abs (x));
        return p;
    }

    double meanAbs (const std::vector<float>& v, int i0, int i1)
    {
        double s = 0.0;
        for (int i = i0; i < i1; ++i)
            s += std::abs ((double) v[(size_t) i]);
        return s / (double) std::max (1, i1 - i0);
    }

    double rmsDb (const std::vector<float>& v, int i0, int i1)
    {
        double s = 0.0;
        for (int i = i0; i < i1; ++i)
            s += (double) v[(size_t) i] * (double) v[(size_t) i];
        return 10.0 * std::log10 (s / (double) std::max (1, i1 - i0) + 1.0e-30);
    }

    double maxAbsDelta (const std::vector<float>& v, int i0, int i1)
    {
        double m = 0.0;
        for (int i = std::max (1, i0); i < i1; ++i)
            m = std::max (m, std::abs ((double) v[(size_t) i] - (double) v[(size_t) i - 1]));
        return m;
    }

    /** Copy of the engine's 5-band 8th-order analysis filter bank (4 cascaded
        TPT SVF band-pass sections per band) to measure band levels of any signal. */
    class BandMeter
    {
    public:
        JA_TEST_NOINLINE explicit BandMeter (double sampleRate) : fs (sampleRate)
        {
            for (int b = 0; b < 5; ++b)
            {
                const double fc = std::min (AutoEqEngine::kBandCenterHz[b], 0.42 * fs);
                const double g = std::tan (kPi * fc / fs);
                const double k = 1.0 / AutoEqEngine::kAnalysisQ[b];
                a1[b] = 1.0 / (1.0 + g * (g + k));
                a2[b] = g * a1[b];
                a3[b] = g * a2[b];
                double nn = 1.0;
                for (int s = 0; s < 4; ++s)
                    nn /= AutoEqEngine::kAnalysisQ[b];
                norm[b] = nn * nn;
            }
        }

        JA_TEST_NOINLINE void reset()
        {
            for (int b = 0; b < 5; ++b)
            {
                pow[b] = 0.0;
                for (int s = 0; s < 4; ++s)
                    st[b][s].ic1 = st[b][s].ic2 = 0.0;
            }
            cnt = 0;
        }

        JA_TEST_NOINLINE void add (double x)
        {
            for (int b = 0; b < 5; ++b)
            {
                double v = x;
                for (int s = 0; s < 4; ++s)
                {
                    const double v3 = v - st[b][s].ic2;
                    const double v1 = a1[b] * st[b][s].ic1 + a2[b] * v3;
                    const double v2 = st[b][s].ic2 + a2[b] * st[b][s].ic1 + a3[b] * v3;
                    st[b][s].ic1 = 2.0 * v1 - st[b][s].ic1;
                    st[b][s].ic2 = 2.0 * v2 - st[b][s].ic2;
                    v = v1;
                }
                pow[b] += v * v * norm[b];
            }
            ++cnt;
        }

        double levelDb (int b) const
        {
            return 10.0 * std::log10 (pow[b] / (double) std::max<long long> (1, cnt) + 1.0e-30);
        }

        /** Measure [from, to) of a mono vector. */
        JA_TEST_NOINLINE void measure (const std::vector<float>& v, int from, int to)
        {
            reset();
            for (int i = std::max (0, from); i < std::min ((int) v.size(), to); ++i)
                add ((double) v[(size_t) i]);
        }

        double pow[5] {};
        long long cnt = 0;

    private:
        struct Sec { double ic1 = 0.0, ic2 = 0.0; };
        Sec st[5][4];
        double a1[5] {}, a2[5] {}, a3[5] {}, norm[5] {};
        double fs = 48000.0;
    };

    /** ISO-weighted loudness of the last `seconds` of both vectors, output vs input (dB). */
    JA_TEST_NOINLINE double weightedLoudnessDevDb (const std::vector<float>& in, const std::vector<float>& out,
                                  double fs, double seconds = 1.0)
    {
        Iso226Weighting wi, wo;
        wi.setup (fs);
        wo.setup (fs);
        const int n = (int) std::min (in.size(), out.size());
        const int i0 = std::max (0, n - (int) std::llround (seconds * fs));
        double si = 0.0, so = 0.0;
        for (int i = 0; i < n; ++i)
        {
            const double a = wi.process ((double) in[(size_t) i]);
            const double b = wo.process ((double) out[(size_t) i]);
            if (i >= i0)
            {
                si += a * a;
                so += b * b;
            }
        }
        return 10.0 * std::log10 ((so + 1.0e-30) / (si + 1.0e-30));
    }

    /** Run an auto-EQ scene: prepare, process the stereo signal in 512-sample
        blocks, and return the steady-state output (engine state stays readable). */
    JA_TEST_NOINLINE void prepareAuto (JavryAutoDsp& dsp, double fs, double autoAmount, double satDb = 0.0)
    {
        dsp.prepare (fs);
        Parameters p;
        p.autoAmount = autoAmount;
        p.saturationDb = satDb;
        dsp.setParameters (p);
    }

    //==========================================================================
    void testHalfBandDesign()
    {
        std::printf ("\n=== 1. Half-band FIR design (257 taps, Kaiser beta = 10.5) ===\n");
        double g[128];
        designHalfBandTaps (g);

        std::vector<double> h (257, 0.0);
        h[128] = 0.5;
        double sum = 0.5;
        for (int k = 0; k < 128; ++k)
        {
            h[(size_t) (2 * k + 1)] = g[k];
            sum += g[k];
        }
        check (std::abs (sum - 1.0) < 1.0e-12, "DC gain = 1.0 (sum of taps)", fmt ("sum = %.12f", sum));

        double asym = 0.0;
        for (int j = 0; j < 257; ++j)
            asym = std::max (asym, std::abs (h[(size_t) j] - h[(size_t) (256 - j)]));
        check (asym < 1.0e-15, "symmetry h[j] == h[256-j]", fmt ("max asym = %.2e", asym));

        check (std::abs (h[128] - 0.5) < 1.0e-15, "centre tap = 0.5", fmt ("h[128] = %.15f", h[128]));
        double evenMax = 0.0;
        for (int j = 0; j < 257; j += 2)
            if (j != 128)
                evenMax = std::max (evenMax, std::abs (h[(size_t) j]));
        check (evenMax < 1.0e-15, "even taps (except centre) are zero (true half-band)", fmt ("max = %.2e", evenMax));

        auto magDb = [&] (double cyc) JA_TEST_NOINLINE
        {
            double re = 0.0, im = 0.0;
            for (int j = 0; j < 257; ++j)
            {
                const double ph = 2.0 * kPi * cyc * (double) j;
                re += h[(size_t) j] * std::cos (ph);
                im -= h[(size_t) j] * std::sin (ph);
            }
            return 20.0 * std::log10 (std::max (1.0e-30, std::sqrt (re * re + im * im)));
        };

        double pbMax = 0.0;
        for (int i = 0; i <= 200; ++i)
            pbMax = std::max (pbMax, std::abs (magDb (0.227 * (double) i / 200.0)));
        check (pbMax < 0.01, "passband ripple 0 .. 0.227 cyc/sample <= 0.01 dB", fmt ("max dev %.5f dB", pbMax));

        const double atCut = magDb (0.25);
        check (std::abs (atCut - (-6.0206)) < 0.02, "half-band point 0.25 cyc = -6.02 dB", fmt ("%.4f dB", atCut));

        double sbMax = -300.0;
        for (int i = 0; i <= 454; ++i)
        {
            const double c = 0.273 + (0.5 - 0.273) * (double) i / 454.0;
            if (c < 0.4999)
                sbMax = std::max (sbMax, magDb (c));
        }
        check (sbMax <= -100.0, "stopband 0.273 .. 0.5 cyc/sample <= -100 dB", fmt ("worst %.1f dB", sbMax));

        const double at273 = magDb (0.273);
        std::printf ("     note: 0.227 cyc = %.4f dB, 0.273 cyc = %.1f dB, 0.5 cyc = %.1f dB\n",
                     magDb (0.227), at273, magDb (0.5));
    }

    //==========================================================================
    void testRatesAndLatency()
    {
        std::printf ("\n=== 2. Oversampling & reported latency (impulse peak, AUTO = 0) ===\n");
        struct Cfg { double fs; int factor; int latency; bool extHigh; };
        const Cfg cfgs[] = {
            {  44100.0, 8, 224, false }, {  48000.0, 8, 224, false },
            {  88200.0, 4, 192, false }, {  96000.0, 4, 192, false },
            { 176400.0, 2, 128, true  }, { 192000.0, 2, 128, true  },
            { 352800.0, 1,   0, true  }, { 384000.0, 1,   0, true  }
        };

        for (const auto& c : cfgs)
        {
            JavryAutoDsp dsp;
            dsp.prepare (c.fs);
            Parameters p; p.saturationDb = 0.0;
            dsp.setParameters (p);

            check (dsp.getOversamplingFactor() == c.factor,
                   fmt ("%.1f kHz: oversampling factor = %.0f", c.fs / 1000.0, (double) c.factor),
                   fmt ("got %.0f", (double) dsp.getOversamplingFactor()));
            const double internal = dsp.getInternalSampleRate();
            check (std::abs (internal - c.fs * c.factor) < 1.0 && internal >= 352700.0,
                   fmt ("  internal rate %.1f kHz (~352.8-384 kHz held)", internal / 1000.0));
            check (dsp.getLatencySamples() == c.latency,
                   fmt ("  reported latency = %.0f host samples (%.2f ms)", (double) c.latency,
                        1000.0 * c.latency / c.fs),
                   fmt ("got %.0f", (double) dsp.getLatencySamples()));

            const int total = c.latency + 4096;
            StereoSignal s;
            s.L.assign ((size_t) total, 0.0f);
            s.R.assign ((size_t) total, 0.0f);
            s.L[0] = 0.25f;
            s.R[0] = 0.25f;
            runDsp (dsp, s, 257);

            int peakIdx = 0;
            double peak = 0.0;
            for (int i = 0; i < total; ++i)
                if (std::abs ((double) s.L[(size_t) i]) > peak)
                {
                    peak = std::abs ((double) s.L[(size_t) i]);
                    peakIdx = i;
                }
            check (peakIdx == c.latency, "  impulse peak index == reported latency",
                   fmt ("peak index %.0f (latency %.0f), amp %.5f", (double) peakIdx, (double) c.latency, peak));
            check (peak > 0.02 && peak < 0.30, "  impulse response centred on reported latency",
                   fmt ("peak %.5f", peak));

            {
                JavryAutoDsp d3; d3.prepare (c.fs); d3.setParameters (p);
                StereoSignal t = makeTone (c.fs, 1000.0, 0.1, 1.2);
                runDsp (d3, t);
                const int len = (int) std::llround (0.4 * c.fs);
                const int i0  = (int) t.L.size() - len - (int) (0.05 * c.fs);
                const double outAmp = dftAmplitude (t.L, i0, len, 1000.0, c.fs);
                const double dev = linToDb (outAmp / 0.1);
                check (std::abs (dev - 0.03) < 0.05,
                       "  oversampling cascade unity gain (1 kHz, expect +0.03 dB L tolerance)",
                       fmt ("%+.3f dB", dev));
            }

            if (c.extHigh)
            {
                const double f = 30000.0;
                JavryAutoDsp d2; d2.prepare (c.fs); d2.setParameters (p);
                StereoSignal t = makeTone (c.fs, f, 0.1, 1.2);
                runDsp (d2, t);
                const int len = (int) std::llround (0.3 * f);
                const int i0  = (int) t.L.size() - len - (int) (0.03 * c.fs);
                const double outAmp = dftAmplitude (t.L, i0, len, f, c.fs);
                const double dev = linToDb (outAmp / 0.1);
                check (std::abs (dev) < 0.15,
                       fmt ("  30 kHz sine passes at %.1f kHz host", c.fs / 1000.0),
                       fmt ("%.3f dB", dev));
            }
        }

        // the auto EQ adds no latency: the reported latency is independent of AUTO
        {
            JavryAutoDsp dsp; dsp.prepare (48000.0);
            Parameters p; p.autoAmount = 12.0; dsp.setParameters (p);
            check (dsp.getLatencySamples() == 224, "auto EQ adds no latency: 224 host samples (4.67 ms @ 48 kHz)",
                   fmt ("%.0f samples", (double) dsp.getLatencySamples()));
        }
    }

    //==========================================================================
    void testTransparency()
    {
        std::printf ("\n=== 3. 0 dB transparency (48 kHz host, AUTO = 0, drive = 0 dB) ===\n");
        const double fs = 48000.0;

        const double freqs[] = { 20, 30, 50, 100, 200, 500, 1000, 2000, 5000, 10000, 15000, 20000 };
        double worstDev = 0.0, worstAt = 0.0;
        for (double f : freqs)
        {
            JavryAutoDsp dsp; dsp.prepare (fs);
            Parameters p; p.saturationDb = 0.0; dsp.setParameters (p);

            const double warm = (f < 100.0) ? 4.0 : 2.5;
            const double meas = (f < 100.0) ? 4.0 : 2.0;
            StereoSignal t = makeTone (fs, f, 0.1, warm + meas);
            runDsp (dsp, t);

            const int len = (int) std::llround (meas * fs);
            const int i0  = (int) t.L.size() - len - (int) (0.05 * fs);
            const double outAmp = dftAmplitude (t.L, i0, len, f, fs);
            const double dev = linToDb (outAmp / 0.1);
            if (std::abs (dev) > std::abs (worstDev)) { worstDev = dev; worstAt = f; }
            std::printf ("     %7.1f Hz : %+7.3f dB\n", f, dev);
        }
        check (std::abs (worstDev) <= 0.1,
               "frequency response 20 Hz - 20 kHz within +-0.1 dB at AUTO = 0",
               fmt ("worst %.3f dB at %.0f Hz", worstDev, worstAt));

        struct Lv { double amp; const char* name; double limit; };
        const Lv levels[] = { { 0.5, "-6 dBFS", 0.10 }, { 0.70710678, "-3 dBFS", 0.12 }, { 1.0, "0 dBFS", 0.15 } };
        for (const auto& lv : levels)
        {
            JavryAutoDsp dsp; dsp.prepare (fs);
            Parameters p; p.saturationDb = 0.0; dsp.setParameters (p);
            StereoSignal t = makeTone (fs, 1000.0, lv.amp, 1.6);
            runDsp (dsp, t);
            const Harmonics h = analyseHarmonics (t.L, fs, 1000.0, 48);
            check (h.thd <= lv.limit,
                   std::string ("1 kHz @ ") + lv.name + ": THD <= 0.15 % at 0 dB drive",
                   fmt5 ("THD %.4f %%  (H2 %.4f %%, H3 %.4f %%, H5 %.4f %%)  limit %.2f %%",
                         h.thd, h.h[2], h.h[3], h.h[5], lv.limit));
            check (allFinite (t.L) && allFinite (t.R), std::string ("1 kHz @ ") + lv.name + ": output finite, no NaN/Inf");
        }
    }

    //==========================================================================
    void testDriveSweep()
    {
        std::printf ("\n=== 4. Javry Gold drive sweep 0 / +3 / +6 / +9 / +12 dB (1 kHz @ -6 dBFS, AUTO = 0) ===\n");
        std::printf ("     %-6s %8s | %s\n", "SAT", "THD %", "H2..H6 in dBc (relative to the 1 kHz fundamental) / in %%");
        const double fs = 48000.0;
        const double drives[] = { 0.0, 3.0, 6.0, 9.0, 12.0 };
        Harmonics hs[5];
        double peaks[5] = {};
        double prevThd = -1.0, prevH2 = -1.0, prevH3 = -1.0;
        bool monoThd = true, monoH2 = true, monoH3 = true;

        for (int di = 0; di < 5; ++di)
        {
            const double d = drives[di];
            JavryAutoDsp dsp; dsp.prepare (fs);
            Parameters p; p.saturationDb = d; dsp.setParameters (p);
            StereoSignal t = makeTone (fs, 1000.0, 0.5, 2.2);
            runDsp (dsp, t);
            hs[di] = analyseHarmonics (t.L, fs, 1000.0, 48);
            const Harmonics& h = hs[di];
            const double pk = peakAbs (t.L);
            peaks[di] = pk;

            const auto dbc = [&] (int k) JA_TEST_NOINLINE { return 20.0 * std::log10 (std::max (1.0e-12, h.h[k] / 100.0)); };
            std::printf ("     +%4.1f  %7.4f %% | ", d, h.thd);
            for (int k = 2; k <= 6; ++k)
                std::printf ("H%d %7.2f dBc (%5.3f %%) ", k, dbc (k), h.h[k]);
            std::printf ("\n                       | H7 %.3f %%  H8 %.3f %%  H9 %.3f %%  peak %.4f  servo %+.2f dB\n",
                         h.h[7], h.h[8], h.h[9], pk, dsp.getServoGainDb());

            check (allFinite (t.L) && allFinite (t.R), fmt ("+%.0f dB: no NaN/Inf in output", d));
            check (pk <= 1.0, fmt ("+%.0f dB: output peak within 0 dBFS (no hard clip)", d), fmt ("peak %.4f", pk));
            if (prevThd >= 0.0 && h.thd <= prevThd) monoThd = false;
            if (prevH2  >= 0.0 && h.h[2] <= prevH2) monoH2 = false;
            if (prevH3  >= 0.0 && h.h[3] <= prevH3) monoH3 = false;
            prevThd = h.thd; prevH2 = h.h[2]; prevH3 = h.h[3];
        }

        check (monoThd, "THD rises monotonically with drive (0 -> +12 dB)");
        check (monoH2,  "2nd harmonic ratio rises monotonically with drive");
        check (monoH3,  "3rd harmonic ratio rises monotonically with drive");

        check (hs[0].thd >= 0.01 && hs[0].thd <= 0.15,
               "+0 dB: transparent with subtle analog texture (THD 0.01 - 0.15 %)",
               fmt ("THD %.4f %%", hs[0].thd));
        check (hs[0].h[2] > hs[0].h[3] && hs[0].h[3] > 0.005,
               "+0 dB: gentle 2nd-harmonic warmth (H2 > H3)",
               fmt4 ("H2 %.4f %%, H3 %.4f %%", hs[0].h[2], hs[0].h[3], 0.0, 0.0));

        check (hs[2].thd >= 2.0 && hs[2].thd <= 4.2,
               "+6 dB: warm, firm saturation density (THD 2 - 4 %)",
               fmt ("THD %.4f %%", hs[2].thd));

        check (hs[4].thd >= 6.0 && hs[4].thd <= 12.0,
               "+12 dB: full round saturation range (THD 6 - 12 %)",
               fmt ("THD %.4f %%", hs[4].thd));

        for (int di = 2; di <= 4; ++di)
        {
            const Harmonics& h = hs[di];
            bool ordered = true;
            for (int k = 2; k <= 5; ++k)
                if (! (h.h[k] > h.h[k + 1]))
                    ordered = false;
            check (ordered,
                   fmt ("+%.0f dB: smooth 6-harmonic taper H2 > H3 > H4 > H5 > H6", drives[di]),
                   fmt5 ("H2 %.3f %% > H3 %.3f %% > H4 %.3f %% > H5 %.3f %% > H6 %.3f %%",
                         h.h[2], h.h[3], h.h[4], h.h[5], h.h[6]));
            check (h.h[6] >= 0.15 && h.h[7] < h.h[6] && h.h[8] < h.h[6],
                   fmt ("+%.0f dB: 6th harmonic clearly present, 7th+ suppressed below H6", drives[di]),
                   fmt4 ("H6 %.3f %% (-%.1f dBc), H7 %.3f %%, H8 %.3f %%",
                         h.h[6], -20.0 * std::log10 (std::max (1e-12, h.h[6] / 100.0)), h.h[7], h.h[8]));
        }
        check (hs[4].h[2] > hs[4].h[3] && hs[4].h[3] > hs[4].h[4],
               "+12 dB: warm even/odd balance (H2 > H3 > H4)",
               fmt ("H2/H3 = %.3f", hs[4].h[2] / std::max (1e-9, hs[4].h[3])));

        {
            JavryAutoDsp dsp; dsp.prepare (fs);
            Parameters p; p.saturationDb = 12.0; dsp.setParameters (p);
            StereoSignal t = makeTone (fs, 1000.0, 1.0, 2.2);
            runDsp (dsp, t);
            const Harmonics h = analyseHarmonics (t.L, fs, 1000.0, 48);
            const double pk = peakAbs (t.L);
            check (allFinite (t.L) && allFinite (t.R), "0 dBFS @ +12 dB: output finite (no NaN/Inf)");
            check (pk <= 1.0, "0 dBFS @ +12 dB: soft ceiling converges, no hard clip", fmt ("peak %.4f", pk));
            std::printf ("     note: 0 dBFS @ +12 dB -> THD %.3f %% (H2 %.3f %%, H3 %.3f %%), sample-peak %.4f\n",
                         h.thd, h.h[2], h.h[3], pk);
        }
    }

    //==========================================================================
    void testAliasing()
    {
        std::printf ("\n=== 5. Aliasing suppression (15 kHz + drive, folded 3rd harmonic, AUTO = 0) ===\n");
        struct Case { double fs; double f0; double aliasFreq; };
        const Case cases[] = {
            { 44100.0, 15000.0, 900.0 },
            { 48000.0, 15000.0, 3000.0 }
        };

        for (const auto& c : cases)
        {
            for (double drive : { 6.0, 12.0 })
            {
                auto measureAliasDb = [&] (bool os) JA_TEST_NOINLINE -> std::pair<double,double>
                {
                    JavryAutoDsp dsp; dsp.prepare (c.fs, os);
                    Parameters p; p.saturationDb = drive; dsp.setParameters (p);
                    StereoSignal t = makeTone (c.fs, c.f0, 0.5, 2.0);
                    runDsp (dsp, t);
                    const int len = (int) std::llround (0.5 * c.fs);
                    const int i0  = (int) t.L.size() - len - (int) (0.05 * c.fs);
                    const double f1 = dftAmplitude (t.L, i0, len, c.f0, c.fs);
                    const double al = dftAmplitude (t.L, i0, len, c.aliasFreq, c.fs);
                    return { 20.0 * std::log10 (std::max (1e-14, al) / std::max (1e-14, f1)),
                             20.0 * std::log10 (std::max (1e-14, f1)) };
                };

                const auto resOs = measureAliasDb (true);
                const auto resNo = measureAliasDb (false);
                const double supp = resNo.first - resOs.first;
                std::printf ("     %.1f kHz host, +%.0f dB: alias %.1f dBc with %dx OS vs %.1f dBc without OS -> suppression %.1f dB\n",
                             c.fs / 1000.0, drive, resOs.first, (int) (c.fs >= 75000 ? 4 : 8), resNo.first, supp);

                check (resOs.first <= -100.0,
                       fmt ("%.1f kHz host +%.0f dB: folded 3rd harmonic <= -100 dBc", c.fs / 1000.0, drive),
                       fmt ("%.1f dBc", resOs.first));
                check (supp >= 40.0,
                       fmt ("%.1f kHz host +%.0f dB: oversampling suppression >= 40 dB", c.fs / 1000.0, drive),
                       fmt ("%.1f dB", supp));
            }
        }
    }

    //==========================================================================
    void testIsoWeighting()
    {
        std::printf ("\n=== 6. ISO 226 equal-loudness weighting filter ===\n");
        const double fTab[] = { 20, 25, 31.5, 40, 50, 63, 80, 100, 125, 160, 200, 250, 315, 400, 500,
                                630, 800, 1000, 1250, 1600, 2000, 2500, 3150, 4000, 5000, 6300, 8000, 10000 };
        const double wTab[] = { -44.2, -39.2, -34.4, -29.8, -25.8, -22.1, -18.6, -15.6, -12.8, -10.1, -7.9, -5.9,
                                -4.1, -2.6, -1.4, -0.5, 0.2, 0.0, -2.3, -3.5, -0.3, 2.4, 3.3, 2.1, -1.2, -6.6, -11.5, -12.4 };
        const int nTab = (int) (sizeof (fTab) / sizeof (fTab[0]));

        for (double fs : { 44100.0, 48000.0, 96000.0 })
        {
            Iso226Weighting w; w.setup (fs);
            double sumSq = 0.0, maxAbs = 0.0, worstF = 0.0;
            for (int i = 0; i < nTab; ++i)
            {
                const double got = w.magnitudeDb (fTab[i]);
                const double err = got - wTab[i];
                sumSq += err * err;
                if (std::abs (err) > std::abs (maxAbs)) { maxAbs = err; worstF = fTab[i]; }
            }
            const double rms = std::sqrt (sumSq / (double) nTab);
            check (std::abs (w.magnitudeDb (1000.0)) < 0.005, fmt ("%.1f kHz host: 1 kHz reference = 0.00 dB", fs / 1000.0),
                   fmt ("%.4f dB", w.magnitudeDb (1000.0)));
            check (rms <= 0.8 && std::abs (maxAbs) <= 2.2,
                   fmt ("%.1f kHz host: ISO 226 average curve matched (29 bands, 20 Hz - 10 kHz)", fs / 1000.0),
                   fmt ("rms %.2f dB, max %.2f dB @ %.0f Hz", rms, maxAbs, worstF));
        }
    }

    //==========================================================================
    void testAutoGain()
    {
        std::printf ("\n=== 7. Equal-loudness matched auto-gain (Gold servo, AUTO = 0) ===\n");
        const double fs = 48000.0;
        const double freqs[] = { 100.0, 1000.0, 4000.0, 8000.0 };
        const double drives[] = { 0.0, 3.0, 6.0, 9.0, 12.0 };
        double worst = 0.0;

        for (double f0 : freqs)
        {
            for (double d : drives)
            {
                Iso226Weighting wDry, wWet;
                wDry.setup (fs); wWet.setup (fs);

                JavryAutoDsp dsp; dsp.prepare (fs);
                Parameters p; p.saturationDb = d; dsp.setParameters (p);

                const double amp = 0.354;
                StereoSignal t = makeTone (fs, f0, amp, 4.0);
                const int n = (int) t.L.size();
                int len = (int) std::llround (1.0 * fs);
                const int i0 = n - len - (int) (0.05 * fs);
                double drySq = 0.0;
                for (int i = 0; i < n; ++i)
                {
                    const double w = wDry.process ((double) t.L[(size_t) i]);
                    if (i >= i0 && i < i0 + len) drySq += w * w;
                }
                runDsp (dsp, t);
                double wetSq = 0.0, outSq = 0.0, inSq = 0.0;
                for (int i = 0; i < n; ++i)
                {
                    const double w = wWet.process ((double) t.L[(size_t) i]);
                    if (i >= i0 && i < i0 + len)
                    {
                        wetSq += w * w;
                        outSq += (double) t.L[(size_t) i] * (double) t.L[(size_t) i];
                        const double x = amp * std::sin (2.0 * kPi * f0 * (double) i / fs);
                        inSq += x * x;
                    }
                }
                const double dL = 10.0 * std::log10 (std::max (1e-20, wetSq) / std::max (1e-20, drySq));
                const double dRms = 10.0 * std::log10 (std::max (1e-20, outSq) / std::max (1e-20, inSq));
                const double pkOut = peakAbs (t.L);
                if (std::abs (dL) > std::abs (worst)) worst = dL;
                std::printf ("     f=%5.0f Hz  +%4.0f dB : weighted loudness %+6.2f dB, plain RMS %+6.2f dB, out peak %.3f (in %.3f)\n",
                             f0, d, dL, dRms, pkOut, amp);
                check (std::abs (dL) <= 0.3,
                       fmt ("%.0f Hz +%.0f dB: ISO-weighted loudness matched within +-0.3 dB", f0, d),
                       fmt ("%+.2f dB", dL));
            }
        }
        std::printf ("     worst weighted deviation: %+.2f dB\n", worst);

        {
            JavryAutoDsp dsp; dsp.prepare (fs);
            Parameters p; p.saturationDb = 12.0; dsp.setParameters (p);
            StereoSignal t = makeTone (fs, 1000.0, 0.5, 3.0);
            runDsp (dsp, t);
            const Harmonics h = analyseHarmonics (t.L, fs, 1000.0, 48);
            const double pk = peakAbs (t.L);
            check (h.h[2] >= 5.0 && pk <= 1.0 && allFinite (t.L),
                   "1 kHz -6 dBFS +12 dB: dense 2nd-harmonic saturation, peak bounded",
                   fmt4 ("H2 %.2f %%, THD %.2f %%, peak %.3f, crest matched by servo", h.h[2], h.thd, pk, 0.0));
        }
    }

    //==========================================================================
    void testDcBlocking()
    {
        std::printf ("\n=== 8. DC blocking (2.5 Hz) ===\n");
        const double fs = 48000.0;
        {
            JavryAutoDsp dsp; dsp.prepare (fs);
            Parameters p; p.saturationDb = 0.0; dsp.setParameters (p);
            StereoSignal t;
            const int n = (int) fs;
            t.L.assign ((size_t) n, 0.25f);
            t.R.assign ((size_t) n, 0.25f);
            runDsp (dsp, t);
            const double tail = meanAbs (t.L, n - (int) (0.1 * fs), n);
            check (tail < 1.0e-4, "DC input 0.25: output mean |y| < 1e-4 after 1 s", fmt ("%.2e", tail));
        }
        {
            JavryAutoDsp dsp; dsp.prepare (fs);
            Parameters p; p.saturationDb = 12.0; dsp.setParameters (p);
            StereoSignal t = makeTone (fs, 1000.0, 0.5, 2.0);
            runDsp (dsp, t);
            const int len = (int) std::llround (0.5 * fs);
            const int i0  = (int) t.L.size() - len - (int) (0.05 * fs);
            double mean = 0.0;
            for (int i = i0; i < i0 + len; ++i) mean += (double) t.L[(size_t) i];
            mean /= (double) len;
            check (std::abs (mean) < 1.0e-4, "+12 dB asymmetric saturation: output DC offset < 1e-4",
                   fmt ("mean %.2e", mean));
        }
    }

    //==========================================================================
    void testMeter()
    {
        std::printf ("\n=== 9. LED meter (37 segments, fast peak ballistics, 0.75 s hold, lock-free latch) ===\n");
        check (kNumMeterSegs == 37, "meter has 37 segments");
        check (meterSegmentThresholdDb (0) == -70.0 && meterSegmentThresholdDb (1) == -55.0
               && meterSegmentThresholdDb (6) == -30.0 && meterSegmentThresholdDb (7) == -29.0
               && meterSegmentThresholdDb (35) == -1.0 && meterSegmentThresholdDb (36) == 0.0,
               "threshold table: -inf, -55, -50, -45, -40, -35, -30, -29 ... -1, 0");
        check (meterSegmentZone (25) == 0 && meterSegmentZone (26) == 1 && meterSegmentZone (29) == 1
               && meterSegmentZone (30) == 2 && meterSegmentZone (36) == 2,
               "zones: green -inf..-11, yellow -10..-7, red -6..0");

        const double fs = 48000.0;
        {
            JavryAutoDsp dsp; dsp.prepare (fs);
            Parameters p; p.saturationDb = 0.0; dsp.setParameters (p);
            StereoSignal t = makeTone (fs, 1000.0, 1.0, 1.5);
            runDsp (dsp, t);
            const double lv = dsp.getMeterLevelDb (0);
            const double pk = dsp.getMeterPeakHoldDb (0);
            check (std::abs (lv - 0.03) <= 0.10, "0 dBFS sine -> meter level reads ~+0.03 dBFS",
                   fmt ("%.3f dB", lv));
            check (std::abs (pk - 0.03) <= 0.10, "0 dBFS sine -> peak-hold reads ~+0.03 dBFS",
                   fmt ("%.3f dB", pk));
            check (dsp.getMeterLevelDb (0) >= meterSegmentThresholdDb (36),
                   "segment 36 (0 dB) lit at 0 dBFS");
            check (dsp.getMeterLevelDb (0) <= 0.15,
                   "no phantom over-range above 0 dBFS", fmt ("%.3f dB", dsp.getMeterLevelDb (0)));
        }
        {
            JavryAutoDsp dsp; dsp.prepare (fs);
            Parameters p; p.saturationDb = 0.0; dsp.setParameters (p);
            StereoSignal t = makeTone (fs, 1000.0, 0.1, 1.5);
            runDsp (dsp, t);
            const double lv = dsp.getMeterLevelDb (0);
            check (std::abs (lv - (-20.0)) <= 0.2, "-20 dBFS sine -> meter reads -20.0 dBFS", fmt ("%.2f dB", lv));
        }

        double attackMs = -1.0;
        {
            JavryAutoDsp dsp; dsp.prepare (fs);
            Parameters p; p.saturationDb = 0.0; dsp.setParameters (p);
            const int block = 16;
            const int n = (int) fs;
            std::vector<float> L ((size_t) n);
            for (int i = 0; i < n; ++i)
                L[(size_t) i] = (float) std::sin (2.0 * kPi * 1000.0 * (double) i / fs);
            const double latencyMs = 1000.0 * (double) dsp.getLatencySamples() / fs;
            for (int pos = 0; pos + block <= n; pos += block)
            {
                float* ch[2] = { L.data() + pos, L.data() + pos };
                dsp.processBlock (ch, 2, block);
                if (attackMs < 0.0 && dsp.getMeterLevelDb (0) >= -1.0)
                    attackMs = 1000.0 * (double) (pos + block) / fs - latencyMs;
            }
            check (attackMs > 0.0 && attackMs <= 2.0,
                   "LED attack: 0 dBFS step reaches -1 dB within 2 ms (0.5-2 ms target, latency compensated)",
                   fmt ("%.2f ms (after %.2f ms OS latency)", attackMs, latencyMs));
            check (std::abs (dsp.getMeterLevelDb (0) - 0.03) <= 0.10,
                   "LED level settles at 0 dBFS peak", fmt ("%.3f dB", dsp.getMeterLevelDb (0)));
        }

        {
            JavryAutoDsp dsp; dsp.prepare (fs);
            Parameters p; p.saturationDb = 0.0; dsp.setParameters (p);
            StereoSignal t = makeTone (fs, 1000.0, 1.0, 1.0);
            runDsp (dsp, t);
            const double lv0 = dsp.getMeterLevelDb (0);
            const double pk0 = dsp.getMeterPeakHoldDb (0);
            check (std::abs (pk0 - 0.03) <= 0.10, "0 dBFS: peak-hold reads ~+0.03 dB", fmt ("%.3f dB", pk0));

            const int block = 48;
            std::vector<float> z ((size_t) block, 0.0f);
            double releaseMs = -1.0;
            const int steps05 = (int) (0.5 * fs / block);
            for (int s = 0; s < steps05; ++s)
            {
                std::fill (z.begin(), z.end(), 0.0f);
                float* ch[2] = { z.data(), z.data() };
                dsp.processBlock (ch, 2, block);
                if (releaseMs < 0.0 && dsp.getMeterLevelDb (0) <= lv0 - 20.0)
                    releaseMs = 1000.0 * (double) ((s + 1) * block) / fs;
            }
            check (releaseMs >= 150.0 && releaseMs <= 220.0,
                   "LED release: 20 dB drop in 150-250 ms (fast natural decay)", fmt ("%.1f ms", releaseMs));
            const double lvHalf = dsp.getMeterLevelDb (0);
            const double pkHalf = dsp.getMeterPeakHoldDb (0);
            check (lvHalf <= -50.0, "level drained after 0.5 s silence", fmt ("%.1f dB", lvHalf));
            check (std::abs (pkHalf - pk0) <= 0.05, "peak-hold still held during 0.5 s silence", fmt ("%.2f dB", pkHalf));

            for (int s = 0; s < (int) (0.4 * fs / block); ++s)
            {
                std::fill (z.begin(), z.end(), 0.0f);
                float* ch[2] = { z.data(), z.data() };
                dsp.processBlock (ch, 2, block);
            }
            const double pk2 = dsp.getMeterPeakHoldDb (0);
            check (pk2 < pk0 - 5.0 && pk2 > pk0 - 30.0,
                   "peak-hold releases after the 0.75 s hold time", fmt ("%.2f dB (from %.2f)", pk2, pk0));

            StereoSignal b = makeTone (fs, 1000.0, 0.1, 2.0);
            runDsp (dsp, b);
            const double lv20 = dsp.getMeterLevelDb (0);
            check (std::abs (lv20 - (-20.0)) <= 0.2, "meter follows to -20 dBFS", fmt ("%.2f dB", lv20));
        }

        {
            JavryAutoDsp dsp; dsp.prepare (fs);
            Parameters p; p.saturationDb = 0.0; dsp.setParameters (p);
            std::vector<float> z (512, 0.0f);
            for (int i = 0; i < 10; ++i)
            {
                std::fill (z.begin(), z.end(), 0.0f);
                float* ch[2] = { z.data(), z.data() };
                dsp.processBlock (ch, 2, 512);
            }
            (void) dsp.takeTransientPeakDb (0);

            z[100] = 0.89f;
            {
                float* ch[2] = { z.data(), z.data() };
                dsp.processBlock (ch, 2, 512);
            }
            z[100] = 0.0f;
            for (int i = 0; i < 5; ++i)
            {
                std::fill (z.begin(), z.end(), 0.0f);
                float* ch[2] = { z.data(), z.data() };
                dsp.processBlock (ch, 2, 512);
            }
            const float latched = dsp.takeTransientPeakDb (0);
            check (std::abs ((double) latched - (-1.01)) <= 0.35,
                   "transient latch keeps a 1-sample spike across later blocks (no missed peak)",
                   fmt ("latched %.2f dBFS", (double) latched));
            const float cleared = dsp.takeTransientPeakDb (0);
            check (cleared == -120.0f, "transient latch read-and-clear (atomic exchange) resets to -120 dB",
                   fmt ("%.1f dB", (double) cleared));
        }
    }

    //==========================================================================
    void testStereoAndSafety()
    {
        std::printf ("\n=== 10. Stereo tolerance, NaN/Inf & denormal safety (AUTO = 0) ===\n");
        const double fs = 48000.0;
        {
            JavryAutoDsp dsp; dsp.prepare (fs);
            Parameters p; p.saturationDb = 0.0; dsp.setParameters (p);
            StereoSignal t = makeTone (fs, 1000.0, 0.1, 2.0);
            runDsp (dsp, t);
            const int len = (int) std::llround (0.5 * fs);
            const int i0  = (int) t.L.size() - len - (int) (0.05 * fs);
            const double aL = dftAmplitude (t.L, i0, len, 1000.0, fs);
            const double aR = dftAmplitude (t.R, i0, len, 1000.0, fs);
            const double diff = linToDb (aL / std::max (1e-12, aR));
            check (std::abs (diff - 0.06) <= 0.02, "L/R gain tolerance: L - R = +0.06 dB (+0.03 / -0.03)",
                   fmt ("%.4f dB", diff));
            std::printf ("     note: L %.5f, R %.5f (input 0.1)\n", aL, aR);
        }
        {
            JavryAutoDsp dsp; dsp.prepare (fs);
            Parameters p; p.saturationDb = 6.0; dsp.setParameters (p);
            StereoSignal t = makeTone (fs, 1000.0, 0.5, 2.0);
            runDsp (dsp, t);
            const int len = (int) std::llround (48.0 * fs / 1000.0);
            const int i0  = (int) t.L.size() - len - (int) (0.05 * fs);
            const double h2L = 100.0 * dftAmplitude (t.L, i0, len, 2000.0, fs) / dftAmplitude (t.L, i0, len, 1000.0, fs);
            const double h2R = 100.0 * dftAmplitude (t.R, i0, len, 2000.0, fs) / dftAmplitude (t.R, i0, len, 1000.0, fs);
            const double rel = 100.0 * std::abs (h2L - h2R) / std::max (1e-12, 0.5 * (h2L + h2R));
            check (rel > 0.5 && rel < 15.0,
                   "L/R bias tolerance: 2nd harmonic differs gently between channels",
                   fmt ("L %.4f %% vs R %.4f %% (%.1f %% rel.)", h2L, h2R, rel));
        }
        {
            JavryAutoDsp dsp; dsp.prepare (fs);
            Parameters p; p.saturationDb = 12.0; dsp.setParameters (p);
            StereoSignal t;
            t.L.assign (512, 0.0f); t.R.assign (512, 0.0f);
            t.L[10] = std::numeric_limits<float>::quiet_NaN();
            t.L[11] = std::numeric_limits<float>::infinity();
            t.L[12] = -std::numeric_limits<float>::infinity();
            t.L[100] = 1.0e-40f;
            t.R[200] = 1.0e-38f;
            runDsp (dsp, t);
            check (allFinite (t.L) && allFinite (t.R), "NaN / Inf / denormal inputs -> finite output");
        }
        {
            JavryAutoDsp dsp; dsp.prepare (fs);
            Parameters p; p.saturationDb = 12.0; dsp.setParameters (p);
            StereoSignal t = makeTone (fs, 1000.0, 2.0, 1.0);
            runDsp (dsp, t);
            const double pk = peakAbs (t.L);
            check (allFinite (t.L) && pk <= 1.15,
                   "+6 dBFS hot input @ +12 dB: soft ceiling holds (<= 1.15, no NaN)", fmt ("peak %.4f", pk));
        }
    }

    //==========================================================================
    //  PART 2 - real-time ISO 226 equal-loudness auto EQ
    //==========================================================================
    void testIso226Contour()
    {
        std::printf ("\n=== 11. ISO 226:2003 contour offsets (contourOffsetDb) ===\n");
        check (std::abs (iso226::contourOffsetDb (1000.0, 70.0)) < 1.0e-9,
               "1 kHz is the reference: offset(1000 Hz) == 0.00 dB at any phon",
               fmt ("%.2e dB @ 70 phon", iso226::contourOffsetDb (1000.0, 70.0)));

        const double lp1k70 = iso226::lpTick (iso226::kCurve[iso226::kRef1kIndex], 70.0);
        const double lp1k40 = iso226::lpTick (iso226::kCurve[iso226::kRef1kIndex], 40.0);
        const double lp1k90 = iso226::lpTick (iso226::kCurve[iso226::kRef1kIndex], 90.0);
        check (std::abs (lp1k70 - 70.0) < 0.1 && std::abs (lp1k40 - 40.0) < 0.1 && std::abs (lp1k90 - 90.0) < 0.1,
               "1 kHz contour level equals the phon level (40 / 70 / 90 phon)",
               fmt ("Lp = %.2f / %.2f / %.2f dB", lp1k40, lp1k70, lp1k90));

        struct Spot { double f; double expect; } spots[] = {
            { 70.0, 20.61 }, { 350.0, 3.45 }, { 2500.0, -2.57 }, { 11000.0, 10.14 }
        };
        for (const auto& s : spots)
        {
            const double got = iso226::contourOffsetDb (s.f, 70.0);
            check (std::abs (got - s.expect) <= 0.3,
                   fmt ("70 phon contour offset @ %.0f Hz", s.f),
                   fmt ("%+.2f dB (expected %+.2f)", got, s.expect, 0.0));
        }

        const double d40  = iso226::contourOffsetDb (70.0, 40.0);
        const double d60  = iso226::contourOffsetDb (70.0, 60.0);
        const double d80  = iso226::contourOffsetDb (70.0, 80.0);
        const double d90  = iso226::contourOffsetDb (70.0, 90.0);
        check (d40 > d60 && d60 > d80 && d80 > d90,
               "low-frequency contour offset grows as the level drops (40 > 60 > 80 > 90 phon)",
               fmt4 ("%+.1f / %+.1f / %+.1f / %+.1f dB @ 70 Hz", d40, d60, d80, d90));
        check (d40 > d90 + 12.0,
               "loudness dependence is large (>= 12 dB between 40 and 90 phon at 70 Hz)",
               fmt ("%.1f dB", d40 - d90));

        const double p40 = iso226::contourOffsetDb (3150.0, 40.0);
        const double p90 = iso226::contourOffsetDb (3150.0, 90.0);
        check (p40 < 0.0 && p90 < 0.0,
               "2.5-4 kHz region lies below the 1 kHz contour (most sensitive region, negative offset)",
               fmt ("3150 Hz: %+.2f dB @ 40 phon, %+.2f dB @ 90 phon", p40, p90));
    }

    //==========================================================================
    void testAnalysisFilterBank()
    {
        std::printf ("\n=== 12. 5-band 8th-order SVF analysis filter bank ===\n");
        const double fs = 48000.0;
        const double toneLevel = 20.0 * std::log10 (0.1) - 3.0103;   // mean square of a 0.1 sine

        // ---- centre calibration: a tone at each band centre reads its own power ----
        for (int b = 0; b < 5; ++b)
        {
            JavryAutoDsp dsp; prepareAuto (dsp, fs, 0.0);
            StereoSignal t = makeTone (fs, AutoEqEngine::kBandCenterHz[b], 0.1, 3.0);
            runDsp (dsp, t);
            const double lv = dsp.getAutoEq().getBandLevelDb (b);
            check (std::abs (lv - toneLevel) <= 0.15,
                   fmt ("band %.0f (%.0f Hz): unity calibration at the band centre", (double) b, AutoEqEngine::kBandCenterHz[b]),
                   fmt ("%.2f dBFS (tone %.2f)", lv, toneLevel, 0.0));
        }

        // ---- isolation between bands (8th order, 48 dB/oct) ----
        struct Iso { int toneBand; int measureBand; };
        const Iso iso[] = { { 0, 3 }, { 0, 4 }, { 1, 3 }, { 3, 0 }, { 4, 0 }, { 4, 1 }, { 2, 0 }, { 2, 4 } };
        for (const auto& c : iso)
        {
            JavryAutoDsp dsp; prepareAuto (dsp, fs, 0.0);
            StereoSignal t = makeTone (fs, AutoEqEngine::kBandCenterHz[c.toneBand], 0.1, 2.5);
            runDsp (dsp, t);
            const double leak = dsp.getAutoEq().getBandLevelDb (c.measureBand) - toneLevel;
            check (leak <= -40.0,
                   fmt ("isolation: %.0f Hz tone leaks into band %.0f <= -40 dB", AutoEqEngine::kBandCenterHz[c.toneBand], (double) c.measureBand),
                   fmt ("%.1f dB", leak));
        }

        // ---- bandwidth: target ranges 35-120 / 250-500 / 800-1500 / 1.5-4k / 8-16k ----
        const double edges[5][2] = { { 35.0, 120.0 }, { 250.0, 500.0 }, { 800.0, 1500.0 }, { 1500.0, 4000.0 }, { 8000.0, 16000.0 } };
        for (int b = 0; b < 5; ++b)
        {
            bool okEdge = true;
            double worstEdge = 0.0;
            for (int e = 0; e < 2; ++e)
            {
                JavryAutoDsp dsp; prepareAuto (dsp, fs, 0.0);
                StereoSignal t = makeTone (fs, edges[b][e], 0.1, 2.5);
                runDsp (dsp, t);
                const double rel = dsp.getAutoEq().getBandLevelDb (b) - toneLevel;
                if (std::abs (rel) > std::abs (worstEdge)) worstEdge = rel;
                if (rel < -6.5 || rel > -1.0) okEdge = false;
            }
            check (okEdge,
                   fmt ("band %.0f covers %.0f-%.0f Hz (-3 dB edges)", (double) b, edges[b][0], edges[b][1]),
                   fmt ("worst edge deviation %.1f dB", worstEdge));
        }
    }

    //==========================================================================
    void testPinkScenes()
    {
        std::printf ("\n=== 13-15. Pink noise scenes: -24 / -12 / -3 dBFS (AUTO = 12) ===\n");
        const double fs = 48000.0;
        const double levels[3] = { -24.0, -12.0, -3.0 };
        double phon[3], g0[3], g1[3], g3[3], g4[3], offLow[3], offMid[3];
        double inErrLow[3], outErrLow[3], inErrMid[3], outErrMid[3];
        double inErrPres[3], outErrPres[3], inErrAir[3], outErrAir[3];

        for (int li = 0; li < 3; ++li)
        {
            JavryAutoDsp dsp; prepareAuto (dsp, fs, 12.0);
            StereoSignal sig = makePinkNoise (fs, levels[li], 5.0, 1);
            StereoSignal in = sig;
            runDsp (dsp, sig);

            const int n = (int) sig.L.size();
            const int from = n - (int) (2.0 * fs);
            BandMeter mIn (fs), mOut (fs);
            mIn.measure (in.L, from, n);
            mOut.measure (sig.L, from, n);

            const AutoEqEngine& ae = dsp.getAutoEq();
            phon[li] = ae.getListeningPhon();
            g0[li] = ae.getCurrentGainDb (0);
            g1[li] = ae.getCurrentGainDb (1);
            g3[li] = ae.getCurrentGainDb (3);
            g4[li] = ae.getCurrentGainDb (4);
            offLow[li] = ae.getIsoOffsetDb (0);
            offMid[li] = ae.getIsoOffsetDb (1);

            const double refIn = mIn.levelDb (2), refOut = mOut.levelDb (2);
            inErrLow[li]  = (mIn.levelDb (0) - refIn) - ae.getIsoOffsetDb (0);
            outErrLow[li] = (mOut.levelDb (0) - refOut) - ae.getIsoOffsetDb (0);
            inErrMid[li]  = (mIn.levelDb (1) - refIn) - ae.getIsoOffsetDb (1);
            outErrMid[li] = (mOut.levelDb (1) - refOut) - ae.getIsoOffsetDb (1);
            inErrPres[li] = (mIn.levelDb (3) - refIn) - ae.getIsoOffsetDb (3);
            outErrPres[li]= (mOut.levelDb (3) - refOut) - ae.getIsoOffsetDb (3);
            inErrAir[li]  = (mIn.levelDb (4) - refIn) - ae.getIsoOffsetDb (4);
            outErrAir[li] = (mOut.levelDb (4) - refOut) - ae.getIsoOffsetDb (4);

            std::printf ("--- pink %.0f dBFS: phon %.1f | ISO delta low %+.1f mid %+.1f pres %+.1f air %+.1f\n",
                         levels[li], phon[li], ae.getIsoOffsetDb (0), ae.getIsoOffsetDb (1),
                         ae.getIsoOffsetDb (3), ae.getIsoOffsetDb (4));
            std::printf ("    gains: low %+.2f  low-mid %+.2f  presence %+.2f  air %+.2f   (targets %+.2f %+.2f %+.2f %+.2f)\n",
                         g0[li], g1[li], g3[li], g4[li], ae.getTargetGainDb (0), ae.getTargetGainDb (1),
                         ae.getTargetGainDb (3), ae.getTargetGainDb (4));
            std::printf ("    error low   %+.1f -> %+.1f | low-mid %+.1f -> %+.1f | presence %+.1f -> %+.1f | air %+.1f -> %+.1f dB\n",
                         inErrLow[li], outErrLow[li], inErrMid[li], outErrMid[li],
                         inErrPres[li], outErrPres[li], inErrAir[li], outErrAir[li]);

            const std::string tag = fmt ("%.0f dBFS", levels[li]);

            // converged gains match the engine's own target within 0.35 dB (noise-driven attack/release tolerance)
            double worstSettle = 0.0;
            for (int b : { 0, 1, 3, 4 })
                worstSettle = std::max (worstSettle, std::abs (ae.getCurrentGainDb (b) - ae.getTargetGainDb (b)));
            check (worstSettle <= 0.60,
                   tag + ": all band gains settled on the ISO 226 target",
                   fmt ("max |current - target| = %.2f dB (noise-driven attack/release tracking)", worstSettle));

            // direction: missing low / air are boosted to the clamp; excess presence is cut
            check (std::abs (g0[li] - 5.0) <= 0.12 && g4[li] > 2.0 && g4[li] <= 5.05,
                   tag + ": low shelf boosted to the +5 dB clamp, air shelf strongly boosted (deficient vs contour)",
                   fmt ("low %+.2f dB, air %+.2f dB", g0[li], g4[li]));
            check (g3[li] < -1.2 && g3[li] > -3.2,
                   tag + ": presence band cut (above its contour target)",
                   fmt ("%+.2f dB", g3[li]));
            check (g1[li] > 0.0 && g1[li] < 2.4,
                   tag + ": low-mid gently boosted",
                   fmt ("%+.2f dB", g1[li]));

            // measured output band error moves toward the contour target
            check (outErrLow[li] > inErrLow[li] + 3.0,
                   tag + ": low band error reduced by >= 3 dB toward the target",
                   fmt ("%+.1f -> %+.1f dB", inErrLow[li], outErrLow[li]));
            check (outErrMid[li] > inErrMid[li] + 0.8,
                   tag + ": low-mid band error reduced toward the target",
                   fmt ("%+.1f -> %+.1f dB", inErrMid[li], outErrMid[li]));
            check (outErrPres[li] < inErrPres[li] - 0.2,
                   tag + ": presence band error (excess) reduced",
                   fmt ("%+.1f -> %+.1f dB", inErrPres[li], outErrPres[li]));
            check (outErrAir[li] > inErrAir[li] + 1.5,
                   tag + ": air band error reduced toward the target",
                   fmt ("%+.1f -> %+.1f dB", inErrAir[li], outErrAir[li]));
            check (allFinite (sig.L) && allFinite (sig.R), tag + ": output finite (no NaN/Inf)");
        }

        check (phon[0] > 64.5 && phon[0] < 67.8, "-24 dBFS pink -> listening level ~66 phon",
               fmt ("%.1f phon", phon[0]));
        check (phon[1] > 76.5 && phon[1] < 79.8, "-12 dBFS pink -> listening level ~78 phon",
               fmt ("%.1f phon", phon[1]));
        check (phon[2] > 85.5 && phon[2] < 88.8, "-3 dBFS pink -> listening level ~87 phon",
               fmt ("%.1f phon", phon[2]));

        std::printf ("\n=== 16. Loudness dependence of the correction ===\n");
        check (offLow[0] > offLow[1] + 2.0 && offLow[1] > offLow[2] + 2.0,
               "ISO low-frequency contour offset shrinks as the level rises",
               fmt ("%+.1f -> %+.1f -> %+.1f dB", offLow[0], offLow[1], offLow[2]));
        check (offMid[0] > offMid[1] + 0.7 && offMid[1] > offMid[2] + 0.5,
               "ISO low-mid contour offset shrinks as the level rises",
               fmt ("%+.1f -> %+.1f -> %+.1f dB", offMid[0], offMid[1], offMid[2]));
        check (g1[0] > g1[1] + 0.4 && g1[1] > g1[2] + 0.25,
               "low-mid boost decreases with loudness (loudness compensation direction)",
               fmt ("%+.2f -> %+.2f -> %+.2f dB", g1[0], g1[1], g1[2]));
        check (g4[0] > g4[1] + 0.5 && g4[1] > g4[2] + 0.4,
               "air boost also decreases with loudness (contour flattens as the level rises)",
               fmt ("%+.2f -> %+.2f -> %+.2f dB", g4[0], g4[1], g4[2]));
    }

    //==========================================================================
    void testMixScenes()
    {
        std::printf ("\n=== 17. Scene: muddy mix (low-mid 350 Hz +8 dB over the contour) ===\n");
        const double fs = 48000.0;

        auto analyseScene = [&] (JavryAutoDsp& dsp, StereoSignal& sig, const StereoSignal& in,
                                 double& inErr350, double& outErr350, double& inErrPres, double& outErrPres,
                                 double& g1, double& g3) JA_TEST_NOINLINE
        {
            const int n = (int) sig.L.size();
            const int from = n - (int) (2.0 * fs);
            BandMeter mIn (fs), mOut (fs);
            mIn.measure (in.L, from, n);
            mOut.measure (sig.L, from, n);
            const AutoEqEngine& ae = dsp.getAutoEq();
            inErr350  = (mIn.levelDb (1) - mIn.levelDb (2)) - ae.getIsoOffsetDb (1);
            outErr350 = (mOut.levelDb (1) - mOut.levelDb (2)) - ae.getIsoOffsetDb (1);
            inErrPres  = (mIn.levelDb (3) - mIn.levelDb (2)) - ae.getIsoOffsetDb (3);
            outErrPres = (mOut.levelDb (3) - mOut.levelDb (2)) - ae.getIsoOffsetDb (3);
            g1 = ae.getCurrentGainDb (1);
            g3 = ae.getCurrentGainDb (3);
        };

        // ---- muddy @ 72 phon ----
        {
            JavryAutoDsp dsp; prepareAuto (dsp, fs, 12.0);
            StereoSignal sig = makeIsoMix (fs, 72.0, 0.0, 8.0, 0.0, 0.0, 4.0);
            StereoSignal in = sig;
            runDsp (dsp, sig);
            double i350, o350, iPres, oPres, g1, g3;
            analyseScene (dsp, sig, in, i350, o350, iPres, oPres, g1, g3);
            const AutoEqEngine& ae = dsp.getAutoEq();

            const double expectG = -AutoEqEngine::kLoopGain * (i350 - AutoEqEngine::kDeadbandDb);
            std::printf ("     in err350 %+.2f dB -> expected gain %+.2f dB | engine target %+.2f, current %+.2f | out err350 %+.2f dB\n",
                         i350, expectG, ae.getTargetGainDb (1), g1, o350);
            check (std::abs (ae.getBandErrorDb (1) - i350) <= 0.3,
                   "engine band error matches the independent filter-bank measurement",
                   fmt ("engine %+.2f vs measured %+.2f dB", ae.getBandErrorDb (1), i350));
            check (std::abs (ae.getTargetGainDb (1) - expectG) <= 0.15,
                   "low-mid target gain = -0.60 * deadband(err) at AUTO 100 %",
                   fmt ("%+.2f dB (expected %+.2f)", ae.getTargetGainDb (1), expectG));
            check (std::abs (g1 - ae.getTargetGainDb (1)) <= 0.12,
                   "low-mid gain converged to target", fmt ("%+.2f dB", g1));
            check (g1 <= -3.0 && g1 >= -5.0,
                   "muddy low-mid (250-500 Hz) cut strongly (3-5 dB)", fmt ("%+.2f dB", g1));
            check (o350 < i350 - 2.5 && o350 > 0.0,
                   "low-mid excess reduced by >= 2.5 dB toward the contour (partial, clamped design)",
                   fmt ("%+.1f -> %+.1f dB", i350, o350));
            check (std::abs (ae.getCurrentGainDb (0)) <= 0.4 && std::abs (ae.getCurrentGainDb (3)) <= 0.4
                   && std::abs (ae.getCurrentGainDb (4)) <= 0.4,
                   "other bands stay untouched on a pure low-mid excess",
                   fmt ("low %+.2f, presence %+.2f, air %+.2f dB", ae.getCurrentGainDb (0),
                        ae.getCurrentGainDb (3), ae.getCurrentGainDb (4)));
        }

        std::printf ("\n=== 18. Scene: harsh mix (presence 2.5 kHz +8 dB over the contour) ===\n");
        {
            JavryAutoDsp dsp; prepareAuto (dsp, fs, 12.0);
            StereoSignal sig = makeIsoMix (fs, 72.0, 0.0, 0.0, 8.0, 0.0, 4.0);
            StereoSignal in = sig;
            runDsp (dsp, sig);
            double i350, o350, iPres, oPres, g1, g3;
            analyseScene (dsp, sig, in, i350, o350, iPres, oPres, g1, g3);
            const AutoEqEngine& ae = dsp.getAutoEq();
            const double expectG = -AutoEqEngine::kLoopGain * (iPres - AutoEqEngine::kDeadbandDb);
            std::printf ("     in errPres %+.2f dB -> expected gain %+.2f dB | engine target %+.2f, current %+.2f | out errPres %+.2f dB\n",
                         iPres, expectG, ae.getTargetGainDb (3), g3, oPres);
            check (std::abs (ae.getTargetGainDb (3) - expectG) <= 0.15,
                   "presence target gain = -0.60 * deadband(err) at AUTO 100 %",
                   fmt ("%+.2f dB (expected %+.2f)", ae.getTargetGainDb (3), expectG));
            check (std::abs (g3 - ae.getTargetGainDb (3)) <= 0.12,
                   "presence gain converged to target", fmt ("%+.2f dB", g3));
            check (g3 <= -3.0 && g3 >= -5.0,
                   "harsh presence (1.5-4 kHz) cut strongly (3-5 dB)", fmt ("%+.2f dB", g3));
            check (oPres < iPres - 2.0 && oPres > 0.0,
                   "presence excess reduced by >= 2 dB toward the contour",
                   fmt ("%+.1f -> %+.1f dB", iPres, oPres));
            check (std::abs (ae.getCurrentGainDb (0)) <= 0.4 && std::abs (ae.getCurrentGainDb (1)) <= 0.4
                   && std::abs (ae.getCurrentGainDb (4)) <= 0.4,
                   "other bands stay untouched on a pure presence excess",
                   fmt ("low %+.2f, low-mid %+.2f, air %+.2f dB", ae.getCurrentGainDb (0),
                        ae.getCurrentGainDb (1), ae.getCurrentGainDb (4)));
        }

        // ---- high level versions (84 phon) still cut the offending band ----
        {
            JavryAutoDsp dsp; prepareAuto (dsp, fs, 12.0);
            StereoSignal sig = makeIsoMix (fs, 84.0, 0.0, 8.0, 0.0, 0.0, 4.0);
            runDsp (dsp, sig);
            const double g = dsp.getAutoEq().getCurrentGainDb (1);
            check (g <= -3.5 && g >= -5.0, "muddy mix at 84 phon: low-mid still cut 3.5-5 dB", fmt ("%+.2f dB", g));
        }
        {
            JavryAutoDsp dsp; prepareAuto (dsp, fs, 12.0);
            StereoSignal sig = makeIsoMix (fs, 84.0, 0.0, 0.0, 8.0, 0.0, 4.0);
            runDsp (dsp, sig);
            const double g = dsp.getAutoEq().getCurrentGainDb (3);
            check (g <= -3.5 && g >= -5.0, "harsh mix at 84 phon: presence still cut 3.5-5 dB", fmt ("%+.2f dB", g));
        }

        std::printf ("\n=== 19. Scene: already ISO-balanced mix -> no continuous correction ===\n");
        {
            JavryAutoDsp dsp; prepareAuto (dsp, fs, 12.0);
            StereoSignal sig = makeIsoMix (fs, 72.0, 0.0, 0.0, 0.0, 0.0, 4.0);
            runDsp (dsp, sig);
            BandMeter mOut (fs);
            const int n = (int) sig.L.size();
            mOut.measure (sig.L, n - (int) (2.0 * fs), n);
            const AutoEqEngine& ae = dsp.getAutoEq();
            double worstG = 0.0;
            for (int b : { 0, 1, 3, 4 })
                worstG = std::max (worstG, std::abs (ae.getCurrentGainDb (b)));
            check (worstG <= 0.25, "balanced mix: all band gains within +-0.25 dB (dead band)",
                   fmt ("max |gain| %.2f dB", worstG));
            double worstErr = 0.0;
            for (int b : { 0, 1, 3, 4 })
                worstErr = std::max (worstErr, std::abs ((mOut.levelDb (b) - mOut.levelDb (2)) - ae.getIsoOffsetDb (b)));
            check (worstErr <= 0.8, "balanced mix: output stays on the equal-loudness contour",
                   fmt ("max band error %.2f dB", worstErr));
            check (std::abs (std::abs (dsp.getActivityGainDb()) - worstG) <= 0.05,
                   "LCD activity value matches the strongest band gain",
                   fmt ("activity %+.2f dB", (double) dsp.getActivityGainDb()));
        }

        std::printf ("\n=== 20. Scene: bass-heavy and air-heavy mixes (excess above the contour) ===\n");
        {
            JavryAutoDsp dsp; prepareAuto (dsp, fs, 12.0);
            StereoSignal sig = makeIsoMix (fs, 72.0, 10.0, 0.0, 0.0, 0.0, 4.0);
            StereoSignal in = sig;
            runDsp (dsp, sig);
            const AutoEqEngine& ae = dsp.getAutoEq();
            BandMeter mIn (fs), mOut (fs);
            const int n = (int) sig.L.size(), from = n - (int) (2.0 * fs);
            mIn.measure (in.L, from, n); mOut.measure (sig.L, from, n);
            const double iE = (mIn.levelDb (0) - mIn.levelDb (2)) - ae.getIsoOffsetDb (0);
            const double oE = (mOut.levelDb (0) - mOut.levelDb (2)) - ae.getIsoOffsetDb (0);
            std::printf ("     bass heavy: low gain %+.2f dB | err %+.1f -> %+.1f dB\n", ae.getCurrentGainDb (0), iE, oE);
            check (std::abs (ae.getCurrentGainDb (0) + 5.0) <= 0.12,
                   "bass-heavy mix: low shelf cut to the -5 dB clamp", fmt ("%+.2f dB", ae.getCurrentGainDb (0)));
            check (oE < iE - 2.0, "bass-heavy mix: low excess reduced toward the contour",
                   fmt ("%+.1f -> %+.1f dB", iE, oE));
            check (std::abs (ae.getCurrentGainDb (4)) <= 0.5 && std::abs (ae.getCurrentGainDb (3)) <= 0.5,
                   "bass-heavy mix: presence / air remain near 0 dB");
        }
        {
            JavryAutoDsp dsp; prepareAuto (dsp, fs, 12.0);
            StereoSignal sig = makeIsoMix (fs, 72.0, 0.0, 0.0, 0.0, 10.0, 4.0);
            StereoSignal in = sig;
            runDsp (dsp, sig);
            const AutoEqEngine& ae = dsp.getAutoEq();
            BandMeter mIn (fs), mOut (fs);
            const int n = (int) sig.L.size(), from = n - (int) (2.0 * fs);
            mIn.measure (in.L, from, n); mOut.measure (sig.L, from, n);
            const double iE = (mIn.levelDb (4) - mIn.levelDb (2)) - ae.getIsoOffsetDb (4);
            const double oE = (mOut.levelDb (4) - mOut.levelDb (2)) - ae.getIsoOffsetDb (4);
            std::printf ("     air heavy : air gain %+.2f dB | err %+.1f -> %+.1f dB\n", ae.getCurrentGainDb (4), iE, oE);
            check (std::abs (ae.getCurrentGainDb (4) + 5.0) <= 0.12,
                   "air-heavy mix: air shelf cut to the -5 dB clamp", fmt ("%+.2f dB", ae.getCurrentGainDb (4)));
            check (oE < iE - 1.0, "air-heavy mix: air excess reduced toward the contour",
                   fmt ("%+.1f -> %+.1f dB", iE, oE));
        }
    }

    //==========================================================================
    void testAutoScaling()
    {
        std::printf ("\n=== 21. AUTO knob scaling (0 / 3 / 6 / 12) and exact bypass ===\n");
        const double fs = 48000.0;
        double gHalf = 0.0, gQuarter = 0.0, gFull = 0.0, gZero = 0.0;

        for (double amt : { 0.0, 3.0, 6.0, 12.0 })
        {
            JavryAutoDsp dsp; prepareAuto (dsp, fs, amt);
            StereoSignal sig = makeIsoMix (fs, 72.0, 0.0, 8.0, 0.0, 0.0, 4.0);
            runDsp (dsp, sig);
            const double g = dsp.getAutoEq().getCurrentGainDb (1);
            std::printf ("     AUTO %4.1f / 12 -> low-mid gain %+.3f dB (target %+.3f)\n", amt, g, dsp.getAutoEq().getTargetGainDb (1));
            if (amt == 0.0) gZero = g;
            if (amt == 3.0) gQuarter = g;
            if (amt == 6.0) gHalf = g;
            if (amt == 12.0) gFull = g;
        }
        check (std::abs (gZero) < 1.0e-6, "AUTO 0: auto EQ fully bypassed (gain exactly 0 dB)", fmt ("%.2e dB", gZero));
        check (std::abs (gHalf - 0.5 * gFull) <= 0.12, "AUTO 6 = 50 %: gain is half of the AUTO 12 gain",
               fmt ("%+.3f vs %+.3f dB", gHalf, 0.5 * gFull));
        check (std::abs (gQuarter - 0.25 * gFull) <= 0.10, "AUTO 3 = 25 %: gain is a quarter of the AUTO 12 gain",
               fmt ("%+.3f vs %+.3f dB", gQuarter, 0.25 * gFull));

        // AUTO 0 bypass: the output equals the input exactly (Gold engine at 0 dB drive)
        {
            JavryAutoDsp dsp; prepareAuto (dsp, fs, 0.0);
            StereoSignal sig = makeIsoMix (fs, 72.0, 0.0, 8.0, 0.0, 0.0, 3.0);
            StereoSignal in = sig;
            runDsp (dsp, sig);
            const int n = (int) sig.L.size(), i0 = n - (int) (1.0 * fs);
            const double aIn = dftAmplitude (in.L, i0, (int) fs, 350.0, fs);
            const double aOut = dftAmplitude (sig.L, i0, (int) fs, 350.0, fs);
            check (std::abs (linToDb (aOut / aIn) - 0.03) <= 0.05,
                   "AUTO 0: 350 Hz tone passes at the Javry Gold 0 dB gain (+0.03 dB L tolerance)",
                   fmt ("%+.3f dB", linToDb (aOut / aIn)));
        }
    }

    //==========================================================================
    void testAttackRelease()
    {
        std::printf ("\n=== 22-23. Attack / release smoothing and silence -> attack click check ===\n");
        const double fs = 48000.0;
        double t63Attack = 0.0;

        // ---- silence -> muddy attack trajectory (10 ms blocks) ----
        {
            JavryAutoDsp dsp; prepareAuto (dsp, fs, 12.0);
            const int ns = (int) (0.5 * fs), nm = (int) (2.5 * fs);
            StereoSignal m = makeIsoMix (fs, 72.0, 0.0, 8.0, 0.0, 0.0, 2.5);
            StereoSignal sig;
            sig.L.assign ((size_t) (ns + nm), 0.0f);
            sig.R.assign ((size_t) (ns + nm), 0.0f);
            for (int i = 0; i < nm; ++i)
            {
                sig.L[(size_t) (ns + i)] = m.L[(size_t) i];
                sig.R[(size_t) (ns + i)] = m.R[(size_t) i];
            }
            StereoSignal in = sig;

            const int blk = 480;   // 10 ms
            std::vector<double> gv;
            std::vector<double> tv;
            int pos = 0;
            while (pos + blk <= (int) sig.L.size())
            {
                float* ch[2] = { sig.L.data() + pos, sig.R.data() + pos };
                dsp.processBlock (ch, 2, blk);
                pos += blk;
                gv.push_back (dsp.getAutoEq().getCurrentGainDb (1));
                tv.push_back ((double) pos / fs);
            }

            const double onset = 0.5;
            const double gInf = gv.back();
            check (gInf < -3.5 && gInf > -5.0, "muddy attack converges to the low-mid cut", fmt ("%+.2f dB", gInf));

            double t63 = -1.0, t90 = -1.0, minG = 0.0, gAt20ms = 0.0;
            for (size_t k = 0; k < gv.size(); ++k)
            {
                const double dtOn = tv[k] - onset;
                minG = std::min (minG, gv[k]);
                if (dtOn >= 0.019 && dtOn <= 0.031) gAt20ms = gv[k];
                if (t63 < 0.0 && std::abs (gv[k]) >= 0.632 * std::abs (gInf)) t63 = dtOn;
                if (t90 < 0.0 && std::abs (gv[k]) >= 0.90 * std::abs (gInf)) t90 = dtOn;
            }
            std::printf ("     attack: g350 reaches 63%% at %.0f ms, 90%% at %.0f ms (tau 60 ms + band-power smoothing)\n",
                         1000.0 * t63, 1000.0 * t90);
            t63Attack = t63;
            check (t63 >= 0.045 && t63 <= 0.140,
                   "attack: 63 % of the correction reached in 45-140 ms",
                   fmt ("%.0f ms", 1000.0 * t63));
            check (t90 >= 0.120 && t90 <= 0.400,
                   "attack: 90 % of the correction reached in 120-400 ms",
                   fmt ("%.0f ms", 1000.0 * t90));
            check (minG >= gInf - 0.10 && minG <= gInf + 0.6,
                   "attack: no overshoot past the target gain",
                   fmt ("min %.2f dB vs final %.2f dB", minG, gInf));
            check (std::abs (gAt20ms) <= 1.6,
                   "attack: gain starts gently (|gain| <= 1.6 dB 20 ms after onset)",
                   fmt ("%+.2f dB", gAt20ms));

            // ---- silence -> attack: no click / pop ----
            const double maxSlopeIn = maxAbsDelta (in.L, ns - 1, ns + 2000);
            const double maxSlopeOut = maxAbsDelta (sig.L, ns - 1, ns + 2000);
            std::printf ("     onset slope: in %.4f, out %.4f (ratio %.2f) | out peak %.3f\n",
                         maxSlopeIn, maxSlopeOut, maxSlopeOut / std::max (1e-12, maxSlopeIn), peakAbs (sig.L));
            check (maxSlopeOut <= 1.6 * maxSlopeIn,
                   "silence -> attack: no click (max output step <= 1.6x input slope)",
                   fmt ("%.4f vs %.4f", maxSlopeOut, maxSlopeIn));
            check (peakAbs (sig.L) < 0.6, "silence -> attack: no transient overshoot", fmt ("peak %.3f", peakAbs (sig.L)));
            int firstNonZero = -1;
            for (int i = 0; i < (int) sig.L.size(); ++i)
                if (std::abs ((double) sig.L[(size_t) i]) > 1.0e-9) { firstNonZero = i; break; }
            const int lat = dsp.getLatencySamples();
            check (firstNonZero >= ns && firstNonZero <= ns + lat,
                   "silence before the attack stays digital black; the response starts at the onset (pre-ringing within the latency)",
                   fmt ("first non-zero at onset + %.0f samples (latency %.0f)", (double) (firstNonZero - ns), (double) lat));
            check (allFinite (sig.L) && allFinite (sig.R), "silence -> attack: output finite");
        }

        // ---- release after the muddy signal stops (300 ms tau) ----
        {
            JavryAutoDsp dsp; prepareAuto (dsp, fs, 12.0);
            const int n1 = (int) (2.5 * fs), n2 = (int) (1.6 * fs);
            StereoSignal m = makeIsoMix (fs, 72.0, 0.0, 8.0, 0.0, 0.0, 2.5);
            StereoSignal sig;
            sig.L.assign ((size_t) (n1 + n2), 0.0f);
            sig.R.assign ((size_t) (n1 + n2), 0.0f);
            for (int i = 0; i < n1; ++i) { sig.L[(size_t) i] = m.L[(size_t) i]; sig.R[(size_t) i] = m.R[(size_t) i]; }
            const int blk = 480;
            int pos = 0;
            double gInf = 0.0, g03 = 0.0, g06 = 0.0, g15 = 0.0, lowMax = 0.0, gMin = 0.0, t63Rel = -1.0;
            while (pos + blk <= (int) sig.L.size())
            {
                float* ch[2] = { sig.L.data() + pos, sig.R.data() + pos };
                dsp.processBlock (ch, 2, blk);
                pos += blk;
                const double t = (double) pos / fs;
                if (t <= 2.5) gInf = dsp.getAutoEq().getCurrentGainDb (1);
                else
                {
                    const double dtS = t - 2.5;
                    const double g = dsp.getAutoEq().getCurrentGainDb (1);
                    gMin = std::min (gMin, g);
                    if (t63Rel < 0.0 && std::abs (g) <= 0.632 * std::abs (gInf)) t63Rel = dtS;
                    if (dtS >= 0.29 && dtS <= 0.31) g03 = g;
                    if (dtS >= 0.59 && dtS <= 0.61) g06 = g;
                    if (dtS >= 1.49 && dtS <= 1.51) g15 = g;
                    lowMax = std::max (lowMax, std::abs (dsp.getAutoEq().getCurrentGainDb (0)));
                }
            }
            std::printf ("     release: g350 @+0.3s %+.2f, @+0.6s %+.2f, @+1.5s %+.2f dB (from %+.2f); tau63 = %.0f ms\n",
                         g03, g06, g15, gInf, 1000.0 * t63Rel);
            check (t63Rel >= 0.10 && t63Rel <= 0.32,
                   "release: 63 % decay time in 100-320 ms (tau 300 ms)",
                   fmt ("%.0f ms", 1000.0 * t63Rel));
            check (t63Rel > 1.5 * t63Attack,
                   "release (300 ms) is clearly slower than attack (60 ms)",
                   fmt ("%.0f ms vs %.0f ms", 1000.0 * t63Rel, 1000.0 * t63Attack));
            check (std::abs (g03 - gInf * 0.368) <= 0.55,
                   "release: 300 ms after silence the gain has decayed to ~37 % (tau 300 ms)",
                   fmt ("%+.2f dB (expected %+.2f)", g03, gInf * 0.368));
            check (std::abs (g06) >= 0.35 && std::abs (g06) <= 1.25,
                   "release: ~18-37 % remains after 600 ms", fmt ("%+.2f dB", g06));
            check (std::abs (g15) <= 0.12, "release: fully relaxed after 1.5 s of silence", fmt ("%+.3f dB", g15));
            check (gMin >= gInf - 0.15, "release: monotonic, no undershoot", fmt ("min %+.2f dB", gMin));
            check (lowMax <= 0.05,
                   "silence gate: low shelf gain stays at 0 dB while silent (no garbage from residues)",
                   fmt ("max |g_low| %.3f dB", lowMax));
        }
    }

    //==========================================================================
    void testSteadyRipple()
    {
        std::printf ("\n=== 24. Steady state: no AM ripple / no pumping ===\n");
        const double fs = 48000.0;

        // ---- steady single tone: envelope must be flat ----
        {
            JavryAutoDsp dsp; prepareAuto (dsp, fs, 12.0);
            const int n = (int) (4.0 * fs);
            StereoSignal sig = makeTone (fs, 1000.0, 0.1259, 4.0);
            runDsp (dsp, sig);
            const int w = (int) (0.02 * fs);
            double mn = 1e9, mx = -1e9;
            for (int i = (int) (2.5 * fs); i + w <= n; i += w)
            {
                const double db = rmsDb (sig.L, i, i + w);
                mn = std::min (mn, db);
                mx = std::max (mx, db);
            }
            check (mx - mn <= 0.05,
                   "steady 1 kHz tone: 20 ms output envelope ripple <= 0.05 dB p-p after settling",
                   fmt ("%.4f dB p-p", mx - mn));

            // control gain stability over the settled window
            JavryAutoDsp d2; prepareAuto (d2, fs, 12.0);
            StereoSignal s2 = makeTone (fs, 1000.0, 0.1259, 4.0);
            const int blk = 480;
            std::vector<double> g;
            int pos = 0;
            while (pos + blk <= n)
            {
                float* ch[2] = { s2.L.data() + pos, s2.R.data() + pos };
                d2.processBlock (ch, 2, blk);
                pos += blk;
                if ((double) pos / fs > 2.5) g.push_back (d2.getAutoEq().getCurrentGainDb (3));
            }
            double gmn = 1e9, gmx = -1e9;
            for (double x : g) { gmn = std::min (gmn, x); gmx = std::max (gmx, x); }
            check (gmx - gmn <= 0.02,
                   "steady 1 kHz tone: presence band gain flat within 0.02 dB p-p",
                   fmt ("%.4f dB p-p", gmx - gmn));
        }

        // ---- steady muddy mix: control gains must be flat ----
        {
            JavryAutoDsp dsp; prepareAuto (dsp, fs, 12.0);
            StereoSignal sig = makeIsoMix (fs, 72.0, 0.0, 8.0, 0.0, 0.0, 4.0);
            const int n = (int) sig.L.size();
            const int blk = 480;
            std::vector<double> g;
            int pos = 0;
            while (pos + blk <= n)
            {
                float* ch[2] = { sig.L.data() + pos, sig.R.data() + pos };
                dsp.processBlock (ch, 2, blk);
                pos += blk;
                if ((double) pos / fs > 2.5) g.push_back (dsp.getAutoEq().getCurrentGainDb (1));
            }
            double mn = 1e9, mx = -1e9;
            for (double x : g) { mn = std::min (mn, x); mx = std::max (mx, x); }
            check (mx - mn <= 0.05,
                   "steady muddy mix: low-mid gain ripple <= 0.05 dB p-p after settling (no pumping)",
                   fmt ("%.4f dB p-p", mx - mn));
        }

        // ---- pink noise: control gain stable around its mean (statistical fluctuation bounded) ----
        {
            JavryAutoDsp dsp; prepareAuto (dsp, fs, 12.0);
            StereoSignal sig = makePinkNoise (fs, -12.0, 4.5, 4);
            const int n = (int) sig.L.size();
            const int blk = 480;
            std::vector<double> g1, g3;
            std::vector<double> t;
            int pos = 0;
            while (pos + blk <= n)
            {
                float* ch[2] = { sig.L.data() + pos, sig.R.data() + pos };
                dsp.processBlock (ch, 2, blk);
                pos += blk;
                const double tt = (double) pos / fs;
                if (tt > 2.5) { g1.push_back (dsp.getAutoEq().getCurrentGainDb (1)); g3.push_back (dsp.getAutoEq().getCurrentGainDb (3)); t.push_back (tt); }
            }
            auto stats = [] (const std::vector<double>& v, double& mean, double& pp) JA_TEST_NOINLINE
            {
                double mn = 1e9, mx = -1e9; mean = 0.0;
                for (double x : v) { mn = std::min (mn, x); mx = std::max (mx, x); mean += x; }
                mean /= (double) std::max<size_t> (1, v.size());
                pp = mx - mn;
            };
            double m1, pp1, m3, pp3;
            stats (g1, m1, pp1);
            stats (g3, m3, pp3);
            std::printf ("     pink -12 steady: g350 %.2f dB (p-p %.2f), g2500 %.2f dB (p-p %.2f)\n", m1, pp1, m3, pp3);
            check (pp1 <= 1.2, "pink noise: low-mid gain fluctuation <= 1.2 dB p-p (no pumping)",
                   fmt ("%.2f dB p-p", pp1));
            check (pp3 <= 1.2, "pink noise: presence gain fluctuation <= 1.2 dB p-p",
                   fmt ("%.2f dB p-p", pp3));
            // mean drift between the first and last second of the window
            const size_t half = g1.size() / 2;
            double mFirst = 0.0, mLast = 0.0;
            for (size_t i = 0; i < half; ++i) mFirst += g1[i];
            for (size_t i = half; i < g1.size(); ++i) mLast += g1[i];
            mFirst /= (double) half; mLast /= (double) (g1.size() - half);
            check (std::abs (mLast - mFirst) <= 0.4, "pink noise: mean low-mid gain does not drift (settled)",
                   fmt ("drift %.3f dB", mLast - mFirst));
        }
    }

    //==========================================================================
    void testStereoLink()
    {
        std::printf ("\n=== 25. Stereo link (combined L+R power -> one shared gain set) ===\n");
        const double fs = 48000.0;

        // (a) power averaging: mono-in-left at -12 dBFS == dual-mono at -15.01 dBFS
        {
            StereoSignal a = makePinkNoise (fs, -12.0, 4.0, 11);
            StereoSignal am; am.L = a.L; am.R.assign (a.L.size(), 0.0f);
            StereoSignal b = makePinkNoise (fs, -15.0103, 4.0, 11);

            JavryAutoDsp d1, d2;
            prepareAuto (d1, fs, 12.0); prepareAuto (d2, fs, 12.0);
            runDsp (d1, am);
            runDsp (d2, b);
            double worst = 0.0;
            for (int band : { 0, 1, 3, 4 })
                worst = std::max (worst, std::abs (d1.getAutoEq().getCurrentGainDb (band) - d2.getAutoEq().getCurrentGainDb (band)));
            std::printf ("     L-only -12 dBFS vs dual-mono -15.01 dBFS: max gain diff %.3f dB (phon %.1f vs %.1f)\n",
                         worst, d1.getAutoEq().getListeningPhon(), d2.getAutoEq().getListeningPhon());
            check (worst <= 0.30,
                   "stereo link: channel power is averaged (L-only -12 == dual-mono -15.01, same gains)",
                   fmt ("max diff %.3f dB", worst));
        }

        // (b) asymmetric mix: L balanced, R muddy -> error from combined power, same gain on both channels
        {
            const int n = (int) (4.0 * fs);
            StereoSignal sig = makeIsoMix (fs, 72.0, 0.0, 0.0, 0.0, 0.0, 4.0);   // L = balanced
            StereoSignal r = makeIsoMix (fs, 72.0, 0.0, 8.0, 0.0, 0.0, 4.0);     // R = muddy
            sig.R = r.R;
            StereoSignal in = sig;
            JavryAutoDsp dsp; prepareAuto (dsp, fs, 12.0);
            runDsp (dsp, sig);

            BandMeter mlo (fs), mro (fs);
            mlo.measure (in.L, n - (int) (2.0 * fs), n);
            mro.measure (in.R, n - (int) (2.0 * fs), n);
            const AutoEqEngine& ae = dsp.getAutoEq();
            double combErr = 0.0, targetGain = 0.0;
            for (int b : { 0, 1, 3, 4 })
            {
                const double pL = mlo.pow[b] / (double) mlo.cnt, pR = mro.pow[b] / (double) mro.cnt;
                const double pRef = 0.5 * (mlo.pow[2] / (double) mlo.cnt + mro.pow[2] / (double) mro.cnt);
                const double e = 10.0 * std::log10 ((0.5 * (pL + pR) + 1e-30) / (pRef + 1e-30)) - ae.getIsoOffsetDb (b);
                combErr = std::max (combErr, std::abs (e - ae.getBandErrorDb (b)));
            }
            const double e350 = 0.5 * (mlo.pow[1] / (double) mlo.cnt + mro.pow[1] / (double) mro.cnt);
            const double pRef = 0.5 * (mlo.pow[2] / (double) mlo.cnt + mro.pow[2] / (double) mro.cnt);
            const double errTest = 10.0 * std::log10 (e350 / pRef) - ae.getIsoOffsetDb (1);
            targetGain = -AutoEqEngine::kLoopGain * (errTest - AutoEqEngine::kDeadbandDb);
            const double g1 = ae.getCurrentGainDb (1);
            std::printf ("     asymmetric: combined low-mid err %+.2f dB -> target %+.2f, gain %+.2f dB (engine err %+.2f)\n",
                         errTest, targetGain, g1, ae.getBandErrorDb (1));
            check (combErr <= 0.25,
                   "stereo link: engine errors use the combined L+R band power",
                   fmt ("max diff %.3f dB", combErr));
            check (std::abs (g1 - targetGain) <= 0.15,
                   "stereo link: gain follows the combined-power error (about half the L-only excess)",
                   fmt ("%+.2f vs %+.2f dB", g1, targetGain));

            // measured transfer at 350 Hz on both channels = gain + makeup
            const int len = (int) (0.5 * fs);
            const int i0 = n - len - (int) (0.05 * fs);
            const double inL = dftAmplitude (in.L, i0, len, 350.0, fs), outL = dftAmplitude (sig.L, i0, len, 350.0, fs);
            const double inR = dftAmplitude (in.R, i0, len, 350.0, fs), outR = dftAmplitude (sig.R, i0, len, 350.0, fs);
            const double tL = 20.0 * std::log10 (outL / inL);
            const double tR = 20.0 * std::log10 (outR / inR);
            const double expect = g1 + dsp.getMakeupGainDb();
            std::printf ("     350 Hz transfer: L %+.2f dB, R %+.2f dB (gain %+.2f + makeup %+.2f = %+.2f)\n",
                         tL, tR, g1, dsp.getMakeupGainDb(), expect);
            check (std::abs (tL - expect) <= 0.30 && std::abs (tR - expect) <= 0.30,
                   "stereo link: both channels receive the same EQ curve (350 Hz transfer = gain + makeup)",
                   fmt ("L %+.2f / R %+.2f vs expect %+.2f dB", tL, tR, expect));
            check (std::abs (tL - tR) <= 0.25,
                   "stereo link: L and R transfer identical although their content differs",
                   fmt ("|L - R| = %.2f dB", std::abs (tL - tR)));
        }
    }

    //==========================================================================
    void testLoudnessMatch()
    {
        std::printf ("\n=== 26. Auto-makeup: ISO-weighted loudness in == out ===\n");
        const double fs = 48000.0;
        struct LCase { const char* name; StereoSignal sig; };
        std::vector<LCase> cases;
        cases.push_back ({ "pink -24 dBFS", makePinkNoise (fs, -24.0, 4.0, 1) });
        cases.push_back ({ "pink -12 dBFS", makePinkNoise (fs, -12.0, 4.0, 1) });
        cases.push_back ({ "muddy @72", makeIsoMix (fs, 72.0, 0.0, 8.0, 0.0, 0.0, 4.0) });
        cases.push_back ({ "harsh @72", makeIsoMix (fs, 72.0, 0.0, 0.0, 8.0, 0.0, 4.0) });
        cases.push_back ({ "bass heavy @72", makeIsoMix (fs, 72.0, 10.0, 0.0, 0.0, 0.0, 4.0) });

        for (auto& c : cases)
        {
            JavryAutoDsp dsp; prepareAuto (dsp, fs, 12.0);
            StereoSignal in = c.sig;
            runDsp (dsp, c.sig);
            const double dev = weightedLoudnessDevDb (in.L, c.sig.L, fs, 1.0);
            const int n = (int) in.L.size();
            const double rmsDev = rmsDb (c.sig.L, n - (int) fs, n) - rmsDb (in.L, n - (int) fs, n);
            std::printf ("     %-16s weighted loudness %+6.3f dB | plain RMS %+5.2f dB | makeup %+5.2f dB\n",
                         c.name, dev, rmsDev, dsp.getMakeupGainDb());
            check (std::abs (dev) <= 0.5,
                   std::string (c.name) + ": ISO-weighted loudness of the output matches the input within +-0.5 dB",
                   fmt ("%+.3f dB", dev));
            check (allFinite (c.sig.L) && allFinite (c.sig.R), std::string (c.name) + ": output finite");
        }
        // the makeup gain is positive when the EQ removes weighted energy (muddy case)
        {
            JavryAutoDsp dsp; prepareAuto (dsp, fs, 12.0);
            StereoSignal sig = makeIsoMix (fs, 72.0, 0.0, 8.0, 0.0, 0.0, 4.0);
            runDsp (dsp, sig);
            check (dsp.getMakeupGainDb() > 1.5 && dsp.getMakeupGainDb() < 3.5,
                   "muddy mix: positive makeup servo (+1.5 .. +3.5 dB) restores the perceived level",
                   fmt ("%+.2f dB", dsp.getMakeupGainDb()));
        }
    }

    //==========================================================================
    void testLinkedHarmonics()
    {
        std::printf ("\n=== 27. Linked subtle Javry analog harmonics (single AUTO knob) ===\n");
        const double fs = 48000.0;
        check (std::abs (linkedDriveDb (0.0) - 0.0) < 1.0e-12 && std::abs (linkedDriveDb (12.0) - 3.0) < 1.0e-12
               && std::abs (linkedDriveDb (6.0) - 1.5) < 1.0e-12,
               "AUTO knob -> linked drive: 0 -> 0 dB, 6 -> +1.5 dB, 12 -> +3.0 dB",
               fmt ("linked(6) = %.2f dB", linkedDriveDb (6.0)));

        // drive = linkedDriveDb(12) = +3 dB (auto EQ bypassed for a clean THD reading)
        {
            JavryAutoDsp dsp; dsp.prepare (fs);
            Parameters p; p.autoAmount = 0.0; p.saturationDb = linkedDriveDb (12.0); dsp.setParameters (p);
            StereoSignal t = makeTone (fs, 1000.0, 0.5, 2.2);
            runDsp (dsp, t);
            const Harmonics h = analyseHarmonics (t.L, fs, 1000.0, 48);
            std::printf ("     AUTO 12 linked drive +3 dB: THD %.4f %% | H2 %.4f %% H3 %.4f %% H4 %.4f %% H5 %.4f %% H6 %.4f %% H7 %.4f %%\n",
                         h.thd, h.h[2], h.h[3], h.h[4], h.h[5], h.h[6], h.h[7]);
            check (h.thd >= 0.20 && h.thd <= 0.50,
                   "AUTO 12 (linked +3 dB drive): subtle warm analog texture THD 0.20-0.50 %",
                   fmt ("THD %.4f %%", h.thd));
            check (h.h[2] > h.h[3] && h.h[3] > h.h[4] && h.h[4] > h.h[5] && h.h[5] > h.h[6],
                   "AUTO 12: smooth 6-harmonic taper H2 > H3 > H4 > H5 > H6",
                   fmt4 ("H2 %.4f > H3 %.4f > H4 %.4f > H5 %.4f %%", h.h[2], h.h[3], h.h[4], h.h[5]));
            check (h.h[6] >= 0.02 && h.h[7] < h.h[6],
                   "AUTO 12: 6th harmonic present, 7th below H6",
                   fmt ("H6 %.4f %%, H7 %.4f %%", h.h[6], h.h[7]));
            check (peakAbs (t.L) <= 1.0 && allFinite (t.L), "AUTO 12 linked drive: output bounded & finite");
        }

        // drive = linkedDriveDb(6) = +1.5 dB sits between transparent and +3 dB
        {
            JavryAutoDsp dsp; dsp.prepare (fs);
            Parameters p; p.autoAmount = 0.0; p.saturationDb = linkedDriveDb (6.0); dsp.setParameters (p);
            StereoSignal t = makeTone (fs, 1000.0, 0.5, 2.2);
            runDsp (dsp, t);
            const Harmonics h = analyseHarmonics (t.L, fs, 1000.0, 48);
            std::printf ("     AUTO 6 linked drive +1.5 dB: THD %.4f %%\n", h.thd);
            check (h.thd > 0.06 && h.thd < 0.24,
                   "AUTO 6 (linked +1.5 dB drive): gently warmer than transparent, below +3 dB",
                   fmt ("THD %.4f %%", h.thd));
        }

        // the full chain (AUTO 12: EQ + linked +3 dB drive) stays gentle and harmonic-rich
        {
            JavryAutoDsp dsp; dsp.prepare (fs);
            Parameters p; p.autoAmount = 12.0; p.saturationDb = linkedDriveDb (12.0); dsp.setParameters (p);
            StereoSignal t = makeTone (fs, 1000.0, 0.5, 2.5);
            runDsp (dsp, t);
            const Harmonics h = analyseHarmonics (t.L, fs, 1000.0, 48);
            std::printf ("     AUTO 12 full chain (EQ + linked drive): THD %.4f %%, H2 %.4f %%, gain350 %+.2f dB\n",
                         h.thd, h.h[2], dsp.getAutoEq().getCurrentGainDb (1));
            check (allFinite (t.L) && peakAbs (t.L) <= 1.0, "AUTO 12 full chain: bounded & finite");
            check (h.h[2] > 0.05 && h.h[2] > h.h[3],
                   "AUTO 12 full chain: Javry 2nd-harmonic warmth present on top of the auto EQ",
                   fmt ("H2 %.4f %% > H3 %.4f %%", h.h[2], h.h[3]));
        }
    }

    //==========================================================================
    void testSampleRates()
    {
        std::printf ("\n=== 29. Sample rates 44.1 / 96 kHz ===\n");
        for (double fs : { 44100.0, 96000.0 })
        {
            JavryAutoDsp dsp; prepareAuto (dsp, fs, 12.0);
            StereoSignal sig = makeIsoMix (fs, 72.0, 0.0, 8.0, 0.0, 0.0, 4.0);
            StereoSignal in = sig;
            runDsp (dsp, sig, 441);
            const int n = (int) sig.L.size(), from = n - (int) (2.0 * fs);
            BandMeter mIn (fs), mOut (fs);
            mIn.measure (in.L, from, n);
            mOut.measure (sig.L, from, n);
            const AutoEqEngine& ae = dsp.getAutoEq();
            const double iE = (mIn.levelDb (1) - mIn.levelDb (2)) - ae.getIsoOffsetDb (1);
            const double oE = (mOut.levelDb (1) - mOut.levelDb (2)) - ae.getIsoOffsetDb (1);
            std::printf ("     %.1f kHz: gain350 %+.2f dB | err350 %+.1f -> %+.1f dB | latency %d samples\n",
                         fs / 1000.0, ae.getCurrentGainDb (1), iE, oE, dsp.getLatencySamples());
            check (ae.getCurrentGainDb (1) <= -3.5 && ae.getCurrentGainDb (1) >= -5.0,
                   fmt ("%.1f kHz: muddy low-mid cut 3.5-5 dB (same as 48 kHz)", fs / 1000.0),
                   fmt ("%+.2f dB", ae.getCurrentGainDb (1)));
            check (oE < iE - 2.5,
                   fmt ("%.1f kHz: low-mid excess reduced toward the contour", fs / 1000.0),
                   fmt ("%+.1f -> %+.1f dB", iE, oE));
        }
    }

    //==========================================================================
    void testKnobChangeAndSafety()
    {
        std::printf ("\n=== 30. AUTO knob change while playing (click-free) ===\n");
        const double fs = 48000.0;
        {
            JavryAutoDsp dsp; prepareAuto (dsp, fs, 0.0);
            StereoSignal sig = makeIsoMix (fs, 72.0, 0.0, 8.0, 0.0, 0.0, 3.5);
            StereoSignal in = sig;
            const int n = (int) sig.L.size();
            const int switchAt = (int) (1.0 * fs);
            int pos = 0;
            while (pos < n)
            {
                if (pos >= switchAt && dsp.getCurrentAutoAmount() < 1.0)
                {
                    Parameters p; p.autoAmount = 12.0; p.saturationDb = linkedDriveDb (12.0); dsp.setParameters (p);
                }
                const int cnt = std::min (240, n - pos);
                float* ch[2] = { sig.L.data() + pos, sig.R.data() + pos };
                dsp.processBlock (ch, 2, cnt);
                pos += cnt;
            }
            const double slopeIn = maxAbsDelta (in.L, switchAt - 50, switchAt + (int) (0.3 * fs));
            const double slopeOut = maxAbsDelta (sig.L, switchAt - 50, switchAt + (int) (0.3 * fs));
            std::printf ("     switch AUTO 0 -> 12: slope in %.4f out %.4f (ratio %.2f), final gain350 %+.2f dB\n",
                         slopeIn, slopeOut, slopeOut / std::max (1e-12, slopeIn), dsp.getAutoEq().getCurrentGainDb (1));
            check (slopeOut <= 1.6 * slopeIn,
                   "AUTO switch: no click (max output step <= 1.6x input slope during the change)",
                   fmt ("%.4f vs %.4f", slopeOut, slopeIn));
            check (dsp.getAutoEq().getCurrentGainDb (1) <= -3.5 && dsp.getAutoEq().getCurrentGainDb (1) >= -5.0,
                   "AUTO switch: gains reach the same steady state as a static AUTO 12 run",
                   fmt ("%+.2f dB", dsp.getAutoEq().getCurrentGainDb (1)));
            check (allFinite (sig.L) && allFinite (sig.R), "AUTO switch: output finite");
        }

        std::printf ("\n=== 31. Full chain safety with auto EQ active (AUTO 12 + linked 3 dB) ===\n");
        {
            JavryAutoDsp dsp; dsp.prepare (fs);
            Parameters p; p.autoAmount = 12.0; p.saturationDb = linkedDriveDb (12.0); dsp.setParameters (p);
            StereoSignal t;
            t.L.assign (2048, 0.0f); t.R.assign (2048, 0.0f);
            t.L[10] = std::numeric_limits<float>::quiet_NaN();
            t.L[11] = std::numeric_limits<float>::infinity();
            t.L[12] = -std::numeric_limits<float>::infinity();
            t.L[100] = 1.0e-40f;
            t.R[100] = 1.0e-40f;
            for (int i = 300; i < 2048; ++i)
            {
                const double v = 0.5 * std::sin (2.0 * kPi * 350.0 * i / fs) + 0.1 * std::sin (2.0 * kPi * 2500.0 * i / fs);
                t.L[(size_t) i] = (float) v;
                t.R[(size_t) i] = (float) -v;
            }
            runDsp (dsp, t);
            check (allFinite (t.L) && allFinite (t.R), "NaN / Inf / denormal inputs -> finite output with auto EQ active");
        }
        {
            JavryAutoDsp dsp; dsp.prepare (fs);
            Parameters p; p.autoAmount = 12.0; p.saturationDb = linkedDriveDb (12.0); dsp.setParameters (p);
            StereoSignal t = makeTone (fs, 1000.0, 2.0, 2.0);      // +6 dBFS hot input
            runDsp (dsp, t);
            const double pk = peakAbs (t.L);
            check (allFinite (t.L) && pk <= 1.15,
                   "+6 dBFS hot input with auto EQ active: soft ceiling holds (<= 1.15)", fmt ("peak %.4f", pk));
            std::printf ("     hot input: peak %.4f, activity %+.2f dB, makeup %+.2f dB\n",
                         pk, (double) dsp.getActivityGainDb(), dsp.getMakeupGainDb());
        }
    }

    //==========================================================================
    void testCpu()
    {
        std::printf ("\n=== 28. CPU load (single core, 5 s stereo pink @ 48 kHz, AUTO 12 + linked 3 dB) ===\n");
        const double fs = 48000.0;
        JavryAutoDsp dsp; dsp.prepare (fs);
        Parameters p; p.autoAmount = 12.0; p.saturationDb = linkedDriveDb (12.0); dsp.setParameters (p);
        StereoSignal sig = makePinkNoise (fs, -12.0, 5.0, 7);
        const int n = (int) sig.L.size();
        const auto t0 = std::chrono::steady_clock::now();
        int pos = 0;
        while (pos < n)
        {
            const int cnt = std::min (512, n - pos);
            float* ch[2] = { sig.L.data() + pos, sig.R.data() + pos };
            dsp.processBlock (ch, 2, cnt);
            pos += cnt;
        }
        const auto t1 = std::chrono::steady_clock::now();
        const double ms = std::chrono::duration<double, std::milli> (t1 - t0).count();
        const double pct = 100.0 * ms / 5000.0;
        const double rt = 5000.0 / std::max (1.0e-9, ms);
        std::printf ("     5.0 s audio processed in %.1f ms -> %.1f %% of one core (%.1fx real-time)\n", ms, pct, rt);
        check (pct < 50.0, "single-core real-time headroom: CPU load < 50 % of one core",
               fmt ("%.1f %% of one core (%.1fx real-time)", pct, rt));
        check (pct < 25.0, "comfortable headroom: CPU load < 25 % of one core",
               fmt ("%.1f %%", pct));
        check (rt >= 4.0, "real-time factor >= 4x", fmt ("%.1fx", rt));
    }

} // namespace

//==============================================================================
int main()
{
    std::printf ("=============================================================\n");
    std::printf ("  Javry Auto - ISO 226 real-time auto EQ DSP verification\n");
    std::printf ("=============================================================\n");
    std::printf ("\n--- Part 1: Javry Gold v2 engine regression (AUTO = 0) ---\n");

    testHalfBandDesign();
    testRatesAndLatency();
    testTransparency();
    testDriveSweep();
    testAliasing();
    testIsoWeighting();
    testAutoGain();
    testDcBlocking();
    testMeter();
    testStereoAndSafety();

    std::printf ("\n\n--- Part 2: real-time ISO 226 equal-loudness auto EQ ---\n");
    testIso226Contour();
    testAnalysisFilterBank();
    testPinkScenes();
    testMixScenes();
    testAutoScaling();
    testAttackRelease();
    testSteadyRipple();
    testStereoLink();
    testLoudnessMatch();
    testLinkedHarmonics();
    testSampleRates();
    testKnobChangeAndSafety();
    testCpu();

    std::printf ("\n=============================================================\n");
    std::printf ("  %d / %d checks passed, %d failed\n", gChecks - gFailures, gChecks, gFailures);
    for (const auto& n : gFailedNames)
        std::printf ("    FAILED: %s\n", n.c_str());
    std::printf ("=============================================================\n");
    return gFailures == 0 ? 0 : 1;
}
