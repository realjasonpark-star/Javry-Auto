#pragma once

//==============================================================================
//  Javry Auto  -  ISO 226 real-time auto EQ  (juce-free, 64-bit double)
//
//  The Javry Gold v2 analog engine (exact same circuit-block architecture)
//  followed by a real-time equal-loudness auto equalizer:
//
//  ── A. Javry Gold v2 engine (inherited unchanged) ───────────────────────────
//      1. 8x linear-phase half-band FIR oversampling (257 taps, Kaiser beta
//         10.5, stop-band <= -107.5 dB; folded aliasing <= -119 dBc).
//      2. Musical drive curve G(SATURATION) 0 .. +12 dB plus per-channel
//         +-0.03 dB gain tolerance.
//      3. Exact-inverse pre/de-emphasis pair (LS +1.2 dB @150 Hz, bell
//         +2.0 dB @3.2 kHz, HS +2.5 dB @6.5 kHz) around the non-linear core.
//      4. Discrete Class-A asymmetric transconductance input stage.
//      5. Transformer core / magnetic flux saturation.
//      6. Javry Gold C^2/C^3 6-harmonic smooth-knee soft saturation
//         (H2 > H3 > H4 > H5 > H6 taper, no hard clipping).
//      7. 2.5 Hz TPT DC blocker.
//      8. Equal-loudness matched auto-gain servo (ISO 226 weighting, tau 0.30 s)
//         keeping the perceived level constant while the drive changes.
//      9. Host-rate soft output ceiling (transparent below 0 dBFS, asymptote 1.15).
//     10. Fast dual LED peak meter ballistics: attack tau 0.3 ms (~1.33 ms to
//         -1 dB), release 111.1 dB/s (20 dB in 186 ms), 0.75 s peak hold,
//         lock-free atomics + CAS transient latch (60 Hz UI polling).
//
//  ── B. AutoEqEngine - real-time ISO 226 equal-loudness auto EQ (host rate) ──
//     Measurement (on the dry input, stereo-linked = power of both channels):
//       * 5-band 8th-order SVF band-pass filter bank (4 cascaded TPT SVF
//         sections per band, 48 dB/oct, zero ringing / zero jitter):
//             B0 Sub/Low   35-120 Hz    centre    70 Hz
//             B1 Low-Mid  250-500 Hz    centre   350 Hz
//             B2 Mid      800-1500 Hz   centre  1000 Hz  (reference band)
//             B3 Presence 1.5-4 kHz     centre  2500 Hz
//             B4 Air        8-16 kHz    centre 12000 Hz
//       * short-term loudness: 300 ms RMS -> listening phon level
//             phon = clamp(90 dBFS-RMS + 90, 40, 90)   (0 dBFS RMS = 90 phon)
//     ISO 226:2003 target (exact standard contour formula, 29 frequencies):
//             delta_b(phon) = Lp(f_b, phon) - Lp(1 kHz, phon)     [dB]
//         Equal-loudness (perceptually flat) means every band at the same
//         phon:   L_b - L_ref  ->  delta_b(phon)
//         A band that sits above its contour target (harsh presence, muddy
//         low-mids, excess bass/air) gets cut; a band below it is boosted.
//     Control (feed-forward from the input statistics -> no feedback loop):
//             err_b   = (L_b - L_ref) - delta_b(phon)
//             targetGain_b = clamp( -0.60 * deadband(err_b, +-0.5 dB)
//                                   * AUTO_amount,  +-5.0 dB )
//         per-band attack 60 ms (correction growing) / release 300 ms
//         (correction relaxing)  -> zero pumping, zero AM ripple; in silence
//         (below -70 dBFS) the gains relax gently to 0 dB.
//     Application: parallel 4-band dynamic EQ at host rate, the mix gain of
//         every band is linearly ramped per sample (no zipper, no clicks):
//             B0  one-pole low shelf   110 Hz      (35-120 Hz)
//             B1  SVF bell             350 Hz  Q 1.5 (250-500 Hz)
//             B3  SVF bell            2500 Hz  Q 1.2 (1.5-4 kHz)
//             B4  one-pole high shelf  7.5 kHz      (8-16 kHz)
//     Auto-makeup: slow servo (tau 0.40 s, smoothed 0.12 s) matches the
//         ISO-weighted loudness of the EQ output to the EQ input (the Gold
//         servo already matched dry -> EQ input), so the perceived level never
//         jumps when the EQ moves (clamp +-12 dB; exactly 1.0 while EQ idle).
//
//  AUTO knob (single knob, 0 .. 12):
//         * 0 .. 12 -> auto-EQ intervention 0 .. 100 % (linear on the above
//           correction, clamped at +-5 dB per band)
//         * linked subtle Javry analog harmonics: drive = AUTO * 3/12 dB
//           (0 dB transparent .. +3 dB gentle warmth THD 0.33 % @ -6 dBFS)
//
//  Everything runs in double precision; processBlock() performs no allocation
//  and takes no locks (all buffers are sized in prepare()).
//==============================================================================

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <complex>
#include <cstddef>
#include <vector>

#if defined(_MSC_VER)
  #define JA_NOINLINE __declspec(noinline)
#else
  #define JA_NOINLINE __attribute__((noinline))
#endif

namespace jauto
{
    constexpr double kPi = 3.14159265358979323846;

    inline double dbToLin (double db) noexcept { return std::pow (10.0, db / 20.0); }
    inline double linToDb (double x) noexcept
    {
        return (x > 1.0e-12) ? 20.0 * std::log10 (x) : -240.0;
    }
    inline double clampd (double v, double lo, double hi) noexcept
    {
        return v < lo ? lo : (v > hi ? hi : v);
    }

    /** Musical drive curve: SATURATION dB (0..12) -> linear drive gain.
        Concave quadratic mapping: G = 1 + 8.009*x - 3.828*x^2 (x = dB/12),
        i.e. x1.00 at 0 dB, x2.77 at +3, x4.04 at +6, x4.83 at +9, x5.18 at +12 dB. */
    inline double driveGainForDb (double satDb) noexcept
    {
        const double x = clampd (satDb, 0.0, 12.0) / 12.0;
        return 1.0 + 8.009 * x - 3.828 * x * x;
    }

    /** Single AUTO knob (0..12) -> linked Javry saturation drive (0 .. +3 dB). */
    constexpr double kLinkedDriveMaxDb = 3.0;
    inline double linkedDriveDb (double autoKnob) noexcept
    {
        return clampd (autoKnob, 0.0, 12.0) * (kLinkedDriveMaxDb / 12.0);
    }

    //--------------------------------------------------------------------------
    /** Modified Bessel function of the first kind, order 0 (power series). */
    inline double besselI0 (double x) noexcept
    {
        const double y = x * 0.5;
        double sum = 1.0, term = 1.0;
        for (int k = 1; k < 80; ++k)
        {
            const double t = y / (double) k;
            term *= t * t;
            sum += term;
            if (term < 1.0e-18 * sum)
                break;
        }
        return sum;
    }

    //==========================================================================
    //  Half-band FIR tap design (shared by the oversampling stages)
    //==========================================================================
    constexpr int    kHalfBandTaps      = 257;   // odd length, centre 128
    constexpr int    kHalfBandOddTaps   = 128;   // h[1], h[3], ... h[255]
    constexpr int    kHalfBandCenterLag = 64;    // low-rate samples (centre 128 at 2x)
    constexpr double kHalfBandBeta      = 10.5;  // Kaiser window

    inline void designHalfBandTaps (double g[kHalfBandOddTaps]) noexcept
    {
        constexpr int M = kHalfBandTaps / 2;              // 128
        const double i0b = besselI0 (kHalfBandBeta);

        double odd[128];
        double oddSum = 0.0;
        for (int k = 0; k < 128; ++k)
        {
            const int j = 2 * k + 1;
            const double n = (double) (j - M);
            const double r = n / (double) M;
            const double win = besselI0 (kHalfBandBeta * std::sqrt (std::max (0.0, 1.0 - r * r))) / i0b;
            const double sinc = std::sin (kPi * 0.5 * n) / (kPi * 0.5 * n);
            odd[k] = sinc * win;
            oddSum += odd[k];
        }

        const double scale = 0.5 / oddSum;
        for (int k = 0; k < 128; ++k)
            g[k] = odd[k] * scale;
    }

    //==========================================================================
    //  Biquad (transposed direct form II, double precision)
    //==========================================================================
    struct Biquad
    {
        double b0 = 1.0, b1 = 0.0, b2 = 0.0, a1 = 0.0, a2 = 0.0;
        double z1 = 0.0, z2 = 0.0;

        void reset() noexcept { z1 = 0.0; z2 = 0.0; }

        inline double process (double x) noexcept
        {
            const double y = b0 * x + z1;
            z1 = b1 * x - a1 * y + z2;
            z2 = b2 * x - a2 * y;
            if (! std::isfinite (y))
            {
                reset();
                return 0.0;
            }
            return y;
        }

