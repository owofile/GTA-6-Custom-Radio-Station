# BUG A 根因复现器：弹窗封面 R/B 通道交换（像素级验证）
#
# 按插件完整管线逐像素重算：WIC 等价中心方形裁剪 -> custom_logo_decode_memory 双线性 -> 256 ->
# composite_cover 双线性 -> 93 -> 与背景(18,18,24) alpha 合成，然后与游戏实际生成的卡片 PNG 对比。
# R/B 交换版 MAD(bug)=0（逐字节全等）证明根因是 RGBA 封面被直写进 BGRA DIB；正确合成版 MAD 显著非零。
# 修复见 src/nowplaying.cpp composite_cover()。
#
# 用法：
#   powershell -File covercheck.ps1 [cover] [card]
#   例：powershell -File covercheck.ps1 <游戏>\bin\plugins\gta6-custom-radio\default_cover.png <游戏>\bin\scripts\playlist_7.png
param(
    [string]$Cover = "D:\game\shinen-amd\bin\plugins\gta6-custom-radio\default_cover.png",
    [string]$Card  = "D:\game\shinen-amd\bin\scripts\playlist_7.png"
)

Add-Type -AssemblyName System.Drawing
$code = @"
using System;
using System.Drawing;
using System.Drawing.Imaging;
using System.Runtime.InteropServices;

public static class CoverCheck {
    static int Clamp(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }
    static byte[] LoadBgra(string path, out int w, out int h, out int stride) {
        using (var bmp = new Bitmap(path)) {
            w = bmp.Width; h = bmp.Height;
            var rect = new Rectangle(0, 0, w, h);
            var d = bmp.LockBits(rect, ImageLockMode.ReadOnly, PixelFormat.Format32bppArgb);
            stride = d.Stride;
            byte[] bytes = new byte[stride * h];
            Marshal.Copy(d.Scan0, bytes, 0, bytes.Length);
            bmp.UnlockBits(d);
            return bytes;
        }
    }
    public static string Run(string coverPath, string cardPath) {
        int w, h, stride;
        byte[] src = LoadBgra(coverPath, out w, out h, out stride);
        // --- replicating custom_logo_decode_memory on default_cover.png (2945x2896) ---
        int side = Math.Min(w, h), ox = (w - side) / 2, oy = (h - side) / 2;
        // RGBA getter from 32bppArgb memory (B,G,R,A) inside the cropped square
        Func<int,int,int> R = (x,y) => src[(oy+y)*stride + (ox+x)*4 + 2];
        Func<int,int,int> G = (x,y) => src[(oy+y)*stride + (ox+x)*4 + 1];
        Func<int,int,int> B = (x,y) => src[(oy+y)*stride + (ox+x)*4 + 0];
        Func<int,int,int> A = (x,y) => src[(oy+y)*stride + (ox+x)*4 + 3];
        // stage 1: side -> 256, naive bilinear, nearbyint, clamp 0..255
        int[] mid = new int[256*256*4];
        for (int y = 0; y < 256; y++) {
            double sy = (double)y * (side - 1) / 255.0; int y0 = (int)sy, y1 = Math.Min(y0+1, side-1); double fy = sy - y0;
            for (int x = 0; x < 256; x++) {
                double sx = (double)x * (side - 1) / 255.0; int x0 = (int)sx, x1 = Math.Min(x0+1, side-1); double fx = sx - x0;
                for (int c = 0; c < 4; c++) {
                    Func<int,int,int> f = c == 0 ? R : c == 1 ? G : c == 2 ? B : A;
                    double a = f(x0,y0), b = f(x1,y0), d = f(x0,y1), e = f(x1,y1);
                    double top = a + (b-a)*fx, bot = d + (e-d)*fx;
                    mid[(y*256+x)*4+c] = Clamp((int)Math.Round(top + (bot-top)*fy, MidpointRounding.ToEven), 0, 255);
                }
            }
        }
        // --- card actual pixels ---
        int cw, ch, cs;
        byte[] card = LoadBgra(cardPath, out cw, out ch, out cs);
        double sumBug = 0, sumOk = 0; int n = 0;
        for (int y = 1; y < 93; y += 2) {
            double sy = (double)y * 255 / 93.0; int y0 = (int)sy, y1 = Math.Min(y0+1, 255); double fy = sy - y0;
            for (int x = 1; x < 93; x += 2) {
                double sx = (double)x * 255 / 93.0; int x0 = (int)sx, x1 = Math.Min(x0+1, 255); double fx = sx - x0;
                int[] c = new int[4];
                for (int chn = 0; chn < 4; chn++) {
                    double a = mid[(y0*256+x0)*4+chn], b = mid[(y0*256+x1)*4+chn], d = mid[(y1*256+x0)*4+chn], e = mid[(y1*256+x1)*4+chn];
                    double top = a + (b-a)*fx, bot = d + (e-d)*fx;
                    c[chn] = Clamp((int)Math.Round(top + (bot-top)*fy, MidpointRounding.ToEven), 0, 255);
                }
                // composite over card background (memory B=18,G=18,R=24), plugin code path (bug):
                //   d[ch] = (c[ch]*al + d_bg[ch]*(255-al))/255  -- writes c[0] into B slot, c[2] into R slot
                int al = c[3];
                int bugB = (c[0]*al + 18*(255-al)) / 255;
                int bugG = (c[1]*al + 18*(255-al)) / 255;
                int bugR = (c[2]*al + 24*(255-al)) / 255;
                // correct composite (if channels matched): cover R into R slot, B into B slot
                int okB = (c[2]*al + 18*(255-al)) / 255;
                int okG = (c[1]*al + 18*(255-al)) / 255;
                int okR = (c[0]*al + 24*(255-al)) / 255;
                int mem = (12+y)*cs + (12+x)*4;
                int actB = card[mem], actG = card[mem+1], actR = card[mem+2];
                sumBug += Math.Abs(actB-bugB) + Math.Abs(actG-bugG) + Math.Abs(actR-bugR);
                sumOk  += Math.Abs(actB-okB)  + Math.Abs(actG-okG)  + Math.Abs(actR-okR);
                n++;
            }
        }
        return string.Format("samples={0}  MAD(bug=R/B-swapped)={1:F3}  MAD(correct)={2:F3}", n, sumBug/(n*3), sumOk/(n*3));
    }
}
"@
Add-Type -TypeDefinition $code -ReferencedAssemblies System.Drawing
[CoverCheck]::Run($Cover, $Card)
