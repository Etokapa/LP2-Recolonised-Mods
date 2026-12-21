use egui::{
    pos2, vec2, Align, Align2, Color32, FontId, Id, Key, Pos2, Rect, RichText, Sense, Stroke, Ui,
};

use crate::catalog::{Selection, Variant, PREFIXES};
use crate::theme::*;
use crate::{App, Picker};

pub fn selection_stem(cat: usize, sel: Selection) -> String {
    format!("{}{:02x}{:02x}", PREFIXES[cat].0, sel.set, sel.variant)
}

pub fn selection_code(cat: usize, sel: Selection) -> String {
    format!("{}{:02x}", selection_stem(cat, sel), sel.color)
}

pub(crate) const UV_RECT: Rect = Rect::from_min_max(Pos2::new(0.0, 0.0), Pos2::new(1.0, 1.0));

/// A drawn cross: the bundled fonts have no multiplication-x glyph, so a text
/// label would render as a "missing glyph" box.
pub(crate) fn paint_cross(painter: &egui::Painter, rect: Rect, width: f32, color: Color32) {
    let inner = rect.shrink(rect.width().min(rect.height()) * 0.28);
    let stroke = Stroke::new(width, color);
    painter.line(vec![inner.left_top(), inner.right_bottom()], stroke);
    painter.line(vec![inner.right_top(), inner.left_bottom()], stroke);
}

enum Action {
    Assign(Selection),
    ClearDefault,
    None,
}

impl App {
    pub fn show_picker(&mut self, ctx: &egui::Context) {
        if self.picker.is_none() {
            return;
        }
        let Some(mut picker) = self.picker.take() else {
            return;
        };
        let mut action = Action::None;
        // The picker owns the central area: slots pin to the top, the preset
        // bar to the bottom, and this panel grows with the window.
        egui::CentralPanel::default().show(ctx, |ui| {
            if ctx.input(|i| i.key_pressed(Key::Escape)) {
                picker.open = false;
            }
            // Custom header: centered title, close button at the right edge.
            let title = format!("{} - roster slot {}", PREFIXES[picker.cat].1, picker.slot);
            let (hr, _) = ui.allocate_exact_size(vec2(ui.available_width(), 30.0), Sense::hover());
            ui.painter().text(
                hr.center(),
                Align2::CENTER_CENTER,
                title,
                FontId::proportional(17.0),
                TEXT,
            );
            let close = Rect::from_min_max(hr.max - vec2(32.0, 28.0), hr.max - vec2(2.0, 2.0));
            let cresp = ui.allocate_rect(close, Sense::click());
            ui.painter().rect_filled(
                close,
                5.0,
                if cresp.hovered() {
                    BTN_HOVER
                } else {
                    Color32::TRANSPARENT
                },
            );
            paint_cross(
                ui.painter(),
                Rect::from_center_size(close.center(), vec2(10.0, 10.0)),
                1.5_f32,
                if cresp.hovered() { TEXT } else { MUTED },
            );
            if cresp.clicked() {
                picker.open = false;
            }
            ui.separator();
            action = self.picker_contents(ui, &mut picker);
        });
        match action {
            Action::Assign(sel) => {
                self.slots[picker.slot][picker.cat] = Some(sel);
                self.dirty = true;
                self.status_ok(&format!(
                    "Slot {} {} set to {} - press Save to write the INI",
                    picker.slot,
                    PREFIXES[picker.cat].1,
                    selection_code(picker.cat, sel)
                ));
            }
            Action::ClearDefault => {
                self.slots[picker.slot][picker.cat] = None;
                self.dirty = true;
                self.status_ok(&format!(
                    "Slot {} {} set back to its default - press Save to write the INI",
                    picker.slot, PREFIXES[picker.cat].1
                ));
            }
            Action::None => {}
        }
        self.picker = if picker.open { Some(picker) } else { None };
    }