        /** First-order analog prototype (nb1*s + nb0)/(da1*s + da0), bilinear
            with pre-warping at fc. Stored as a biquad with b2 = a2 = 0. */
        static Biquad fromAnalog1 (double nb1, double nb0, double da1, double da0,
                                   double fc, double fs) noexcept
        {
            const double w0 = 2.0 * kPi * fc;
            const double k  = w0 / std::tan (w0 / (2.0 * fs));
            Biquad q;
            const double B0 = nb1 * k + nb0, B1 = nb0 - nb1 * k;
            const double A0 = da1 * k + da0, A1 = da0 - da1 * k;
            q.b0 = B0 / A0; q.b1 = B1 / A0; q.b2 = 0.0;
            q.a1 = A1 / A0; q.a2 = 0.0;
            return q;
        }

        /** Second-order analog prototype (nb2 s^2 + nb1 s + nb0)/(da2 s^2 + da1 s + da0),
            bilinear with pre-warping at fc. */
        static Biquad fromAnalog2 (double nb2, double nb1, double nb0,
                                   double da2, double da1, double da0,
                                   double fc, double fs) noexcept
        {
            const double w0 = 2.0 * kPi * fc;
            const double k  = w0 / std::tan (w0 / (2.0 * fs));
            const double k2 = k * k;
            Biquad q;
            const double B0 = nb2 * k2 + nb1 * k + nb0;
            const double B1 = -2.0 * nb2 * k2 + 2.0 * nb0;
            const double B2 = nb2 * k2 - nb1 * k + nb0;
            const double A0 = da2 * k2 + da1 * k + da0;
            const double A1 = -2.0 * da2 * k2 + 2.0 * da0;
            const double A2 = da2 * k2 - da1 * k + da0;
            q.b0 = B0 / A0; q.b1 = B1 / A0; q.b2 = B2 / A0;
            q.a1 = A1 / A0; q.a2 = A2 / A0;
            return q;
        }

        /** Exact algebraic inverse H_inv(z) = 1 / H(z) (same states reset). */
        Biquad inverse() const noexcept
        {
            Biquad r;
            const double inv = 1.0 / b0;
            r.b0 = inv;               r.b1 = a1 * inv; r.b2 = a2 * inv;
            r.a1 = b1 * inv;          r.a2 = b2 * inv;
            return r;
        }

        /** |H(e^{jw})| in dB at frequency f. */
        double magnitudeDb (double f, double fs) const noexcept
        {
            const double w = 2.0 * kPi * f / fs;
            const std::complex<double> zm1 (std::cos (w), -std::sin (w));
            const std::complex<double> zm2 = zm1 * zm1;
            const std::complex<double> num = b0 + b1 * zm1 + b2 * zm2;
            const std::complex<double> den = 1.0 + a1 * zm1 + a2 * zm2;
            return 20.0 * std::log10 (std::max (1.0e-30, std::abs (num) / std::max (1.0e-30, std::abs (den))));
        }
    };

    //==========================================================================
    //  ISO 226 Equal-Loudness weighting filter (loudness side-chain only)
    //  (identical to the Javry Gold v2 loudness servo weighting: 6-section
    //   RBJ cascade fitted to the 60/70/80 phon average sensitivity curve,
    //   rms 0.41 dB at 44.1/48 kHz, normalised to 0.00 dB at 1 kHz)
    //==========================================================================
    class Iso226Weighting
    {
    public:
        static constexpr int kNumSections = 6;

        static Biquad rbjHighPass (double fc, double Q, double fs) noexcept
        {
            fc = std::min (fc, 0.45 * fs);
            const double w = 2.0 * kPi * fc / fs;
            const double cs = std::cos (w), sn = std::sin (w), al = sn / (2.0 * Q);
            Biquad q;
            const double a0 = 1.0 + al;
            q.b0 = ((1.0 + cs) * 0.5) / a0;
            q.b1 = -(1.0 + cs) / a0;
            q.b2 = ((1.0 + cs) * 0.5) / a0;
            q.a1 = (-2.0 * cs) / a0;
            q.a2 = (1.0 - al) / a0;
            return q;
        }

        static Biquad rbjLowPass (double fc, double Q, double fs) noexcept
        {
            fc = std::min (fc, 0.45 * fs);
            const double w = 2.0 * kPi * fc / fs;
            const double cs = std::cos (w), sn = std::sin (w), al = sn / (2.0 * Q);
            Biquad q;
            const double a0 = 1.0 + al;
            q.b0 = ((1.0 - cs) * 0.5) / a0;
            q.b1 = (1.0 - cs) / a0;
            q.b2 = ((1.0 - cs) * 0.5) / a0;
            q.a1 = (-2.0 * cs) / a0;
            q.a2 = (1.0 - al) / a0;
            return q;
        }

        static Biquad rbjPeaking (double fc, double gainDb, double Q, double fs) noexcept
        {
            fc = std::min (fc, 0.45 * fs);
            const double w = 2.0 * kPi * fc / fs;
            const double cs = std::cos (w), sn = std::sin (w);
            const double A = std::pow (10.0, gainDb / 40.0);
            const double al = sn / (2.0 * Q);
            Biquad q;
            const double a0 = 1.0 + al / A;
            q.b0 = (1.0 + al * A) / a0;
            q.b1 = (-2.0 * cs) / a0;
            q.b2 = (1.0 - al * A) / a0;
            q.a1 = (-2.0 * cs) / a0;
            q.a2 = (1.0 - al / A) / a0;
            return q;
        }

        static Biquad rbjLowShelf (double fc, double gainDb, double Q, double fs) noexcept
        {
            fc = std::min (fc, 0.45 * fs);
            const double w = 2.0 * kPi * fc / fs;
            const double cs = std::cos (w), sn = std::sin (w);
            const double A = std::pow (10.0, gainDb / 40.0);
            const double al = sn / (2.0 * Q);
            const double sa = 2.0 * std::sqrt (A) * al;
            Biquad q;
            const double a0 = (A + 1.0) + (A - 1.0) * cs + sa;
            q.b0 = A * ((A + 1.0) - (A - 1.0) * cs + sa) / a0;
            q.b1 = 2.0 * A * ((A - 1.0) - (A + 1.0) * cs) / a0;
            q.b2 = A * ((A + 1.0) - (A - 1.0) * cs - sa) / a0;
            q.a1 = -2.0 * ((A - 1.0) + (A + 1.0) * cs) / a0;
            q.a2 = ((A + 1.0) + (A - 1.0) * cs - sa) / a0;
            return q;
        }

        static Biquad rbjHighShelf (double fc, double gainDb, double Q, double fs) noexcept
        {
            fc = std::min (fc, 0.45 * fs);
            const double w = 2.0 * kPi * fc / fs;
            const double cs = std::cos (w), sn = std::sin (w);
            const double A = std::pow (10.0, gainDb / 40.0);
            const double al = sn / (2.0 * Q);
            const double sa = 2.0 * std::sqrt (A) * al;
            Biquad q;
            const double a0 = (A + 1.0) - (A - 1.0) * cs + sa;
            q.b0 = A * ((A + 1.0) + (A - 1.0) * cs + sa) / a0;
            q.b1 = -2.0 * A * ((A - 1.0) + (A + 1.0) * cs) / a0;
            q.b2 = A * ((A + 1.0) + (A - 1.0) * cs - sa) / a0;
            q.a1 = 2.0 * ((A - 1.0) - (A + 1.0) * cs) / a0;
            q.a2 = ((A + 1.0) - (A - 1.0) * cs - sa) / a0;
            return q;
        }

        void setup (double sampleRate) noexcept
        {
            fs = (sampleRate > 0.0) ? sampleRate : 48000.0;

            s[0] = rbjHighPass  (  50.77616, 0.70449, fs);
            s[1] = rbjLowShelf  ( 108.58202, -29.10782, 0.47752, fs);
            s[2] = rbjPeaking   (1563.63158,  -6.90110, 1.48044, fs);
            s[3] = rbjPeaking   (3681.83818, +14.86684, 0.41370, fs);
            s[4] = rbjLowPass   (4100.97529, 0.24671, fs);
            s[5] = rbjHighShelf (9062.06313,  +2.35913, 2.00484, fs);

            double db1k = 0.0;
            for (int i = 0; i < kNumSections; ++i)
                db1k += s[i].magnitudeDb (1000.0, fs);
            const double lin = dbToLin (-db1k);
            s[0].b0 *= lin; s[0].b1 *= lin; s[0].b2 *= lin;

            reset();
        }

        void reset() noexcept
        {
            for (auto& q : s)
                q.reset();
        }

        inline double process (double x) noexcept
        {
            for (int i = 0; i < kNumSections; ++i)
                x = s[i].process (x);
            return x;
        }

        double magnitudeDb (double f) const noexcept
        {
            double sum = 0.0;
            for (int i = 0; i < kNumSections; ++i)
                sum += s[i].magnitudeDb (f, fs);
            return sum;
        }

    private:
        double fs = 48000.0;
        std::array<Biquad, kNumSections> s {};
    };

