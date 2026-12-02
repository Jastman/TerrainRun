<#
  Terrain Run: turns an aircraft showcase render on a flat colour backdrop into a transparent PNG for the mission-select ("character select") portrait.

  Windows PowerShell 5.1 (System.Drawing). Written for the Windows build; not used by the game at run time.

  powershell -ExecutionPolicy Bypass -File Key-AircraftPortrait.ps1 -In render.png -Out Content\GroundTruthData\UI\Aircraft\PETREL.png

  How it works
    * The backdrop colour is SAMPLED from the four corners of the render (tone mapping makes the colour in the file differ from the colour you asked the game for),
      so the render must keep every corner clear of the aircraft. The script stops if the corners disagree (an uneven backdrop cannot be keyed).
    * Each pixel's distance from the backdrop (0..1, RMS over the colour channels) becomes alpha: at or below -Low it is backdrop, at or above -High it is aircraft,
      smooth in between. Edge pixels are un-mixed (the backdrop share is removed from their colour), so there is no coloured fringe.
    * Transparent pixels get the colour of the nearest aircraft pixel (a few passes) so bilinear filtering in the game never pulls in a backdrop colour.
    * The result is cropped to the aircraft plus -Pad pixels and scaled down to -MaxWidth if wider.
  Pick a backdrop colour that is not on the aircraft (they are grey / white / black with orange: use a green or a magenta, not orange, red or grey).
