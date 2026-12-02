<#
  Terrain Run (Windows): turn a music file into a game track (2026-11-29).
  Windows companion to prep_music.py, which needs ffmpeg and Python (neither is on this PC).

  Reads WAV / FLAC / OGG / AIFF through the libsndfile that ships with Unreal (Engine\Binaries\ThirdParty\libsndfile): nothing is
  downloaded or sent anywhere. Writes a 16-bit PCM WAV (mono stays mono, stereo stays stereo) at 48 kHz into
  Content\GroundTruthData\Audio\music\, with the integrated loudness set to -16 LUFS (ITU-R BS.1770-4 K-weighting with the EBU R128
  gates), the sample peak kept under -1.5 dBFS, and TPDF dither on the 16-bit requantise. Then it reads the written file back and
  reports what is really in it.

    powershell -ExecutionPolicy Bypass -File Unreal\GroundTruth\Audio\prep_music_win.ps1 -In "C:\path\take.flac" -Out rebel_base_loop.wav
      -Loop                 the file is already a seamless loop: a rate change then wraps around the seam, so it stays seamless
      -LoopFadeSeconds 3    the file is NOT a seamless loop: bake an equal-power loop seam (the tail is crossfaded into the head; the
                            file gets that much shorter)
      -TrimStartSeconds 2 -TrimEndSeconds 4   cut a fade-in / fade-out off first (a one-shot track), then make the loop from what is left
      -AnalyzeOnly          print the report (format, peak, clipping, loudness, loop seam) and write nothing;  -Envelope adds RMS per second
      -TargetLufs -16  -PeakCeilingDb -1.5  -Rate 48000   the defaults, matching audio.json's gains

  Needs Unreal Engine installed (for libsndfile). It never touches the Cesium ion token.
#>
[CmdletBinding()]
param(
  [Parameter(Mandatory = $true)][string]$In,
  [string]$Out = "",
  [double]$TargetLufs = -16.0,
  [double]$PeakCeilingDb = -1.5,
  [double]$TrimStartSeconds = 0.0,
  [double]$TrimEndSeconds = 0.0,
  [double]$LoopFadeSeconds = 0.0,
  [int]$Rate = 48000,
  [switch]$Loop,
  [switch]$AnalyzeOnly,
  [switch]$Envelope
)
$ErrorActionPreference = "Stop"

function Find-LibSndfile {
  $roots = @()
  if ($env:UE_ROOT) { $roots += $env:UE_ROOT }
  $reg = "HKLM:\SOFTWARE\EpicGames\Unreal Engine\5.8"
  if (Test-Path $reg) { $d = (Get-ItemProperty $reg).InstalledDirectory; if ($d) { $roots += $d } }
  $roots += "C:\Program Files\Epic Games\UE_5.8"
  foreach ($r in $roots) {
    $dir = Join-Path $r "Engine\Binaries\ThirdParty\libsndfile\Win64"
    if (Test-Path (Join-Path $dir "libsndfile-1.dll")) { return $dir }
  }
  throw "libsndfile-1.dll not found under any Unreal 5.8 install (set UE_ROOT)."
}

if (-not (Test-Path -LiteralPath $In)) { throw "Input not found: $In" }
$In = (Resolve-Path -LiteralPath $In).Path
$musicDir = Join-Path (Split-Path -Parent $PSScriptRoot) "Content\GroundTruthData\Audio\music"
if (-not $AnalyzeOnly) {
  if (-not $Out) { throw "Pass -Out <name.wav> (written into $musicDir) or use -AnalyzeOnly." }
  if ($Out -notmatch '^[A-Za-z0-9_\-]+\.wav$') { throw "-Out must be a plain file name like rebel_base_loop.wav" }
  New-Item -ItemType Directory -Force $musicDir | Out-Null
}
$env:PATH = (Find-LibSndfile) + ";" + $env:PATH

$source = @'
using System;
using System.IO;
using System.Runtime.InteropServices;
using System.Text;

public static class GTMusicPrep
{
    [StructLayout(LayoutKind.Sequential)]
    struct SFInfo { public long Frames; public int SampleRate; public int Channels; public int Format; public int Sections; public int Seekable; }