    fn picker_contents(&mut self, ui: &mut Ui, picker: &mut Picker) -> Action {
        let current = self.slots[picker.slot][picker.cat];
        let mut action = Action::None;

        // The grid owns everything from just under the header down to a button
        // strip pinned to the bottom of the panel, so it grows with the window.
        let avail = ui.available_rect_before_wrap();
        let body = Rect::from_min_max(avail.min, pos2(avail.max.x, avail.max.y - 46.0));
        let buttons = Rect::from_min_max(
            pos2(body.min.x, body.max.y - 32.0),
            pos2(body.max.x, body.max.y),
        );
        let body_area = Rect::from_min_max(body.min, pos2(body.max.x, buttons.min.y - 4.0));
        // A dedicated child region keeps the grid at the full body height:
        // nesting `Ui::vertical` would inherit a squeezed `max_rect` instead.
        let mut grid_ui = ui.new_child(
            egui::UiBuilder::new()
                .id_salt("picker-grid")
                .max_rect(body_area)
                .layout(egui::Layout::top_down(Align::LEFT)),
        );
        {
            let ui = &mut grid_ui;
            ui.add_sized(
                [ui.available_width(), 24.0],
                egui::TextEdit::singleline(&mut picker.query).hint_text("search code or name..."),
            );
            let query = picker.query.trim().to_lowercase();
            let list: Vec<Variant> = self.catalog.cats[picker.cat]
                .iter()
                .filter(|v| {
                    query.is_empty()
                        || v.id.contains(&query)
                        || self
                            .names
                            .get(&v.id)
                            .map(|a| a.to_lowercase().contains(&query))
                            .unwrap_or(false)
                })
                .cloned()
                .collect();
            ui.label(
                RichText::new(format!(
                    "{} parts available - clicking a tile assigns it, \
                     its arrows pick which color",
                    list.len()
                ))
                .small()
                .color(MUTED),
            );
            egui::ScrollArea::vertical()
                .id_salt("picker-scroll")
                .auto_shrink([false, false])
                .show(ui, |ui| {
                    let cols = (((ui.available_width() - 6.0) / (PICKER_CELL + 6.0)).floor()
                        as usize)
                        .max(1);
                    let mut last_set = None;
                    let mut index = 0;
                    while index < list.len() {
                        if last_set != Some(list[index].set) {
                            ui.add_space(7.0);
                            ui.label(
                                RichText::new(format!("SET {:02x}", list[index].set))
                                    .small()
                                    .weak(),
                            );
                            last_set = Some(list[index].set);
                        }
                        let row_end = (index + cols).min(list.len());
                        ui.horizontal(|ui| {
                            for j in index..row_end {
                                if let Some(sel) = self.variant_cell(ui, &list[j], picker, current)
                                {
                                    action = Action::Assign(sel);
                                }
                                if j + 1 < row_end {
                                    ui.add_space(6.0);
                                }
                            }
                        });
                        index = row_end;
                    }
                    if list.is_empty() {
                        ui.label(RichText::new("No parts match.").color(MUTED));
                    }
                });
        }

        let mut button_ui = ui.new_child(
            egui::UiBuilder::new()
                .id_salt("picker-buttons")
                .max_rect(buttons)
                .layout(egui::Layout::left_to_right(Align::Center)),
        );
        button_ui.horizontal(|ui| {
            if ui.button("Close").clicked() {
                picker.open = false;
            }
            if current.is_some()
                && ui
                    .button("Set default")
                    .on_hover_text("Leave this category at the native appearance")
                    .clicked()
            {
                action = Action::ClearDefault;
            }
            ui.with_layout(egui::Layout::right_to_left(Align::Center), |ui| {
                match current {
                    Some(sel) => ui.label(
                        RichText::new(format!("now: {}", selection_code(picker.cat, sel)))
                            .monospace()
                            .color(ORANGE),
                    ),
                    None => ui.label(RichText::new("now: default").color(MUTED)),
                };
            });
        });

        action
    }