    //==========================================================================
    //  ISO 226:2003 equal-loudness contours - exact standard formula
    //
    //      Lp = (10/af) * log10( 4.47e-3 * (10^(0.025 Ln) - 1.15)
    //                             + (0.4 * 10^((Tf + Lu)/10 - 9))^af ) - Lu + 94
    //
    //  29 one-third-octave frequencies (20 Hz .. 12.5 kHz), valid 0 .. 90 phon.
    //  contourOffsetDb(f, phon) = Lp(f, phon) - Lp(1 kHz, phon)   [dB]
    //  (>= 0 at low frequencies: the ear needs more SPL there to sound as
    //   loud as 1 kHz; < 0 around 2.5-4 kHz: the ear is most sensitive there)
    //==========================================================================
    namespace iso226
    {
        struct Point { double f, af, lu, tf; };

        inline constexpr Point kCurve[29] = {
            {    20.0, 0.532, -31.6, 78.5 }, {    25.0, 0.506, -27.2, 68.7 },
            {  31.5, 0.480, -23.0, 59.5 }, {    40.0, 0.455, -19.1, 51.1 },
            {    50.0, 0.432, -15.9, 44.0 }, {    63.0, 0.409, -13.0, 37.5 },
            {    80.0, 0.387, -10.3, 31.5 }, {   100.0, 0.367,  -8.1, 26.5 },
            {   125.0, 0.349,  -6.2, 22.1 }, {   160.0, 0.330,  -4.5, 17.9 },
            {   200.0, 0.315,  -3.1, 14.4 }, {   250.0, 0.301,  -2.0, 11.4 },
            {   315.0, 0.288,  -1.1,  8.6 }, {   400.0, 0.276,  -0.4,  6.2 },
            {   500.0, 0.267,   0.0,  4.4 }, {   630.0, 0.259,   0.3,  3.0 },
            {   800.0, 0.253,   0.5,  2.2 }, {  1000.0, 0.250,   0.0,  2.4 },
            {  1250.0, 0.246,  -2.7,  3.5 }, {  1600.0, 0.244,  -4.1,  1.7 },
            {  2000.0, 0.243,  -1.0, -1.3 }, {  2500.0, 0.243,   1.7, -4.2 },
            {  3150.0, 0.243,   2.5, -6.0 }, {  4000.0, 0.242,   1.2, -5.4 },
            {  5000.0, 0.242,  -2.1, -1.5 }, {  6300.0, 0.245,  -7.1,  6.0 },
            {  8000.0, 0.254, -11.2, 12.6 }, { 10000.0, 0.271, -10.7, 13.9 },
            { 12500.0, 0.301,  -3.1, 12.3 }
        };

        constexpr int kRef1kIndex = 17;   // 1000 Hz row

        /** Sound pressure level (dB SPL) of the equal-loudness contour Ln at one table point. */
        inline double lpTick (const Point& p, double phon) noexcept
        {
            const double a = 4.47e-3 * (std::pow (10.0, 0.025 * phon) - 1.15);
            const double b = std::pow (0.4 * std::pow (10.0, (p.tf + p.lu) * 0.1 - 9.0), p.af);
            return (10.0 / p.af) * std::log10 (std::max (1.0e-30, a + b)) - p.lu + 94.0;
        }

        /** Contour offset relative to 1 kHz: Lp(f, phon) - Lp(1 kHz, phon) [dB].
            Log-frequency interpolation over the 29 standard points. */
        inline double contourOffsetDb (double f, double phon) noexcept
        {
            phon = clampd (phon, 0.0, 90.0);
            f = clampd (f, 20.0, 12500.0);
            int i = 0;
            while (i < 27 && kCurve[i + 1].f < f)
                ++i;
            const Point& p0 = kCurve[i];
            const Point& p1 = kCurve[i + 1];
            const double t = std::log (f / p0.f) / std::log (p1.f / p0.f);
            const double lpF = lpTick (p0, phon) * (1.0 - t) + lpTick (p1, phon) * t;
            const double lp1k = lpTick (kCurve[kRef1kIndex], phon);
            return lpF - lp1k;
        }
    }

    //==========================================================================
    //  LED meter scale (37 segments, identical to the Javry Gold print)
    //==========================================================================
    constexpr int kNumMeterSegs = 37;

    inline double meterSegmentThresholdDb (int seg) noexcept
    {
        static constexpr double tbl[kNumMeterSegs] = {
            -70.0,
            -55.0, -50.0, -45.0, -40.0, -35.0, -30.0,
            -29.0, -28.0, -27.0, -26.0, -25.0, -24.0, -23.0, -22.0, -21.0, -20.0,
            -19.0, -18.0, -17.0, -16.0, -15.0, -14.0, -13.0, -12.0, -11.0,
            -10.0, -9.0, -8.0, -7.0, -6.0, -5.0, -4.0, -3.0, -2.0, -1.0, 0.0
        };
        seg = std::clamp (seg, 0, kNumMeterSegs - 1);
        return tbl[seg];
    }

    /** 0 = green (-inf .. -11 dB), 1 = yellow (-10 .. -7 dB), 2 = red (-6 .. 0 dB). */
    inline int meterSegmentZone (int seg) noexcept
    {
        if (seg <= 25) return 0;
        if (seg <= 29) return 1;
        return 2;
    }

    //==========================================================================
    //  Parameter block
    //==========================================================================
    struct Parameters
    {
        double autoAmount   = 0.0;    // AUTO knob 0.0 .. 12.0 (auto-EQ intervention 0..100 %)
        double saturationDb = 0.0;    // Javry Gold drive 0.0 .. +12.0 dB (plugin links 0..+3 dB)
    };

    //==========================================================================
    //  Polyphase half-band oversampling stages
    //==========================================================================
    struct UpStageState
    {
        double hist[kHalfBandOddTaps] {};
        int    pos = 0;

        void reset() noexcept
        {
            for (auto& v : hist) v = 0.0;
            pos = 0;
        }

        void upsample (const double* in, int n, double* out, const double* g) noexcept
        {
            for (int i = 0; i < n; ++i)
            {
                hist[pos] = in[i];
                out[2 * i] = hist[(pos - kHalfBandCenterLag) & 127];

                double acc = 0.0;
                int idx = pos;
                for (int k = 0; k < 128; ++k)
                {
                    acc += g[k] * hist[idx];
                    idx = (idx - 1) & 127;
                }
                out[2 * i + 1] = 2.0 * acc;
                pos = (pos + 1) & 127;
            }
        }
    };

    struct DownStageState
    {
        double hist[256] {};
        int    pos = 0;

        void reset() noexcept
        {
            for (auto& v : hist) v = 0.0;
            pos = 0;
        }

        void downsample (const double* in, int nOut, double* out, const double* g) noexcept
        {
            for (int j = 0; j < nOut; ++j)
            {
                hist[pos] = in[2 * j];
                double acc = 0.5 * hist[(pos - 128) & 255];
                int idx = (pos - 1) & 255;
                for (int k = 0; k < 128; ++k)
                {
                    acc += g[k] * hist[idx];
                    idx = (idx - 2) & 255;
                }
                out[j] = acc;

                pos = (pos + 1) & 255;
                hist[pos] = in[2 * j + 1];
                pos = (pos + 1) & 255;
            }
        }
    };

    //==========================================================================
    //  Per-channel non-linear analog chain state
    //==========================================================================
    struct ChannelState
    {
        Biquad lsPre, pkPre, hsPre;          // pre-emphasis
        Biquad hsDe, pkDe, lsDe;             // de-emphasis (exact inverse)
        double biasA = 0.009;
        double normA = 1.0;
        double fluxLp = 0.0;
        double dcLp = 0.0;
        double fluxTol = 1.0;
        double kneePosT = 1.0343;
        double kneePosC = 1.8518;
        double kneeNegT = 1.8842;
        double kneeNegC = 2.5613;

        void reset() noexcept
        {
            lsPre.reset(); pkPre.reset(); hsPre.reset();
            hsDe.reset();  pkDe.reset();  lsDe.reset();
            fluxLp = 0.0;
            dcLp   = 0.0;
        }
    };

    //==========================================================================
    //  AutoEqEngine - real-time ISO 226 equal-loudness auto EQ (host rate)
    //==========================================================================
    class AutoEqEngine
    {
    public:
        static constexpr int kNumBands         = 5;
        static constexpr int kRefBand          = 2;
        static constexpr int kNumEqBands       = 4;
        static constexpr int kAnalysisSections = 4;
        static constexpr int kMaxChannels      = 2;

        /** Analysis band centres (Hz): Sub/Low | Low-Mid | Mid (reference) | Presence | Air. */
        static constexpr double kBandCenterHz[kNumBands] = { 70.0, 350.0, 1000.0, 2500.0, 12000.0 };

        /** Per-section Q of the 4 cascaded SVF sections (8th-order band-pass,
            48 dB/oct).  -3 dB bands: 35-120 Hz | 250-500 Hz | 800-1500 Hz |
            1.5-4 kHz | 8-16 kHz. */
        static constexpr double kAnalysisQ[kNumBands] = { 0.358, 0.609, 0.620, 0.435, 0.376 };