    [DllImport("libsndfile-1.dll", CallingConvention = CallingConvention.Cdecl, CharSet = CharSet.Unicode, EntryPoint = "sf_wchar_open")]
    static extern IntPtr SfOpenW(string path, int mode, ref SFInfo info);
    [DllImport("libsndfile-1.dll", CallingConvention = CallingConvention.Cdecl, CharSet = CharSet.Ansi, EntryPoint = "sf_open")]
    static extern IntPtr SfOpen(string path, int mode, ref SFInfo info);
    [DllImport("libsndfile-1.dll", CallingConvention = CallingConvention.Cdecl, EntryPoint = "sf_readf_float")]
    static extern long SfReadFrames(IntPtr file, float[] buffer, long frames);
    [DllImport("libsndfile-1.dll", CallingConvention = CallingConvention.Cdecl, EntryPoint = "sf_close")]
    static extern int SfClose(IntPtr file);
    [DllImport("libsndfile-1.dll", CallingConvention = CallingConvention.Cdecl, EntryPoint = "sf_strerror")]
    static extern IntPtr SfError(IntPtr file);

    const int ReadMode = 0x10;

    static string FormatName(int format)
    {
        string major;
        switch (format & 0x0FFF0000)
        {
            case 0x010000: major = "WAV"; break;
            case 0x020000: major = "AIFF"; break;
            case 0x170000: major = "FLAC"; break;
            case 0x200000: major = "OGG"; break;
            default: major = "format 0x" + (format & 0x0FFF0000).ToString("X"); break;
        }
        string sub;
        switch (format & 0xFFFF)
        {
            case 0x0001: sub = "PCM 8-bit"; break;
            case 0x0002: sub = "PCM 16-bit"; break;
            case 0x0003: sub = "PCM 24-bit"; break;
            case 0x0004: sub = "PCM 32-bit"; break;
            case 0x0006: sub = "float 32-bit"; break;
            case 0x0060: sub = "Vorbis"; break;
            default: sub = "subtype 0x" + (format & 0xFFFF).ToString("X"); break;
        }
        return major + " " + sub;
    }

    static float[][] Decode(string path, out int rate, out string formatName)
    {
        SFInfo info = new SFInfo();
        IntPtr f;
        try { f = SfOpenW(path, ReadMode, ref info); }
        catch (EntryPointNotFoundException) { f = SfOpen(path, ReadMode, ref info); }
        if (f == IntPtr.Zero)
            throw new InvalidOperationException("libsndfile could not open " + path + ": " + Marshal.PtrToStringAnsi(SfError(IntPtr.Zero)));
        rate = info.SampleRate;
        formatName = FormatName(info.Format);
        int ch = info.Channels;
        if (ch < 1 || ch > 2) { SfClose(f); throw new InvalidOperationException("Only mono and stereo are supported (this file has " + ch + " channels)."); }
        long frames = info.Frames;
        float[] inter = new float[frames * ch];
        long got = SfReadFrames(f, inter, frames);
        SfClose(f);
        if (got != frames) throw new InvalidOperationException("Short read: " + got + " of " + frames + " frames.");
        float[][] x = new float[ch][];
        for (int c = 0; c < ch; c++) x[c] = new float[frames];
        for (long i = 0; i < frames; i++) for (int c = 0; c < ch; c++) x[c][i] = inter[i * ch + c];
        return x;
    }

    static float Clamp(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }

    // ---- loop seam: the tail is crossfaded into the head (equal power); the result is Fade frames shorter and wraps without a jump ----
    static float[][] BakeLoopFade(float[][] x, int fade)
    {
        long n = x[0].Length;
        if (fade <= 0 || fade * 2 > n) throw new InvalidOperationException("Loop fade does not fit the file.");
        long m = n - fade;
        float[][] y = new float[x.Length][];
        for (int c = 0; c < x.Length; c++)
        {
            y[c] = new float[m];
            Array.Copy(x[c], y[c], m);
            for (int i = 0; i < fade; i++)
            {
                double t = (i + 0.5) / fade;
                double wIn = Math.Sin(t * Math.PI / 2.0), wOut = Math.Cos(t * Math.PI / 2.0);
                y[c][i] = (float)(x[c][i] * wIn + x[c][n - fade + i] * wOut);
            }
        }
        return y;
    }