#>
param(
  [Parameter(Mandatory)][string]$In,
  [Parameter(Mandatory)][string]$Out,
  [string]$Matte = '',
  [double]$Low = 0.06,
  [double]$High = 0.20,
  [int]$Pad = 24,
  [int]$MaxWidth = 1280,
  [double]$CornerTolerance = 0.06
)
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing
if (-not ('GTPortraitKey' -as [type])) {
Add-Type -ReferencedAssemblies System.Drawing -TypeDefinition @'
using System;
using System.Drawing;
using System.Drawing.Drawing2D;
using System.Drawing.Imaging;
using System.Runtime.InteropServices;

public static class GTPortraitKey
{
    static double Smooth(double t) { if (t <= 0) return 0; if (t >= 1) return 1; return t * t * (3 - 2 * t); }

    static double[] CornerColour(byte[] p, int w, int h, int stride, double cornerTol, out double spread)
    {
        int patch = Math.Max(4, Math.Min(w, h) / 40);
        double[][] cs = new double[4][];
        int[][] origin = new int[][] { new int[] { 0, 0 }, new int[] { w - patch, 0 }, new int[] { 0, h - patch }, new int[] { w - patch, h - patch } };
        for (int c = 0; c < 4; c++)
        {
            double r = 0, g = 0, b = 0; int n = 0;
            for (int y = origin[c][1]; y < origin[c][1] + patch; y++)
                for (int x = origin[c][0]; x < origin[c][0] + patch; x++)
                { int i = y * stride + x * 4; b += p[i]; g += p[i + 1]; r += p[i + 2]; n++; }
            cs[c] = new double[] { r / n / 255.0, g / n / 255.0, b / n / 255.0 };
        }
        double[] bg = new double[3];
        for (int k = 0; k < 3; k++) bg[k] = (cs[0][k] + cs[1][k] + cs[2][k] + cs[3][k]) / 4.0;
        spread = 0;
        for (int c = 0; c < 4; c++)
        {
            double dd = Math.Sqrt(((cs[c][0] - bg[0]) * (cs[c][0] - bg[0]) + (cs[c][1] - bg[1]) * (cs[c][1] - bg[1]) + (cs[c][2] - bg[2]) * (cs[c][2] - bg[2])) / 3.0);
            if (dd > spread) spread = dd;
        }
        if (spread > cornerTol)
            throw new Exception(string.Format("The four corners are not one colour (spread {0:F3} > {1:F3}); the backdrop is uneven or the aircraft reaches a corner. Re-render with a flat backdrop / larger -GTAvisZoom.", spread, cornerTol));
        return bg;
    }
    public static string Run(string inPath, string mattePath, string outPath, double low, double high, int pad, int maxWidth, double cornerTol)
    {
        int w, h, stride;
        byte[] px;
        using (Bitmap src = new Bitmap(inPath))
        {
            w = src.Width; h = src.Height;
            BitmapData d = src.LockBits(new Rectangle(0, 0, w, h), ImageLockMode.ReadOnly, PixelFormat.Format32bppArgb);
            stride = d.Stride;
            px = new byte[stride * h];
            Marshal.Copy(d.Scan0, px, 0, px.Length);
            src.UnlockBits(d);
        }
        // Optional matte picture: the same view rendered with a brighter backdrop. The alpha comes from it (a dark picture cannot tell near-black parts from a dark sky);
        // the colours come from the main picture.
        byte[] mp = px;
        if (!string.IsNullOrEmpty(mattePath))
        {
            using (Bitmap msrc = new Bitmap(mattePath))
            {
                if (msrc.Width != w || msrc.Height != h) throw new Exception("The matte picture is not the same size as the colour picture.");
                BitmapData md = msrc.LockBits(new Rectangle(0, 0, w, h), ImageLockMode.ReadOnly, PixelFormat.Format32bppArgb);
                mp = new byte[md.Stride * h];
                Marshal.Copy(md.Scan0, mp, 0, mp.Length);
                msrc.UnlockBits(md);
            }
        }

        // Backdrop = mean of four corner patches; refuse to key if the corners disagree.
        double spread;
        double[] bg = CornerColour(px, w, h, stride, cornerTol, out spread);
        double spreadM;
        double[] bgM = ReferenceEquals(mp, px) ? bg : CornerColour(mp, w, h, stride, cornerTol, out spreadM);

        // Alpha + un-mix.
        byte[] outpx = new byte[stride * h];
        bool[] filled = new bool[w * h];
        int minX = w, minY = h, maxX = -1, maxY = -1;
        for (int y = 0; y < h; y++)
        {
            for (int x = 0; x < w; x++)
            {
                int i = y * stride + x * 4;
                double b = px[i] / 255.0, g = px[i + 1] / 255.0, r = px[i + 2] / 255.0;
                double mb = mp[i] / 255.0, mg = mp[i + 1] / 255.0, mr = mp[i + 2] / 255.0;
                double dist = Math.Sqrt(((mr - bgM[0]) * (mr - bgM[0]) + (mg - bgM[1]) * (mg - bgM[1]) + (mb - bgM[2]) * (mb - bgM[2])) / 3.0);
                double a = Smooth((dist - low) / (high - low));
                if (a < 0.02) { continue; }
                double fr = r, fg = g, fb = b;
                if (a < 1.0)
                {
                    fr = (r - (1 - a) * bg[0]) / a; fg = (g - (1 - a) * bg[1]) / a; fb = (b - (1 - a) * bg[2]) / a;
                    fr = Math.Max(0, Math.Min(1, fr)); fg = Math.Max(0, Math.Min(1, fg)); fb = Math.Max(0, Math.Min(1, fb));
                }
                outpx[i] = (byte)Math.Round(fb * 255); outpx[i + 1] = (byte)Math.Round(fg * 255); outpx[i + 2] = (byte)Math.Round(fr * 255); outpx[i + 3] = (byte)Math.Round(a * 255);
                filled[y * w + x] = true;
                if (a > 0.04) { if (x < minX) minX = x; if (x > maxX) maxX = x; if (y < minY) minY = y; if (y > maxY) maxY = y; }
            }
        }
        if (maxX < 0) throw new Exception("Nothing left after keying: the whole picture matched the backdrop colour.");

        // Bleed colour into the transparent pixels next to the aircraft (a few passes).
        for (int pass = 0; pass < 4; pass++)
        {
            bool[] next = (bool[])filled.Clone();
            for (int y = 0; y < h; y++)
                for (int x = 0; x < w; x++)
                {
                    if (filled[y * w + x]) continue;
                    int sr = 0, sg = 0, sb = 0, n = 0;
                    for (int dy = -1; dy <= 1; dy++)
                        for (int dx = -1; dx <= 1; dx++)
                        {
                            int xx = x + dx, yy = y + dy;
                            if (xx < 0 || yy < 0 || xx >= w || yy >= h || !filled[yy * w + xx]) continue;
                            int j = yy * stride + xx * 4; sb += outpx[j]; sg += outpx[j + 1]; sr += outpx[j + 2]; n++;
                        }
                    if (n == 0) continue;
                    int i = y * stride + x * 4;
                    outpx[i] = (byte)(sb / n); outpx[i + 1] = (byte)(sg / n); outpx[i + 2] = (byte)(sr / n); outpx[i + 3] = 0;
                    next[y * w + x] = true;
                }
            filled = next;
        }

        // Crop to the aircraft + padding.
        int cx0 = Math.Max(0, minX - pad), cy0 = Math.Max(0, minY - pad), cx1 = Math.Min(w - 1, maxX + pad), cy1 = Math.Min(h - 1, maxY + pad);
        int cw = cx1 - cx0 + 1, ch = cy1 - cy0 + 1;
        using (Bitmap full = new Bitmap(w, h, PixelFormat.Format32bppArgb))
        {
            BitmapData od = full.LockBits(new Rectangle(0, 0, w, h), ImageLockMode.WriteOnly, PixelFormat.Format32bppArgb);
            if (od.Stride == stride) Marshal.Copy(outpx, 0, od.Scan0, outpx.Length);
            else for (int y = 0; y < h; y++) Marshal.Copy(outpx, y * stride, new IntPtr(od.Scan0.ToInt64() + (long)y * od.Stride), w * 4);
            full.UnlockBits(od);
            int tw = cw, th = ch;
            if (tw > maxWidth) { th = (int)Math.Round(ch * (double)maxWidth / cw); tw = maxWidth; }
            using (Bitmap dst = new Bitmap(tw, th, PixelFormat.Format32bppArgb))
            {
                using (Graphics gr = Graphics.FromImage(dst))
                {
                    gr.Clear(Color.Transparent);
                    gr.InterpolationMode = InterpolationMode.HighQualityBicubic;
                    gr.PixelOffsetMode = PixelOffsetMode.HighQuality;
                    gr.CompositingMode = CompositingMode.SourceCopy;
                    gr.DrawImage(full, new Rectangle(0, 0, tw, th), new Rectangle(cx0, cy0, cw, ch), GraphicsUnit.Pixel);
                }
                dst.Save(outPath, ImageFormat.Png);
            }
            return string.Format("backdrop rgb=({0:F3},{1:F3},{2:F3}) corner spread={3:F3}  crop {4}x{5} -> {6}x{7}{8}", bg[0], bg[1], bg[2], spread, cw, ch, tw, th, ReferenceEquals(mp, px) ? "" : "  (alpha from the matte picture)");
        }
    }
}
'@
}

$inFull = (Resolve-Path -LiteralPath $In).Path
$outDir = Split-Path -Parent $Out
if ($outDir -and -not (Test-Path -LiteralPath $outDir)) { New-Item -ItemType Directory -Force $outDir | Out-Null }
$outFull = Join-Path (Resolve-Path -LiteralPath $outDir).Path (Split-Path -Leaf $Out)
$matteFull = if ($Matte) { (Resolve-Path -LiteralPath $Matte).Path } else { '' }
$msg = [GTPortraitKey]::Run($inFull, $matteFull, $outFull, $Low, $High, $Pad, $MaxWidth, $CornerTolerance)
Write-Host "Keyed $inFull"
Write-Host "  -> $outFull"
Write-Host "  $msg"