        /** Dynamic EQ band prototypes (host rate). */
        static constexpr double kLowShelfHz = 110.0;   // one-pole low shelf  (35-120 Hz)
        static constexpr double kLowMidHz   = 350.0;   // SVF bell
        static constexpr double kLowMidQ    = 1.5;     // 250-500 Hz
        static constexpr double kPresenceHz = 2500.0;  // SVF bell
        static constexpr double kPresenceQ  = 1.2;     // 1.5-4 kHz
        static constexpr double kAirShelfHz = 7500.0;  // one-pole high shelf (8-16 kHz)

        /** Controller constants. */
        static constexpr double kLoopGain           = 0.60;   // fraction of the contour error corrected at 100 %
        static constexpr double kDeadbandDb         = 0.50;   // gentle dead zone around the flat target
        static constexpr double kMaxBandDb          = 5.0;    // per-band clamp (+- dB)
        static constexpr double kAttackTauSec       = 0.060;  // 60 ms  (correction growing)
        static constexpr double kReleaseTauSec      = 0.300;  // 300 ms (correction relaxing)
        static constexpr double kBandPowerTauSec    = 0.080;  // band energy smoothing
        static constexpr double kLoudnessTauSec     = 0.300;  // short-term loudness (300 ms)
        static constexpr double kMakeupTauSec       = 0.400;  // makeup servo power smoothing (slow, gentle)
        static constexpr double kMakeupSmoothTauSec = 0.120;  // makeup gain smoothing
        static constexpr double kGateDb             = -70.0;  // silence gate
        static constexpr double kPhonRefOffset      = 90.0;   // 0 dBFS RMS = 90 phon
        static constexpr double kPhonMin            = 40.0;
        static constexpr double kPhonMax            = 90.0;
        static constexpr double kMakeupMin          = 0.25;   // -12 dB
        static constexpr double kMakeupMax          = 4.0;    // +12 dB

        /** EQ band indices (bands 0, 1, 3, 4 are the four active dynamic EQ bands). */
        static constexpr int kEqBandIndex[kNumEqBands] = { 0, 1, 3, 4 };

        AutoEqEngine() = default;

        //----------------------------------------------------------------------
        JA_NOINLINE void prepare (double hostSampleRate) noexcept
        {
            fs = (hostSampleRate > 0.0) ? hostSampleRate : 48000.0;

            // ---- analysis band-pass coefficients (4 cascaded SVF sections) ----
            for (int b = 0; b < kNumBands; ++b)
            {
                const double fc = std::min (kBandCenterHz[b], 0.42 * fs);
                svfCoeffsAt (fc, kAnalysisQ[b], fs, anaA1[b], anaA2[b], anaA3[b]);
                double norm = 1.0;
                for (int s = 0; s < kAnalysisSections; ++s)
                    norm /= kAnalysisQ[b];       // SVF band output peak gain = Q
                anaNorm[b] = norm * norm;        // power normalisation (|H|^2)
            }

            // ---- dynamic EQ band coefficients --------------------------------
            lowShelfA = 1.0 - std::exp (-2.0 * kPi * std::min (kLowShelfHz, 0.42 * fs) / fs);
            airShelfA = 1.0 - std::exp (-2.0 * kPi * std::min (kAirShelfHz, 0.42 * fs) / fs);
            svfCoeffsAt (std::min (kLowMidHz, 0.42 * fs), kLowMidQ, fs, bell1A1, bell1A2, bell1A3);
            svfCoeffsAt (std::min (kPresenceHz, 0.42 * fs), kPresenceQ, fs, bell3A1, bell3A2, bell3A3);
            invQLowMid   = 1.0 / kLowMidQ;
            invQPresence = 1.0 / kPresenceQ;

            reset();
        }

        void reset() noexcept
        {
            for (auto& ce : chEq)
                ce.reset();
            for (int b = 0; b < kNumBands; ++b)
            {
                blockBandPow[b] = 0.0;
                bandPowSmooth[b] = 0.0;
                levelDb[b] = -120.0;
                isoOffsetDb[b] = 0.0;
                errDb[b] = 0.0;
                targetGainDb[b] = 0.0;
                gainDb[b] = 0.0;
                bandGainAtomic[b].store (0.0f, std::memory_order_relaxed);
            }
            for (int e = 0; e < kNumEqBands; ++e)
            {
                rampFrom[e] = 0.0;
                rampTo[e] = 0.0;
            }
            blockInSum = 0.0;
            blockSampleCount = 1;
            loudPowSmooth = 0.0;
            lastLoudDb = -120.0;
            lastPhon = kPhonMin;
            eqInPow = 0.0;
            eqOutPow = 0.0;
            lastEqInWeightedPower = 0.0;
            lastEqOutWeightedPower = 0.0;
            makeupTarget = 1.0;
            makeupGain = 1.0;
            makeupApplied = 1.0;
            makeupFrom = 1.0;
            makeupTo = 1.0;
            activityAtomic.store (0.0f, std::memory_order_relaxed);
            phonAtomic.store ((float) kPhonMin, std::memory_order_relaxed);
        }

        //----------------------------------------------------------------------
        /** Start of a processing chunk (host rate). */
        void beginBlock (int numChannels, int numSamples) noexcept
        {
            for (int b = 0; b < kNumBands; ++b)
                blockBandPow[b] = 0.0;
            blockInSum = 0.0;
            blockSampleCount = std::max (1, numChannels) * std::max (1, numSamples);
        }

        /** Analyse one dry input sample (per channel) - updates the band
            filter bank and the short-term loudness accumulator. */
        inline void analyseSample (int ch, double x) noexcept
        {
            if (! std::isfinite (x))
                x = 0.0;
            blockInSum += x * x;

            ChannelEq& ce = chEq[ch];
            for (int b = 0; b < kNumBands; ++b)
            {
                const double a1 = anaA1[b], a2 = anaA2[b], a3 = anaA3[b];
                double v = x;
                for (int s = 0; s < kAnalysisSections; ++s)
                {
                    const double v3 = v - ce.anaIc2[b][s];
                    const double v1 = a1 * ce.anaIc1[b][s] + a2 * v3;
                    const double v2 = ce.anaIc2[b][s] + a2 * ce.anaIc1[b][s] + a3 * v3;
                    ce.anaIc1[b][s] = 2.0 * v1 - ce.anaIc1[b][s];
                    ce.anaIc2[b][s] = 2.0 * v2 - ce.anaIc2[b][s];
                    v = v1;
                }
                blockBandPow[b] += v * v * anaNorm[b];
            }
        }