    // ---- windowed-sinc resampler (64 taps, Kaiser beta 8, 0.95 of the lower Nyquist), exact per-phase table ----
    static double Bessel0(double x)
    {
        double sum = 1.0, term = 1.0, q = x * x / 4.0;
        for (int k = 1; k < 80; k++) { term *= q / ((double)k * k); sum += term; if (term < 1e-14 * sum) break; }
        return sum;
    }
    static int Gcd(int a, int b) { while (b != 0) { int t = a % b; a = b; b = t; } return a; }

    static float[][] Resample(float[][] x, int inRate, int outRate, bool circular)
    {
        if (inRate == outRate) return x;
        int g = Gcd(inRate, outRate);
        int up = outRate / g, down = inRate / g;
        const int Half = 32;
        const int Taps = Half * 2;
        const double Beta = 8.0;
        double cutoff = Math.Min(1.0, (double)outRate / inRate) * 0.95;
        double i0Beta = Bessel0(Beta);
        float[] table = new float[up * Taps];
        for (int p = 0; p < up; p++)
        {
            double frac = (double)p / up, sum = 0.0;
            double[] tmp = new double[Taps];
            for (int k = 0; k < Taps; k++)
            {
                double d = frac - (k - (Half - 1));
                double a = cutoff * d;
                double sinc = Math.Abs(a) < 1e-12 ? 1.0 : Math.Sin(Math.PI * a) / (Math.PI * a);
                double r = d / Half;
                double win = Math.Abs(r) >= 1.0 ? 0.0 : Bessel0(Beta * Math.Sqrt(1.0 - r * r)) / i0Beta;
                tmp[k] = cutoff * sinc * win;
                sum += tmp[k];
            }
            for (int k = 0; k < Taps; k++) table[p * Taps + k] = (float)(tmp[k] / sum);
        }
        long inN = x[0].Length;
        long outN = (long)((double)inN * outRate / inRate);
        float[][] y = new float[x.Length][];
        for (int c = 0; c < x.Length; c++)
        {
            float[] src = x[c];
            float[] dst = new float[outN];
            for (long n = 0; n < outN; n++)
            {
                long num = n * down;
                long i0 = num / up;
                int p = (int)(num % up);
                double acc = 0.0;
                long b = i0 - (Half - 1);
                int tb = p * Taps;
                for (int k = 0; k < Taps; k++)
                {
                    long idx = b + k;
                    if (circular) { idx %= inN; if (idx < 0) idx += inN; }
                    else if (idx < 0 || idx >= inN) continue;
                    acc += src[idx] * table[tb + k];
                }
                dst[n] = (float)acc;
            }
            y[c] = dst;
        }
        return y;
    }

