//! Direct2D on a GDI surface (software DC render target) and text with DirectWrite.
use windows::core::{w, Result, HSTRING, PCWSTR};
use windows::Win32::Foundation::{BOOL, RECT};
use windows::Win32::Graphics::Direct2D::Common::*;
use windows::Win32::Graphics::Direct2D::*;
use windows::Win32::Graphics::DirectWrite::*;
use windows::Win32::Graphics::Dxgi::Common::DXGI_FORMAT_B8G8R8A8_UNORM;
use windows::Win32::Graphics::Gdi::HDC;

#[derive(Clone, Copy, Debug, PartialEq, Default)]
pub struct R {
    pub x: f32,
    pub y: f32,
    pub w: f32,
    pub h: f32,
}

pub const fn r(x: f32, y: f32, w: f32, h: f32) -> R {
    R { x, y, w, h }
}

impl R {
    pub fn has(&self, x: f32, y: f32) -> bool {
        x >= self.x && x < self.x + self.w && y >= self.y && y < self.y + self.h
    }
    pub fn inset(&self, d: f32) -> R {
        r(self.x + d, self.y + d, self.w - 2.0 * d, self.h - 2.0 * d)
    }
    pub fn right(&self) -> f32 {
        self.x + self.w
    }
    pub fn bottom(&self) -> f32 {
        self.y + self.h
    }
    pub fn cut(&self, o: &R) -> R {
        let (x, y) = (self.x.max(o.x), self.y.max(o.y));
        r(x, y, (self.right().min(o.right()) - x).max(0.0), (self.bottom().min(o.bottom()) - y).max(0.0))
    }
    fn f(&self) -> D2D_RECT_F {
        D2D_RECT_F { left: self.x, top: self.y, right: self.right(), bottom: self.bottom() }
    }
}

#[derive(Clone, Copy)]
pub enum F {
    Title,
    Body,
    Strong,
    Small,
    Mono,
    Icon,
    IconSmall,
}

pub struct Gfx {
    rt: ID2D1DCRenderTarget,
    dw: IDWriteFactory,
    fonts: Vec<IDWriteTextFormat>,
    brush: ID2D1SolidColorBrush,
    image: Option<(u64, ID2D1Bitmap)>,
}

fn color(c: u32) -> D2D1_COLOR_F {
    D2D1_COLOR_F { r: (c >> 16 & 255) as f32 / 255.0, g: (c >> 8 & 255) as f32 / 255.0, b: (c & 255) as f32 / 255.0, a: 1.0 }
}