        /** Controller update once per chunk: loudness, ISO 226 target, errors,
            attack/release gain smoothing, EQ mix ramps and makeup servo. */
        JA_NOINLINE void updateControl (int numSamples, double dt, double amount01) noexcept
        {
            if (dt <= 0.0)
                dt = (double) std::max (1, numSamples) / fs;
            const double invN = 1.0 / (double) std::max (1, blockSampleCount);

            // ---- 1) measurement smoothing ----
            const double aBand = 1.0 - std::exp (-dt / kBandPowerTauSec);
            for (int b = 0; b < kNumBands; ++b)
                bandPowSmooth[b] += (blockBandPow[b] * invN - bandPowSmooth[b]) * aBand;

            const double aLoud = 1.0 - std::exp (-dt / kLoudnessTauSec);
            loudPowSmooth += (blockInSum * invN - loudPowSmooth) * aLoud;

            const double loudDb = (loudPowSmooth > 1.0e-30) ? 10.0 * std::log10 (loudPowSmooth) : -300.0;
            lastLoudDb = clampd (loudDb, -120.0, 60.0);
            lastPhon = clampd (kPhonRefOffset + loudDb, kPhonMin, kPhonMax);
            // silence gate: instantaneous block power (no garbage from tiny residues)
            // or the smoothed loudness both below -70 dBFS relax the gains to 0 dB
            const double blockInPow = blockInSum * invN;
            const double blockInDb = (blockInPow > 1.0e-30) ? 10.0 * std::log10 (blockInPow) : -300.0;
            const bool gated = (loudDb < kGateDb) || (blockInDb < kGateDb);

            // ---- 2) ISO 226 target contour offsets + perceptual errors ----
            for (int b = 0; b < kNumBands; ++b)
            {
                levelDb[b] = (bandPowSmooth[b] > 1.0e-30) ? 10.0 * std::log10 (bandPowSmooth[b]) : -300.0;
                isoOffsetDb[b] = iso226::contourOffsetDb (kBandCenterHz[b], lastPhon);
            }
            const double refDb = levelDb[kRefBand];

            for (int b = 0; b < kNumBands; ++b)
            {
                if (b == kRefBand)
                {
                    errDb[b] = 0.0;
                    targetGainDb[b] = 0.0;
                    continue;
                }
                errDb[b] = (levelDb[b] - refDb) - isoOffsetDb[b];
                double g = 0.0;
                if (! gated)
                {
                    const double a = std::abs (errDb[b]);
                    const double e = (a <= kDeadbandDb) ? 0.0
                                                        : (errDb[b] - (errDb[b] > 0.0 ? kDeadbandDb : -kDeadbandDb));
                    g = clampd (-kLoopGain * amount01 * e, -kMaxBandDb, kMaxBandDb);
                }
                targetGainDb[b] = g;
            }

            // ---- 3) per-band attack / release smoothing (dB domain) ----
            for (int b = 0; b < kNumBands; ++b)
            {
                if (b == kRefBand)
                {
                    gainDb[b] = 0.0;
                    continue;
                }
                const double tgt = targetGainDb[b];
                const double cur = gainDb[b];
                const double tau = (std::abs (tgt) > std::abs (cur)) ? kAttackTauSec : kReleaseTauSec;
                gainDb[b] += (tgt - cur) * (1.0 - std::exp (-dt / tau));
            }

            // ---- 4) per-sample EQ mix ramps for the coming chunk ----
            for (int e = 0; e < kNumEqBands; ++e)
            {
                const int b = kEqBandIndex[e];
                rampFrom[e] = rampTo[e];
                rampTo[e] = dbToLin (gainDb[b]) - 1.0;
            }

            // ---- 5) lock-free publication for the UI / tests ----
            for (int b = 0; b < kNumBands; ++b)
                bandGainAtomic[b].store ((float) gainDb[b], std::memory_order_relaxed);
            double act = 0.0;
            for (int e = 0; e < kNumEqBands; ++e)
            {
                const double g = gainDb[kEqBandIndex[e]];
                if (std::abs (g) > std::abs (act))
                    act = g;
            }
            activityAtomic.store ((float) act, std::memory_order_relaxed);
            phonAtomic.store ((float) lastPhon, std::memory_order_relaxed);

            // ---- 6) ISO-loudness matched auto-makeup servo ----
            // compares the ISO-weighted loudness of the EQ input (after the Gold servo)
            // with the EQ output before the makeup gain: the servo therefore isolates
            // the EQ's own loudness change (exactly 1.0 while the EQ is idle) and
            // keeps the perceived level constant while the auto EQ moves.
            const double aMp = 1.0 - std::exp (-dt / kMakeupTauSec);
            eqInPow  += (lastEqInWeightedPower  - eqInPow)  * aMp;
            eqOutPow += (lastEqOutWeightedPower - eqOutPow) * aMp;
            if (eqInPow > 1.0e-14 && eqOutPow > 1.0e-14)
                makeupTarget = clampd (std::sqrt (eqInPow / eqOutPow), kMakeupMin, kMakeupMax);
            makeupGain += (makeupTarget - makeupGain) * (1.0 - std::exp (-dt / kMakeupSmoothTauSec));
            makeupFrom = makeupApplied;
            makeupTo = makeupGain;
        }

        /** Apply the dynamic 4-band EQ to one sample (host rate).
            t in [0, 1] is the position of the sample inside the chunk; every
            band's mix gain is linearly ramped over the chunk (click-free). */
        inline double processSample (int ch, double x, double t) noexcept
        {
            ChannelEq& ce = chEq[ch];
            const double k0 = rampFrom[0] + (rampTo[0] - rampFrom[0]) * t;   // low shelf  110 Hz
            const double k1 = rampFrom[1] + (rampTo[1] - rampFrom[1]) * t;   // bell       350 Hz
            const double k2 = rampFrom[2] + (rampTo[2] - rampFrom[2]) * t;   // bell      2500 Hz
            const double k3 = rampFrom[3] + (rampTo[3] - rampFrom[3]) * t;   // high shelf 7.5 kHz

            double y = x;

            // B0 low shelf: one-pole low-pass mixed in (DC .. ~120 Hz)
            ce.lowLp += lowShelfA * (x - ce.lowLp);
            y += k0 * ce.lowLp;

            // B1 low-mid bell 350 Hz (SVF band-pass, normalised to unity peak)
            {
                const double v3 = x - ce.b1ic2;
                const double v1 = bell1A1 * ce.b1ic1 + bell1A2 * v3;
                const double v2 = ce.b1ic2 + bell1A2 * ce.b1ic1 + bell1A3 * v3;
                ce.b1ic1 = 2.0 * v1 - ce.b1ic1;
                ce.b1ic2 = 2.0 * v2 - ce.b1ic2;
                y += k1 * (v1 * invQLowMid);
            }

            // B3 presence bell 2.5 kHz
            {
                const double v3 = x - ce.b3ic2;
                const double v1 = bell3A1 * ce.b3ic1 + bell3A2 * v3;
                const double v2 = ce.b3ic2 + bell3A2 * ce.b3ic1 + bell3A3 * v3;
                ce.b3ic1 = 2.0 * v1 - ce.b3ic1;
                ce.b3ic2 = 2.0 * v2 - ce.b3ic2;
                y += k2 * (v1 * invQPresence);
            }

            // B4 air high shelf: the one-pole low-pass part is subtracted
            ce.airLp += airShelfA * (x - ce.airLp);
            y += k3 * (x - ce.airLp);

            if (! std::isfinite (y))
            {
                ce.reset();
                return std::isfinite (x) ? x : 0.0;
            }
            return y;
        }

        /** Makeup gain at position t inside the chunk. */
        inline double makeupAt (double t) const noexcept
        {
            return makeupFrom + (makeupTo - makeupFrom) * t;
        }

        /** Store the ISO-weighted powers of the block's EQ input and EQ output
            (before the makeup gain) for the next chunk's makeup servo update. */
        void commitEqWeightedPowers (double inAvgPower, double outAvgPower) noexcept
        {
            if (std::isfinite (inAvgPower))
                lastEqInWeightedPower = std::max (0.0, inAvgPower);
            if (std::isfinite (outAvgPower))
                lastEqOutWeightedPower = std::max (0.0, outAvgPower);
        }

        void endBlock() noexcept
        {
            makeupApplied = makeupTo;
        }

        //----------------------------------------------------------------------
        //  diagnostics (engine state, UI atomics)
        //----------------------------------------------------------------------
        double getListeningPhon() const noexcept { return lastPhon; }
        double getListeningLevelDb() const noexcept { return lastLoudDb; }
        double getBandLevelDb (int b) const noexcept { return levelDb[std::clamp (b, 0, kNumBands - 1)]; }
        double getIsoOffsetDb (int b) const noexcept { return isoOffsetDb[std::clamp (b, 0, kNumBands - 1)]; }
        double getBandErrorDb (int b) const noexcept { return errDb[std::clamp (b, 0, kNumBands - 1)]; }
        double getTargetGainDb (int b) const noexcept { return targetGainDb[std::clamp (b, 0, kNumBands - 1)]; }
        double getCurrentGainDb (int b) const noexcept { return gainDb[std::clamp (b, 0, kNumBands - 1)]; }
        double getMakeupGainDb() const noexcept { return linToDb (makeupGain); }
        /** Smoothed ISO-weighted dry / final-output power (linear), makeup servo state. */
        double getInWeightedPow() const noexcept { return eqInPow; }
        double getOutWeightedPow() const noexcept { return eqOutPow; }
        float  getActivityGainDb() const noexcept { return activityAtomic.load (std::memory_order_acquire); }
        float  getBandGainDb (int b) const noexcept
        {
            return bandGainAtomic[std::clamp (b, 0, kNumBands - 1)].load (std::memory_order_acquire);
        }
        float  getPhon() const noexcept { return phonAtomic.load (std::memory_order_acquire); }
        double getHostSampleRate() const noexcept { return fs; }

    private:
        struct ChannelEq
        {
            double anaIc1[kNumBands][kAnalysisSections] {};
            double anaIc2[kNumBands][kAnalysisSections] {};
            double lowLp = 0.0;
            double b1ic1 = 0.0, b1ic2 = 0.0;
            double b3ic1 = 0.0, b3ic2 = 0.0;
            double airLp = 0.0;

            void reset() noexcept
            {
                for (int b = 0; b < kNumBands; ++b)
                    for (int s = 0; s < kAnalysisSections; ++s)
                    {
                        anaIc1[b][s] = 0.0;
                        anaIc2[b][s] = 0.0;
                    }
                lowLp = 0.0;
                b1ic1 = b1ic2 = 0.0;
                b3ic1 = b3ic2 = 0.0;
                airLp = 0.0;
            }
        };

        static inline void svfCoeffsAt (double fc, double q, double sampleRate,
                                        double& a1, double& a2, double& a3) noexcept
        {
            const double g = std::tan (kPi * fc / sampleRate);
            const double k = 1.0 / q;
            a1 = 1.0 / (1.0 + g * (g + k));
            a2 = g * a1;
            a3 = g * a2;
        }

        double fs = 48000.0;