    // ---- ITU-R BS.1770-4 K-weighting + EBU R128 integrated loudness ----
    struct Biquad
    {
        public double B0, B1, B2, A1, A2;
        public double Run(double v, ref double z1, ref double z2)
        {
            double o = B0 * v + z1;
            z1 = B1 * v - A1 * o + z2;
            z2 = B2 * v - A2 * o;
            return o;
        }
    }
    static Biquad HighShelf(int rate)
    {
        double G = 3.999843853973347, Q = 0.7071752369554196, fc = 1681.9744509555319;
        double A = Math.Pow(10.0, G / 40.0), w0 = 2.0 * Math.PI * fc / rate, alpha = Math.Sin(w0) / (2.0 * Q), cw = Math.Cos(w0), sA = Math.Sqrt(A);
        double a0 = (A + 1) - (A - 1) * cw + 2 * sA * alpha;
        Biquad b = new Biquad();
        b.B0 = A * ((A + 1) + (A - 1) * cw + 2 * sA * alpha) / a0;
        b.B1 = -2.0 * A * ((A - 1) + (A + 1) * cw) / a0;
        b.B2 = A * ((A + 1) + (A - 1) * cw - 2 * sA * alpha) / a0;
        b.A1 = 2.0 * ((A - 1) - (A + 1) * cw) / a0;
        b.A2 = ((A + 1) - (A - 1) * cw - 2 * sA * alpha) / a0;
        return b;
    }
    static Biquad HighPass(int rate)
    {
        double Q = 0.5003270373253953, fc = 38.13547087613982;
        double K = Math.Tan(Math.PI * fc / rate), den = 1.0 + K / Q + K * K;
        Biquad b = new Biquad();
        b.B0 = 1.0; b.B1 = -2.0; b.B2 = 1.0;
        b.A1 = 2.0 * (K * K - 1.0) / den;
        b.A2 = (1.0 - K / Q + K * K) / den;
        return b;
    }
    static double IntegratedLufs(float[][] x, int rate)
    {
        int chans = x.Length;
        long n = x[0].Length;
        int block = (int)Math.Round(0.4 * rate), hop = (int)Math.Round(0.1 * rate);
        if (n < block) return double.NegativeInfinity;
        Biquad shelf = HighShelf(rate), hp = HighPass(rate);
        double[][] cum = new double[chans][];
        for (int c = 0; c < chans; c++)
        {
            cum[c] = new double[n + 1];
            double s1 = 0, s2 = 0, h1 = 0, h2 = 0, acc = 0;
            float[] src = x[c];
            for (long i = 0; i < n; i++)
            {
                double v = shelf.Run(src[i], ref s1, ref s2);
                v = hp.Run(v, ref h1, ref h2);
                acc += v * v;
                cum[c][i + 1] = acc;
            }
        }
        long blocks = (n - block) / hop + 1;
        double[] z = new double[blocks];
        for (long j = 0; j < blocks; j++)
        {
            long s = j * hop;
            double sum = 0;
            for (int c = 0; c < chans; c++) sum += (cum[c][s + block] - cum[c][s]) / block;
            z[j] = sum;
        }
        double absGate = Math.Pow(10.0, (-70.0 + 0.691) / 10.0);
        double tot = 0; long cnt = 0;
        for (long j = 0; j < blocks; j++) if (z[j] > absGate) { tot += z[j]; cnt++; }
        if (cnt == 0) return double.NegativeInfinity;
        double relGate = (tot / cnt) * Math.Pow(10.0, -1.0);   // -10 LU
        double tot2 = 0; long cnt2 = 0;
        for (long j = 0; j < blocks; j++) if (z[j] > absGate && z[j] > relGate) { tot2 += z[j]; cnt2++; }
        if (cnt2 == 0) return double.NegativeInfinity;
        return -0.691 + 10.0 * Math.Log10(tot2 / cnt2);
    }

    static double PeakDb(float[][] x)
    {
        double p = 0;
        for (int c = 0; c < x.Length; c++) { float[] s = x[c]; for (long i = 0; i < s.Length; i++) { double a = Math.Abs(s[i]); if (a > p) p = a; } }
        return p <= 0 ? double.NegativeInfinity : 20.0 * Math.Log10(p);
    }
    static double RmsDb(float[][] x, long from, long count)
    {
        double acc = 0; long n = 0;
        for (int c = 0; c < x.Length; c++) for (long i = from; i < from + count && i < x[c].Length; i++) { acc += (double)x[c][i] * x[c][i]; n++; }
        return n == 0 || acc <= 0 ? double.NegativeInfinity : 10.0 * Math.Log10(acc / n);
    }