    /// One grid tile: the thumbnail, the game's banner for the recolor a click
    /// would assign, arrows cycling that recolor, then the in-game name and the
    /// file stem. Returns the selection if the tile was clicked.
    fn variant_cell(
        &mut self,
        ui: &mut Ui,
        v: &Variant,
        picker: &mut Picker,
        current: Option<Selection>,
    ) -> Option<Selection> {
        let w = PICKER_CELL;
        let h = PICKER_CELL + 62.0;
        let (rect, resp) = ui.allocate_exact_size(vec2(w, h), Sense::click());
        let img = Rect::from_min_size(rect.min, vec2(w, w));
        let painter = ui.painter();
        painter.rect_filled(img, 5.0, PANEL2);
        if let Some(tex) = self.tex(ui.ctx(), &v.id) {
            painter.image(tex.id(), img, UV_RECT, Color32::WHITE);
        }
        // The recolor this tile hands out: remembered per tile, and always one
        // the mod can actually load (a missing archive would silently fall back).
        let chosen = picker
            .banner_colors
            .get(&v.id)
            .copied()
            .filter(|c| v.colors.contains(c))
            .or_else(|| v.colors.first().copied())
            .unwrap_or(0);
        let arrow_w = 13.0;
        let band_y = img.max.y + 5.0;
        let band_h = 14.0;
        let band = Rect::from_min_max(
            pos2(rect.min.x + arrow_w + 1.0, band_y),
            pos2(rect.max.x - arrow_w - 1.0, band_y + band_h),
        );
        if let Some(tex) = self.banner(ui.ctx(), &v.id, chosen) {
            painter.image(tex.id(), band, UV_RECT, Color32::WHITE);
        } else {
            painter.rect_filled(band, 2.0, PANEL2);
        }
        let la = Rect::from_min_max(
            pos2(rect.min.x, band_y),
            pos2(rect.min.x + arrow_w, band_y + band_h),
        );
        let ra = Rect::from_min_max(
            pos2(rect.max.x - arrow_w, band_y),
            pos2(rect.max.x, band_y + band_h),
        );
        let multi = v.colors.len() > 1;
        let lr = ui.interact(
            la,
            Id::new((v.id.as_str(), 'l')),
            if multi {
                Sense::click()
            } else {
                Sense::hover()
            },
        );
        let rr = ui.interact(
            ra,
            Id::new((v.id.as_str(), 'r')),
            if multi {
                Sense::click()
            } else {
                Sense::hover()
            },
        );
        // Step to the neighbouring recolor this part actually offers.
        let step = |dir: isize| -> u8 {
            let n = v.colors.len() as isize;
            let pos = v
                .colors
                .iter()
                .position(|c| *c == chosen)
                .unwrap_or(0)
                .saturating_add_signed(dir);
            v.colors[(pos as isize).rem_euclid(n) as usize]
        };
        if lr.clicked() {
            picker.banner_colors.insert(v.id.clone(), step(-1));
        }
        if rr.clicked() {
            picker.banner_colors.insert(v.id.clone(), step(1));
        }
        for (a, hovered) in [(la, lr.hovered()), (ra, rr.hovered())] {
            if hovered && multi {
                painter.rect_filled(a, 3.0, BTN_HOVER);
            }
            painter.text(
                a.center(),
                Align2::CENTER_CENTER,
                if a == la { "\u{25c0}" } else { "\u{25b6}" },
                FontId::proportional(8.5),
                if !multi {
                    Color32::from_rgb(0x4a, 0x54, 0x62)
                } else if hovered {
                    TEXT
                } else {
                    Color32::from_rgb(0x9a, 0xa5, 0xb4)
                },
            );
        }
        let is_current = current
            .map(|c| c.set == v.set && c.variant == v.variant)
            .unwrap_or(false);
        let stroke = if is_current {
            Stroke::new(2.0_f32, ORANGE)
        } else if resp.hovered() {
            Stroke::new(1.0_f32, Color32::from_rgb(0x6f, 0x80, 0x93))
        } else {
            Stroke::new(1.0_f32, Color32::from_rgb(0x33, 0x3b, 0x46))
        };
        painter.rect_stroke(
            Rect::from_min_max(rect.min, pos2(rect.max.x, band_y + band_h)),
            5.0,
            stroke,
            egui::StrokeKind::Inside,
        );
        // Game name on top (white), file stem beneath in the muted color.
        let code_y = img.max.y + 30.0;
        let name_color = if is_current { ORANGE } else { TEXT };
        match self.names.get(&v.id).filter(|a| !a.trim().is_empty()) {
            Some(alias) => {
                let font = FontId::proportional(11.0);
                let maxw = w - 6.0;
                let fits = |s: &str| {
                    ui.fonts(|f| f.layout_no_wrap(s.to_owned(), font.clone(), name_color))
                        .rect
                        .width()
                        <= maxw
                };
                let mut label = alias.clone();
                if !fits(&label) {
                    loop {
                        label.pop();
                        while label.ends_with(' ') {
                            label.pop();
                        }
                        if label.chars().count() <= 2 {
                            break;
                        }
                        if fits(&format!("{label}…")) {
                            label.push('…');
                            break;
                        }
                    }
                }
                painter.text(
                    pos2(rect.center().x, code_y),
                    Align2::CENTER_CENTER,
                    label,
                    font,
                    name_color,
                );
                painter.text(
                    pos2(rect.center().x, code_y + 17.0),
                    Align2::CENTER_CENTER,
                    v.id.as_str(),
                    FontId::monospace(10.5),
                    MUTED,
                );
            }
            None => {
                painter.text(
                    pos2(rect.center().x, code_y),
                    Align2::CENTER_CENTER,
                    v.id.as_str(),
                    FontId::monospace(11.5),
                    name_color,
                );
            }
        }
        let mut assign = None;
        if resp.clicked() && !lr.clicked() && !rr.clicked() {
            assign = Some(Selection {
                set: v.set,
                variant: v.variant,
                color: chosen,
            });
        }
        resp.on_hover_ui(|ui| {
            ui.label(format!("{} - {}", v.id, category_label(&v.id)));
            ui.label(format!(
                "colors: {}",
                v.colors
                    .iter()
                    .map(|c| format!("{:02x}", c))
                    .collect::<Vec<_>>()
                    .join(", ")
            ));
            if is_current {
                ui.colored_label(ORANGE, "currently in this slot");
            }
            ui.label(format!("click to assign {}{:02x}", v.id, chosen));
        });
        assign
    }
}

pub fn category_label(id: &str) -> &'static str {
    PREFIXES
        .iter()
        .find(|(p, _)| id.starts_with(p))
        .map(|(_, l)| *l)
        .unwrap_or("?")
}