impl Gfx {
    pub fn new() -> Result<Gfx> {
        unsafe {
            let d2d: ID2D1Factory = D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, None)?;
            let rt = d2d.CreateDCRenderTarget(&D2D1_RENDER_TARGET_PROPERTIES {
                r#type: D2D1_RENDER_TARGET_TYPE_SOFTWARE, // CPU and GDI only
                pixelFormat: D2D1_PIXEL_FORMAT { format: DXGI_FORMAT_B8G8R8A8_UNORM, alphaMode: D2D1_ALPHA_MODE_IGNORE },
                dpiX: 96.0,
                dpiY: 96.0,
                usage: D2D1_RENDER_TARGET_USAGE_GDI_COMPATIBLE,
                minLevel: D2D1_FEATURE_LEVEL_DEFAULT,
            })?;
            let dw: IDWriteFactory = DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED)?;
            let mut all = None;
            dw.GetSystemFontCollection(&mut all, false)?;
            let all = all.unwrap();
            // The first one that exists: Windows 11, then Windows 10
            let pick = |names: &[PCWSTR]| {
                *names.iter().find(|n| {
                    let (mut i, mut ok) = (0, BOOL(0));
                    all.FindFamilyName(**n, &mut i, &mut ok).is_ok() && ok.as_bool()
                }).unwrap_or(&w!("Segoe UI"))
            };
            let ui = pick(&[w!("Segoe UI Variable Text"), w!("Segoe UI")]);
            let mono = pick(&[w!("Cascadia Mono"), w!("Consolas")]);
            let icon = pick(&[w!("Segoe Fluent Icons"), w!("Segoe MDL2 Assets")]);
            // The language decides which font draws each character when the main one lacks it (Japanese)
            let locale = HSTRING::from(crate::i18n::LANGS[crate::i18n::current()].code);
            let mut fonts = Vec::new();
            for (family, weight, size) in [
                (ui, DWRITE_FONT_WEIGHT_SEMI_BOLD, 18.0), (ui, DWRITE_FONT_WEIGHT_NORMAL, 13.5), (ui, DWRITE_FONT_WEIGHT_SEMI_BOLD, 13.5),
                (ui, DWRITE_FONT_WEIGHT_NORMAL, 12.0), (mono, DWRITE_FONT_WEIGHT_NORMAL, 11.0), (icon, DWRITE_FONT_WEIGHT_NORMAL, 16.0), (icon, DWRITE_FONT_WEIGHT_NORMAL, 13.0),
            ] {
                let f = dw.CreateTextFormat(family, None, weight, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, size, &locale)?;
                let sign = dw.CreateEllipsisTrimmingSign(&f)?;
                f.SetTrimming(&DWRITE_TRIMMING { granularity: DWRITE_TRIMMING_GRANULARITY_CHARACTER, delimiter: 0, delimiterCount: 0 }, &sign)?;
                fonts.push(f);
            }
            let brush = rt.CreateSolidColorBrush(&color(0), None)?;
            Ok(Gfx { rt, dw, fonts, brush, image: None })
        }
    }

    pub fn begin(&self, dc: HDC, w: i32, h: i32, scale: f32, bg: u32) -> Result<()> {
        unsafe {
            self.rt.BindDC(dc, &RECT { left: 0, top: 0, right: w, bottom: h })?;
            self.rt.SetDpi(96.0 * scale, 96.0 * scale);
            self.rt.BeginDraw();
            self.rt.Clear(Some(&color(bg)));
            Ok(())
        }
    }

    pub fn end(&self) -> Result<()> {
        unsafe { self.rt.EndDraw(None, None) }
    }

    fn ink(&self, c: u32) -> &ID2D1SolidColorBrush {
        unsafe { self.brush.SetColor(&color(c)) };
        &self.brush
    }

    pub fn fill(&self, a: R, radius: f32, c: u32) {
        unsafe { self.rt.FillRoundedRectangle(&D2D1_ROUNDED_RECT { rect: a.f(), radiusX: radius, radiusY: radius }, self.ink(c)) }
    }

    pub fn frame(&self, a: R, radius: f32, width: f32, c: u32) {
        unsafe { self.rt.DrawRoundedRectangle(&D2D1_ROUNDED_RECT { rect: a.f(), radiusX: radius, radiusY: radius }, self.ink(c), width, None) }
    }

    pub fn clip(&self, a: R) {
        unsafe { self.rt.PushAxisAlignedClip(&a.f(), D2D1_ANTIALIAS_MODE_ALIASED) }
    }

    pub fn unclip(&self) {
        unsafe { self.rt.PopAxisAlignedClip() }
    }

    fn layout(&self, s: &str, f: F, w: f32, h: f32, wrap: bool) -> Option<IDWriteTextLayout> {
        unsafe {
            let l = self.dw.CreateTextLayout(&HSTRING::from(s).as_wide(), &self.fonts[f as usize], w.max(0.0), h.max(0.0)).ok()?;
            let _ = l.SetWordWrapping(if wrap { DWRITE_WORD_WRAPPING_WRAP } else { DWRITE_WORD_WRAPPING_NO_WRAP });
            Some(l)
        }
    }

    /// Width of a text on one line
    pub fn width(&self, s: &str, f: F) -> f32 {
        let Some(l) = self.layout(s, f, 10000.0, 100.0, false) else { return 0.0 };
        let mut m = DWRITE_TEXT_METRICS::default();
        unsafe {
            let _ = l.GetMetrics(&mut m);
        }
        m.width.ceil()
    }

    /// align: 0 left, 1 center, 2 right. Vertically centered.
    pub fn text(&self, s: &str, f: F, a: R, c: u32, align: u8) {
        // Debug builds report the texts that do not fit: used to check every language at the minimum size
        #[cfg(debug_assertions)]
        if self.width(s, f) > a.w + 0.5 {
            eprintln!("TRIMMED {} | {:.0} > {:.0}", s, self.width(s, f), a.w);
        }
        let Some(l) = self.layout(s, f, a.w, a.h, false) else { return };
        unsafe {
            let _ = l.SetTextAlignment([DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_TEXT_ALIGNMENT_TRAILING][align as usize]);
            let _ = l.SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
            self.rt.DrawTextLayout(D2D_POINT_2F { x: a.x, y: a.y }, &l, self.ink(c), D2D1_DRAW_TEXT_OPTIONS_CLIP);
        }
    }

    /// Text on several lines; returns its height. With color None it only measures.
    pub fn para(&self, s: &str, f: F, x: f32, y: f32, w: f32, c: Option<u32>, center: bool) -> f32 {
        let Some(l) = self.layout(s, f, w, 10000.0, true) else { return 0.0 };
        unsafe {
            if center {
                let _ = l.SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
            }
            if let Some(c) = c {
                self.rt.DrawTextLayout(D2D_POINT_2F { x, y }, &l, self.ink(c), D2D1_DRAW_TEXT_OPTIONS_NONE);
            }
            let mut m = DWRITE_TEXT_METRICS::default();
            let _ = l.GetMetrics(&mut m);
            m.height
        }
    }

    pub fn image(&mut self, id: u64, w: u32, h: u32, bgra: &[u8], to: R) {
        unsafe {
            if self.image.as_ref().map_or(true, |i| i.0 != id) {
                self.image = self.rt.CreateBitmap(
                    D2D_SIZE_U { width: w, height: h }, Some(bgra.as_ptr() as *const _), w * 4,
                    &D2D1_BITMAP_PROPERTIES { pixelFormat: D2D1_PIXEL_FORMAT { format: DXGI_FORMAT_B8G8R8A8_UNORM, alphaMode: D2D1_ALPHA_MODE_IGNORE }, dpiX: 96.0, dpiY: 96.0 },
                ).ok().map(|b| (id, b));
            }
            if let Some((_, b)) = &self.image {
                self.rt.DrawBitmap(b, Some(&to.f()), 1.0, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR, None);
            }
        }
    }
}