    // Wrap smoothness: the step from the last frame to the first, against the typical step at the end of the file (1 = a smooth wrap; much more = a click).
    static string SeamReport(float[][] x, int rate)
    {
        long n = x[0].Length;
        long tail = Math.Min(n - 1, 4096);
        double worstRatio = 0;
        double jumpMax = 0;
        for (int c = 0; c < x.Length; c++)
        {
            double jump = Math.Abs((double)x[c][0] - x[c][n - 1]);
            double acc = 0;
            for (long i = n - tail; i < n - 1; i++) { double d = (double)x[c][i + 1] - x[c][i]; acc += d * d; }
            double rms = Math.Sqrt(acc / (tail - 1));
            double ratio = jump / Math.Max(rms, 1e-9);
            if (ratio > worstRatio) worstRatio = ratio;
            if (jump > jumpMax) jumpMax = jump;
        }
        long edge = (long)(0.05 * rate), half = (long)(0.5 * rate);
        StringBuilder sb = new StringBuilder();
        sb.AppendFormat("  loop seam: wrap step {0:F5} full scale = {1:F1}x the typical sample step ({2})\n", jumpMax, worstRatio, worstRatio < 6 ? "smooth" : "a jump, would click without a crossfade");
        sb.AppendFormat("  level at the ends: first 50 ms {0:F1} dB, last 50 ms {1:F1} dB, first 0.5 s {2:F1} dB, last 0.5 s {3:F1} dB, whole file {4:F1} dB (RMS)\n",
            RmsDb(x, 0, edge), RmsDb(x, n - edge, edge), RmsDb(x, 0, half), RmsDb(x, n - half, half), RmsDb(x, 0, n));
        return sb.ToString();
    }

    // Samples at (or within a hair of) full scale: a hot master that was clipped stays distorted however far it is turned down.
    static string ClipReport(float[][] x)
    {
        long n = 0, total = 0;
        for (int c = 0; c < x.Length; c++) { float[] s = x[c]; for (long i = 0; i < s.Length; i++) { total++; if (Math.Abs(s[i]) >= 0.99990f) n++; } }
        return string.Format("  samples at full scale: {0} of {1} ({2:F4} %)\n", n, total, 100.0 * n / Math.Max(1, total));
    }

    // RMS in 1-second windows (dB): the shape of the track over time, to find fades and a steady body for a loop.
    static string EnvelopeReport(float[][] x, int rate)
    {
        long n = x[0].Length;
        StringBuilder sb = new StringBuilder("  RMS per second (dB):");
        for (long s = 0; s < n; s += rate)
        {
            double db = RmsDb(x, s, Math.Min(rate, n - s));
            sb.Append(' ').Append(double.IsNegativeInfinity(db) ? "-inf" : db.ToString("F0"));
        }
        return sb.ToString() + "\n";
    }

    // Cuts frames off the head and tail (the fade-in and fade-out of a one-shot track) before it becomes a loop.
    static float[][] Trim(float[][] x, long headFrames, long tailFrames)
    {
        long n = x[0].Length, m = n - headFrames - tailFrames;
        if (headFrames < 0 || tailFrames < 0 || m < 2) throw new InvalidOperationException("Trim does not fit the file.");
        float[][] y = new float[x.Length][];
        for (int c = 0; c < x.Length; c++) { y[c] = new float[m]; Array.Copy(x[c], headFrames, y[c], 0, m); }
        return y;
    }

    static void WriteWav16(string path, float[][] x, int rate, double gain)
    {
        int ch = x.Length;
        long n = x[0].Length;
        long dataBytes = n * ch * 2;
        uint seed = 0x9E3779B9u;
        using (FileStream fs = new FileStream(path, FileMode.Create, FileAccess.Write))
        using (BinaryWriter w = new BinaryWriter(fs))
        {
            w.Write(Encoding.ASCII.GetBytes("RIFF")); w.Write((uint)(36 + dataBytes)); w.Write(Encoding.ASCII.GetBytes("WAVE"));
            w.Write(Encoding.ASCII.GetBytes("fmt ")); w.Write((uint)16); w.Write((ushort)1); w.Write((ushort)ch); w.Write((uint)rate);
            w.Write((uint)(rate * ch * 2)); w.Write((ushort)(ch * 2)); w.Write((ushort)16);
            w.Write(Encoding.ASCII.GetBytes("data")); w.Write((uint)dataBytes);
            byte[] buf = new byte[1 << 16];
            int fill = 0;
            for (long i = 0; i < n; i++)
            {
                for (int c = 0; c < ch; c++)
                {
                    seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5;
                    double r1 = (seed & 0xFFFFFF) / 16777216.0;
                    seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5;
                    double r2 = (seed & 0xFFFFFF) / 16777216.0;
                    double v = x[c][i] * gain * 32767.0 + (r1 - r2);   // TPDF dither, +-1 LSB
                    long q = (long)Math.Round(v);
                    if (q > 32767) q = 32767; else if (q < -32768) q = -32768;
                    buf[fill++] = (byte)(q & 0xFF); buf[fill++] = (byte)((q >> 8) & 0xFF);
                    if (fill == buf.Length) { w.Write(buf, 0, fill); fill = 0; }
                }
            }
            if (fill > 0) w.Write(buf, 0, fill);
        }
    }

