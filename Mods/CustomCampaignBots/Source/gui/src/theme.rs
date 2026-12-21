use egui::{Color32, Context, Stroke};

// Palette lifted from the Project LP workbench (frontend/src/style.css).
pub const BG: Color32 = Color32::from_rgb(0x10, 0x13, 0x18);
pub const PANEL: Color32 = Color32::from_rgb(0x17, 0x1c, 0x23);
pub const PANEL2: Color32 = Color32::from_rgb(0x18, 0x1d, 0x25);
pub const LINE: Color32 = Color32::from_rgb(0x29, 0x30, 0x3a);
pub const MUTED: Color32 = Color32::from_rgb(0x85, 0x90, 0xa1);
pub const TEXT: Color32 = Color32::from_rgb(0xd8, 0xdf, 0xe9);
pub const ORANGE: Color32 = Color32::from_rgb(0xee, 0x9d, 0x54);
pub const BTN: Color32 = Color32::from_rgb(0x20, 0x26, 0x30);
pub const BTN_HOVER: Color32 = Color32::from_rgb(0x30, 0x39, 0x47);
pub const BTN_LINE: Color32 = Color32::from_rgb(0x32, 0x3b, 0x48);
pub const WARN_BG: Color32 = Color32::from_rgb(0x48, 0x2c, 0x25);
pub const WARN_TEXT: Color32 = Color32::from_rgb(0xf6, 0xc6, 0xad);
pub const OK_TEXT: Color32 = Color32::from_rgb(0x9c, 0xc9, 0xec);
pub const TILE: f32 = 112.0;
pub const PICKER_CELL: f32 = 100.0;

pub fn apply_fonts(ctx: &Context) {
    let mut fonts = egui::FontDefinitions::default();
    if let Ok(data) = std::fs::read(std::path::Path::new(r"C:\Windows\Fonts\segoeui.ttf")) {
        fonts
            .font_data
            .insert("segoe".to_owned(), egui::FontData::from_owned(data).into());
    }
    if let Ok(data) = std::fs::read(std::path::Path::new(r"C:\Windows\Fonts\consolas.ttf")) {
        fonts.font_data.insert(
            "consolas".to_owned(),
            egui::FontData::from_owned(data).into(),
        );
    }
    for (_family, list) in fonts.families.iter_mut() {
        let is_mono = list.iter().any(|f| f == "Hack");
        let pick = if is_mono { "consolas" } else { "segoe" };
        if fonts.font_data.contains_key(pick) {
            list.insert(0, pick.to_owned());
        }
    }
    ctx.set_fonts(fonts);
}

pub fn apply_style(ctx: &Context) {
    let mut v = egui::Visuals::dark();
    v.override_text_color = Some(TEXT);
    v.panel_fill = BG;
    v.window_fill = PANEL;
    v.extreme_bg_color = Color32::from_rgb(0x10, 0x14, 0x1a);
    v.faint_bg_color = PANEL2;
    v.widgets.noninteractive.bg_fill = BG;
    v.widgets.noninteractive.bg_stroke = Stroke::new(1.0_f32, LINE);
    v.widgets.inactive.weak_bg_fill = BTN;
    v.widgets.inactive.bg_fill = BTN;
    v.widgets.inactive.bg_stroke = Stroke::new(1.0_f32, BTN_LINE);
    v.widgets.hovered.weak_bg_fill = BTN_HOVER;
    v.widgets.hovered.bg_fill = BTN_HOVER;
    v.widgets.hovered.bg_stroke = Stroke::new(1.0_f32, Color32::from_rgb(0x4c, 0x59, 0x69));
    v.widgets.active.weak_bg_fill = BTN;
    v.widgets.active.bg_fill = BTN;
    v.selection.bg_fill = Color32::from_rgb(0x59, 0x41, 0x28);
    v.selection.stroke = Stroke::new(1.0_f32, ORANGE);
    ctx.set_visuals(v);
}