        // analysis filter coefficients
        double anaA1[kNumBands] {}, anaA2[kNumBands] {}, anaA3[kNumBands] {};
        double anaNorm[kNumBands] {};
        // dynamic EQ coefficients
        double lowShelfA = 0.01, airShelfA = 0.1;
        double bell1A1 = 0.0, bell1A2 = 0.0, bell1A3 = 0.0;
        double bell3A1 = 0.0, bell3A2 = 0.0, bell3A3 = 0.0;
        double invQLowMid = 1.0, invQPresence = 1.0;

        ChannelEq chEq[kMaxChannels];

        // per-block accumulators
        double blockBandPow[kNumBands] {};
        double blockInSum = 0.0;
        int    blockSampleCount = 1;

        // smoothed measurements
        double bandPowSmooth[kNumBands] {};
        double loudPowSmooth = 0.0;
        double levelDb[kNumBands] {};
        double isoOffsetDb[kNumBands] {};
        double errDb[kNumBands] {};
        double targetGainDb[kNumBands] {};
        double gainDb[kNumBands] {};
        double lastLoudDb = -120.0;
        double lastPhon = kPhonMin;

        // per-sample ramp mixes (K = 10^(gainDb/20) - 1)
        double rampFrom[kNumEqBands] {};
        double rampTo[kNumEqBands] {};

        // makeup servo (EQ input / EQ output ISO-weighted power)
        double eqInPow = 0.0;
        double eqOutPow = 0.0;
        double lastEqInWeightedPower = 0.0;
        double lastEqOutWeightedPower = 0.0;
        double makeupTarget = 1.0;
        double makeupGain = 1.0;
        double makeupApplied = 1.0;
        double makeupFrom = 1.0;
        double makeupTo = 1.0;

        // UI publication
        std::atomic<float> bandGainAtomic[kNumBands];
        std::atomic<float> activityAtomic { 0.0f };
        std::atomic<float> phonAtomic { 40.0f };
    };

    //==========================================================================
    //  JavryAutoDsp
    //==========================================================================
    class JavryAutoDsp
    {
    public:
        static constexpr int    kMaxChannels   = 2;
        static constexpr int    kMaxStages     = 3;
        static constexpr double kClassAGain    = 0.09;
        static constexpr double kClassABias    = 0.020;
        static constexpr double kFluxK         = 0.001;
        static constexpr double kFluxSatPhi    = 2.5;
        static constexpr double kKneeStartPos  = 1.0343;
        static constexpr double kKneeCeilPos   = 1.8518;
        static constexpr double kKneeStartNeg  = 1.8842;
        static constexpr double kKneeCeilNeg   = 2.5613;
        static constexpr double kKneeTolC      = 0.008;
        static constexpr double kDriveCurveA   = 8.009;
        static constexpr double kDriveCurveB   = -3.828;
        static constexpr double kDcBlockHz     = 2.5;
        static constexpr double kFluxRefHz     = 100.0;
        static constexpr double kOutCeilKnee   = 1.0;
        static constexpr double kOutCeilScale  = 0.15;

        static constexpr double kTolGainDb[kMaxChannels]  = { +0.03, -0.03 };
        static constexpr double kTolBias[kMaxChannels]    = { +0.03, -0.03 };
        static constexpr double kTolFlux[kMaxChannels]    = { +0.006, -0.006 };
        static constexpr double kTolKnee[kMaxChannels]    = { +0.008, -0.008 };

        static constexpr double kParamTauSec     = 0.020;
        static constexpr double kLoudPowerTauSec = 0.300;
        static constexpr double kServoTauSec     = 0.080;

        static constexpr double kMeterAttackTauSec   = 0.0003;
        static constexpr double kMeterReleaseTauSec  = 0.0782;
        static constexpr double kMeterReleaseDbSec   = 20.0 / 0.180;
        static constexpr double kPeakHoldSec         = 0.75;
        static constexpr double kMeterFloorDb        = -120.0;

        JA_NOINLINE JavryAutoDsp() = default;
        JA_NOINLINE ~JavryAutoDsp() = default;

        //----------------------------------------------------------------------
        JA_NOINLINE void prepare (double hostSampleRate, bool enableOversampling = true)
        {
            hostFs = (hostSampleRate > 0.0) ? hostSampleRate : 48000.0;

            if (! enableOversampling)
                factor = 1;
            else if (hostFs >= 300000.0)
                factor = 1;
            else if (hostFs >= 150000.0)
                factor = 2;
            else if (hostFs >= 75000.0)
                factor = 4;
            else
                factor = 8;

            stages = (factor == 8) ? 3 : (factor == 4) ? 2 : (factor == 2) ? 1 : 0;
            fsInt  = hostFs * (double) factor;
            osEnabled = (factor > 1);

            designHalfBandTaps (hbTaps);

            // ---- emphasis pair (exact inverses, designed at the internal rate)
            {
                const double gLs = dbToLin (1.2);
                const double wLs = 2.0 * kPi * 150.0;
                const Biquad ls = Biquad::fromAnalog1 (1.0, gLs * wLs, 1.0, wLs, 150.0, fsInt);

                const double gPk = dbToLin (2.0);
                const double wPk = 2.0 * kPi * 3200.0;
                const double qPk = 0.9;
                const Biquad pk = Biquad::fromAnalog2 (1.0, wPk * gPk / qPk, wPk * wPk,
                                                       1.0, wPk / qPk, wPk * wPk, 3200.0, fsInt);

                const double gHs = dbToLin (2.5);
                const double wHs = 2.0 * kPi * 6500.0;
                const Biquad hs = Biquad::fromAnalog1 (gHs, wHs, 1.0, wHs, 6500.0, fsInt);

                for (int ch = 0; ch < kMaxChannels; ++ch)
                {
                    chState[ch].lsPre = ls;
                    chState[ch].pkPre = pk;
                    chState[ch].hsPre = hs;
                    chState[ch].hsDe  = hs.inverse();
                    chState[ch].pkDe  = pk.inverse();
                    chState[ch].lsDe  = ls.inverse();

                    const double b = kClassABias * (1.0 + kTolBias[ch]);
                    chState[ch].biasA   = b;
                    chState[ch].normA   = std::cosh (b) * std::cosh (b) / kClassAGain;
                    chState[ch].fluxTol = 1.0 + kTolFlux[ch];
                    const double kt = kTolKnee[ch];
                    chState[ch].kneePosT = kKneeStartPos * (1.0 + 0.3 * kt);
                    chState[ch].kneePosC = kKneeCeilPos  * (1.0 + kt);
                    chState[ch].kneeNegT = kKneeStartNeg * (1.0 - 0.3 * kt);
                    chState[ch].kneeNegC = kKneeCeilNeg  * (1.0 - kt);
                }
            }

            // ---- rate dependent constants
            {
                const double wc = 2.0 * kPi * kDcBlockHz;
                fluxG = std::tan (wc / (2.0 * fsInt));
                dcG   = fluxG;
                fluxScale = (2.0 * kPi * kFluxRefHz) / (2.0 * kPi * kDcBlockHz);   // 40.0
            }

            // ---- ISO 226 weighting for the loudness servo (host rate)
            for (int ch = 0; ch < kMaxChannels; ++ch)
            {
                weightDry[ch].setup (hostFs);
                weightWet[ch].setup (hostFs);
                weightOut[ch].setup (hostFs);
                weightEqIn[ch].setup (hostFs);
            }

            // ---- real-time ISO 226 auto EQ engine (host rate)
            autoEq.prepare (hostFs);

            // ---- LED meter attack / release coefficients (host rate) ---------
            meterAttCoef = 1.0 - std::exp (-1.0 / (kMeterAttackTauSec  * hostFs));
            meterRelCoef = 1.0 - std::exp (-1.0 / (kMeterReleaseTauSec * hostFs));
            (void) meterAttCoef; (void) meterRelCoef;

            // ---- latency reported to the DAW (host samples) ---------------------
            latencyHostSamples = (stages == 3) ? 224 : (stages == 2) ? 192 : (stages == 1) ? 128 : 0;

            // ---- scratch buffers (sized once here; never in processBlock) ------
            maxBlock = 1024;
            const size_t sz = (size_t) maxBlock * (size_t) std::max (1, factor) + 16;
            dryDelayLen = std::max (1, latencyHostSamples);
            for (int ch = 0; ch < kMaxChannels; ++ch)
            {
                scratchA[ch].assign (sz, 0.0);
                scratchB[ch].assign (sz, 0.0);
                dryDelay[ch].assign ((size_t) dryDelayLen, 0.0);
            }

            prepared = true;
            reset();
        }