    public static string Run(string input, string output, double targetLufs, double ceilingDb, double trimStartSeconds, double trimEndSeconds, double loopFadeSeconds, int outRate, bool loop, bool analyzeOnly, bool envelope)
    {
        StringBuilder sb = new StringBuilder();
        int rate; string fmt;
        float[][] x = Decode(input, out rate, out fmt);
        long frames = x[0].Length;
        sb.AppendFormat("{0}\n  {1}, {2} Hz, {3} ch, {4:F2} s ({5} frames)\n", input, fmt, rate, x.Length, (double)frames / rate, frames);
        sb.AppendFormat("  source peak {0:F2} dBFS, integrated loudness {1:F2} LUFS (at {2} Hz)\n", PeakDb(x), IntegratedLufs(x, rate), rate);
        sb.Append(ClipReport(x));
        sb.Append(SeamReport(x, rate));
        if (envelope) sb.Append(EnvelopeReport(x, rate));
        if (trimStartSeconds > 0 || trimEndSeconds > 0)
        {
            x = Trim(x, (long)Math.Round(trimStartSeconds * rate), (long)Math.Round(trimEndSeconds * rate));
            sb.AppendFormat("  trimmed {0:F2} s off the head and {1:F2} s off the tail: now {2:F2} s\n", trimStartSeconds, trimEndSeconds, (double)x[0].Length / rate);
        }
        if (loopFadeSeconds > 0)
        {
            int fade = (int)Math.Round(loopFadeSeconds * rate);
            x = BakeLoopFade(x, fade);
            sb.AppendFormat("  baked a {0:F1} s equal-power loop seam: now {1:F2} s\n", loopFadeSeconds, (double)x[0].Length / rate);
            sb.Append(SeamReport(x, rate));
            if (envelope) sb.Append(EnvelopeReport(x, rate));
        }
        if (analyzeOnly) return sb.ToString();

        if (rate != outRate)
        {
            x = Resample(x, rate, outRate, loop || loopFadeSeconds > 0);
            sb.AppendFormat("  resampled {0} -> {1} Hz (64-tap Kaiser sinc{2})\n", rate, outRate, (loop || loopFadeSeconds > 0) ? ", wrapped around the loop seam" : "");
        }
        double lufs = IntegratedLufs(x, outRate), peak = PeakDb(x);
        double gainDb = targetLufs - lufs, limit = ceilingDb - peak;
        bool limited = gainDb > limit;
        if (limited) gainDb = limit;
        sb.AppendFormat("  gain {0:+0.00;-0.00} dB to reach {1:F1} LUFS{2}\n", gainDb, targetLufs, limited ? " (limited by the " + ceilingDb.ToString("F1") + " dBFS peak ceiling)" : "");
        WriteWav16(output, x, outRate, Math.Pow(10.0, gainDb / 20.0));

        int r2; string f2;
        float[][] back = Decode(output, out r2, out f2);
        sb.AppendFormat("wrote {0}\n  {1}, {2} Hz, {3} ch, {4:F2} s, {5:F1} MB\n", output, f2, r2, back.Length, (double)back[0].Length / r2, new FileInfo(output).Length / 1048576.0);
        sb.AppendFormat("  read back: peak {0:F2} dBFS, integrated loudness {1:F2} LUFS\n", PeakDb(back), IntegratedLufs(back, r2));
        sb.Append(SeamReport(back, r2));
        return sb.ToString();
    }
}
'@

Add-Type -TypeDefinition $source -Language CSharp
$outPath = if ($Out) { Join-Path $musicDir $Out } else { "" }
Write-Output ([GTMusicPrep]::Run($In, $outPath, $TargetLufs, $PeakCeilingDb, $TrimStartSeconds, $TrimEndSeconds, $LoopFadeSeconds, $Rate, [bool]$Loop, [bool]$AnalyzeOnly, [bool]$Envelope))