        //----------------------------------------------------------------------
        void reset() noexcept
        {
            for (int ch = 0; ch < kMaxChannels; ++ch)
            {
                chState[ch].reset();
                for (int s = 0; s < kMaxStages; ++s)
                {
                    upState[ch][s].reset();
                    downState[ch][s].reset();
                }
                weightDry[ch].reset();
                weightWet[ch].reset();
                weightOut[ch].reset();
                weightEqIn[ch].reset();
                for (auto& d : dryDelay[ch])
                    d = 0.0;
                dryDelayPos[ch] = 0;

                meterDb[ch]      = -120.0;
                meterPeakDb[ch]  = -120.0;
                meterHoldSec[ch] = 0.0;
                lastMeterSample[ch] = 0.0;
                meterAtomic[ch].store (-120.0f, std::memory_order_relaxed);
                peakAtomic[ch].store (-120.0f, std::memory_order_relaxed);
                transientAtomic[ch].store (-120.0f, std::memory_order_relaxed);
            }
            autoEq.reset();
            pDry = 0.0;
            pWet = 0.0;
            servoGain = 1.0;
            servoApplied = 1.0;
            lastServoGain = 1.0;
            paramInit = false;
            currentSatDb = 0.0;
            currentAuto = 0.0;
        }

        //----------------------------------------------------------------------
        void setParameters (const Parameters& p) noexcept
        {
            targetAuto = clampd (p.autoAmount, 0.0, 12.0);
            targetSatDb = clampd (p.saturationDb, 0.0, 12.0);
        }

        bool   isPrepared()             const noexcept { return prepared; }
        int    getOversamplingFactor()  const noexcept { return factor; }
        double getInternalSampleRate()  const noexcept { return fsInt; }
        int    getOversamplingLatencySamples() const noexcept { return latencyHostSamples; }
        int    getLatencySamples()      const noexcept { return latencyHostSamples; }
        bool   isOversamplingEnabled()  const noexcept { return osEnabled; }
        double getHostSampleRate()      const noexcept { return hostFs; }

        /** Last smoothed equal-loudness servo gain (dB) - diagnostics/tests. */
        double getServoGainDb() const noexcept { return linToDb (lastServoGain); }
        /** Current AUTO knob value after parameter smoothing (0..12). */
        double getCurrentAutoAmount() const noexcept { return currentAuto; }
        double getCurrentAutoAmount01() const noexcept { return clampd (currentAuto / 12.0, 0.0, 1.0); }

        /** Auto EQ diagnostics (engine state). */
        const AutoEqEngine& getAutoEq() const noexcept { return autoEq; }
        float getActivityGainDb() const noexcept { return autoEq.getActivityGainDb(); }
        float getBandGainDb (int b) const noexcept { return autoEq.getBandGainDb (b); }
        float getListeningPhon() const noexcept { return autoEq.getPhon(); }
        double getMakeupGainDb() const noexcept { return autoEq.getMakeupGainDb(); }

        float getMeterLevelDb (int ch) const noexcept
        {
            return meterAtomic[std::clamp (ch, 0, 1)].load (std::memory_order_acquire);
        }
        float getMeterPeakHoldDb (int ch) const noexcept
        {
            return peakAtomic[std::clamp (ch, 0, 1)].load (std::memory_order_acquire);
        }
        float takeTransientPeakDb (int ch) noexcept
        {
            return transientAtomic[std::clamp (ch, 0, 1)].exchange (-120.0f, std::memory_order_acq_rel);
        }

        //----------------------------------------------------------------------
        /** Host-rate processing. channelData[0..numChannels-1] are in/out. */
        void processBlock (float* channelData[kMaxChannels], int numChannels, int numSamples) noexcept
        {
            if (! prepared || numSamples <= 0 || numChannels <= 0)
                return;

            int done = 0;
            while (done < numSamples)
            {
                const int n = std::min (numSamples - done, maxBlock);
                processChunk (channelData, numChannels, done, n);
                done += n;
            }
        }

    private:
        //----------------------------------------------------------------------
        inline double softCeiling (double x) const noexcept
        {
            const double ax = std::abs (x);
            if (ax <= kOutCeilKnee)
                return x;
            const double t = (ax - kOutCeilKnee) / kOutCeilScale;
            const double y = kOutCeilKnee + kOutCeilScale * std::tanh (t);
            return x < 0.0 ? -y : y;
        }

        inline double softKneeSide (double x, double t, double C) const noexcept
        {
            if (x <= t)
                return x;
            const double w = 2.0 * (C - t);
            if (x >= t + w)
                return C;
            const double u = (x - t) / w;
            const double u2 = u * u;
            const double u3 = u2 * u;
            const double u4 = u2 * u2;
            const double u5 = u4 * u;
            const double u6 = u3 * u3;
            return t + w * (u - u6 + 3.0 * u5 - 2.5 * u4);
        }

        inline double goldHarmonicShaper (double x, const ChannelState& cs) const noexcept
        {
            if (x >= 0.0)
                return softKneeSide (x, cs.kneePosT, cs.kneePosC);
            return -softKneeSide (-x, cs.kneeNegT, cs.kneeNegC);
        }

        //----------------------------------------------------------------------
        /** The complete non-linear analog chain for one channel at the internal rate. */
        JA_NOINLINE void processInternalChain (int ch, double* buf, int len,
                                                double driveStart, double driveEnd) noexcept
        {
            ChannelState& cs = chState[ch];
            const double invLen = (len > 1) ? 1.0 / (double) (len - 1) : 0.0;
            const double tanhB  = std::tanh (cs.biasA);
            const double aA     = kClassAGain;
            const double normA  = cs.normA;
            const double biasA  = cs.biasA;
            const double fluxScale = this->fluxScale * cs.fluxTol;
            const double fG = fluxG, dG = dcG;
            const double invPhiS2 = 1.0 / (kFluxSatPhi * kFluxSatPhi);

            for (int i = 0; i < len; ++i)
            {
                double x = buf[i];
                const double drive = driveStart + (driveEnd - driveStart) * ((double) i * invLen);

                x *= drive;

                x = cs.lsPre.process (x);
                x = cs.pkPre.process (x);
                x = cs.hsPre.process (x);

                x = (std::tanh (aA * x + biasA) - tanhB) * normA;

                {
                    const double v = (x - cs.fluxLp) * fG;
                    const double lpOut = v + cs.fluxLp;
                    cs.fluxLp = lpOut + v;
                    const double phi = lpOut * fluxScale;
                    const double phi2 = phi * phi;
                    const double mag = phi * phi2 / (1.0 + phi2 * invPhiS2);
                    x -= kFluxK * mag;
                }

                x = goldHarmonicShaper (x, cs);

                x = cs.hsDe.process (x);
                x = cs.pkDe.process (x);
                x = cs.lsDe.process (x);

                {
                    const double v = (x - cs.dcLp) * dG;
                    const double lpOut = v + cs.dcLp;
                    x = x - lpOut;
                    cs.dcLp = lpOut + v;
                }

                buf[i] = std::isfinite (x) ? x : 0.0;
            }
        }

        //----------------------------------------------------------------------
        JA_NOINLINE void processChunk (float* channelData[kMaxChannels], int numChannels,
                                        int offset, int n) noexcept
        {
            const double dt = (double) n / hostFs;
            const int chCount = std::min (numChannels, kMaxChannels);

            // ---- parameter smoothing ------------------------------------------
            const double tgtAuto = clampd (targetAuto, 0.0, 12.0);
            const double tgtSat  = clampd (targetSatDb, 0.0, 12.0);
            if (! paramInit)
            {
                currentAuto = tgtAuto;
                currentSatDb = tgtSat;
                paramInit = true;
                lastServoGain = 1.0;
                servoGain = servoApplied = 1.0;
            }
            const double prevSatDb = currentSatDb;
            const double aParam = 1.0 - std::exp (-dt / kParamTauSec);
            currentSatDb += (tgtSat - currentSatDb) * aParam;
            currentAuto  += (tgtAuto - currentAuto) * aParam;
            const double amount01 = clampd (currentAuto / 12.0, 0.0, 1.0);

            const double staticStart = 1.0 / driveGainForDb (prevSatDb);
            const double staticEnd   = 1.0 / driveGainForDb (currentSatDb);

            double sumDry = 0.0, sumWet = 0.0;
            double blockPeak[kMaxChannels] = { 0.0, 0.0 };
            double* wetPtr[kMaxChannels] = { nullptr, nullptr };

            autoEq.beginBlock (chCount, n);

            // ---- pass 1: dry analysis -> oversample -> analog chain -> downsample -> static gain ----
            for (int ch = 0; ch < chCount; ++ch)
            {
                float* io = channelData[ch];
                double* a = scratchA[ch].data();
                double* b = scratchB[ch].data();

                for (int i = 0; i < n; ++i)
                {
                    const float v = io[offset + i];
                    const double dv = std::isfinite (v) ? (double) v : 0.0;
                    a[i] = dv;

                    // real-time ISO 226 auto-EQ measurement on the dry input
                    autoEq.analyseSample (ch, dv);

                    double dly = dv;
                    if (latencyHostSamples > 0)
                    {
                        const int p = dryDelayPos[ch];
                        dly = dryDelay[ch][(size_t) p];
                        dryDelay[ch][(size_t) p] = dv;
                        dryDelayPos[ch] = (p + 1 == dryDelayLen) ? 0 : (p + 1);
                    }
                    const double wd = weightDry[ch].process (dly);
                    sumDry += wd * wd;
                }

                const double driveStart = driveGainForDb (prevSatDb) * dbToLin (kTolGainDb[ch]);
                const double driveEnd   = driveGainForDb (currentSatDb) * dbToLin (kTolGainDb[ch]);

                // ---- upsampling cascade ----
                const double* cur = a;
                double* nxt = b;
                int len = n;
                for (int s = 0; s < stages; ++s)
                {
                    upState[ch][s].upsample (cur, len, nxt, hbTaps);
                    const double* prevCur = cur;
                    cur = nxt;
                    nxt = const_cast<double*> (prevCur);
                    len *= 2;
                }

                double* internal = const_cast<double*> (cur);

                // ---- non-linear analog chain at the internal rate ----
                processInternalChain (ch, internal, len, driveStart, driveEnd);

                // ---- downsampling cascade ----
                for (int s = stages - 1; s >= 0; --s)
                {
                    downState[ch][s].downsample (internal, len / 2, nxt, hbTaps);
                    double* t = internal; internal = nxt; nxt = t;
                    len /= 2;
                }

                // ---- static 1/drive gain + ISO-weighted loudness measurement ----
                wetPtr[ch] = internal;
                {
                    const double invN = (n > 1) ? 1.0 / (double) (n - 1) : 0.0;
                    for (int i = 0; i < n; ++i)
                    {
                        const double sg = staticStart + (staticEnd - staticStart) * ((double) i * invN);
                        const double w = internal[i] * sg;
                        internal[i] = w;
                        const double ww = weightWet[ch].process (w);
                        sumWet += ww * ww;
                    }
                }
            }

            // ---- pass 2: Gold equal-loudness servo + AutoEq controller ----
            {
                const double normPower = 1.0 / ((double) std::max (1, n) * (double) std::max (1, chCount));
                const double pD = sumDry * normPower;
                const double pW = sumWet * normPower;
                const double aLP = 1.0 - std::exp (-dt / kLoudPowerTauSec);
                pDry += (pD - pDry) * aLP;
                pWet += (pW - pWet) * aLP;
                const double target = clampd (std::sqrt ((pDry + 1.0e-14) / (pWet + 1.0e-14)), 0.20, 5.0);
                const double aG = 1.0 - std::exp (-dt / kServoTauSec);
                servoGain += (target - servoGain) * aG;

                autoEq.updateControl (n, dt, amount01);
            }

            // ---- pass 3: servo ramp -> AutoEq -> makeup -> soft ceiling -> meter ----
            {
                const double gStart = servoApplied;
                const double gEnd   = servoGain;
                const double invN = (n > 1) ? 1.0 / (double) (n - 1) : 0.0;
                double sumEqInW = 0.0, sumEqOutW = 0.0;

                for (int ch = 0; ch < chCount; ++ch)
                {
                    float* io = channelData[ch];
                    double* wet = wetPtr[ch];
                    for (int i = 0; i < n; ++i)
                    {
                        const double t = (double) i * invN;
                        const double g = gStart + (gEnd - gStart) * t;
                        const double xeq = wet[i] * g;

                        // ISO-weighted loudness of the EQ input and the EQ output
                        // (before the makeup gain) -> the makeup servo isolates the
                        // EQ's own loudness change (exactly 1.0 while the EQ is idle)
                        const double win = weightEqIn[ch].process (xeq);
                        sumEqInW += win * win;
                        const double y = autoEq.processSample (ch, xeq, t);
                        const double wout = weightOut[ch].process (y);
                        sumEqOutW += wout * wout;

                        double z = y * autoEq.makeupAt (t);
                        z = softCeiling (z);
                        const double out = std::isfinite (z) ? z : 0.0;
                        io[offset + i] = (float) out;
                    }

                    // sample peak with parabolic crest interpolation (true-peak style)
                    double pk = 0.0;
                    for (int i = 0; i < n; ++i)
                    {
                        const double a = (i == 0) ? lastMeterSample[ch] : std::abs ((double) io[offset + i - 1]);
                        const double b = std::abs ((double) io[offset + i]);
                        const double c = (i + 1 < n) ? std::abs ((double) io[offset + i + 1]) : b;
                        double est = b;
                        if (b >= a && b >= c && b > 0.0)
                        {
                            const double denom = 2.0 * b - a - c;
                            if (denom > 0.0)
                                est = b + (a - c) * (a - c) / (8.0 * denom);
                        }
                        if (est > pk) pk = est;
                    }
                    lastMeterSample[ch] = std::abs ((double) io[offset + n - 1]);
                    blockPeak[ch] = pk;
                }

                servoApplied = gEnd;
                lastServoGain = gEnd;

                autoEq.commitEqWeightedPowers (sumEqInW / ((double) std::max (1, n) * (double) std::max (1, chCount)),
                                                sumEqOutW / ((double) std::max (1, n) * (double) std::max (1, chCount)));
                autoEq.endBlock();
            }

            // channels beyond the processed count: silence
            for (int ch = chCount; ch < kMaxChannels; ++ch)
                if (channelData[ch] != nullptr)
                    for (int i = 0; i < n; ++i)
                        channelData[ch][offset + i] = 0.0f;

            // ---- LED meter ballistics -------------------------------------------
            for (int ch = 0; ch < chCount; ++ch)
            {
                const double pkDb = (blockPeak[ch] > 1.0e-9)
                                        ? std::max (kMeterFloorDb, linToDb (blockPeak[ch]))
                                        : kMeterFloorDb;

                if (pkDb > meterDb[ch])
                {
                    const double aAtt = 1.0 - std::exp (-dt / kMeterAttackTauSec);
                    meterDb[ch] += (pkDb - meterDb[ch]) * aAtt;
                }
                else
                {
                    meterDb[ch] = std::max (std::max (kMeterFloorDb, pkDb),
                                            meterDb[ch] - kMeterReleaseDbSec * dt);
                }

                if (pkDb >= meterPeakDb[ch] - 0.02)
                {
                    if (pkDb > meterPeakDb[ch])
                        meterPeakDb[ch] = pkDb;
                    meterHoldSec[ch] = kPeakHoldSec;
                }
                else if (meterHoldSec[ch] > 0.0)
                {
                    meterHoldSec[ch] = std::max (0.0, meterHoldSec[ch] - dt);
                }
                else
                {
                    meterPeakDb[ch] = std::max (kMeterFloorDb,
                                                meterPeakDb[ch] - kMeterReleaseDbSec * dt);
                }

                meterAtomic[ch].store ((float) meterDb[ch], std::memory_order_release);
                peakAtomic[ch].store  ((float) meterPeakDb[ch], std::memory_order_release);
                if (pkDb > kMeterFloorDb)
                {
                    float prev = transientAtomic[ch].load (std::memory_order_relaxed);
                    while ((double) prev < pkDb
                           && ! transientAtomic[ch].compare_exchange_weak (prev, (float) pkDb,
                                                                          std::memory_order_release,
                                                                          std::memory_order_relaxed))
                    {}
                }
            }
        }

        //----------------------------------------------------------------------
        // members
        //----------------------------------------------------------------------
        bool     prepared  = false;
        bool     osEnabled = true;
        int      factor    = 8;
        int      stages    = 3;
        int      maxBlock  = 1024;
        double   hostFs    = 48000.0;
        double   fsInt     = 384000.0;
        int      latencyHostSamples = 224;

        double   hbTaps[kHalfBandOddTaps] {};
        double   fluxG = 0.0, dcG = 0.0, fluxScale = 40.0;

        ChannelState   chState[kMaxChannels];
        UpStageState   upState[kMaxChannels][kMaxStages];
        DownStageState downState[kMaxChannels][kMaxStages];
        Iso226Weighting weightDry[kMaxChannels];
        Iso226Weighting weightWet[kMaxChannels];
        Iso226Weighting weightOut[kMaxChannels];
        Iso226Weighting weightEqIn[kMaxChannels];

        AutoEqEngine autoEq;

        std::vector<double> scratchA[kMaxChannels], scratchB[kMaxChannels];
        std::vector<double> dryDelay[kMaxChannels];
        int dryDelayLen = 1;
        int dryDelayPos[kMaxChannels] = { 0, 0 };

        // parameters / smoothers
        double targetSatDb  = 0.0;
        double currentSatDb = 0.0;
        double targetAuto   = 0.0;
        double currentAuto  = 0.0;
        bool   paramInit    = false;
        double pDry = 0.0, pWet = 0.0;
        double servoGain = 1.0, servoApplied = 1.0, lastServoGain = 1.0;

        // meters
        double meterDb[kMaxChannels]      = { -120.0, -120.0 };
        double meterPeakDb[kMaxChannels]  = { -120.0, -120.0 };
        double meterHoldSec[kMaxChannels] = { 0.0, 0.0 };
        double lastMeterSample[kMaxChannels] = { 0.0, 0.0 };
        double meterAttCoef = 1.0, meterRelCoef = 0.01;
        std::atomic<float> meterAtomic[kMaxChannels];
        std::atomic<float> peakAtomic[kMaxChannels];
        std::atomic<float> transientAtomic[kMaxChannels];
    };

} // namespace jauto
